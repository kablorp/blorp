# An HTTP client

Status: approved by Keith, 2026-12-14, with HC1 to HC6 as recommended
("Decisions"). Written against `main` (`14f4f86c3`). Landings 1 to 4
landed on 2026-12-16. Landing 5, HTTPS through Secure Transport, was dropped for
TLS 1.3 in Blorp ([`TLS_PLAN.md`](TLS_PLAN.md)).
One soundness and one ergonomics review found no blockers; their fixes are in
("Reviews").

## Problem

A Blorp program can serve HTTP but cannot fetch anything. The first line a
newcomer would write has nothing to call:

```blorp
import:
    network/http_client as http
```

```text
fetch.brp:2:5: error: could not read module <standard library>/network/http_client.brp: no such file
```

Three pieces are missing:
- **Names.** `tcp.with_connection` takes an `IpAddress`, and nothing turns
  `example.com` into one.
- **The client half of HTTP.** `network/http` reads requests and writes
  responses only.
- **The client itself,** with one deadline from lookup to last byte.

**And most of the web needs HTTPS.** Of 30 well-known sites asked over plain
HTTP, 26 answered: 7 with a page, and 19 with a redirect to `https`. So
without HC1, demos suit local services and a few sites.

## Background

- **Decided** (`LIBRARY_DOMAINS_PLAN.md`):
  - no third-party code, even where the OS ships it, only the platform's own
    interfaces;
  - LD2: an operation that blocks is a runtime native in `system_job`;
  - LD3: no TLS for now, and an HTTPS client later means TLS in Blorp, or
    none on Linux.
- **Keith, 2026-12-08:** a location is a value (`Url`), and so are requests
  and responses. A whole-body exchange is a plain impure call. Streams and
  held connections are lent in a scope.
- **Names:** NW6 (`NETWORKING_PLAN.md`) approved `network/dns` and
  `network/http_client`. `MANIFEST_PERMISSIONS_PLAN.md` settled
  `http.send` as the one HTTP gateway, over an `HttpRequest`.
- **No wall clock is needed.** A plain client reads only `elapsed()`.

**The spike.** The Blorp below compiled and ran in a scratch copy of the
library, with a stand-in for the lookup native; only section 3's fault split
did not. The C is from a separate prototype. "Evidence" gives the results.

## Proposed solution

```blorp
-- Checks many pages at once: `blorp run links.brp URL URL ...`
import:
    console/output: print
    list: List methods
    network/http_client as http
    url: to_url


func status_line(text: String) -> String:
    match text.to_url():
        Err(error):
            "${text}: ${error}"
        Ok(url):
            match http.get(url):
                Ok(response): "${text}: ${response.status}"
                Err(error): "${text}: ${error}"


func main(arguments: List[String]) -> Int:
    allow Clock, Console, Network:
        lines = arguments
            .drop(1)
            .concurrently(8)
            .map(status_line)

        for line in lines:
            print(line)

    0
```

**A 404 is an `Ok`.** `Err` means there is no response. So that nobody saves
an error page as data, `network/http` gains `status.is_success()` (200 to
299), which `get`'s docstring names. A `Status` prints as `404 Not Found`.

### 1. The client (`network/http_client.brp`)

```blorp
---
A request to send. Build one with `http_request` and change it with a record update.
---
record HttpRequest {
    method: Method,
    url: Url,
    -- Written in order after `host`.
    fields: List[Field],
    body: Bytes,
    -- For the whole exchange: the name's lookup, connecting, sending and receiving.
    timeout: Duration,
    -- The most content the response may hold; more is `ResponseTooLarge`.
    max_body_bytes: Int
}


record HttpResponse {
    status: Status,
    fields: List[Field],
    body: Bytes,
    -- The URL that answered: the request's, or the last redirect's.
    url: Url
}


union HttpError:
    InvalidUrl
    HttpsUnavailable
    HostNotFound
    -- The name service did not answer, or failed.
    LookupUnavailable
    Refused
    Unreachable
    TimedOut
    Cancelled
    -- The server closed the connection before its response was whole.
    Closed
    InvalidResponse(ResponseFault)
    -- More than `max_body_bytes`.
    ResponseTooLarge
    OutOfResources
    OtherOs(Int)


-- A request with no fields and no body, a 30-second timeout and a 16 MiB limit.
pure func http_request(method: Method, url: Url) -> HttpRequest

-- One exchange. It never follows a redirect, so each call reaches exactly the host
-- its URL names.
func send(request: HttpRequest) -> Result[HttpResponse, HttpError]

-- `GET url`, following up to 10 redirects.
func get(url: Url) -> Result[HttpResponse, HttpError]

-- Sends `request`, then each redirect, up to `limit` of them, within its one timeout.
func send_following(request: HttpRequest, limit: Int) -> Result[HttpResponse, HttpError]
```

**Anything else** is a record update. `get`'s docstring shows the first:

```blorp
func quick_get(url: Url) -> Result[http.HttpResponse, http.HttpError]:
    { http_request(GET, url) | timeout = seconds(2) }.send_following(10)


func send_order(url: Url, fields: List[Field]) -> Result[HttpResponse, HttpError]:
    request = { http_request(POST, url) |
        fields = fields,
        body = "{\"size\": \"large\"}".to_bytes(),
        timeout = seconds(5)
    }

    http.send(request)
```

**Fields** are made once and read by name, through two new functions in
`network/http` that servers can use too (HC6):

```blorp
fields = to_fields([("content-type", "application/json"), ("authorization", "Bearer abc")])

kind = response.fields
    .find_field("Content-Type")
    .get_or("no type")
```

**One exchange per connection.** `write_request` sends `connection: close`.
Reuse needs a connection lent in a scope, so it comes later.

**Trying each address.** Only a failure to connect moves to the next address.
Once connected, the server may have acted on the request, so it is never sent
twice. The type keeps the two apart:

```blorp
-- Whether an exchange failed before its connection opened, when the next address
-- may still answer, or after, when the server may have acted on the request.
private union Attempt:
    NotConnected(HttpError)
    Failed(HttpError)


private func exchange_with_any(
    addresses: NonEmptyList[IpAddress],
    port: Int,
    request: HttpRequest,
    deadline: Duration
) -> Result[HttpResponse, HttpError]:
    share = connect_share(deadline, addresses.length())

    match exchange_at(addresses.head, port, share, request, deadline):
        Ok(response):
            Ok(response)
        Err(Failed(error)):
            Err(error)
        Err(NotConnected(HttpError.Cancelled)):
            Err(HttpError.Cancelled)
        Err(NotConnected(error)):
            match addresses.tail.to_non_empty_list():
                Some(rest): exchange_with_any(rest, port, request, deadline)
                None: Err(error)
```

`connect_share` gives each untried address an equal share of the time left, or
two seconds if that is more, and never more than is left, as Go's dialer does.
`with_connection`'s `on_error` builds `NotConnected`, and the body's errors
become `Failed`, so nothing is guessed from an error's name. `TimedOut` and
`Closed` do not say whether the server acted, and the docstring says so.

**A send that the peer resets still reads,** since a server may answer 413 and
close before it has read the body.

**Redirects** (`redirected`, pure) are 301, 302, 303, 307 and 308 with a
`location`:
- 303 becomes a `GET`, and so does a `POST` answered 301 or 302. 307 and 308
  keep the method and the body, even to another origin.
- To another scheme, host or port, only `accept`, `accept-encoding`,
  `accept-language`, `content-type` and `user-agent` are carried. A field
  outside that list may hold a secret, such as `authorization`, `cookie` or a
  vendor's `x-api-key`, so a new one is dropped by default.
- From `https` to `http` is not followed. A URL with user info is
  `InvalidUrl`, so a redirect cannot add credentials.
- Past the limit, the last redirect is returned as it came.

**Waiting.**
- A cancelled task's lookup, connect and receive end at once with
  `Cancelled`. A send does not: `tcp.send` cannot be cancelled, so a stalled
  upload holds its task until the timeout.
- The request is written whole before the response is read, so a server that
  answers at length without reading could stall both, until the timeout.

### 2. Names (`network/dns.brp`)

```blorp
---
The addresses of `name`, in the order the system says to try them (RFC 6724), each
once. An address's own text, such as `127.0.0.1`, is that address, without a lookup.
A link-local address that needs an interface is left out, since an `IpAddress` names
none.
---
func lookup(name: String, timeout: Duration) -> Result[NonEmptyList[IpAddress], LookupError]:
    match name.to_ip_address():
        Some(address):
            Ok({ head = address, tail = [] })
        None:
            if name.is_host_name():
                match native_lookup(name, timeout.to_nanoseconds()):
                    Ok(texts): addresses_of(texts)
                    Err(code): Err(error_of(code))
            else:
                Err(InvalidName)
```

`LookupError` is `InvalidName | NotFound | Unavailable | TimedOut | Cancelled
| OutOfResources | OtherOs(Int)`. The runtime maps `getaddrinfo`'s codes to
its own, since they differ by platform: "no such name" is 8 on macOS and −2
on glibc.

**`is_host_name` is a security check.** `getaddrinfo` reads numbers as
addresses: `2130706433`, `0x7f.1` and `127.1` all gave 127.0.0.1, on macOS
and on glibc. A program that refuses `127.0.0.1` by name would miss them. So
a name whose last label is a number is `InvalidName`. (The WHATWG URL Standard
reads such a host as an address, never as a name.) A NUL, which would cut the
C text short, is refused too, with every byte but letters, digits, `-`, `_`
and `.`.

**The native (HC2).** `getaddrinfo` cannot be cancelled, and took 5 s on
macOS and 10 s on glibc when nobody answered. So a detached thread runs it,
and the job that waits can leave. The two share one record, which the last to
leave frees:

```c
struct blorp_lookup{
    atomic_int holders;      /* the thread and its waiter; the last to leave frees it */
    int finished;            /* the write end of the waiter's pipe, which the thread closes */
    int code;
    int number;              /* errno, when code is EAI_SYSTEM */
    struct addrinfo *found;
    char name[];
};
static void *blorp_lookup_run(void *argument){
struct blorp_lookup *const lookup=argument;
const struct addrinfo hints={.ai_flags=AI_ADDRCONFIG,.ai_family=AF_UNSPEC,.ai_socktype=SOCK_STREAM};
lookup->code=getaddrinfo(lookup->name,NULL,&hints,&lookup->found);
lookup->number=errno;
atomic_fetch_sub_explicit(&blorp_lookups_running,1,memory_order_relaxed);
const int finished=lookup->finished;
blorp_lookup_leave(lookup);
(void)close(finished);
return NULL;
}
```

- **Its pipe comes from `blorp_process_pipe`,** which holds the fork lock. A
  child that inherited the write end would keep the waiter asleep until its
  deadline (probed).
- **It starts as a pool helper does** (`blorp_blocking_spawn`), detached,
  with the same stack size, and with every signal blocked throughout.
- **If the pipe or the thread cannot be made,** the waiting half undoes what
  it did and returns `OutOfResources`. Nothing aborts.
- **The thread leaves the record, then closes the pipe.** A close publishes
  nothing under C's memory model, so the waiter it wakes reads `holders` with
  acquire, finds 1, and may then read the result. In the other order,
  ThreadSanitizer reported a race.
- **The pool does not change.** The waiting half is an ordinary
  `FallibleCancellable` body, as `tcp.connect`'s is. It waits in
  `blorp_wait_readable` on the pipe, the cancel and the deadline.
- **A bound.** At most 256 lookups run at once, abandoned ones included until
  the system gives up on them. One more is `OutOfResources`, so a dead name
  server cannot pile up threads. The docstring says so.

### 3. The client half of `network/http`

```blorp
---
How a response's body is framed (RFC 9112, section 6.3).
---
fixed union ResponseFraming:
    Framed(Framing)
    -- Neither a length nor `chunked`: the content is all bytes until the server
    -- closes the connection.
    UntilClose


---
A final response's head: what the reader read before the content.
---
private_create record ResponseHead {
    status: Status,
    -- In order, repeats kept.
    fields: List[Field],
    framing: ResponseFraming
}


pure func read_response_head(
    received: Bytes,
    start: Int,
    previously_received: Int,
    method: Method,
    limits: Limits
) -> ReadOutcome[ResponseHead, ResponseFault]


-- None unless the URL is `http` or `https`, with a host and no user info: a `Url` can
-- be `mailto:a@b`, and no request line fits that.
pure func write_request(
    method: Method,
    url: Url,
    fields: List[Field],
    body: Bytes
) -> Option[Bytes]
```

- **`UntilClose` is its own type,** so a request's head cannot hold it.
- **The method is an argument,** since a response to `HEAD` has a length but
  no content.
- **`Method` is `private_create`,** a checked token, with `GET`, `HEAD`,
  `POST`, `PUT`, `PATCH`, `DELETE` and `OPTIONS` as constants. `Url` and
  `Field` already are, so no caller's text can add a line to the request.
- **Interim responses (1xx) are skipped,** and count against one header
  limit, so a server cannot send them forever. 101 is a fault.
- **`write_request` owns** `host`, `content-length`, `connection` and the
  framing fields, and drops a caller's own, as `write_response` does. A
  `POST`, `PUT` or `PATCH` with no body says `content-length: 0`. It adds
  `user-agent: blorp` unless the caller gives one, since some servers refuse a
  request without it.
- **Strict, with two exceptions.** A status line may leave out the space
  before an empty reason, as some servers do. A folded line in the head is
  read as one field, as RFC 9112, section 5.2, requires of a user agent.

**Faults split by direction.** Today every fault is a `Rejection`, worded for
a server's log. The spike, reusing it, called an HTTP/2 reply an "invalid
request line". So the shared faults move out, as built in landing 1:

```blorp
-- What is wrong with a message, whichever way it travels.
fixed union MessageFault:
    -- RFC 9112, section 2.1: a request line and a status line are both a start line.
    InvalidStartLine
    UnsupportedVersion
    BareLineEnd
    InvalidFieldName
    HeaderSectionTooLarge
    ConflictingLengths
    InvalidChunk
    BodyTooLarge
    -- ... and the other nine that are not about a request.


-- What only a request can get wrong, and the message's faults.
fixed union Rejection:
    MethodTooLong
    TargetTooLong
    InvalidTarget
    ConnectNotImplemented
    MissingHost
    RepeatedHost
    InvalidHost
    UnsupportedExpectation
    InvalidMessage(MessageFault)


fixed union ResponseFault:
    UnexpectedUpgrade
    InvalidMessage(MessageFault)
```

`ReadOutcome[t]` becomes `ReadOutcome[t, f]`, and `read_body_part` gives a
`MessageFault` directly.

**How the scanners carry them.** The scanners that both directions share return
a private `Halt` (`MoreBytes` or `Refused(MessageFault)`), so they hold no type
parameter. A generic `Halt[f]` does not work: the checker cannot infer a type
parameter that only the result mentions (`cannot infer the type parameter from
the argument`). The request's own scanners (`request_line_at`, `space_after_run`,
`head_of`) return a private `RequestHalt`, and the response's a `ResponseHalt`;
one `in_request` and one `in_response` lift a shared `Halt` into them. The value
checks that never need more bytes (`target_form`, `validated_host`,
`expects_continue`) return `Result[t, Rejection]`.

**The shared receive loop.** `http_server`'s private `receive_until_read` and
`Reading` move, generic in the fault, to an internal `network/_reading.brp`
that both import. `NETWORKING_PLAN.md` left a receive helper waiting for this
second reader. It stays internal.

### 4. Permissions and tests

- **A fetch needs `Network` and `Clock`,** since the deadline reads
  `elapsed()`, as serving does (HC4).
- **A program's tests need no network.** Landed `mock` replaces `send`, and
  `get` and `send_following` go through it:

```blorp
pure func answered(request: HttpRequest) -> Result[HttpResponse, HttpError]:
    Ok({ status = OK, fields = [], body = "sunny".to_bytes(), url = request.url })


func mocked() -> Bool:
    match "http://weather.example/today".to_url():
        Ok(url):
            mock http.send = answered:
                fetch_length(url) == Ok(5)
        Err(_):
            False
```

**`MANIFEST_PERMISSIONS_PLAN.md` needed four corrections,** which its L4
made on 2026-12-21:
1. The manifest path is `network/http_client.send`, not `network/http.send`.
2. `send` is written in Blorp, so it uses `check_permission(Network, request,
   HttpError.PermissionDenied)`, not a `builtin` with `deny =`. `lookup` is a
   gateway too. Both error unions gain `PermissionDenied` then, and not before.
3. A gateway may not call another in its domain, and `send` uses `tcp` and
   `dns`. Their ungated halves move to internal modules, which the branch's
   `seal_gateway_state` allows (read, not run).
4. `allow Network(network/http_client.send(check)):` also needs `Clock`.

A check runs again on each redirect, because each is its own `send`. It sees
the URL's host and not the address it resolves to, so it cannot stop a name
that points at a private address. The README says so.

## Decisions

**HC1. HTTPS.** Small C probes tried Apple's two interfaces, (b) against the 30
sites and both against three bad certificates.
- **(a) None.** Demos stay on plain HTTP.
- **(b) macOS only, through Secure Transport.** It runs over the socket the
  client already has, so deadlines and cancels work as they do now. It shook
  hands with 29 of the 30 sites; the other's certificate had expired, and curl
  refused it too. It refused an expired, a wrong-host and a self-signed
  certificate. But Apple deprecated it in 10.15, and it stops at TLS 1.2.
- **(c) macOS only, through Network.framework.** Current, with TLS 1.3. It
  refused the wrong-host and self-signed certificates; its try at the expired
  one ended in a reset, which settles nothing. It opens its own connection and
  calls back through blocks on its own queue, so the client would need a
  second transport, and macOS builds would need clang.
- **(d) TLS 1.3 in Blorp,** on both platforms. It needs X25519, AES-GCM or
  ChaCha20-Poly1305, HKDF, X.509, RSA and ECDSA, secure random bytes, a wall
  clock and the system's root certificates. My unmeasured guess is 5,000 to
  8,000 lines. The C compiler does not promise constant time, and a mistake
  in checking certificates is silent.
- **Recommended: (b), as its own landing after this plan,** with its own
  brief and soundness review, behind one internal module. It is the smallest
  step to real demos, and the API does not change if (c) or (d) replaces it.
  **The cost:** the same program gives `HttpsUnavailable` on Linux until (d).
- **Dropped, 2026-12-15:** built, then checked against the TLS specifications,
  which found faults inside the library. [`TLS_PLAN.md`](TLS_PLAN.md) is (d),
  approved the same day, and measures the protocol at 2,775 lines without certificates.

**HC2. Name lookup.** (a) `getaddrinfo` on a thread its waiter can leave; (b)
`DNSServiceGetAddrInfo` on macOS, which can be cancelled, and (a) on Linux,
which has no counterpart; (c) a resolver in Blorp over UDP, which would miss
`/etc/hosts`, mDNS and a VPN's resolver. **Recommended: (a).** It is one
implementation, and it agrees with the rest of the machine.

**HC3. Redirects.** (a) `send` never follows, while `get` and
`send_following` do; (b) `send` follows, with a limit in the request.
**Recommended: (a).** A permission check then sees every host.

**HC4. `Clock` for a fetch.** (a) Require it, as `http_server` does; (b)
exempt the library's own deadlines. **Recommended: (a).** The checker keeps
reporting what the code does. The cost is one more word in every `allow`.

**HC5. The `own` fix first (landing 3).** A `var` that a loop carries is
copied at each call when some path leaves the loop without reassigning it
(`NETWORKING_PLAN.md`, "N5's results"). In the client that copies the whole
buffer at each chunk: after one 15 MiB chunk, every one-byte chunk that
arrived alone cost 1.8 ms of CPU. So a hostile server holds most of the one
core until the timeout. (a) Fix `own` before landing 4; (b) land with a note.
**Recommended: (a).** A client talks to servers its author does not run, and
N5 already waits for the fix before serving untrusted clients.

**HC6. Several fields at once.** `to_field` gives an `Option`, so two fields
took the ergonomics reviewer a helper function and nested matches. (a) `to_fields(pairs) -> Option[List[Field]]`, checked when made; (b)
`HttpRequest` holds text pairs, and `send` fails with `InvalidField`.
**Recommended: (a).** One `match` covers any number of fields, and a request
never holds a bad one. Its `None` does not say which pair was bad.

## Evidence

2026-12-14, macOS arm64, and glibc 2.43 in Docker:
- **The client** made 27 requests for awkward responses from a raw server:
  interim, until-close and cut-short ones, an HTTP/2 reply, endless 1xx, and
  bodies over the limit among them. ASan, UBSan and strict leak checking were
  clean. The results are this plan's, with three differences: faults have
  today's names, a folded line is still refused, and under the sanitizers a 10
  MiB chunked body ran past its 2 s timeout (0.08 s without them). `localhost`
  fell through from `::1` to `127.0.0.1`.
- **Strict reading holds up.** It read all 28 replies recorded from
  well-known sites. The largest head was 5.3 kB, against a 16 KiB limit.
  That limit proved too low on 2026-12-16: about 1 in 40 replies from
  `www.cloudflare.com` had an 18.6 kB head. The client now reads heads of up to
  64 KiB, .NET's default too. The worst found for a hostile server to send is
  interim responses with a few short fields each, arriving one by one, since
  each is read again at every later one: about 1.8 s at `-O2` and 14 s at `-O0`.
  At 256 KiB that would be 26 s at `-O2`. Trailer fields stay at 16 KiB.
- **Trailer fields were read again at every arrival** until 2026-12-16: 16 KiB of
  short ones, a byte at a time, cost 7.4 s at `-O2`. The server reads requests with
  the same step, so eight connections that sent 2 kB a second between them kept its
  core busy, and another client's median wait rose from 0.3 to 12 ms.
  `read_body_part` now takes the head step's hint and parses them once, in 3 ms,
  and the same attack leaves that wait at 0.3 ms. A size line of 1,000 bytes of
  extensions is still checked at every arrival, for 8 to 20 µs each.
- **Waiting:** 24 stalled requests, 8 at a time, took 90 s, not 720 s. A
  cancelled `send` ended 10 ms after its 300 ms `first:` timeout.
- **Memory:** a 10 MiB body peaked at 17 to 44 MB of heap. The chunked one's
  resident memory reached 567 MB, which is macOS's malloc keeping the freed
  copies HC5 describes; with that cache off it was 27 MB.
- **The lookup prototype** left at its deadline and at a cancel, with 64
  others running, clean under TSan and ASan on both platforms, waiting with
  `poll`, and with `select` as macOS's runtime does. Exiting with one still
  running was clean too. The runtime's own waits are landing 2's to test.
- **Offline,** glibc still answers `localhost`, with no network at all.

## Landings

| Landing | What | Production lines |
| --- | --- | --- |
| 1 | `network/http`: the fault split, `Method`, the response reader and the request writer. Pure. | +480; built +573: the fault split cost 96 lines the spike had not measured |
| 2 | `network/dns` and its native | +360; landed +491, since the spike measured `dns.brp` alone, with a stand-in for the native |
| 3 | No copy of a carried `var` that nothing reads after the loop (HC5). Done 2026-12-14; landing 4's loop must leave by `break` to gain from it (`NETWORKING_PLAN.md`, "N5's results") | its own brief |
| 4 | `network/_reading` and `network/http_client`, and the README | +600, raised to +650 for what the review found (memory kept past the limit, a cut-off reply read as whole); built +648, counting the 102 lines `http_server` gave up |
| 5 | HTTPS on macOS, through Secure Transport. Dropped | [`TLS_PLAN.md`](TLS_PLAN.md) replaces it |
| 6 | `ResponseHeadersTooLarge` (2026-12-18): a head or trailers past the client's limits, which `InvalidResponse` called invalid HTTP/1.1 with advice to raise a limit the client does not offer. `NETWORKING_PLAN.md`'s N5c had given the client a count of 100 fields a section, Python's `http.client`'s too | +10 (+20); built +9, tests +16. One review: the name, first `ResponseFieldsTooLarge`, and the message now say what a program can and cannot do |

After `blorp format`, the spike measured +326 for landing 1 without the split
or HC6, 195 for `dns.brp`, and 585 for landing 4's two modules, before
`http_server` gives up its copy of the loop. The rest is estimated, so each
ceiling is a trigger for an audit (AGENTS.md).

Landings 1 to 3 are independent, and 4 needs all three. Landing 2 adds one
operation's rows to the compiler, so its self-compile cost should hold within
noise. Landing 3 changes `own`, so its brief sets cost ceilings first, and
`blorp/scripts/self-compile-cost` measures both. No seed rotation is needed,
since `blorp/src` does not import these modules.

## Scope and non-goals

**Later, each on a named need:** connection reuse, streaming bodies,
compression, proxies, cookies, HTTP/2, and racing IPv6 against IPv4.
The client never asks for compression, so a body arrives as it is. A caller
who sends `accept-encoding` gets the bytes the server sent.

**Not this plan's:** the wall clock and the response's `date`; N3b; the rest
of `http_server`, beyond the moved loop and the fault split's call sites.

## Risks and unknowns

- **The fault split cost +96 production lines** of landing 1's +573 (measured
  on the built split alone, after `blorp format`), under its 150. A first try, a
  generic `Halt[f]`, failed in the checker (see "Faults split by direction"); the
  start line became a shared fault, `InvalidStartLine`, so no scanner has an
  impossible arm. The fallback, one union with neutral wording, was not needed.
- **`getaddrinfo` is the system's,** so its answers differ by machine, and
  suites never ask a real name server.
- **The unlanded permissions branch** (`feat/manifest-permissions-l2`) edits
  `network/tcp.brp` too.

## Testing

- **Landing 1:** `test_network/test_http.brp`. Every fault by name and
  message; a head split at each byte; `HEAD`, 204 and 304 with a length; 1xx
  up to the limit; a folded line; a status line with no reason, with and
  without its space; a request that cannot hold a second line. The existing
  request tests pass with only their fault names changed.
- **Landing 2:** a C suite beside `tcp_suite.brp`. Its fixture defines
  `getaddrinfo` as a function the test holds, as `blocking_test.c` already
  does for `pthread_create`, so the runtime carries no hook. It covers found,
  each error code, the deadline, a cancel, a pipe and a thread that cannot be
  made, the 257th lookup, and a child forked during a lookup. It joins
  `make -C blorp test-runtime-tsan`. `test_network/test_dns.brp` covers
  `is_host_name`.
  **Bite:** close the pipe before leaving the record, and TSan must fail.
- **Landing 4:** an e2e fixture in which one program serves the awkward
  responses with `tcp` and fetches them with `http_client`, on a free port of
  `127.0.0.1`. `redirected` has unit tests, secrets across origins first.
  **Bite:** treat `Failed` as `NotConnected`, and the check that one `POST`
  arrives once must fail.

```bash
make -C blorp test-target-e2e TARGET_E2E_SUITES="network"
```

## Acceptance criteria

- [x] `links.brp` above prints one line per URL against `http_server`.
- [x] `2130706433`, `0x7f.1`, `127.1` and a name holding a NUL are
  `InvalidName`, with no lookup made.
- [x] A lookup whose resolver never returns ends within 50 ms of its timeout,
  and of a cancel, in an ordinary build on both platforms. The same suite is
  clean under `make -C blorp test-runtime-tsan`, with no time limit.
- [x] A program that runs a long-lived child during a lookup still gets the
  lookup's answer when it comes.
- [x] A `POST` reaches a server once when the server closes without
  answering.
- [x] A redirect to another origin carries no `authorization`, `cookie` or
  `x-api-key`.
- [x] After landing 3, a 15 MiB chunk and then 2,000 chunks that arrive
  alone cost under 0.5 s of CPU (3.8 s before, 0.05 s now).
- [x] The mocked test above passes with only `Console` allowed.
- [x] `scripts/ci --host mac-studio --job linux-amd64-gcc` passes for
  landings 2 and 4.

## Reviews

- **Soundness** (0 blockers, 7 should-fixes, 5 nits): all taken but one nit,
  a line count from before formatting. The main ones: the fork-safe pipe, a
  lookup that cannot start, and a landing for HC5's fix.
- **Ergonomics** (0 blockers, 5 should-fixes), from six programs written
  against the spike. Taken: `is_success`, a printed `Status`, `find_field`,
  the timeout idiom and HC6. Declined: the URL and the phase in an error, since
  the caller holds the URL, and one `TimedOut` is easier to match.

## Handback

Each landing returns its commit, the evidence for its criteria, its lines
against the ceiling, and what was found but not done. Stop and ask if the
lookup needs a change to the pool, or a decision above does not fit.
