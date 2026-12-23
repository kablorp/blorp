# Networking: sockets, `serve` and an HTTP server

Status: approved by Keith on 2026-12-09 ("Approve as recommended"), NW1 to
NW7 as recommended ("Decisions"). Revision 3, written against main
`c7067c774`. Revision 4 records spike SN1 ("SN1 results") and sets §6's
formula and reserve. Keith read NW7's memory threshold as a cost per
connection on 2026-12-10, so landing 8 does not come before N5
("Decisions"). The same day Keith put network code under
`standard_library/network/`, `http` included (NW6), and revision 5
answered a proposal for receive helpers ("Reviews"). N1 and N2 are done
("Landings"). `serve` and `serve_at` came early, with admission by `limit`
only, and were rebuilt on 5g's callback path ("N3, early", now N3a). N5's
HTTP server followed, all but the response's `date` ("N5's results"), and
then N4's `wait_for_termination` ("N4's results"). Revision 6 brings the
rest up to date with what has landed since, and N5b added the response's
`date` with it ("N5b's results"). N3b finished N3: `serve` races in
`first:` on a lent listener, under a process-wide ceiling ("N3b's
results"). A review then attacked the server, and N5c fixed what it found,
so the README now says how to serve clients it does not trust ("The
server's attack review"). No landing of this plan is due ("Order").
- **Revision 1** was reviewed once for soundness and once for ergonomics.
- **Soundness:** 3 blockers, all taken:
  - a client could abort the server through an `accept` error;
  - `wait_for_termination` in `process.brp` would have needed a seed
    rotation;
  - the claim that no client can abort the server was false as written.

  It also found 12 should-fixes, all taken, and 4 nits, all taken.
- **Ergonomics:** 0 blockers and 8 should-fixes, all taken but one.
  - **The headline change:** the goal program shrinks from three
    functions and an identity converter to a 13-line `main`, through
    `serve_at` and `http_handler`.
  - **Declined:** a body without `on_error` for `with_listener`
    ("Reviews").
- **Revision 2** had a second soundness round, on the blocker fixes:
  - B2 was fixed;
  - B1 was fixed, except for errnos outside its lists;
  - B3 was only partly fixed.

  The round also found 5 should-fixes. All are taken in revision 3, and
  the reviewer saw no need for a third round.
- **Revision 4** adds SN1's results. One code review checked the harness
  and the results: 1 blocker (NW7's outcome was stated as settled on one
  reading of its threshold), 6 should-fixes and 5 nits, all taken.
- **Revision 5** answers a proposal for receive helpers that Keith
  brought on 2026-12-10. It takes the goal as one private helper in N5,
  and rewrites §2's receive loop with `break`. It declines the public
  fold and the generic driver. One review: 0 blockers, 3 should-fixes and
  4 nits, all taken ("Reviews").
- **Revision 6** (2026-12-17, the coordinator, at Keith's request) brings
  N3b and the date up to date with what has landed:
  - **5k designated only the terminal's reads** (`FIBERS_PLAN.md`, "5k
    Soundness Addendum"), so N3b designates `serve` itself, with an
    addendum to 5k's proof (§4). `http_handler` becomes a pure function,
    so that 5k's purity condition admits it as `serve`'s argument.
  - **Two serves on one listener** in one `first:` need no exclusion, by
    that proof. 5k's notes asked N3 for one, so NW8 asked Keith, who chose
    (a) on 2026-12-17: no exclusion.
  - **The reserve** counts the name lookups and certificate checks that
    the HTTP client added, each capped at 256 threads (§6).
  - **The date needs no public wall clock.** Certificate checking added a
    private one inside `network/` (§7, N5b).
  - **N3b's line ceilings** are set ("Landings"), and the lines on TLS,
    DNS and the client are brought up to date. `NEXT.md` also records the
    client's misleading hint for a reply whose head is too large.
  - **One soundness review** (Opus): 0 blockers, 6 should-fixes and 5
    nits, all taken ("Reviews").

This plan owns the networking domain of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md) (step 5, "Networking").
It works within that plan's decisions:
- **LD2:** sockets are runtime natives in `system_job`, and every wait
  stays under the scheduler;
- **LD3:** no TLS. `HTTP_CLIENT_PLAN.md`'s HC1 and `TLS_PLAN.md` amended
  it for the client, which speaks TLS 1.3; a server still has none;
- **LD4 (a):** a `first:` branch may be one call on a lent resource, and
  accepted connections fan out through a library function;
- **LD7:** the legacy's algorithms are ported, and its OS boundary is
  redesigned;
- **Keith, 2026-12-08:** HTTP uses resources only for streaming bodies and
  held connections.

## Problem

No Blorp program can open a socket. The HTTP message layer is done:
`network/http` reads requests and writes responses over `Bytes`, with `url` and
`media_type` beside it. But the networking track's server must "supply the
socket and the clock" (`WEB_FOUNDATIONS_PLAN.md`, landing 5). The case this
plan is for:

> One program listens on two ports at once, 8080 for the public and 9090
> on loopback for an admin page. It accepts many connections on each, and
> answers every connection on its own fiber with the pure HTTP reader and
> writer. On SIGTERM or Ctrl-C it stops accepting, finishes the requests
> it has received, and exits.

| A server needs to | Today |
| --- | --- |
| listen, accept, read and write | Nothing. `Network` is a reserved permission with no builtin (`PERMISSIONS_PLAN.md`). |
| start a fiber for each connection as it arrives | `concurrent:` has a fixed set of tasks, `concurrently` takes a List known up front, and decision 8 rules out a task-group value to spawn into. |
| hand a connection to a task | Decision 6 refuses resources in concurrent tasks. LD4 (a) answers with a library fan-out that nobody has designed yet. |
| bound a slow client | `first:` and cancellation arrive in 5e. A send cannot be a `first:` branch, because its loss leaves bytes sent. |
| hold many idle connections | Each waiting read holds a blocking helper thread until landing 8. This macOS host caps a process at 8,192 threads (`kern.num_taskthreads`), and a helper that cannot start aborts the program (`blorp_blocking_fail` in `runtime/blocking.brp`). |
| stop on SIGTERM | SIGTERM kills the process. Draining on SIGTERM is only proposed (domains plan, "The map"). |
| write `Date` | There is no wall clock yet (domains plan, step 3), so the writer gets `None`. Superseded: certificate checking added one inside `network/` (§7, N5b). |

## Background

### What the runtime already does

- **Fibers** (5a, 5b). An impure task of `concurrent:` runs as a fiber on
  one carrier, the thread that waits on the outermost block. Fibers take
  turns, so impure code uses one core. Pure tasks run on the pool.
- **Jobs** (5c1, 5c2). On a fiber, each system operation's call runs as a
  job on the blocking pool, by its kind in `system_job`
  (`src/common/codegen/runtime/system.brp`):
  - `Bounded`: counted against a cap of 16, and may queue;
  - `Unbounded`: never queues, and runs to its end;
  - `Cancellable(body, call)`: a C body that waits beside its helper's cancel
    pipe. It uses `READINESS_RUNTIME`'s `blorp_wait_readable`, which is
    `select` on macOS and `poll` on Linux, with an optional deadline. That
    wait watches only for reads (`POLLIN`), and a cancel wins over input
    that arrives with it. TCP's waits use their own `poll` wait instead
    (below);
  - `FileRead`, for reads that learn whether they are a file or a
    stream.
- **Helpers** start on demand and retire after 10 seconds idle. Each is a
  thread with an `RLIMIT_STACK` stack (8 MiB of address space by default,
  committed as touched) and a cancel pipe, which is two descriptors.
- **Resources** are `resource union`s with a single private payload. They
  are lent to a `scoped` body by a `with_` scope that always closes them
  (`with_reader` in `files/read.brp`). A scoped callable cannot be passed
  to an ordinary parameter, and a closure that captures a resource is
  scoped (`README.md`, "scoped").
- **Permissions.** Each impure builtin declares an authority:
  - `Requires(...)` for ambient access;
  - `resource` for an operation on a lent resource (Policy 1);
  - `fault`;
  - `scheduler`, for the scheduler's own natives (FIBERS decision 12).
- **The seed.** It parses every module that `src` imports, and refuses a
  builtin label it does not know (`parse.brp`, `consume_builtin_operation`).
  `src/run/run_command.brp` imports `process` and `terminal`, so a new
  label in either needs a seed rotation.
- **HTTP.** `read_request_head` and `read_body_part` are incremental: each
  returns `Complete(value, used)`, `Incomplete` or `Rejected`. `write_response`,
  `write_rejection`, `write_continue`, `keeps_connection` and
  `DEFAULT_LIMITS` complete the set.

### What is coming

From `FIBERS_PLAN.md`:
- 5d: timers, `sleep` and `simulate` (5d1, the runtime, landed as `b306c91fa`);
- 5e: `first:` and the cancellation tree;
- 5f: cancellable natives;
- 5g: `concurrently`, with the `fiber_each` native;
- 5k: a `first:` branch on a lent resource, after a soundness addendum.

From `CONCURRENCY_PLAN.md`:
- landing 6: channels;
- landing 7: several carriers;
- landing 8: readiness I/O.

Landings 7 and 8 are "only for a named workload that needs them".

### The legacy

`net/tcp` at `01af568c7` (545 lines; read it with
`git show 01af568c7:standard_library/src/net/tcp.brp`) had:
- typed `IpAddress`, `DnsName`, `InterfaceScope` and `Port`;
- `TcpListener` and `TcpStream` as `with` bindings;
- a `listen_*` and a `listen_*_any_port` function per kind of address;
- a `ResourceSource` of accepted connections;
- a `TcpError` whose variants carried strings;
- timeouts in Int milliseconds, set on a handle;
- a reactor thread over kqueue, epoll or `poll`.

LD7 keeps the typed endpoints and the RFC parsing, and redesigns the rest.

## Proposed solution

Five landings and a spike:
- **SN1:** measure the helper model.
- **N1:** addresses as values.
- **N2:** TCP natives and their scopes.
- **N3:** `serve` and `serve_at`.
- **N4:** a wait for SIGTERM and SIGINT.
- **N5:** the HTTP connection handler.

**The goal program,** once all five have landed:

```blorp
import:
    console/output: print_error
    first: First(Finished)
    network/http_server: DEFAULT_SERVER_SETTINGS, http_handler
    network/ip_address: ANY_IPV4, LOOPBACK_IPV4
    network/tcp: ListenError, serve_at
    termination: wait_for_termination


func main() -> Int:
    allow Network, Process, Clock, Console:
        public = http_handler(DEFAULT_SERVER_SETTINGS, answer)
        admin = http_handler(DEFAULT_SERVER_SETTINGS, answer_admin)
        outcome: First[Result[Void, ListenError]] = first:
            Ok(wait_for_termination())
            serve_at(ANY_IPV4, 8080, 1000, public)
            serve_at(LOOPBACK_IPV4, 9090, 10, admin)
        match outcome:
            Finished(Err(error)):
                print_error("cannot listen: ${error}")
                1
            _: 0
```

`answer` and `answer_admin` are the program's own functions from `Request` to
`Response`.

**How it runs.**
- **The branches.** `serve_at` listens and serves until it is cancelled.
  A port it cannot listen on finishes its branch with `Err`. That branch
  wins, and the `first:` cancels the other server.
- **Stopping.** SIGTERM or Ctrl-C finishes the first branch. Both servers
  then drain, and the `first:` joins them before it returns.
- **The typing.** Every branch has one type, `Result[Void, ListenError]`.
  `Ok(...)` around a `Void` call gives the termination branch that type
  (probed: "Probes").

### 1. Addresses are values (`network/ip_address.brp`, N1)

`network/ip_address.brp` is pure Blorp, porting the legacy's C builtins:

```blorp
---
An IPv4 or IPv6 address. Build one with `to_ip_address`, or use a constant.
---
fixed union IpAddress:
    -- The address's 32 bits.
    private V4(Int)
    -- The high and low 64 bits.
    private V6(Int, Int)


LOOPBACK_IPV4: IpAddress = V4(0x7f00_0001)    -- 127.0.0.1
LOOPBACK_IPV6: IpAddress = V6(0, 1)           -- ::1
ANY_IPV4: IpAddress = V4(0)                   -- 0.0.0.0: every IPv4 interface
ANY_IPV6: IpAddress = V6(0, 0)                -- ::


---
Reads an IPv4 address in dotted decimal, or an IPv6 address in RFC 4291
section 2.2's text forms; `None` for anything else.
---
pure func to_ip_address(text: String) -> Option[IpAddress]
```

**Text in.**
- **IPv4** is four decimal parts of 0 to 255. A part with a leading zero
  is refused, since some readers take `010` as octal (RFC 6943, section
  3.1.1).
- **IPv6** accepts `::`, and an IPv4 tail as RFC 4291 allows.
- **A zone** (`fe80::1%en0`) is refused. Scoped addresses wait for a need.

**Text out:** `Stringable` writes dotted decimal, or RFC 5952's canonical
IPv6 form. That form is lowercase, drops leading zeros, and compresses the
longest run of two or more zero groups, the first of equal runs.

**Equality** is an explicit `Equatable` implementation over the payload, as
`Duration` has.

### 2. TCP (`network/tcp.brp`, N2 and N3)

**The resources.** A listener and a connection are each lent in a scope:

```blorp
---
A listening socket, lent to the body of `with_listener` and closed when it returns.
---
resource union Listener:
    private Underlying(Int)


---
A connected socket and its peer, lent by `serve` or `with_connection` and
closed when the handler or body returns.
---
resource union Connection:
    private Underlying(Socket)


-- The peer is recorded at accept or connect, so reading it never fails, even
-- after the peer has gone, when getpeername would.
private fixed record Socket {
    descriptor: Int,
    address: IpAddress,
    port: Int
}
```

A resource union holds exactly one private payload (check's rule:
"a resource union has no type parameters and exactly one private variant
with one payload"), so the peer rides in a private fixed record. The probe
in "Probes" compiles and runs this shape.

**Serving.** Most programs need only `serve_at`, an ordinary call that
listens, serves and closes. It needs `Network`:

```blorp
---
Listens on `port` of `address`, and serves it as `serve` does until this task is
cancelled. Fails only if it cannot listen.
---
func serve_at(
    address: IpAddress,
    port: Int,
    limit: Int,
    handler: (Connection) -> Void
) -> Result[Void, ListenError]
```

**The scopes** are for a program that needs the listener first, such as
a test on a free port. They follow `with_reader`: a scoped body, and a
pure converter for the scope's own error. They need `Network`:

```blorp
---
Listens on `port` of `address`, runs `body` with the listener, and closes it before
returning. `ANY_IPV4` listens on every IPv4 interface; to serve IPv4 and IPv6, use two
listeners.
---
func with_listener(
    address: IpAddress,
    port: Int,
    body: scoped (Listener) -> Result[t, e],
    on_error: pure (ListenError) -> e
) -> Result[t, e]


---
As `with_listener`, on a free port the system chooses; read it with `local_port`.
---
func with_listener_on_any_port(
    address: IpAddress,
    body: scoped (Listener) -> Result[t, e],
    on_error: pure (ListenError) -> e
) -> Result[t, e]


---
Connects to `port` of `address`, waiting at most `timeout`, runs `body` with the
connection, and closes it before returning.
---
func with_connection(
    address: IpAddress,
    port: Int,
    timeout: Duration,
    body: scoped (Connection) -> Result[t, e],
    on_error: pure (ConnectError) -> e
) -> Result[t, e]
```

**Operations on a lent resource.** These carry the `resource` authority
and need no permission:

```blorp
func local_port(listener: Listener) -> Int
func peer_address(connection: Connection) -> IpAddress   -- recorded at accept or connect
func peer_port(connection: Connection) -> Int


---
Waits at most `timeout` for bytes from the peer, and returns up to 64 KiB of them.
---
func receive(connection: Connection, timeout: Duration) -> Result[Received, ConnectionError]


---
Sends every byte of `data` within `timeout`, or fails with `TimedOut`. A send is
never cancelled: its timeout bounds it.
---
func send(connection: Connection, data: Bytes, timeout: Duration) -> Result[Void, ConnectionError]


---
Tells the peer that no more bytes will come (a TCP FIN). Receiving goes on.
---
func finish_sending(connection: Connection) -> Void


---
Reads and discards what the peer still sends, until it finishes or `timeout`
passes. It runs even in a cancelled task, so that a closing server's last
response is not destroyed by a reset (RFC 9112, section 9.6).
---
func discard_input(connection: Connection, timeout: Duration) -> Void


union Received:
    -- At least one byte.
    Chunk(Bytes)
    -- Nothing arrived within the timeout, as `read_input`'s `NothingYet`.
    NothingYet
    -- The peer finished sending, as `read_input`'s `EndOfInput`.
    EndOfInput
    -- This task was cancelled, and nothing was buffered.
    Cancelled
```

**`connection_ceiling() -> Int`** returns the process-wide limit that
`serve` admits (§6), so a program can log it beside the `limit` it asked
for. It needs `Network`.

**A receive loop,** as the README shows it (probed):

```blorp
-- Sends back what the peer sends, until it finishes, goes quiet for 30 seconds, or fails.
func echo(connection: Connection) -> Void:
    while True:
        match connection.receive(seconds(30)):
            Ok(Chunk(data)):
                if connection.send(data, seconds(30)).is_err():
                    break
            _: break
    void
```

An echo stops on every case but `Chunk`. A reader that parses messages
must tell them apart: `EndOfInput` mid-message is a cut-off message, and
`Cancelled` is never the peer's end. `http_server` does this once, in a
private helper (§7).

**Errors** are exact unions, as in `files`. `OtherOs` keeps the errno, and
two unions may share a variant name (probed).

```blorp
fixed union ListenError:
    InvalidPort          -- not 1 to 65535
    AddressInUse         -- EADDRINUSE
    AddressNotAvailable  -- EADDRNOTAVAIL: not an address of this machine
    PermissionDenied     -- EACCES: a port below 1024 without the privilege
    OutOfResources       -- EMFILE, ENFILE, ENOBUFS or ENOMEM: no descriptor to listen with
    OtherOs(Int)


fixed union ConnectError:
    InvalidPort
    Refused              -- ECONNREFUSED
    Unreachable          -- ENETUNREACH, EHOSTUNREACH
    TimedOut             -- the timeout passed, or ETIMEDOUT
    Cancelled            -- the task was cancelled while connecting (decision 15)
    OutOfResources
    OtherOs(Int)


fixed union ConnectionError:
    Reset                -- ECONNRESET or EPIPE: the peer is gone
    TimedOut             -- a send did not finish within its timeout
    OutOfResources       -- no thread to wait with (§6)
    OtherOs(Int)
```

**What each error says.** Each union's `Stringable` text teaches the fix,
as `ReadError`'s fixed phrases do. For example:
- `InvalidPort`: "a port is 1 to 65535; for a free port, use
  with_listener_on_any_port";
- `AddressInUse`: "another program, or an earlier run still exiting, is
  listening on this port";
- `PermissionDenied`: "ports below 1024 need privileges: use 8080, behind a
  proxy";
- `OtherOs(24)`: "operating system error 24", as `files` writes it.

**Cancellation** follows decision 2, "waits close", and decision 15, that
each result says what happened:
- A cancelled `receive` first delivers bytes already buffered, as FIBERS
  decision 6 delivers a buffered console line. Only then does it give
  `Cancelled`. It is never `EndOfInput`, so a cut-off stream is never
  taken for a finished one.
- **A cancel never withdraws a send or `discard_input`.** The pool
  withdraws only a cancellable job or a file read. Any other job runs to
  its end, as FIBERS_PLAN's cancellation table says (2026-12-10, "Before
  N3"). For connect and receive, a withdrawal gives `Cancelled`.
- `send` and `discard_input` are not cancelled, and their timeouts bound
  them. This is so a drain finishes the responses it owes (§5).

**Ports are `Int`s** (NW5). The operation that already returns a `Result`
refuses one outside 1 to 65535 with `InvalidPort`. "Any port" is its own
scope, never a magic 0.

**Job kinds,** one table row per operation in `system_job`:

| Operation | Kind | How it waits |
| --- | --- | --- |
| listen (`socket`, `bind`, `listen`), close | `InPlace` | None of them waits: with no `SO_LINGER`, a socket's close returns at once. So neither needs a helper (§6). |
| connect | `Blocking(FallibleCancellable("blorp_tcp_connect_body", codes))` | For writability, with the timeout as the deadline. |
| receive | `TcpReceiveOnFiber` | The fiber tries a nonblocking read first. Only if nothing is buffered does a helper wait for readability, in a job that only waits. The fiber then reads, with one allocation sized by `FIONREAD`, at most 64 KiB, and that allocation is the chunk's bytes. On a cancel it reads once more, so bytes the kernel holds come before `Cancelled`. The helper allocates nothing, and no buffer is held across the wait. |
| send | `Blocking(FallibleUnbounded(code))` | For writability, with the timeout as the deadline for the whole send. |
| `discard_input` | `Blocking(FallibleUnbounded(code))` | For readability, with the timeout as the deadline. |
| `finish_sending`, `local_port`, `peer_address`, `peer_port` | `InPlace` | `shutdown` and `getsockname` never wait, and the peer is in the record. |

**Two parts are not table rows.**
- **Accept** is not a system operation. Its body belongs to `serve`'s
  scheduler native (§3), which submits it as a `Cancellable` job.
- **The socket wait** (`blorp_wait_socket`, for readability or
  writability) is a fragment of its own, beside `READINESS_RUNTIME`. So
  programs without networking keep identical C. It uses `poll` on both
  platforms: it watches only a socket and the cancel pipe's data, never a
  FIFO's close, which is what the console's wait needs `select` for on
  macOS. `select` on macOS allocates its descriptor sets above
  `FD_SETSIZE`, which a server with a few hundred waiting connections
  passes, so no TCP wait uses it.

**How an address reaches C.** `IpAddress` has no accessors, so the listen
and connect natives take its canonical text, which `inet_pton` reads as
`AF_INET` or `AF_INET6`. N3's accept needs the reverse direction, which is
N3's to design.

**Choices this plan makes,** which Keith may overturn:
- **Every socket is nonblocking and close-on-exec from its creation.**
  Linux uses `SOCK_NONBLOCK | SOCK_CLOEXEC`, and `accept4` with the same
  flags. macOS uses `fcntl` under the fork lock's read side, as
  `blorp_process_pipe` does, since a macOS `accept` inherits neither flag
  reliably. So landing 8 changes only where the wait happens.
- **A listener sets `SO_REUSEADDR`,** as Go and Rust's standard library do
  on Unix, so a restarted server can listen again at once. Its backlog is
  `SOMAXCONN`.
- **An IPv6 listener sets `IPV6_V6ONLY`,** so `ANY_IPV6` means the same on
  macOS and Linux. To serve both families, listen twice.
- **No SIGPIPE.** Linux sends pass `MSG_NOSIGNAL`, and every macOS socket,
  accepted ones included, sets `SO_NOSIGPIPE`.
- **Accepted and connected sockets set `TCP_NODELAY`,** as Go does, since
  a server writes whole responses.

### 3. Fan-out: `serve` (N3)

`serve` is LD4 (a)'s library function (NW1). `serve_at` is `with_listener`
around it.

```blorp
---
Accepts connections on `listener` until this task is cancelled, and runs `handler`
on each in a fiber of its own, at most `limit` at once (below 1, one), and never
more than `connection_ceiling()` across the process. The connection is lent to
`handler`, and closed once `handler` returns. When cancelled, `serve` accepts no
more connections and returns after every handler has. It does not return
otherwise, so call it as a `first:` branch, or through `serve_at` in one.
---
func serve(listener: Listener, limit: Int, handler: (Connection) -> Void) -> Void:
    match listener:
        Listener.Underlying(descriptor):
            accept_each(descriptor, limit, func(socket: Socket) -> Void: lend(socket, handler))


-- Runs in the connection's own fiber: the socket becomes a Connection only here,
-- and is closed here, whatever the handler does.
private func lend(socket: Socket, handler: (Connection) -> Void) -> Void:
    handler(Connection.Underlying(socket))
    native_close(socket.descriptor)


private func accept_each(listener: Int, limit: Int, each: (Socket) -> Void) -> Void:
    builtin("tcp.accept_each", scheduler)


-- A socket's close cannot fail in a way its owner can act on: Linux always
-- releases the descriptor, and no SO_LINGER is set, so it returns Void.
private func native_close(descriptor: Int) -> Void:
    builtin("tcp.close", resource)
```

**The native** lives in the scheduler, beside 5g's `fiber_each`. It uses
the `scheduler` authority, whose marker 5d adds to the parser (FIBERS
decision 12). Check reads `handler`'s permissions at the call, as 5g's
`FiberEach` arm does.

1. **Already cancelled.** Called in a task that is already cancelled, it
   returns at once and accepts nothing, as FIBERS' "Natives in a
   cancelled task" has `capture` start nothing.
2. **Admission.** It parks while this `serve`'s live handlers number
   `limit`. It also parks while the connections admitted by every `serve`
   in the process reach the ceiling (§6), which is at least 1. A client's
   own connections (`with_connection`) are not counted, since they come
   out of the reserve.
   - **The park** is an admission wait. Every `serve` queues in one FIFO,
     as console users do, so serves share the ceiling fairly.
   - **It never parks with nothing pending.** It parks only while at
     least one admitted connection, in some `serve`, is live. That
     connection's handler is pending work, so the "every fiber waits"
     stop cannot trip, even when a client in the same process holds a
     connection to this server.
   - Connections wait meanwhile in the kernel's backlog, which is the
     back-pressure.
   - **Accept, then a place** (N3b). A `serve` takes its place under the
     ceiling after its accept, so at the ceiling each waiting `serve`
     holds the one connection it accepted, and the rest wait in the
     backlog. Waiting before the accept would hold a place, or a turn for
     one, with nothing to serve. A cancel while it waits closes that
     connection unserved (§4's addendum, 3).
   - **A nested scheduler** (N3b). Each scheduler counts the places its
     tasks hold. While a handler runs `simulate`, nothing can free a place
     that the suspended scheduler holds. So at the ceiling, an acceptor
     whose own scheduler holds no place closes the connection it accepted
     and backs off as for ENOMEM, instead of waiting for a place that
     cannot come. Each backoff follows an accept, so they are bounded by
     the connections that arrive.
3. **Accept.** It accepts on its own fiber: the listener is nonblocking,
   and only an empty listener waits, through a cancellable job that polls
   for it (N3a). On a descriptor, it starts a fiber that runs
   `each(socket)` as a child of `serve`'s scope, and counts it live. If that fiber cannot be made (§6), it closes the
   connection, and admission sleeps as for ENOMEM below. It does not
   abort.
4. **Accept's errors.** The listening socket is nonblocking, and Linux's
   `accept` reports a pending connection's network errors as its own:
   - **Retried at once:** EAGAIN, EWOULDBLOCK, EINTR, ECONNABORTED and
     EPROTO, and Linux's pending-network errors, which `accept(2)` says to
     treat like EAGAIN: ENETDOWN, ENOPROTOOPT, EHOSTDOWN, ENONET,
     EHOSTUNREACH, EOPNOTSUPP and ENETUNREACH.
   - **Retried after a sleep:** EMFILE, ENFILE, ENOBUFS and ENOMEM.
     - The sleep starts at 5 ms and doubles to at most 1 s, as Go's
       `Server.Serve` does.
     - It is a timer wait (5d), which a cancel ends.
   - **Any other errno** is retried after the sleep. That includes EPERM,
     which Linux returns when a firewall refuses one connection
     (`accept(2)`).
   - **A fault:** EBADF, EINVAL or ENOTSOCK only. Each means the
     descriptor is not a listening socket, which a lent listener always
     is. The errors macOS gives for a connection reset before its accept
     are confirmed by N3's test, not assumed.

   A test injects each errno through a hook the suite defines.
5. **Cancellation.** The cancel ends the listener's wait and a backoff
   sleep in progress. The acceptor asks whether it is cancelled before
   each accept, with no switch between, so it accepts nothing after the
   cancel (`TCP_ACCEPT_RUNTIME`). Every live handler is a child of
   `serve`'s scope, so each continues cancelled. `serve` returns when the
   last one ends.

**Why the socket crosses as plain data.** Only the library sees it, since
`Socket` is private. `lend` turns it into a `Connection` in the handler's
own fiber, and closes it there. No two fibers ever hold one connection.

**Why decision 6 still holds.** `handler` is an ordinary callable
parameter, not a scoped one. So it cannot capture a resource or a scoped
callable (`README.md`: "Scoped callables cannot be ... passed to ordinary
parameters"). Each fiber's connection is its own.

**Its diagnostic must change.** The probe of a handler that captures a
resource is refused today with this:

> `scoped callables require a scoped parameter` /
> `declare the receiving callback parameter scoped and call the function directly`

That help tells the user to change `serve`, which they cannot. N3 makes
the message name what was captured. When the parameter is a library
function's, it says why that cannot work, with no suggestion to rescope:

> `this handler captures upstream, a resource, but serve may keep the
> handler past this call or run it on another fiber` / `open what the
> handler needs inside it, or pass it plain values`

N3b corrected "keeps the handler past this call" to this. Neither `serve`
nor `concurrently`'s `map` keeps its callable past the call, but an
unscoped parameter's type allows both. A stored closure or a forwarded
scoped parameter has no capture to name, so it reads `<argument> is
scoped, but …`, with the help `pass a handler that captures only plain
values`. A program's own function keeps the rescoping help.

**Why `serve` returns `Void`.** A lent listening socket has no fatal
error, and transient ones are retried.

### 4. A free port, and `wait_for_termination` (NW2, NW4)

**A free port.** A test needs the port before its client runs, so it lends
the listener and races `serve` against the client:

```blorp
-- An e2e program: its output is compared, so the client prints what came back.
func check_echo(listener: Listener) -> Result[Void, ListenError]:
    port = listener.local_port()
    outcome: First[Void] = first:
        timeout(seconds(10))
        listener.serve(4, echo)
        print_echo(port)
    match outcome:
        Finished(_): Ok(void)
        Timeout:
            print("the client did not finish")
            Ok(void)
```

**Why this needs 5k's rule.** `listener.serve(...)` is a call on a lent
resource inside a `first:` branch, so it needs LD4 (a)'s rule, which 5k
brought: a losing call consumes nothing from its resource. 5k designated
only `terminal.read_input` and `keys.read_events`, and left `serve` to N3
(`FIBERS_PLAN.md`, "5k Soundness Addendum", 1). So under NW4 (a), N3b
designates `serve` itself, on a stated bar:
- connections still in the kernel's backlog are untouched;
- each connection `serve` accepted was either served by a handler that
  ended before the branch did, or closed unserved.

`serve` is designated by its exact path, as `First`'s home is (FIBERS
decision 11). No mark that a library author could put on any function is
involved, and check infers nothing from a body. HTTP tests pass
`http_handler(...)` to `serve`, so `serve` is the only designated
function. The goal program uses `serve_at`, an ordinary call, and needs
none of this.

#### N3b's addendum to 5k (revision 6)

**1. Designation.** `load` designates `network/tcp.brp` by its library
path, as it designates `terminal.brp` and `keys.brp` (`designate_homes`),
and only as a library module, so a program's own `./network/tcp.brp`
never qualifies. `check`'s `race_safe_resource_functions` adds that
module's public free function `serve` beside `read_input` and
`read_events`. Every other `tcp` function stays refused in a branch:
`receive`, `send`, `finish_sending`, `discard_input`, `local_port` and the
peer reads. `serve_at` needs no designation, since it opens its own
listener.

**2. 5k's six conditions apply unchanged.** Three of them shape how a
program serves in a branch:
- **One resource call** (4b). The port is read before `first:`, as the
  example above does: `local_port` in the branch would be a second call.
- **Pure surroundings** (5). `limit` and `handler` must be pure
  expressions, and a function value is one. `http_handler` is a `func`
  today, so `listener.serve(4, http_handler(settings, answer))` would be
  refused. It only builds a closure, so N3b makes it a `pure func`. A pure
  function may return an impure callable it builds: probed on 2026-12-17,
  a `pure func` that returns `func(count: Int) -> Void: print(...)`
  compiles, and the closure prints when called.
- **No resource in the handler** (2). A handler that captures one is
  refused as a nested capture, so §3's diagnostic is for `serve_at` and
  for `serve` outside `first:`.

**3. Decision 6's three obligations, for `serve`.**
- **The lender outlives every branch.** A `Listener` comes only from a
  `with_listener` scope, which closes it after its scoped body returns.
  `first:` joins every branch before it returns, and a cancelled `serve`
  returns only after its last handler has ended (§3, step 5). So no
  accept, and no handler, outlives the listener.
- **No unsynchronized access to one resource.** A `Listener` holds only
  its descriptor. Unlike the terminal, whose input buffer console
  admission guards, it has no state in user space. Each `serve` keeps
  its acceptor's state (its live count, its limit and its backoff) to
  itself. The process-wide count and the admission queue (§6) live on
  the carrier and change only there. The kernel orders the accepts on one
  descriptor, so each connection reaches exactly one acceptor. So two
  serves on one listener, in two branches, are safe without an
  exclusion: each serves the connections it accepts. A losing acceptor
  gets EAGAIN from the accept and waits again. Keith chose this, NW8 (a).
- **A losing call leaves only what the bar allows.** When its branch
  loses, the cancel reaches the acceptor and every handler (§3, step 5).
  The acceptor asks whether it is cancelled before each accept, with no
  switch between, so it accepts nothing after the cancel (§3, step 5).
  Connections still in the backlog stay there for the listener's next
  user. Each connection accepted before the cancel has its handler, or is
  closed unserved: because its fiber could not be made (§3, step 3), or
  because the cancel came while it waited for a place under the ceiling
  (§3, step 2). A
  running handler ends as a cancelled task: an HTTP handler answers the
  request it has read with `connection: close` (§7).
- **No window after the call returns.** `serve` returns only when
  cancelled, so its branch never wins by returning, and 5k's condition on
  yields after a designated call cannot arise.

**4. Diagnostics.** 5k's help for a refused call names the designated
functions, and gives the reason that they can be cancelled "without losing
input or leaving an effect". That reason does not fit `serve`, whose
handlers' answers are effects, though each is whole. So the help becomes:

> `only terminal.read_input, keys.read_events and tcp.serve can stop when
> another branch wins without losing input; call one of them directly in
> first:, or use <name> before or after first:`

5k's tests that assert the old help change with it. The other messages
stay as 5k wrote them. Under NW8 (b), a second branch that calls `serve`
is refused with:

> `serve is called in two branches of this first:` / `serve in one branch,
> and raise its limit for more connections at once, or give each listener
> serve_at in a branch of its own`

**Docs that change with N3b** (rule 13): `README.md`'s `first:` section and
`grammar.ebnf`'s note on `first:`, which list the designated calls;
`serve`'s docstring in `network/tcp.brp`, which says to race `serve_at`;
and `standard_library/README.md`'s server section, for the ceiling and the
reserve.

**5. Tests.**
- **Admitted:** `serve` as a direct, method and module-aliased call; with
  `http_handler(...)` as its argument; and, under NW8 (a), two branches
  serving one listener, and two serving two listeners beside
  `wait_for_termination`. Under NW8 (b) both are refused cases, with
  (b)'s message.
- **Refused,** each with its exact message, help and span: `local_port`,
  `receive` and `send` in a branch; `serve` beside a second resource call;
  `serve` in a loop; an impure function that makes the handler, as the
  argument; a handler that captures the listener; a program's own
  `./network/tcp.brp`.
- **E2e:** the echo and HTTP servers on a free port, raced against their
  clients. Under NW8 (a), two serves on one listener: each client is
  served once, both serves end on the cancel, and no descriptor is left
  open.
- **Bites:** with `serve` out of the table, the admitted cases fail; with
  `http_handler` impure, the HTTP case does not compile.

**`wait_for_termination`** (N4, NW2) goes in a new module, `termination.brp`,
and needs `Process`. `process.brp` is out, since `src` imports it and a new
label there would need a seed rotation.

```blorp
---
Waits until this process is asked to stop: SIGTERM, as a supervisor sends, or
SIGINT, as Ctrl-C sends. A second signal ends the process at once.
---
func wait_for_termination() -> Void
```

- **The handler.** A program that calls it (emit's inventory knows)
  installs a handler for SIGTERM and SIGINT at start. Programs that never
  call it keep both defaults. The handler:
  - acts only in the process that installed it, by a `getpid` guard as
    `blorp_terminal_owned` has, so a forked child before its `exec` never
    wakes the parent;
  - on the first signal, records it and writes one byte to a self-pipe,
    which is close-on-exec and nonblocking, from `blorp_process_pipe`;
  - on a second signal, ends the process. If the program holds a
    terminal, it gives the terminal back first, through the terminal's own
    ending path (`blorp_terminal_on_end`). Then it acts by default.

  It stays installed, so it runs for the second signal too. Every step is
  async-signal-safe: an atomic exchange, one `write`, and on the second
  signal the terminal's ending path, which already runs in signal context.
  In a forked child, it acts by default, as the terminal's handlers do.
- **A signal ignored at start** stays ignored, as terminal entry installs
  its handlers only over a default disposition. A server that a
  non-interactive shell starts in the background, with SIGINT ignored, is
  not stopped by SIGINT.
- **The wait** is a `Cancellable` job on the pipe, whose withdrawn job
  succeeds (`VoidWait`, "N4's results"). It returns at once if a
  signal came before the call. A cancelled wait leaves the record for a
  later call.
- **`process.run`.** Its counted swap ignores SIGINT while a child holds
  the terminal, and then restores the saved disposition, which is this
  handler. So Ctrl-C reaches the child, as it does today.
- **The terminal scope** handles SIGTERM and SIGINT itself, to give the
  terminal back before the default action ends the program (`README.md`:
  "The terminal comes back ... on SIGTERM"). But `blorp_terminal_arm`
  installs a handler only over a default disposition. So with N4's handler
  in place, it installs none for these two signals, whether the scope is
  entered before or after the first signal. N4's handler covers them:
  - **The first signal** ends nothing, so the terminal comes back when its
    scope leaves during the drain.
  - **The second signal** gives the terminal back before the process ends,
    as above.
  - SIGQUIT, SIGHUP and SIGABRT stay the terminal's.
  - N4 gets its own soundness review and pty tests for this.

### 5. Draining

**When `serve` is cancelled:**
- it accepts no more connections;
- a handler's `receive` returns bytes already buffered, then `Cancelled`;
- a `send` finishes, or fails at its timeout;
- each handler returns, and `serve` returns after the last.

**For HTTP** (§7), that means:
- a request whose head and body have both arrived is answered, with
  `connection: close`. `Exchange.closing` is `cancelled()`.
- an idle kept-alive connection closes;
- a request that arrived only in part is closed without an answer;
- the close lingers as usual, since `discard_input` is not cancelled.

This is close to Go's `Server.Shutdown`. Go also waits for a request still
arriving; here that request is cut off. The README says so.

### 6. The connection ceiling and the blocking pool (NW7)

> **Landing 8 update (`POLLER_AND_CARRIERS_PLAN.md`):** All five waiting TCP
> operations (`accept_each`, `receive`, `connect`, `send`, `discard_input`) now
> park on the carrier-integrated readiness poller (`runtime/poller.brp`) with
> zero blocking-pool helper threads per connection. Each connection holds 1
> descriptor and (on Linux) 2 memory mappings (fiber stack + guard), so
> `connection_ceiling.brp` drops the thread-limit terms and reads only
> `RLIMIT_NOFILE` / open descriptors and (on Linux) `vm.max_map_count` /
> `/proc/self/maps`. DNS lookups and macOS TLS certificate checks remain on
> capped helper threads (`FallibleCancellable`) and reserve their descriptor
> and mapping shares.

**What each open connection held before Landing 8:**
- a fiber stack;
- its socket;
- while its `receive` waits, a helper thread and that helper's cancel
  pipe.

The accept and each send in progress hold a helper too.

**What this plan guarantees.** No client can abort the server through
`serve`'s own work. Two backstops and a ceiling provide it:
- **Network jobs fail softly** (N2).
  - **Today,** `blorp_blocking_submit` hands the job to a helper and
    counts it in `bounded` under the pool's lock. It then starts the
    helper's thread outside the lock, and every failure there aborts.
  - **For a `tcp` job, every failure on that path reports instead of
    aborting:** `calloc` in `blorp_blocking_choose`, the cancel pipe and
    its `fcntl`, the `pthread_attr_*` calls, `pthread_sigmask`,
    `blorp_idle_init` and `pthread_create`. The job's wait then ends as
    not started, and its native fails with `OutOfResources`.
  - **Which jobs may.** Only a `FallibleUnbounded` or
    `FallibleCancellable` job, whose kind never counts against the cap. So
    a failed start never has a place under the cap to give back. Each
    carries the codes its native reports, a cancellable one for a
    withdrawal as well, so a soft-failing native cannot compile without
    them. The types make a `Bounded` or `FileRead` job that reports a
    failed start unrepresentable.
  - **The start state.** While a helper's thread is being started outside
    the lock, the helper is on no list. So no other job is handed a helper
    whose thread may never run. A cancel that frees it meanwhile marks it,
    and its starter makes it idle, or retires it, once the start settles.
  - **The undo runs under the pool's lock.** It withdraws the job if it is
    still handed to the helper, and takes it back out of `bounded` if it
    was counted. It also removes the helper from the pool, from its job or
    from the idle list, where a cancel's vacate may have put it. So no
    helper without a thread stays in the pool to hang a later job.
  - **The wait.** If a cancel withdrew the job first, the cancel's path
    ends the wait, as today. Otherwise the submitter ends its own armed
    wait, and the job completes with `OutOfResources`.
  - The other natives keep today's abort.
- **So do handler fibers** (N3).
  - **Today,** `blorp_fiber_create` "never fails": both its `mmap` and its
    guard's `mprotect` abort. On Linux, `mprotect` fails first, at
    `vm.max_map_count`.
  - **N3 adds a fallible create beside it.** It unmaps the stack when the
    guard fails, and returns none.
  - **It also adds a `blorp_scope_start` form** that leaves the scope's
    `children` and the scheduler's `live` untouched when it fails.
  - **Only `serve` uses them.** A connection whose fiber cannot be made is
    closed (§3, step 3), and every other fiber keeps today's abort.
  - **The task record's own allocation** stays an ordinary allocation.
    Its failure is running out of memory, principle 1's infrastructure
    exception.
- **The ceiling.** `serve` admits at most the process-wide connection
  ceiling, whatever `limit` says. So in normal operation neither backstop
  is reached.

**What it does not guarantee.** A handler that starts its own fibers, or
blocking work other than `tcp`'s, can still exhaust the process and reach
today's aborts. The ceiling's reserve leaves room for modest work of that
kind, and the README says to keep handlers to it. Bounding memory is the
program's job; §7 gives HTTP's worst case.

**The ceiling's formula,** set by SN1 ("SN1 results"). It is computed
once, at the first `serve`, and `connection_ceiling()` returns it. Each
term is what is left of one limit at that moment, over what one connection
holds of it:
- **threads,** one helper per connection:
  - macOS: `kern.num_taskthreads`, less the process's threads;
  - Linux: the least of `RLIMIT_NPROC` less the process's threads,
    `kernel.threads-max` less the system's threads (`/proc/loadavg`'s
    count), and `pids.max` less `pids.current` for the process's own
    cgroup and each of its ancestors. The process's cgroup is named in
    `/proc/self/cgroup`. A systemd service's `TasksMax` is on its own
    cgroup, not on the root;
  - on both, the pure pool's threads count as in use. A program that has
    one starts it before reading the ceiling (N3b), so its size is read
    rather than repeated, and no `join` races the reading. An invalid
    `BLORP_THREADS` therefore stops the program at the first `serve`;
- **descriptors,** three per connection (the socket and a helper's cancel
  pipe): `RLIMIT_NOFILE`, after the runtime's raise, less the descriptors
  open;
- **mappings,** on Linux, four per connection (a fiber stack and its guard,
  and a helper's stack and its guard): `vm.max_map_count`, less the
  process's mappings.

The ceiling is the least term less `BLORP_CONNECTION_RESERVE`, and at
least 1. The reserve is 128 connections' worth: 128 threads, 384
descriptors and, on Linux, 512 mappings. A limit the runtime cannot read
leaves its term out, as an unlimited one does, and N2's soft fail backs
it. A count of what is in use that it cannot read counts as none (N3b),
so its term stays a bound.

**Why each term subtracts what is in use.** A limit counts what the
process already holds. macOS's ramp failed at 8,191 connections against a
limit of 8,192 threads, because the main thread is one of them. On Linux,
`kernel.threads-max` and `pids.max` also count other processes' threads.

**Why the reserve is 128.** SN1 checks the terms, not the reserve. Each
threads term was within two connections of its failure, so any reserve
above two lands below it. 128 is a chosen margin, not a measured one. It
covers the threads the program starts after the first `serve`, which no
term can see:
- an accept wait for each serve, and the termination wait, each a
  helper while it waits;
- console reads, and the blocking jobs a handler starts itself, such as a
  file read, each a helper while it runs;
- a handler's own outgoing connections, such as an HTTP client's fetch:
  each holds what a served connection holds while it connects and
  receives.

**Capped helpers are added to the reserve** (revision 6). The HTTP client
brought two kinds of thread that the runtime caps itself, each at 256:
name lookups (`dns.brp`'s `BLORP_DNS_LOOKUPS_MOST`, abandoned lookups
included) and, on macOS, certificate checks (`tls.brp`'s
`BLORP_TLS_JUDGINGS_MOST`). Each holds a thread and its waiter's pipe, and
on Linux a lookup's stack and guard are two mappings. Either cap exceeds
the reserve, and neither is tied to a connection the ceiling counts: an
abandoned lookup outlives the fetch that started it. So a server whose
handlers fetch could meet N2's soft fail below the ceiling. To prevent
that, when emit selects a capped kind's fragment, each term's limit is
reduced by what that kind can hold before it is divided: 256 threads and
512 descriptors for each kind, and 512 mappings for lookups on Linux. On
macOS, a program that serves and fetches has a ceiling of about 7,550,
where it would be 8,062, since any program that imports the client emits
the certificate check. A program that does neither keeps the formula
above. Outgoing connections have no cap, so they share the 128; past it, a
fetch fails softly with `OutOfResources`, and the README says so beside
`limit`.

Sends need none of it. A send job takes an idle helper, and a
connection's helper is idle once its receive has returned. Under load,
the helper arm ran on N plus 2 threads.

The reserve is a count, not a fraction of the limit, because what it
covers does not grow with the limit. It is 1.6% of macOS's 8,192, and the
ceiling there is 8,062. On Linux it is 0.2% of the mappings term, which
sets the ceiling there at 65,401.

**What SN1 did not test.** Its harness reads `pids.max` at the root of
the cgroup it sees, which in a container is the container's own. The
own-cgroup lookup above, and the pure pool's deduction, are N3's, and N3
tests them. The formula lands with `connection_ceiling` and `serve`, its
only user, as the landings table has it. Revision 4 gave them to N2. That
was corrected by the coordinator on 2026-12-10, when N2 began.

**What the formula does not see.** N2's soft fail (above) is the backstop
for each:
- `RLIMIT_NPROC` counts every process of the user, and the process can
  count only its own threads;
- `kernel.threads-max` and `pids.max` change as other processes start
  threads after the first `serve`;
- memory and address space. Each connection reserves 16 MiB of address
  space (a helper's stack and a fiber's, 8 MiB each). The helper's stack
  is charged to the commit limit, so under `vm.overcommit_memory` 2 that
  limit can come first. SN1's VM had 1; Linux's default, 0, does not
  refuse it.

**Landing 8** replaces "a helper per waiting read" with one kqueue or
epoll poller that parks fibers on descriptors. The ceiling then counts only
descriptors and fiber stacks. Nothing above changes for programs: connect,
accept and receive become a readiness wait on the carrier. Under NW7, it
does not come before N5 (Keith, 2026-12-10, "Decisions").

### 7. The HTTP connection handler (`network/http_server.brp`, N5)

**Whole-body exchanges,** by Keith's 2026-12-08 rule: the handler gets the
whole request and returns the whole response. Streaming bodies come later,
as lent resources.

```blorp
---
A request with all its content, and who sent it.
---
record Request {
    head: RequestHead,
    body: Bytes,
    peer: IpAddress
}


---
How long each wait of a connection may take, how large a request may be, and
what to do with a request the server refuses.
---
record ServerSettings {
    limits: Limits,
    -- How long a kept connection may wait for its next request's first byte.
    idle_timeout: Duration,
    -- How long a request may take to arrive, from when the server starts reading
    -- it (its first byte, or the end of the previous response for one already
    -- buffered) to its last byte.
    request_timeout: Duration,
    -- How long one response's send may take.
    send_timeout: Duration,
    -- Called for each refused request, after its answer is sent.
    on_rejection: (Rejection, IpAddress) -> Void
}


DEFAULT_SERVER_SETTINGS: ServerSettings = {
    limits = DEFAULT_LIMITS,
    idle_timeout = seconds(60),
    request_timeout = seconds(30),
    send_timeout = seconds(30),
    on_rejection = ignore_rejection
}


---
The handler that serves HTTP/1.1 on each connection, calling `answer` once per
request. Pass it to `serve_at` or `serve`.
---
pure func http_handler(settings: ServerSettings, answer: (Request) -> Response) -> (Connection) -> Void:
    func(connection: Connection) -> Void: exchange(connection, settings, answer)
```

**Changing a setting** is a record update, as `PLAIN_SCREEN_MODES` is
changed:

```blorp
settings = { DEFAULT_SERVER_SETTINGS | idle_timeout = seconds(5), on_rejection = log_rejection }
```

**Why `http_handler` returns the handler.** The soundness review proposed
it, so that `serve` stays the one function 5k designates (§4). The
ergonomics review's `serve_at` then serves HTTP with no second serving
function. The probe compiles and runs a function that returns a
`(Connection) -> Void`.

**Each connection's loop,** in `exchange`:
1. **The head.** With no bytes buffered, `exchange` first waits up to
   `idle_timeout` for a chunk, in a receive of its own. `NothingYet`,
   `EndOfInput` or `Cancelled` there closes the connection without an
   answer: an idle connection, a client's clean close, or a drain. Once
   bytes are buffered, the request's deadline is set: an `elapsed()`
   reading plus `request_timeout`, taken when that chunk arrives, or when
   the previous response was sent for a request already buffered. Then
   the helper below reads the head, and every receive it makes waits
   what is left of the deadline.
   - **A timeout closes the connection without an answer,** as Go's
     server does. RFC 9110 allows 408 there but does not require it, and
     `http` has no way to write one without a parsed head.
   - **On `Rejected`,** it sends `write_rejection`, calls `on_rejection`,
     and closes.
2. **`Expect: 100-continue`.** A `Length` framing over
   `limits.body_bytes` is answered 413 at once, before any 100. Otherwise,
   when `expects_continue` is set, it sends `CONTINUE_RESPONSE`.
3. **The body.** It reads parts until `End`, within what is left of the
   same deadline, appending each in place: `Bytes` is its own builder when uniquely owned
   (`BYTES_PLAN.md`, B2). `Limits.body_bytes` bounds the whole.
4. **The answer.** It calls `answer(Request { head, body, peer })`, and
   sends `write_response` with `Exchange { head, body_read = True, closing
   = cancelled() }`, within `send_timeout`. The time is the wall clock's
   (N5b, below).
5. **The next request.** If `keeps_connection` holds, it keeps the bytes
   after this request, which may be a pipelined one, and goes back to
   step 1. Otherwise it closes.

**One receive helper.** Steps 1 and 3 receive through one private helper,
so the cases a hand-written loop gets wrong are handled once:

```blorp
---
Receives into `received` until `step` completes or refuses the value that
begins at `start`, or until the elapsed time reaches `deadline`. It tries `step`
on the bytes it has before it receives. `step` gets the bytes, `start`, and the
length `received` had at its previous call, as `read_request_head` takes them.
---
private func receive_until_read(
    connection: Connection,
    received: Bytes,
    start: Int,
    deadline: Duration,
    step: pure (Bytes, Int, Int) -> ReadOutcome[t]
) -> Result[Reading[t], ConnectionError]


private union Reading[t]:
    -- The value, the bytes received, and where the bytes after the value start.
    Read(t, Bytes, Int)
    Refused(Rejection)
    -- The elapsed time reached the deadline before the value was whole.
    DeadlinePassed
    -- The peer finished before the request was whole.
    CutOff
    -- The task was cancelled. Bytes buffered before the cancel were read first.
    Cancelled
```

- **It steps first,** so a request already buffered, such as a pipelined
  one, is read without a wait.
- **The deadline** is one `elapsed()` reading for the whole request, so a
  slow head followed by a slow body is cut off at `request_timeout`, not
  at twice it. The helper waits `deadline` minus `elapsed()` at each
  receive, and gives `DeadlinePassed` once nothing is left.
- **The hint.** The helper passes the step the previous length of
  `received`, which `read_request_head` takes as `previously_received`.
  So a head that arrives a byte at a time costs each call only the new
  bytes (`standard_library/README.md`, "HTTP requests"). A step given
  only the bytes would rescan the head at every call, a cost that grows
  with the square of its length.
- **The body** calls the helper once per part, with `read_body_part`, from
  the offset the head ended at, in the same buffer. Each part's step is a
  new closure over that part's `content_read`, bound afresh, since a
  closure cannot capture a `var`.
- **Each ending is its own case,** and none is ever taken for another.
  - `NothingYet` from a receive becomes `DeadlinePassed`, since every
    receive waits until the deadline.
  - `EndOfInput` becomes `CutOff`. The helper runs only once a request
    has begun, so the peer's end there always cuts one off. A clean close
    between requests is seen by step 1's own receive.
  - `Cancelled` keeps its name, since it means the same. Where `Received`
    is also in scope it is written `Reading.Cancelled`, since a bare one
    is refused (probed).
- **The bytes after a request,** usually none, move to a new buffer before
  the next one, so a kept connection's buffer does not grow from request
  to request.

The helper and `Reading` are new code, but they replace the loops
`exchange` would otherwise have. So N5's estimate stays, and N5 reports
its lines against it.

**Closing.** When the server closes while the client may still be sending,
its reset can destroy the response before the client reads it (RFC 9112,
section 9.6). So `exchange` calls `finish_sending`, then
`discard_input(connection, LINGER_TIMEOUT)`, and then closes.
`LINGER_TIMEOUT` is 500 ms, as Go's `rstAvoidanceDelay`. Neither call is
cancelled, so a drain lingers too.

**Memory.** A server holds at most `limit` × (`header_section_bytes` +
`body_bytes`) of requests: about 1 GiB at a `limit` of 1,000 with
`DEFAULT_LIMITS`. The README says so beside `limit`. N5 measures the
allocations of a body sent one byte per packet, to show that the append
does not copy.

**Permissions.**
- `answer` may be impure. The handler's permissions are those it reaches,
  including `answer`'s, and check reads them at the `serve_at` or `serve`
  call (decision 14).
- An `answer` that reads files needs `FileRead` allowed there, and the
  error names that call.
- `exchange` reads the clock, so serving HTTP needs `Clock`. It will need
  it anyway once `Date` is written.

**One core.** `answer` runs on the carrier with every other connection's
fiber, so a CPU-heavy answer stalls them all. Heavy pure work belongs in
`parallel` or a pure task, which run on the pool; 5j parks the fiber
meanwhile. Several carriers are landing 7.

**No state across requests.** Handlers share nothing, by value semantics.
A counter or cache across requests waits for channels (landing 6). The
README says so.

**`simulate`.** Servers are not run under `simulate`: there `elapsed()` is
virtual, but a socket's wait is real.

**The date (N5b, revision 6).** RFC 9110, section 6.6.1, says an origin
server with a clock must send `date` in its 2xx, 3xx and 4xx responses.
Certificate checking added the clock N5 waited for: a native,
`clock.unix_seconds`, under `Clock`. It is kept inside `network/`, since
the compiler imports `time.brp` and a native there would wait for a seed
rotation. `_tls.brp` reads it privately today. N5b moves that reading to a
private module that both use:

```blorp
-- The wall clock, for the protocols in network/. It is not in `time`, which the
-- compiler imports: a native there has to wait for a seed that knows it.
import:
    _base: Int, Result(Ok, Err)
    _native_errors: fault
    time: Instant, from_unix_seconds


---
The moment now, by the system's wall clock.
---
func now() -> Instant:
    match native_unix_seconds():
        Ok(count): from_unix_seconds(count)
        Err(_): fault("the runtime could not read the date, which never fails")


private func native_unix_seconds() -> Result[Int, Int]:
    builtin("clock.unix_seconds", Clock)
```

`respond` writes `write_response(response, state, Some(now()))`, and
`refuse` writes `write_rejection(rejection, Some(now()))`, so a refusal's
4xx carries one too. Serving already needs `Clock`. The fault arm cannot
be reached, since the native runs in place and calls `time(NULL)`. A clock
set past the calendar's ends is clamped by `date_at`, so the field keeps
its four-digit year. N5b reports allocations per kept-alive `GET` before
and after. A public wall clock in `time` stays its own change, with its
seed rotation.

**Docs that change with N5b:** `standard_library/README.md`, where
`write_response` says a server passes `None`, and the server section's "no
`date`" line; and `respond`'s comment in `http_server.brp`. N5b also adds
to the server section that the server is not yet for untrusted clients,
until the review under "Order" passes.

### 8. What the README must teach

- **The goal program,** and the free-port test shape.
- **`serve` and `serve_at` return only when cancelled,** so they go in a
  `first:`. Code after a bare `serve` never runs.
- **Why socket waits are arguments,** when a process's is a `first:`
  block (decision 13). A `first:` branch must be safe to lose: a read is,
  and a send is not. So a send's bound can only be an argument, and the
  read's matches it, as `read_input`'s does.
- **The receive loop,** with what each `Received` case means, and why a
  message reader must not take `EndOfInput` or `Cancelled` for a whole
  message.
- **Draining,** including the request cut off mid-upload.
- **Ctrl-C and SIGTERM** both drain, and a second signal ends the process.
- **The ceiling and memory beside `limit`:** `connection_ceiling()`, the
  worst-case request memory, keeping handlers light, and that a handler's
  own fetches come out of the reserve.
- **One core,** with the `parallel` advice.
- **No shared state** until channels.

## SN1: the blocking pool's limit

**The question:** how many idle and active TCP connections can the helper
model hold, at what cost, and where does it fail? And what would landing 8
change?

**The setup.**
- It runs before N2 sets its ceilings, on a branch that never lands
  (`claude/networking-spike`).
- It is direct C against the landed runtime, as 4c's and 5a's suites link
  `BLOCKING_RUNTIME`. It takes the fragments a Blorp program with a fiber
  block emits.
- It opens N loopback connection pairs, and parks N fibers, each in a
  `Cancellable` job whose body is the planned receive body: a nonblocking
  `recv`, then `blorp_wait_readable(socket, cancel, -1, deadline)`, then
  `recv`.

**N:** 100, 1,000, 2,000, 4,000 and 8,000 on both platforms, and 16,000
and 30,000 on Linux. Each run is repeated three times.

**Measured for each N:**
- **Cost:** threads, descriptors, and resident memory, in total and per
  connection, measured idle.
- **Wait time:** the time to park all N; the latency to wake one
  connection, as the median and 99th percentile of 1,000 samples (one byte
  to a random connection, until its fiber runs); and the time to cancel
  all N, which is a drain.
- **Throughput:** all N active, each echoing 1 KiB, in messages per
  second.
- **The failure point and its symptom:** `pthread_create` EAGAIN, EMFILE,
  or `mmap` ENOMEM. The run also checks that the formula in §6 lands
  below it.
- **macOS's `select` at large descriptors:** above `FD_SETSIZE`, each wait
  allocates its sets, and their cost grows with the largest descriptor.

**A reference arm for landing 8:** the same N parked on one kqueue
(macOS) or epoll (Linux) thread that wakes fibers, with no helpers.
Measured: memory per connection, wake latency and throughput.

**Platforms:**
- macOS on this host, recording `kern.num_taskthreads` and `ulimit -n`;
- Linux in the arm64 Docker CI image (`scripts/ci`), recording `ulimit
  -u`, `vm.max_map_count`, `kernel.threads-max` and the container's
  `pids.max`.

**The output:**
- a table under "SN1 results" here, with the raw samples in
  `build/networking/sn1/`;
- the ceiling's formula and reserve (§6);
- a recommendation on NW7.

## SN1 results

Run on 2026-12-09 and 2026-12-10 on the spike branch
`claude/priceless-hellman-a59fe2`, which never lands. The harness is in
`blorp/spike_sn1/` there: `write_runtime.brp`, `sn1.c`, `build.sh`,
`sweep.sh`, `linux.sh` and `summarize.py`. The raw samples are in the main
checkout's ignored `blorp/build/networking/sn1/`, copied from that
worktree: `macos/` and `linux/`, and an earlier sweep in `c52b7146c/`.

**The outcome: under NW7 (a), landing 8 does not come before N5.** Keith
read the memory threshold as a cost per connection (2026-12-10,
"Decisions"). Both readings, at default limits:
- **Idle connections held:** 8,191 on macOS and 79,526 on Linux, against a
  threshold of 4,000. This threshold does not trigger.
- **Memory, read as the cost of each connection:** it does not trigger.
  - On macOS a connection costs 33 to 35 KiB resident (41 to 43 KiB of
    footprint) at every N.
  - On Linux it costs 78 to 111 KiB on average from 1,000 connections up,
    and 75 KiB at the margin.
  - Of Linux's figure, 64 KiB is the receive buffer, which the poller arm
    pays too. The helper model's own share is 13 to 17 KiB ("Further
    findings").
- **Memory, read as SN1's spec measures it** (the idle total over N, at
  each N): it triggers on Linux. At 100 connections the average is
  979 KiB, which is above 128 KiB; at 1,000 it is 111 KiB, which is below.
  - Most of the 100-connection figure is a fixed 94 MiB. glibc gives
    each of the first 47 helpers that allocates its own malloc arena
    (eight per core). With transparent huge pages "always", each arena's
    first 2 MiB is one resident huge page.
  - It does not grow with N. N2 can avoid it by keeping helpers'
    allocations off those arenas ("What N2 takes from it").

So landing 8 would have come before N5 only if NW7's "per idle
connection" meant the average at small N. Keith chose the other reading.

**Two more findings sit beside the thresholds,** for Keith to weigh:
- **systemd's default task limit:** a service gets 15% of
  `kernel.threads-max` (`DefaultTasksMax`): under 5,000 tasks on a 4 GiB
  host and under 2,500 on a 2 GiB one. Below about 3.3 GiB, the helper model holds fewer than 4,000
  connections. §6's `pids.max` term sees that limit once it reads the
  process's own cgroup. SN1 tested only a container's, whose limit is at
  its root. It is not a default of either platform SN1 measured.
- **Active connections:** the helper model's throughput falls five to
  fifteenfold as connections grow, and landing 8's far less: by 34% on
  macOS to 8,000, and not at all on Linux to 30,000. Neither NW7
  threshold measures it. If busy servers with thousands of connections
  matter before N5, that is an argument for NW7 (b).

### How it was run

**Revisions.** The runtime fragments are main `28c16bbc7`'s, unmodified,
written by `write_runtime.brp` in a fiber program's emit order. The runtime
last changed at `b306c91fa` (5d1).

**macOS:** a MacBook Air (M4, 10 cores, 32 GiB), macOS 26.7.1 (25G241),
Apple clang 21.0.0. Its limits:
- `kern.num_taskthreads` 8,192, `kern.num_threads` 40,960;
- `ulimit -n` 256 soft (launchd's default) and unlimited hard, which
  `blorp_blocking_start` raises to `kern.maxfilesperproc`, 122,880;
- `ulimit -u` 5,333, `ulimit -s` 8,176 KiB, 16 KiB pages,
  `kern.ipc.somaxconn` 128.

**Linux:** the arm64 CI image `blorp-ci:b6543360bec1-arm64` (glibc 2.43,
clang 21.1.8), on Docker Desktop's VM: kernel 7.0.14-linuxkit, 6 CPUs and
9.7 GiB. The container is made as `scripts/ci` makes a job's: `--platform
linux/arm64`, `--network none`, user `ci` and Docker's default limits.
`scripts/ci` runs only named jobs, so `linux.sh` makes the container. Its
limits:
- `ulimit -u` unlimited, `ulimit -n` 1,048,576, `ulimit -s` 8 MiB;
- `vm.max_map_count` 262,144, `kernel.threads-max` 79,763, `pids.max`
  max;
- transparent huge pages "always", 4 KiB pages, `vm.overcommit_memory` 1.

**Load.** Other sessions' CI containers kept the host's load average
between 7 and 34 on 10 cores, and shared the VM. So the timings are
noisy. Their shape across N, and the comparison between arms, which
alternate at each N, are sounder than their values. Memory, threads,
descriptors and failure points do not depend on load.

**Commands,** from `blorp/`:

```sh
./build/blorp run spike_sn1/write_runtime.brp build/networking/sn1/gen
spike_sn1/build.sh build/networking/sn1/gen build/networking/sn1/sn1-macos cc
spike_sn1/sweep.sh build/networking/sn1/sn1-macos build/networking/sn1/macos "100 1000 2000 4000 8000" 9000 16000 "1000 8000"
(cd .. && blorp/spike_sn1/linux.sh blorp/build/networking/sn1/gen blorp/build/networking/sn1/linux)
python3 -I spike_sn1/summarize.py --plan build/networking/sn1/macos build/networking/sn1/linux
```

`linux.sh` runs the same sweep with N up to 30,000, ramps of 80,000 and
100,000, and attribution at 1,000, 8,000 and 30,000. It also runs a
second container with `--pids-limit 4915`, which is not a default.
`smaps_linux.sh` records where an idle server's mappings and memory are
(`linux/smaps/`). `profile_macos.sh` took the profile, on `c52b7146c`'s
runtime. `summarize.py --plan` prints the platform tables below. The
failure table and the throughput table under "Further findings" are
written from `ramp.jsonl` and those tables.

**An earlier macOS sweep,** on main `c52b7146c`'s runtime from before
5d1, is kept in `c52b7146c/`. Its memory, threads, descriptors and failure
points match this record's to within 0.5 KiB a connection. Its load
average was near 5, and its throughput was higher in both arms: 139,459
and 149,181 msg/s at 100 connections. The shape was the same: the helper
arm's throughput falls with N, and the poller's does not.

**What it measures.**
- **Two processes.** The parent is the driver and every client. The child
  is the server, with a controller task and a worker task per connection,
  as `serve` would have. The parent reads the server's threads,
  descriptors and memory from outside.
- **The arms.**
  - **helper:** each worker waits in a `Cancellable` job whose body is
    N2's planned receive.
  - **poller:** landing 8's shape. A receive that would block registers
    its socket, one-shot, with one kqueue or epoll thread and parks. That
    thread ends the fiber's wait and queues it through the inbox.
- **Per connection:** the idle server less the just-started one, over N,
  so the descriptors include the socket. RSS does not count the socket's
  kernel memory. The slope is the marginal cost between successive N. On
  macOS, footprint (which counts compressed pages and page tables) is
  steadier than RSS, which the compressor can shrink.
- **"kernel" on Linux** is the VM's kernel stacks, page tables and
  unreclaimable slab. It is VM-wide, so it also counts the clients' ends
  of the sockets and other containers' work.
- **Wake latency:** one byte to a random connection, timed from the
  client's send until the server's fiber runs. The two processes share
  one monotonic clock through shared memory. 1,000 samples, 1 ms apart.
- **Throughput:** every client sends 1 KiB and waits for its echo, over a
  1 s warm-up and a 3 s window.
- **The drain:** the controller cancels every worker, until its scope's
  wait returns.
- **Sends:** N2 plans each send as an `Unbounded` job, and the main tables
  use that. `--send in-place` tries a nonblocking send first.
- **The ramp** accepts and starts a worker per connection until something
  fails. The server computes §6's formula at the ramp's start.
- **The receive buffer** is 64 KiB, allocated before the first `recv`
  and held across the wait. `--buffer released` frees it before the wait
  and allocates it again after. `--thp off` turns transparent huge pages
  off for the server.

### macOS

**helper arm** (median of 3 runs)

| N | threads/conn | fds/conn | RSS/conn KiB | RSS slope KiB | footprint/conn KiB | park ms | wake µs median | wake µs p99 | drain ms | msg/s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 1.01 | 3.02 | 33.9 | — | 42.3 | 2 | 75 | 1,957 | 3 | 65,893 |
| 1,000 | 1.00 | 3.00 | 33.1 | 33.0 | 41.2 | 19 | 79 | 372 | 16 | 62,127 |
| 2,000 | 1.00 | 3.00 | 33.2 | 33.4 | 41.3 | 27 | 75 | 488 | 42 | 49,029 |
| 4,000 | 1.00 | 3.00 | 33.8 | 34.3 | 41.9 | 97 | 81 | 813 | 93 | 25,464 |
| 8,000 | 1.00 | 3.00 | 34.9 | 36.0 | 43.0 | 222 | 83 | 1,491 | 381 | 13,584 |

**poller arm** (median of 3 runs)

| N | threads/conn | fds/conn | RSS/conn KiB | RSS slope KiB | footprint/conn KiB | park ms | wake µs median | wake µs p99 | drain ms | msg/s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 0.01 | 1.02 | 17.4 | — | 21.9 | 1 | 59 | 253 | 1 | 86,522 |
| 1,000 | 0.00 | 1.00 | 16.5 | 16.4 | 20.5 | 6 | 67 | 242 | 10 | 84,368 |
| 2,000 | 0.00 | 1.00 | 16.4 | 16.4 | 20.5 | 14 | 60 | 356 | 22 | 88,211 |
| 4,000 | 0.00 | 1.00 | 16.4 | 16.4 | 20.5 | 31 | 66 | 781 | 43 | 91,477 |
| 8,000 | 0.00 | 1.00 | 16.4 | 16.4 | 20.4 | 42 | 73 | 2,110 | 97 | 57,137 |

**Sends as jobs or in place first:** msg/s, and the server's threads under load

| N | helper, job | helper, in place | poller, job | poller, in place |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 65,893 (102) | 77,812 (102) | 86,522 (103) | 83,210 (3) |
| 1,000 | 62,127 (1,002) | 68,111 (1,002) | 84,368 (477) | 77,578 (3) |
| 2,000 | 49,029 (2,002) | 47,303 (2,002) | 88,211 (322) | 78,554 (3) |
| 4,000 | 25,464 (4,002) | 25,632 (4,002) | 91,477 (372) | 78,034 (3) |
| 8,000 | 13,584 (8,002) | 12,934 (8,002) | 57,137 (398) | 64,787 (3) |

**Idle RSS per connection by receive buffer and THP,** in KiB (send as a job)

| arm | buffer | THP | N=1,000 | N=8,000 | slope |
| --- | --- | --- | ---: | ---: | ---: |
| helper | held | default | 33.1 | 34.9 | 35.2 |
| helper | released | default | 32.8 | 34.7 | 34.9 |
| poller | held | default | 16.5 | 16.4 | 16.4 |
| poller | released | default | 16.2 | 16.2 | 16.1 |

### Linux

**helper arm** (median of 3 runs)

| N | threads/conn | fds/conn | RSS/conn KiB | RSS slope KiB | maps/conn | kernel/conn KiB | park ms | wake µs median | wake µs p99 | drain ms | msg/s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 1.01 | 3.02 | 979.2 | — | 3.95 | 25.6 | 22 | 66 | 225 | 1 | 110,845 |
| 1,000 | 1.00 | 3.00 | 110.9 | 14.5 | 3.10 | 28.6 | 65 | 63 | 148 | 14 | 70,188 |
| 2,000 | 1.00 | 3.00 | 110.7 | 110.6 | 3.07 | 31.0 | 82 | 70 | 398 | 25 | 68,116 |
| 4,000 | 1.00 | 3.00 | 86.5 | 62.2 | 3.04 | 32.5 | 141 | 58 | 167 | 42 | 52,232 |
| 8,000 | 1.00 | 3.00 | 86.2 | 85.9 | 3.02 | 33.5 | 291 | 71 | 618 | 124 | 20,725 |
| 16,000 | 1.00 | 3.00 | 80.1 | 74.1 | 3.01 | 34.5 | 645 | 68 | 182 | 324 | 8,294 |
| 30,000 | 1.00 | 3.00 | 78.1 | 75.8 | 3.00 | 35.0 | 1607 | 101 | 807 | 936 | 7,473 |

**poller arm** (median of 3 runs)

| N | threads/conn | fds/conn | RSS/conn KiB | RSS slope KiB | maps/conn | kernel/conn KiB | park ms | wake µs median | wake µs p99 | drain ms | msg/s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 0.01 | 1.02 | 66.0 | — | 2.04 | 3.2 | 1 | 57 | 214 | 0 | 126,415 |
| 1,000 | 0.00 | 1.00 | 67.7 | 67.9 | 2.00 | 7.8 | 14 | 56 | 160 | 6 | 121,783 |
| 2,000 | 0.00 | 1.00 | 67.6 | 67.6 | 2.00 | 8.3 | 17 | 55 | 174 | 11 | 185,437 |
| 4,000 | 0.00 | 1.00 | 68.2 | 68.7 | 2.00 | 9.0 | 27 | 52 | 131 | 40 | 184,092 |
| 8,000 | 0.00 | 1.00 | 68.1 | 68.1 | 2.00 | 9.3 | 80 | 56 | 146 | 55 | 120,152 |
| 16,000 | 0.00 | 1.00 | 68.1 | 68.1 | 2.00 | 9.5 | 237 | 69 | 306 | 138 | 112,002 |
| 30,000 | 0.00 | 1.00 | 68.2 | 68.2 | 2.00 | 9.7 | 642 | 68 | 436 | 237 | 136,021 |

**Sends as jobs or in place first:** msg/s, and the server's threads under load

| N | helper, job | helper, in place | poller, job | poller, in place |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 110,845 (102) | 148,886 (102) | 126,415 (75) | 157,473 (3) |
| 1,000 | 70,188 (1,002) | 114,403 (1,002) | 121,783 (70) | 139,549 (3) |
| 2,000 | 68,116 (2,002) | 97,006 (2,002) | 185,437 (134) | 140,408 (3) |
| 4,000 | 52,232 (4,002) | 61,709 (4,002) | 184,092 (77) | 121,967 (3) |
| 8,000 | 20,725 (8,002) | 28,706 (8,002) | 120,152 (74) | 103,531 (3) |
| 16,000 | 8,294 (16,002) | 11,401 (16,002) | 112,002 (116) | 90,261 (3) |
| 30,000 | 7,473 (30,002) | 6,011 (30,002) | 136,021 (68) | 101,589 (3) |

**Idle RSS per connection by receive buffer and THP,** in KiB (send as a job)

| arm | buffer | THP | N=1,000 | N=8,000 | N=30,000 | slope |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| helper | held | default | 110.9 | 86.2 | 78.1 | 75.2 |
| helper | released | default | 109.2 | 24.8 | 15.9 | 12.6 |
| helper | held | off | 17.1 | 16.7 | 16.6 | 16.6 |
| helper | released | off | 13.3 | 12.7 | 12.6 | 12.6 |
| poller | held | default | 67.7 | 68.1 | 68.2 | 68.2 |
| poller | released | default | 4.1 | 4.1 | 4.1 | 4.1 |
| poller | held | off | 8.1 | 8.1 | 8.1 | 8.1 |
| poller | released | off | 4.1 | 4.1 | 4.1 | 4.1 |

### Failure points

| platform and arm | the limit | connections held | symptom | formula: threads, descriptors, mappings | ceiling |
| --- | --- | ---: | --- | --- | ---: |
| macOS, helper | `kern.num_taskthreads` 8,192 | 8,191, three times | `pthread_create` EAGAIN, then the pool's abort | 8,190, 40,957, — | 8,062 |
| macOS, poller | none reached | 16,000 | none: the ramp stops there, below the clients' 16,384 ports | | |
| Linux, helper | `kernel.threads-max` 79,763, VM-wide | 79,526 once, 79,527 twice | `pthread_create` EAGAIN, then the pool's abort | 79,526, 349,520, 65,529 | 65,401 |
| Linux, poller | none reached | 100,000, on 3 threads | none | | |
| Linux, helper, `pids.max` 4,915 (not a default) | the cgroup's 4,915 tasks | 4,912, three times | `pthread_create` EAGAIN, then the pool's abort | 4,911, 349,522, 65,529 | 4,783 |

- **The ceiling lands below every failure.**
  - On macOS, and under `pids.max` 4,915, it is 129 connections short:
    the reserve, and one more (below).
  - On Linux it is about 14,100 short, because the mappings term binds.
    SN1 counted 3 mappings a connection, not 4. A fiber's stack and its
    guard are two, but glibc 2.43 keeps a helper's guard inside its
    stack's one 8,256 KiB mapping (`linux/smaps/`). So mappings would run
    out near 87,000, after threads. A glibc or kernel that maps the guard
    apart takes 4, and the formula keeps 4.
- **Each threads term was within two connections of the failure.** One
  is the controller's idle helper: the formula counts it as in use, and
  the first worker reuses it. On Linux, other processes' threads also
  moved between the ramp's start and its end.
- **No descriptor limit was reached.** The runtime's raise gives 122,880
  on macOS and 1,048,576 on Linux, and a connection takes 3.
- **The poller's ramps** are landing 8's limit, not the formula's.
  Neither reached one. macOS's stops at 16,000 by choice: the earlier
  sweep's ramp to 30,000 ran out of the clients' ephemeral ports at
  16,267 (`EADDRNOTAVAIL`; macOS has 16,384 for every destination).
  Linux's ended at 100,000.

### Further findings

- **The helper model's throughput falls with N.**
  - At 100 connections and at the largest N, in msg/s:

    | | helper | poller |
    | --- | ---: | ---: |
    | macOS, 100 | 65,893 | 86,522 |
    | macOS, 8,000 | 13,584 | 57,137 |
    | Linux, 100 | 110,845 | 126,415 |
    | Linux, 30,000 | 7,473 | 136,021 |
  - **The cause is the kernel locks, not `select`.** A profile on macOS
    at 8,000 connections, on `c52b7146c`'s runtime, sampled each of 8,002
    threads 349 times. On average 221 threads sat in `sched_yield` inside
    `blorp_kernel_lock`: two thirds on the blocking pool's lock in
    `blorp_blocking_helper_main`, and a third on the inbox's in
    `blorp_kernel_queue`. Against that, 46 sat in `send` and `recv`, and
    `select` had 349 samples in all. 5d1 left both locks and the pool's
    loop as they were.
  - **The park and the drain grow the same way.** At 30,000 on Linux the
    helper arm took 1,607 ms and 936 ms, against the poller's 642 ms and
    237 ms.
- **Wake latency.**
  - **The median** stays between 52 and 101 µs in both arms at every N.
  - **The 99th percentile** grows with N on macOS, in both arms alike, to
    1.5 to 2.1 ms at 8,000. Since both arms show it, it is not the
    model's. In the quieter earlier sweep the slow samples recurred about
    every 75 samples (about 90 ms), which points at the kernel's TCP
    timers.
  - **On Linux it stays under 1 ms** at every N.
- **macOS's `select` grows linearly with the largest descriptor.** Over
  five runs of the same readiness fragment, one ready wait took:
  - 255 to 462 ns at descriptor 16;
  - 1.35 to 2.7 µs at 8,192;
  - 13 to 24 µs at 100,000. One run, at a load average of 17, took 99 µs.

  At the helper model's limit, 8,191 connections, descriptors reach about
  24,600, where a wait costs 3.6 to 7.5 µs. That is small beside the wake
  latency. Linux's `poll` stays near 430 ns at any descriptor. The runs
  are in `macos/select.jsonl`, `macos/select-rerun.jsonl` and
  `c52b7146c/macos/select.jsonl`.
- **Memory on Linux depends on the receive buffer and on huge pages.**
  - **The buffer:** with transparent huge pages "always", the 64 KiB
    buffer held across the wait is resident whether bytes come or not.
    That holds in both arms.
  - **The arenas:** the helper arm's malloc arenas add a fixed 94 MiB (see
    the outcome): 47 mappings of 2 MiB, each one huge page
    (`linux/smaps/`). Blorp's allocator is `malloc` outside diagnostics,
    so N2's real receive pays the same.
  - **The result:** released before the wait, the helper arm costs
    12.6 KiB a connection at the margin and the poller 4.1 KiB, against
    75 and 68 held.
  - **macOS** is unaffected: an untouched buffer is not resident there.
  - **Kernel memory,** VM-wide, rose 26 to 35 KiB a connection in the
    helper arm and 3 to 10 KiB in the poller's. Both include the clients'
    ends of the sockets and other containers' work. The difference, about
    25 KiB, is mostly the helpers' kernel stacks.
- **Sends.**
  - As jobs, sends start helpers under load in the poller arm: 68 to 477
    threads.
  - In place first, the poller arm runs on 3 threads. But every send's
    system call is then the carrier's, and from 2,000 connections up it
    was slower at every N but one.
  - In the helper arm, a send job takes the helper its receive left idle,
    so the arm ran on N plus 2 threads under load.

### What N2 takes from it

- **§6's formula,** with `BLORP_CONNECTION_RESERVE` at 128. N3, not N2,
  implements it, with `connection_ceiling` (§6, "What SN1 did not
  test").
- **No receive buffer held across the wait.** Allocate it after
  readiness, or free it before the wait. Held, it costs 64 KiB of every
  idle connection under huge pages "always", which is Docker Desktop's
  VM's setting and RHEL's default.
- **The arenas' fixed cost:** up to eight per core, at 2 MiB each under
  huge pages "always". That is 96 MiB at 6 cores and 1 GiB at 64. N2
  either keeps helpers' allocations off malloc's per-thread arenas, or
  states the cost in the README. Kept off, the cost no longer depends on
  how NW7's threshold is read.
- **Sends stay jobs,** as planned. Landing 8 measures in place first
  again, since it moves the waits but not the sends.
- **The README** names systemd's `TasksMax` next to
  `connection_ceiling()`.

## Probes

The sketches that use today's syntax were compiled and run with the main
checkout's `build/blorp` (2026-12-09). The probes are in the main checkout's
ignored `build/networking/probes/`.
- **`addresses.brp`:** `IpAddress` with two private variants, a hex
  constant with separators, and an explicit `Equatable`. It prints `False
  True` for loopback v4 against v6, and v4 against itself.
- **`serve.brp`:** `Listener`, and `Connection` over a private fixed
  record; a `with_` scope with a scoped body; and `serve`'s wrapper and
  `lend`, with stand-ins for the two natives. It runs the handler with the
  lent connection, then closes it.
  - **Correction 1:** revision 1 gave `Connection` three payloads, which
    check refuses.
  - **Correction 2:** revision 1 bound the close's result as the last line
    of a `Void` arm, which check refuses as an arm with no final value.
- **`handler.brp`:** a function that returns a `(Connection) -> Void`
  closure over settings and a callable, as `http_handler` does, passed to
  `serve`.
- **`settings.brp`:** `ServerSettings` and `DEFAULT_SERVER_SETTINGS`,
  whose `seconds(...)` the constant evaluator computes.
- **`typing.brp`,** which checks four rules:
  - `Ok(...)` around a `Void` call types as `Result[Void, ListenError]`;
  - two unions in one module share the variant `InvalidPort`;
  - a record's callable field has a function constant as its default, and
    `{ X | field = value }` updates it;
  - `Some(Err(error))` matches.

  The probe also found that a record's callable field is called by
  binding it first (`report = settings.on_rejection`), since
  `settings.on_rejection(...)` reads as a method call. Only the library
  calls it.
- **`echo.brp`:** revision 4's receive loop, with a flag and a helper. A
  `Void` function that ends in a loop needs a final `void`.
- **`echo_break.brp`:** §2's receive loop, revision 5's: `break` in a
  `match` arm ends a `while True` loop. It echoes two chunks and stops at
  the end.
- **`receive_helper.brp`:** §7's helper over the real `network/http`, with
  a stand-in `receive`. It reads a head and leaves a pipelined request's
  bytes after it, at offset 42 of 51.
  - The step must be a `pure func` closure.
  - `Cancelled` belongs to both `Received` and `Reading`, so
    `http_server` writes it qualified, as `Reading.Cancelled`. A bare one
    is refused, and the help names both spellings
    (`receive_helper_unqualified.brp`).
- **`capture.brp`:** a handler that captures a resource is refused, with
  today's help that §3 replaces.

`first:`, `timeout(...)` and `wait_for_termination` cannot be compiled until
5e and N4. The examples that use them follow `FIBERS_PLAN.md`'s grammar and
typing rules.

## Landings

| Landing | What | Needs | Production lines, estimate (ceiling) | Test lines, estimate (ceiling) |
| --- | --- | --- | ---: | ---: |
| SN1 | the spike | 5c, landed | none | none |
| N1 | `network/ip_address.brp` | nothing | +330 (+400) | +450 (+550) |
| N2 | TCP natives; `network/tcp.brp`'s scopes, `receive`, `send`, `finish_sending`, `discard_input` and ports; the writability wait; network jobs that fail softly, with the submit's undo; `Network` made live | SN1 | +1,150 (+1,350) | +1,100 (+1,750) |
| N3a | `serve` and `serve_at`, early: the `tcp.accept_each` native on 5g's `FiberEach` path; the peer natives; admission by `limit` only; accept's errors and the drain ("N3, early") | N2, 5g | +587 (actual) | +1,156 (actual) |
| N3b | the rest of N3, as "N3, early" lists it as owed: `connection_ceiling` and the ceiling, with the capped helpers in the reserve (§6); the fallible fiber create and scope start; the capture diagnostic; `serve`'s designation and a pure `http_handler` (§4's addendum); the free-port tests | N3a; 5k's rule, landed | +450 (+850); +845 (actual) | +1,150 (+1,700); +1,443 (actual) |
| N4 | `termination.brp`, with one signal handler shared with the terminal | 5e; N3 for its e2e test | +200 (+250) | +300 (+380) |
| N5 | `network/http_server.brp` and the README's server | N3, N4 | +450 (+550) | +1,000 (+1,200) |
| N5b | the response's `date`, through `network/_clock.brp` (§7) | N5 | +20 (+40); +10 (actual) | +40 (+80); +39 (actual) |
| N5c | the attack review's fixes: pipelined requests read from an offset, `header_fields`, a body copied once, the first request's deadline from the accept, and a large response's content sent on its own ("The server's attack review") | N3b, N5b | +70 (+120); +118 (actual) | +200 (+320); +284 (actual) |
| 8 | readiness I/O, only if NW7 says so | SN1, N3 | `CONCURRENCY_PLAN.md`'s own | |

**N3 is split** (coordinator correction, 2026-12-11). N3 became N3a, which is
done, and N3b, the rest. At Keith's request on 2026-12-11 (a
server soon), N3 came before 5g, so it first built its own callback path, at
+606 production and +1,012 tests. Once 5g landed, N3a was rebuilt on 5g's
`FiberEach` path (2026-12-14), at +587 production and +1,156 tests against
`76464a6e0`, under ceilings of +606 and +1,060, the second corrected below.
N3's estimates were +780 and +950 (ceilings +940 and +1,150).

**N3b's estimate** (revision 6). It comes from sketches, not compiled code,
so passing a ceiling stops the landing for a growth audit.
- **Production, +450 (ceiling +700):** the ceiling's terms on macOS and
  Linux, in the runtime's C, +220; admission across serves, its count and
  queue, +60; the fallible fiber create and scope start, +45; the capture
  diagnostic, +45; `serve`'s designation and its help, +40;
  `connection_ceiling` and the capped helpers' share, +30. NW8 (b) would
  add about +25 for its message. 5k's production sketch grew by 55% once
  written (+400 to +621), so the ceiling allows the same.
- **Tests, +1,150 (ceiling +1,700):** the designation's checker cases,
  about 16 with exact message, help and span, +350; each ceiling term and
  the reserve from injected readings, in direct C, +250; the free-port e2e
  servers, +150; admission across serves, +120; the fallible create, +100;
  the capture diagnostic, +60; a cancelled connect and receive, +60; two
  serves on one listener, +60. 5k's tests grew by 81%, but a pty harness
  N3b does not need was part of that, so the ceiling allows about half.
- **Docs** (the READMEs, `grammar.ebnf` and this plan) are not counted.
- **Cost:** N2 to N4's, below. Programs that do not call `serve` emit the
  C they emit today, but for the exception Keith accepted ("Cost
  ceilings").

**Ceilings.** The line ceilings come from uncompiled sketches. Under
AGENTS.md, passing one stops the landing for a growth audit.
- **N2's test ceiling,** two coordinator corrections (2026-12-10). The
  growth is correctness coverage: a C peer for the e2e suite (133 lines),
  since nothing in N2 can accept, and the direct-C suites for a failed
  helper start and its race with a cancel.
  - **1,300 to 1,700,** when N2 measured +1,596.
  - **1,700 to 1,750,** when the review's tests (+119 lines) brought it to
    +1,715.
- **N3a's test ceiling,** coordinator correction (2026-12-14): +1,060 to
  +1,156, for the peer check, the no-borrow emit test and the cancelled-serve
  case moved from N3b.
- **N5's test ceiling,** coordinator correction (2026-12-14): +500 to +568,
  for the closing case moved from N3b.
- **N4's test ceiling** (Keith, 2026-12-14): +380 to +690, for the C
  signal driver, since no harness run can signal a running program, the pty
  cases and the fixture without a terminal scope ("N4's results").
- **N5c's production ceiling,** coordinator correction (2026-12-18): +110
  to +120. Joining content of up to 16 KiB to its head, which the
  throughput measurement called for, brought N5c to +118 ("The server's
  attack review").
- **N3b's production ceiling** (Keith, 2026-12-18, "Accept both"): +700
  to +850, when N3b measured +845. The growth audit found the capture
  diagnostic's forms and the Linux readers, cgroups included ("N3b's
  results").

N3's estimate is set from 5g's: +470 production lines for `concurrently`,
whose native goes through the same phases.

**Order.**
- **N1** can land at any time, beside landing 5.
- **N2** needs SN1, and nothing that has not landed: `Cancellable` bodies
  exist, though nothing cancels them before 5f.
- **N3a** needs N2 and 5g. **N3b** is done ("N3b's results").
- **N5b** is done ("N5b's results").
- **The attack review** is done, and N5c fixed what it found ("The
  server's attack review"). The README now says how to serve clients the
  server does not trust, in place of N5b's line that it was not for them.
- **Landing 8** waits for a workload that needs it (NW7).
- **N4** waits for 5e, and for N3 only for its e2e test.

**No seed rotation.** `src` imports none of `ip_address`, `tcp`,
`termination` or `http_server`, so the seed never reads their labels. That
is why `wait_for_termination` is not in `process.brp`. The embedded library
is text the compiler carries, not modules the seed parses (the second round
checked `Makefile`'s `EMBED_LIBRARY` and `load.brp`). So N2 to N5 must edit
no module that `src` imports.

**Cost ceilings,** measured with `self-compile-cost` and hello-world
importers:
- **N1 and N5** change only library files. The compiler's own C changes
  only by the embedded library's text. On fixed inputs, allocations,
  instructions and C stay identical, as for `http`'s landings.
- **N2 to N4** add rows to the compiler's tables: operations, labels and
  permission arms. They are held to +0.05% allocations and +0.3% retired
  instructions on the fixed inputs.
- **Programs that call no network native** emit identical C after N2 to
  N4, by fragment selection, as 5c1 held programs without fibers. The
  writability wait is a fragment of its own for that reason. The e2e
  corpus is compared to show it.
  - **One exception, Keith's (2026-12-10, "One shared pool"):** N2's
    soft fail lives in the blocking pool that every fiber program emits.
    So fiber programs without networking gain its start state, 201 lines
    of C, with no change in behaviour. One start protocol is
    simpler and safer than a network-only copy of the pool's start code.
    Programs without fiber blocks still emit identical C.
  - **A second, Keith's (2026-12-18, N3b):** fiber create and scope start
    share one fallible core, which only `serve` calls fallibly. So fiber
    programs that do not serve gain 78 lines of C, with no change in
    behaviour, rather than carry a copy for `serve`. Programs without
    fiber blocks still emit identical C.
- **Importers.** A hello world that imports `network/tcp` pays at most
  36,000 more compile allocations. One that imports `network/http_server`
  pays at most 45,000 (`http` alone is +31,744, `WEB_FOUNDATIONS_PLAN.md`).
  - **Keith, 2026-12-10 ("Raise it; split Duration"):** tcp's ceiling
    was 10,000, which left out the modules tcp must import. N2 measured
    +34,598: `time`, for `Duration`, is +20,587, `ip_address` +7,279, and
    tcp's own share +6,674. Moving `Duration` out of `time.brp` is its own
    change, which would cut about 20,000 from every importer of
    `Duration`.
  - **N5's 45,000** was set the same way, and `http` and tcp together
    already pass it. N5 sets its ceiling again from measurement before
    it starts.
- **N5 reports, but holds to no ceiling,** requests per second and
  allocations per request for a kept-alive `GET` on loopback. It measures
  them with a C load generator written for the test fixtures, since no
  third-party tool is used.

**The server's attack review** (2026-12-18), on `faba1ad5c`, and **N5c**,
which fixed what it found.
- **The review** (Opus) attacked `http_server` through `serve` as HTTP
  client landing 4's review attacked the client, with clients written in
  C, on macOS arm64 and in Docker on Linux arm64. It ran ASan, UBSan and
  strict leak checking for aborts, and `-O2` for cost. Its probes and
  report were scratch files, outside the repository.
- **What held:**
  - no abort, memory error or leak, through 73 malformed requests, resets
    and half-closes at every stage, floods past `limit` and a lowered
    ceiling, and SIGTERM under load;
  - all 44 request-smuggling forms were refused, or accepted only where
    RFC 9112 requires;
  - a head, its fields and trailers sent a byte at a time cost CPU in
    proportion, 15 to 20 µs a byte, most of it the helper thread that
    each receive wakes;
  - every wait within a request ended at its timeout and the 0.5 s
    linger.
- **What it found,** each fixed by N5c:
  - **B1, a blocker: pipelining.** `respond` sliced the rest of the buffer
    after each request, a copy of up to 64 KiB per request, so the cost
    was quadratic within a receive. 2,000 pipelined `GET`s took 2,959 M
    instructions, and eight such clients raised another client's median
    wait from 0.23 to 0.9 ms. Now `KeepOpen` carries the buffer and an
    offset, and `_reading.brp`'s `unread_from` drops what was read only
    past 128 KiB: 644 M, about 0.3 M per request at 2,000 and at 16,000.
    The other client's wait is 0.21 to 0.23 ms.
  - **S1: memory per connection.** 3,270 tiny fields in 16 KiB took
    657 KB, a body was copied twice, and the buffer stayed alive through
    `answer`. Now `Limits.header_fields` (100, as Apache's
    `LimitRequestFields`) refuses one more field in any header or trailer
    section with `TooManyFields`, 431; `read_body` takes a first part as
    the body; and `respond` drops a large buffer before `answer`. The
    largest head now takes 49 KB on macOS and 64 KB on Linux, and with a
    held 1 MiB body 1.48 MB, from 1.91 (Linux 1.08, from 1.70). At the
    defaults and a `limit` of 1,000 that is about 1.1 GB on Linux and
    1.5 GB on macOS (2.2 GB by peak heap), from 1.7 to 1.9 GB. At
    `connection_ceiling()` it is still far past any machine's memory
    (71 GB on Linux), so the README gives the formula and says to choose
    `limit` from memory.
  - **S2: the first request waited `idle_timeout`.** A client that sent
    nothing held its place 60.5 s at the defaults, and 90.5 s with one byte
    sent just before the idle timeout. Now a connection's first request
    has `request_timeout` from the accept, as Go's `ReadHeaderTimeout`
    sets. With the timeouts scaled to 2 s and 3 s, both cases hold the
    place 2.2 s, from 3.2 and 5.0.
  - **S3: every response copied its body,** and held the copy until its
    send ended. 1,000 clients that never read an 8 MiB response took the
    server to 2.4 GB on macOS and 3.9 GB on Linux. Now `write_response`
    gives a `WrittenResponse`, the head and the content apart, and the
    server sends content over 16 KiB on its own: 43 MB and 28 MB.
- **Not fixed,** the review's nits:
  - a chunk's size line is checked again at each arrival, about 2 µs more
    each with a 1 KiB line: linear, and bounded by `chunk_line_bytes`;
  - a client that sends a valid request within each `idle_timeout` keeps
    its place, with no cap on requests per connection, which the README
    says;
  - an HTTP/1.0 request in origin form without `Host` is refused 400,
    since `network/http` needs an authority for the target URL.
- **Joined sends.** Every response sent in two cost the server 5.6% more
  CPU per kept-alive `GET`: 47.1 against 44.6 µs, medians of five runs of
  10,000 on loopback. Content up to 16 KiB (`JOINED_CONTENT_BYTES`) now
  goes with its head in one send: 44.9 µs. Allocations per kept-alive
  `GET` are 117, from 116.
- **Tests:**
  - `test_http.brp`: `header_fields` at and past the limit in a request
    head, a trailer section, a response head and an interim response, and
    at 0; `write_response`'s head and content for `GET`, `HEAD`, 204, 205
    and 304. The field-count tests were checked to fail without the
    count.
  - `http_clients.c`:
    - `slow start`: a connection that sends nothing is closed at the
      request timeout (1 s), not the idle timeout (3 s). It failed before
      the fix.
    - `burst`: 2,000 pipelined `POST`s are answered in order.
    - `large`: a 100,000-byte response arrives whole, with the next reply
      after it. It fails when the separate send is dropped.
- **The review's probes, rerun on N5c,** closed B1, S2 and S3, and S1 but
  for the ceiling, which the README answers. The sanitizer runs were clean
  on both platforms, the 431 path included.
- **Lines,** against `faba1ad5c`: production +118 (estimate +70, ceiling
  +110, corrected to +120), and tests +284 (estimate +200, ceiling +320).
- **One review** (Sonnet): 0 blockers, 1 should-fix and 5 nits. The
  README's memory formula now names and adds each term, and three nits were
  taken. Two were declined: `serve_next_request` calls `serve_head` in two
  arms, and `send_response` matches where `?=` cannot go, inside an `if`.
  - **The client** keeps to `header_fields` too: a response head of more
    than 100 fields is refused, which the README says.
- **Cost:** library files only. The e2e server fixture compiles with
  745,436 allocations, from 736,823 with the old library (+1.2%), under
  its ceiling of 808,045.

**N3b's results** (2026-12-18): the rest of N3, on `4e760dc76`. Two
workers built it at once, one the checking and one the runtime, and it
landed as one commit.
- **`serve` in `first:`.** Load designates `network/tcp` by its library
  path (`designate_homes`), and check's `race_safe_resource_functions`
  adds its `serve`. The refusal's help names `tcp.serve`, and
  `http_handler` is a `pure func`.
- **The capture diagnostic** names what was captured, for a read-only
  callee: a library's or a package's. The error carries the parameter and
  what the argument held (`KeptArgument`). The closure admission that
  refuses the argument reports the capture it found, so nothing is walked
  twice. The wording changed (§3).
- **The ceiling** (`runtime/connection_ceiling.brp`):
  - The terms are read once, at the first `serve` or
    `connection_ceiling()`. Each reading is a C function that the direct-C
    suite can replace.
  - It is 8,063 on the coordinator's Mac and 65,403 in Docker on Linux.
  - The capped helpers' shares come from emit, from the same system
    operations that select their fragments (`OtherThreads`,
    `blorp_ceiling_share_of`).
  - Descriptors are counted from `/dev/fd` on macOS, which a probe showed
    to list every descriptor: 5,003 of 5,003 with 5,000 open. On Linux they
    come from `/proc/self/fd`.
  - cgroup v1's `pids` is not read.
- **Admission across serves:** one count and one FIFO on the carrier, with
  accept before a place and per-scheduler places (§3, step 2). The
  implementer found the nested case: without it, a `serve` inside
  `simulate` inside a handler stopped the program with "every fiber
  waits".
- **The fallible fiber create and scope start:** `blorp_fiber_try_create`
  and `blorp_scope_try_start`, which only `serve` uses.
- **`connection_ceiling()`** needs `Network`, and the permissions audit
  counts 62.
- **Tests:**
  - **Direct C** (`tcp_accept_test.c`) covers:
    - each term, the reserve, the floor and the shares;
    - unreadable readings, and Linux's files;
    - the FIFO, and a cancel while queued;
    - a place passed on and a cancel in one instant, in both orders;
    - a handler fiber that cannot be made;
    - a serve under a suspended scheduler's places.

    Each was checked to fail when its code is removed.
  - **The owed test**, in `system_job_test.c`: a cancelled task's connect
    and receive end `Cancelled` through their submit's cancel.
  - **The e2e `race_serve`:**
    - echo and HTTP servers on a free port;
    - two serves on one listener;
    - `connection_ceiling()` is at least 1;
    - no descriptor left open, bounded by the pool's helpers: a round
      holds at most 6, so it measures 13 rounds.
- **Lines,** against `4e760dc76`:
  - production +845, against an estimate of +450 and a ceiling of +700;
  - tests +1,443, against +1,150 and +1,700.

  Where the production lines went:
  - **The capture diagnostic,** about +210 against +45. The error carries
    the parameter and what was held, a program's own function keeps the
    old help, and stored and forwarded callables have their own form
    (review).
  - **The ceiling's readers,** about +330 against +220. Linux's cgroup
    walk alone is about 150.

  Keith raised the production ceiling to +850 ("Ceilings").
- **Cost** (`self-compile-cost`, 3 rounds, from `4e760dc76`):
  - on the fixed input, allocations +0.0000% and instructions −0.1145%,
    with the compiler's C identical;
  - on its own source, which grew, allocations +0.2742% and instructions
    +0.3571%;
  - the e2e server fixture compiles with 221,757 allocations, where it
    took 221,608 (`SERVER_CEILING` 253,796). `race_serve`'s ceiling is
    904,952, its measurement plus 15%.
- **Emitted C:**
  - programs without fibers: identical;
  - fiber programs that do not serve: +78 lines, the fallible core of
    fiber create and scope start, and the scheduler's `places`;
  - serving programs: +484.

  Keith accepted the 78 lines as a second exception ("Cost ceilings").
- **One review** (Opus): 0 blockers, 6 should-fixes and 6 nits. All were
  taken but one, which is recorded instead: the acceptor still accepts
  before it takes a place (§3, step 2).
- **A rough edge:** `tcp_accept_suite` cannot run alone. It is a whole
  suite of `test-e2e-platform`, and `test-target-components` says it has
  no tests.

**N5b's results** (2026-12-17): the response's `date`, on `ff965b13f`.
- **The clock:** `network/_clock.brp`'s `now` is the reading `_tls.brp`
  kept privately, moved as §7 sketches, and `_tls.brp` imports it.
  `respond` passes `Some(now())` to `write_response`, and `refuse` passes
  it to `write_rejection`. `100 Continue` stays a constant with no date,
  as RFC 9110 allows. Programs change nothing: serving already needed
  `Clock`.
- **The test:** `http_clients.c` requires every final reply of every
  check, the 413, the 400 and the closing server's answer included, to
  carry a `date` that is, byte for byte, the C library's IMF-fixdate of a
  second from 5 s before the client read it to then. Before the
  change it failed with `get: expected a date; got none`.
- **The permissions audit** lists `now` under `Clock`, so 61 public
  functions of the library need a permission.
- **Allocations per kept-alive `GET`:** 122 before and 133 after (+11,
  +9%), all released. The fixture was built with `-O2
  -DBLORP_MEMORY_DIAGNOSTICS=1` and sent 1, 101 and 201 `GET`s over one
  loopback connection by curl, by hand; the differences between runs
  give the same figure at both sizes.
- **Compiling the fixture** takes 733,108 allocations before and 735,077
  after (+0.27%), under its ceiling of 808,045.
- **Lines:** +10 production (estimate +20, ceiling +40) and +39 tests
  (estimate +40, ceiling +80).
- **Docs:** `standard_library/README.md`'s `write_response` paragraph and
  the server section's `date` line, and the warning that the server is not
  yet for untrusted clients.

**N5's results** (2026-12-11, rebuilt on N3a on 2026-12-14):
`network/http_server.brp`, all of N5 but the response's `date`.
- **`cancelled()`:** 5e2's `first:` has landed, so `respond` writes
  `closing = cancelled()` (step 4 of section 7). A server cancelled as a
  `first:` branch answers the request it has read with `connection: close`,
  then closes. The e2e server's route for `/slow` writes a line to standard
  error and sleeps; the clients read that line, cancel the serve through the
  server's standard input, and read `connection: close` on the reply. A
  cancel wakes the sleep, so the case waits on no timer.
- **The date:** `now` is `None`, so responses carry no `date`, until a wall
  clock lands.
- **Step 2's 413 needs no code here:** `read_request_head` already refuses a
  `Length` over `body_bytes` with `BodyTooLarge`, so it takes the rejection path
  before any 100.
- **Lines,** against the rebuilt N3a: production +356 (the module, with its
  docs), tests +568 (the e2e case; the `time_left` suite went with the
  review's fixes), docs +139 with the plan's records.
- **Importer cost** (2026-12-11, `BLORP_LEAK_CHECK=strict`, the test
  compiler): a hello world compiles with 55,357 to 55,358 allocations, and
  one that imports `network/http_server` and reads its settings with
  163,860 to 163,861: **+108,503**, against the 45,000 ceiling.
  - **Coordinator correction:** N5's importer ceiling is **124,779** (the
    measurement plus 15%), where it was 45,000. The old figure was set from
    `http` alone, before `time`, `ip_address` and `tcp` were counted in;
    the module pulls in all of them, as N2's did.
  - **The e2e fixture** (`fixtures/network/http_server.brp`) compiles with
    692,918 allocations, about 3.5 times the TCP server fixture's 196,363.
    After the review fixes, 693,749.
  - **`HTTP_SERVER_CEILING`** is corrected on the new base (2026-12-14,
    re-measured at the coordinator's request): the fixture, which now also
    answers `/slow` and stops through `first:` and a line of standard input,
    compiles with 714,116 allocations, so its ceiling, the measurement plus
    15%, is 821,234, where it was 796,856.
- **Does a body part copy the buffer?** Yes. `read_body` passes its `buffer`
  to `receive_until_read` and rebinds it from the result, but its loop still
  carries the old value on the paths that end it: emit dups it, `var buffer = received`
  starts at a reference count of 2, and `buffer + data` copies the whole
  buffer once per part (`blorp_list_concat_take_left` takes the left side in
  place only when unique). Within a part, each further chunk of a receive
  appends in place. A scratch program with no network (`copy-probe/` in the
  coordinator's scratchpad) reproduces the shape, 1 KiB per part, with the
  body's own `body + data`, which stays in place:

  | Parts | Allocations | Bytes allocated | Peak heap |
  | ---: | ---: | ---: | ---: |
  | 9 | 13 | 48,522 | 26,720 |
  | 99 | 103 | 5,073,402 | 333,920 |
  | 999 | 1,003 | 511,514,202 | 3,094,624 |

  Allocations grow with the parts, but the bytes allocated grow with their
  square, and the peak heap does not. So a chunked body that arrives in many
  small parts costs time quadratic in its size, bounded by `body_bytes`
  and the head's `header_section_bytes`. A `Content-Length` body is one
  part.
  - **The compiler's part of the cause is fixed** (2026-12-14). A `var` that a
    loop carries was dup'd at a call whenever a path left the loop without
    reassigning it, even when nothing read it after the loop, because the
    loop handed every carried `var` out. It now hands out only those read
    after it, and so does a match. `faithful_brk.brp`, 500 parts through a
    loop that leaves by `break`, went from 504 allocations and 128 MB to 5
    allocations, growing in place, with the same output.
  - **Where the fact lives.** Checking records it, because it is the first
    phase that resolves every read, and it meets them in order: one table per
    body holds each `var`'s last read, so there is no extra pass and no scan
    per loop. The clock is the count of carrying loops and matches that have
    ended, and it only goes up, so a read in one arm counts as after a loop in
    an arm above it: that can keep a value no run needs, never drop one. A
    loop's end counts as a read of all it carries, for its next round.
    Specialization turns the table into one flag per carried binding. Lowering
    unbinds the others, so a read the table missed would be an internal
    compiler error, not a stale value.
  - **Left in `own`:** a loop drops a `var` it never reads before reassigning
    it at the end of the round, not the start. If another `var` holds the same
    List, a call on that one copies. `for` and `while condition` loops did
    this already; a loop with a `break` now does too when nothing reads the
    `var` after it, where the dead output used to drop it early. Declaring it
    inside the loop avoids the copy.
  - **What it costs the compiler** (macOS arm64, `self-compile-cost 81b7886fd
    HEAD --stage2 --rounds 3` on this landing's commit): on the fixed input,
    18,309,123 to 18,375,554 allocations (+0.36%) and +0.13% retired
    instructions. Stage 2 makes 0.01% fewer allocations and retires 0.04%
    more instructions, so the compiler's own loops gain nothing. 2,378 random
    programs of nested loops, matches and `?=` printed the same under both
    compilers, with no leak, 646 of them under ASan and UBSan.
  - **Limits moved:** two compile ceilings, because the last-read table adds
    about 0.4% to a compile and both were within 0.5% of their limits.
    `int32`'s values program went from 75,536 allocations to 86,972, its
    measured 75,627 plus 15%; the terminal input program from 143,820 to
    144,300, its measured count rounded up to ten. Test files with `assert`,
    which landed on `main` first, make 34 of those. Production lines are +229
    net against a ceiling of +180, accepted because that figure came from no
    spike.
  - **`read_body` leaves by `break`, and drops what it has read** (HTTP client
    landing 4, 2026-12-15). Written on a flag, `while finished.is_none()`, it
    copied its buffer at every part, since the round that set the flag went back
    to the condition with the old `buffer`. It now lives with the receive loop in
    `network/_reading.brp`, which `http_server` and `http_client` share. Past
    128 KiB read, it slices the buffer and starts again at offset 0: without that
    it kept every byte it had handed on, so a chunk line of 1,000 bytes of
    extension for one content byte took the client to 3.0 GB and the server to
    2.5 GB of resident memory under a 16 MiB limit, in 8 s to 30 s; now 18 MB and
    5.8 MB. Measured on macOS arm64, C at `-O1`, no sanitizer, on a scratch
    server whose body limit was 20 MB: one 8 MiB chunk and then 1,000 one-byte
    chunks that each arrive alone cost the server 0.25 s of CPU on a flag
    (landing 3's compiler included) and 0.06 to 0.08 s with `break`, before and
    after the slice; the client's 15 MiB chunk and 2,000 lone chunks cost 0.07 s
    either way. `http_server`'s e2e suite is unchanged and passes, and its
    fixture compiles with 734,121 allocations, from 732,499.
  - **Not yet for untrusted clients.** Both known ways for one client to cost the
    server out of proportion, the copy and the kept bytes, are closed. No review
    has attacked the server as landing 4's attacked the client, and N3b's
    connection ceiling is not built: both come first.
- **Demo** (2026-12-14, `blorp run` of the coordinator's `hello_server.brp`
  on a free port): its `check.sh` passed 10 of 10, and 2,000 requests from 50
  parallel clients all got 200, in 2.73 s.
- **Bite:** with `respond` always closing, the e2e keep-alive check fails;
  with it never closing, the closing check fails.

**N4's results** (2026-12-14): `termination.brp`'s `wait_for_termination`,
on `ba910b98b`.
- **The handler** is §4's: installed at start, beside the clock's origin,
  only in a program that calls the native, and only over a default
  disposition. The first signal is recorded and writes one byte; a second,
  or any signal in a forked child before its `exec`, ends the process.
  - **The ending is chosen at emit time:** a program that selects the
    terminal's entry fragment ends through `blorp_terminal_on_end`, which
    gives a held terminal back and acts by default otherwise, and any other
    program acts by default itself (`termination_ending_runtime`). No weak
    symbol, hook or name test is involved.
  - **The byte stays in the pipe,** and the record is never cleared, so every
    later wait returns at once.
  - **A pipe that cannot be made at start** installs no handler, and every
    wait fails with its errno, as every clock reading does when the origin
    could not be read.
- **One new job kind, `CancellableWait`.** §4 calls the wait `Cancellable`,
  but a `Cancellable` job that a cancel withdraws before its helper takes it
  stops the program ("a withdrawable job ended its wait with an unexpected
  outcome"), since only console reads, which have a reply for it, were
  `Cancellable`. A server whose `serve_at` fails at once while the wait is
  handed reaches that. `CancellableWait` is a `Cancellable` body whose call
  answers a withdrawn job by succeeding, as the body does when it sees the
  cancel.
  - **Folded into `Cancellable` after N4** (2026-12-14). `Cancellable(body,
    call)` names how the call waits for its job and so what it gives when a
    cancel ends that wait before the body runs, whether by withdrawing the job
    or by ending a console user's wait for admission. Before, `system_job`,
    `console_use` and two reply types stated these apart, and a pair that
    disagreed stopped the program. `VoidWait` is the termination wait's, and
    `Launch` became two of the calls. Emitted C is identical for 486 of 488
    compared sources; the two that wait for termination on a fiber gain a pair
    of braces.
    - **Lines:** production -41 (+107, -148), tests +45.
    - **Cost** (`self-compile-cost --rounds 3 --stage2`, arm64 macOS,
      `945c7b952` against the candidate): fixed-input allocations and peak
      heap +0.0000%, retired instructions -0.0011%, the compiler's C
      identical; own source, allocations -0.0897% and instructions +0.0179%;
      stage 2, allocations +0.0000% and instructions -0.0273%.
- **§3's claims hold, with no change to `terminal.brp` or `process.brp`.**
  One parenthetical in the brief was wrong: raw mode keeps `ISIG`, so Ctrl-C
  in a scope is SIGINT, not a byte. The handler covers it as §4 says.
- **The HTTP e2e server now drains on SIGTERM:** it races
  `Ok(wait_for_termination())` against its listener, and the clients send
  SIGTERM instead of a stdin line, so the closing check reads
  `connection: close` and the server returns 0 with its strict report
  balanced. The fixture compiles with 702,647 allocations, so
  `HTTP_SERVER_CEILING`, the measurement plus 15%, is 808,045, where it was
  821,234.
- **A known limit,** recorded in the runtime's header: a second SIGINT is
  lost when `process.run`, on another thread, swaps in SIG_IGN between the
  ending's SIG_DFL and its raise. The terminal's `act_by_default` has the
  same window, and a handler cannot take the fork lock. SIGTERM is not
  affected.
- **Lines,** against `ba910b98b`: production +224, against the ceiling of
  250; tests +690, against 380 ("Ceilings"); docs +155 with this record.
  - **The tests' growth** is the e2e coverage the plan's "Testing" lists:
    `signals.c` (137 lines), a C driver that starts a program in a process
    group of its own and signals it by steps, since no harness run can
    signal a running program; the programs it drives, `wait.brp` (94),
    which never enters a terminal scope, so its second signal ends it
    through termination's own ending, as a server's does, and `no_wait.brp`
    (15); `terminal_scopes.brp` (79), whose scopes `pty_peer.c` drives on a
    terminal; the suite (239); `pty_peer.c`'s terminate modes and settings
    check (+32); the probe's withdrawn wait and forked child (+43); and the
    component tests (+86). The C side's build moved from
    `network.brp` into the harness as `build_c_side`, which `jobs.brp` uses
    too (net -23), and the HTTP case's switch to SIGTERM is -12.
- **Cost** (`self-compile-cost`, 3 rounds, `ba910b98b` against the
  candidate): fixed-input allocations +0.0000% and retired instructions
  -0.0501%, with the compiler's C identical; own source, allocations
  +0.0601% and instructions +0.0983%.
- **C:** every e2e fixture that compiled at `ba910b98b` emits identical C
  but two: `lookup_errors/append_modules`, which compiles the compiler's
  `SystemOperation`, and `network/http_server`, whose source changed. A
  hello world, `concurrently_only`, `network/server.brp` and
  `first/terminal_first` hash as before.
- **Tests:**
  - `termination`'s e2e suite: SIGTERM and SIGINT each end the wait, a
    second of either ends the process by it, one before the call is
    remembered, a SIGINT ignored at start stays ignored, Ctrl-C to the
    process group while `terminal.run` runs a child ends only the child and
    is not recorded (a later wait loses to a timeout), all in a program
    without a terminal scope; in a program with one, on a pty, a scope
    gives the terminal back as it leaves after the first SIGTERM, and a
    second gives back a held terminal, the scope entered before the first
    signal or after; and a program without the call ends at either signal;
  - the HTTP server's drain on SIGTERM, above;
  - in the system job probe, a withdrawn wait returns, and SIGTERM ends a
    child forked before its `exec` by the default action, unrecorded and
    with the pipe empty;
  - the `Requires(Process)` row, its label, the library audit, and an emit
    test that a program without the call has no start and no fragment.
- **Bites,** each reverted: without the `getpid` guard, the forked child
  case fails; installing over any disposition fails the ignored-SIGINT case;
  clearing the record as the wait returns fails the second-signal case;
  ending by default when a scope can hold the terminal fails the held-scope
  pty case on its settings; dropping the default ending's SIG_DFL step
  fails the second-SIGTERM case, since the raise enters the handler again
  until the stack overflows and the program ends by SIGSEGV; and a
  withdrawn wait answered as `Cancellable`'s fails the probe's withdrawn
  wait.
- **Live check:** the coordinator's `hello_server.brp`, raced against the
  wait under `blorp run` on a free port, answered a GET, answered a `/slow`
  request in flight at SIGTERM with `connection: close`, and returned 0;
  two Ctrl-Cs to its process group ended it by SIGINT.
- **Linux:** the drivers, the HTTP clients and the generated C of the
  termination fixtures and the HTTP server build under GCC 15 and clang 21
  at `-O0`, `-O2` and `-O3`, and every termination case, `terminal_first`'s
  pty cases and the HTTP clients pass in the arm64 CI image. The SIG_DFL
  bite ends the program by SIGSEGV there too.

**N2's results** (2026-12-10):
- **Lines:**
  - production +1,275, against a ceiling of 1,350;
  - tests +1,715, against 1,750 after two corrections ("Ceilings");
  - docs +97.
- **Cost** (`self-compile-cost`, 3 rounds, from `120e98476`): allocations
  +0.0000% and retired instructions +0.0225%, both on the fixed inputs,
  with the compiler's C identical. The importer ceiling, 36,000, holds at
  +34,602 compile allocations for a hello world that imports
  `network/tcp`. A `with_connection` program compiles with 133,855.
- **C:**
  - the 696 e2e fixtures without fiber blocks are identical;
  - the 18 fiber fixtures gain the pool's start state, 201 lines each
    (Keith's "One shared pool").
- **Gates:**
  - the format check;
  - the tcp and ip_address suites, 10 of 10 and 11 of 11;
  - platform e2e, 837 of 837;
  - the runtime's TSan suite;
  - and on mac-studio, the linux-arm64 clang and gcc lanes and TSan.
- **Bites,** each caught by a test:
  - buffered bytes dropped on a cancel;
  - `EndOfInput` given for a cancel;
  - a failed helper start that aborts;
  - a send deadline that restarts after a partial write;
  - a descriptor leaked on an `Err` body;
  - `SO_NOSIGPIPE` removed;
  - a withdrawn wait reported as `OutOfResources`;
  - settle's idle push removed;
  - retire's settled check removed;
  - a failed idle start that aborts.
- **Choices N2 made:**
  - receive reads on its fiber (`TcpReceiveOnFiber`), so helpers allocate
    nothing and the per-thread arenas' cost ("SN1 results") does not
    arise;
  - the start state (§6);
  - typed soft-failing kinds (§6);
  - addresses as text (§2).
- **Review:** soundness, on Opus:
  - first round: 0 blockers, 5 should-fixes and 6 nits, all taken. The
    should-fix that mattered: once 5f cancels natives, a withdrawn connect
    or receive would have failed with `OutOfResources` instead of
    `Cancelled`.
  - second round, on the fixes: 0 blockers, 0 should-fixes and 4 nits,
    all taken. Each job kind now has one name, and the receive wait names
    no body it does not run.
- **After landing** (`faf78a648`), the amd64 jobs, which run emulated on
  mac-studio, failed three tests. None was in the library:
  - **the error-texts case's count,** 219 where 111 was held. Its fixture
    lists `/dev/fd` three times, and 108 = 3 × 36, so we infer the
    emulator gives the process 36 descriptors of its own. Its report must
    still balance, but the count is
    no longer held: the harness gained `BalancedAtAnyCount`.
  - **the reset case.** The peer reset at once, so the reset could reach
    the client while its connect was completing, and the connect failed
    with ECONNRESET. Now the client sends a byte once connected, and the
    peer resets only after reading it.
  - **the descriptor-limit probe.** It left the limit lowered, and
    LeakSanitizer's exit check on amd64 makes a pipe. It now lowers only
    the soft limit, and restores it before it returns.
  - **Open for N3:** a server that accepts and resets at once can make a
    connect fail with `OtherOs(104)`. Whether `ConnectError` should name
    it is N3's question, since `serve`'s ceiling may close connections it
    accepts.

**Before N3** (2026-12-10). An audit of N2 and the code around it made
19 claims. Each was checked in the code, most with probes, and 12 needed
fixing. Two were gaps N2 shipped: its "no network helper allocates" did
not hold on macOS, and its soft-failing job kind held TCP's codes as file
constants. These landed together before N3:
- **Fallible kinds carry their codes.** `BlockingJob` gained
  `FallibleUnbounded(String)` and `FallibleCancellable(String,
  SoftFailureCodes)`, and `NativeJobKind` and `FallibleBlocking` are gone.
  Emitted C was byte-identical for 717 fixtures. Self-compile: fixed-input
  allocations +0.0000%, instructions +0.0631%.
- **The pool never withdraws a job that runs to its end.** A cancel
  reaches only a cancellable job or a file read. Every job's call checks
  its wait's outcome, and a console read answers 5e1's cancelled
  admission wait first. 5e1's cancel walk only signals, so only tests
  withdraw before 5f. A withdrawn cancellable job or file read stops the
  program with a named defect until 5f maps it (FIBERS_PLAN, 5f).
- **TCP's reads wait with `poll`.** That makes "no network helper
  allocates" true on macOS too. A tcp case waits at descriptors 1500 and
  1501.
- **`receive` hands its bytes over without a copy.** NothingYet,
  EndOfInput and Cancelled travel as codes 10 to 12 on the native's error
  channel, since a native returns one payload. A 64 KiB receive went
  from 14 allocations to 13, and from 131,291 to 65,830 bytes of peak
  heap.
- **`IpAddress` is `Hashable`.** An importer compiles with 498 more
  allocations, and a program that does not hash emits the same C.
- **Lines,** rebased onto 5e1: production +14 net, from +1, 0, −9 and −6
  for the four fixes plus +28 for the review's nits. Before the rebase
  the first two were −3 and −4; they now carry 5e1's console-read reply.
- **A coordinator correction:** the pool fix's test ceiling went from +80
  to +81, for the review's case of a submit behind a withdrawn queue tail.
- **Reviews:** one soundness review, on Opus, of each fix. It found 1
  should-fix, the outcome codes' implicit C values, and 7 nits, all taken.
- **Not fixed here, with their owners:**
  - before 5e2: a monotonic deadline for fibers' timed waits, EINVAL as a
    broken invariant, a clamped thread stack size, and permission
    checking that states each scheduler call's closures (FIBERS_PLAN,
    "Before 5e2");
  - in N3: a test that a cancelled task's connect and receive end
    `Cancelled` through the cancel their submit carries. A probe showed it
    3 of 3, and each half has its own test, but none covers both;
  - before N5: `MediaType.with_parameter`, a native `copy_range` for
    `take` and `slice` (done 2026-12-18: `list.slice`), and one IP and ASCII
    helper set for `url`, `media_type` and `http`;
  - any time: `RuntimeEffect` from one source.
- **Refuted or not worth changing:**
  - the send deadline;
  - two of the permission claims;
  - merging the nine `SystemOperation` tables, eight of which are
    exhaustive;
  - the leap-second difference between `time` and `toml`;
  - `join.brp`'s wake-up and signal mask;
  - hand-written `CallShape`s.

**N3, early** (2026-12-11, rebuilt 2026-12-14). A Blorp HTTP server was
wanted soon, so `serve` and `serve_at` came ahead of the rest of N3. Rebuilt
once 5g landed, `tcp.accept_each` takes 5g's callback path: specialize's
`MapCallback`, own's and verify's rows, a declared permission flow
(`BUILTIN_ACCEPT_EACH`), and a third kind of job in emit's `fiber_jobs`
inventory, `AcceptEachJob`, whose pieces call the callback through the same
`piece_call` as a fiber each's. Its C is a fragment of its own,
`TCP_ACCEPT_RUNTIME`, emitted only by a program that calls `serve`.
- **What differs from §3:**
  - **The handler takes the descriptor.** A native's callable crosses as
    C values, and `Socket` is a record of the library's. `lend`, on the
    connection's fiber, reads the peer once with `tcp.peer_address` and
    `tcp.peer_port` (`getpeername`, siblings of `tcp.local_port`), records it
    in the `Socket` and builds the `Connection`. A peer that reset between
    the accept and `lend` leaves nothing to read, so its connection is closed
    unserved, as one that fails setup is. `accepted_peer` faults if
    `to_ip_address` ever refuses `inet_ntop`'s text.
  - **Stored closures are accepted.** `serve` hands the native a lambda over
    its handler, so the native's callback is always that lambda, with an
    environment that holds the handler, whether the handler is named or a
    closure held in a variable. The e2e server's handler is a closure that
    captures a counted value, which every connection's fiber borrows.
  - **Accept runs on the acceptor's fiber.** The listener is nonblocking,
    so only an empty listener waits, through a cancellable job that polls
    for `POLLIN`, as receive's wait does. No helper accepts or allocates.
  - **Admission is `limit` only.** The acceptor parks only while `limit`
    handlers are live, so a handler is always pending work when it parks
    (rule 2). The ceiling, `connection_ceiling` and the FIFO across serves
    wait for §6.
  - **A connection that cannot be set up** (`O_NONBLOCK`, `TCP_NODELAY`,
    `SO_NOSIGPIPE`, or a peer not IPv4 or IPv6) is closed, and the
    acceptor tries again at once.
- **macOS and a reset before accept** (rule 4's open question). A probe
  connected and reset (`SO_LINGER` 0) before the accept. On macOS 26 and
  in Linux's Docker image, `accept` succeeds. On macOS, `TCP_NODELAY` then
  fails with EINVAL, so the connection is closed and the next is accepted.
  On Linux, the first receive gives ECONNRESET. The direct-C suite and the
  e2e case each cover it.
- **Cancellation** (rule 5) is 5e1's cancel walk, which reaches the
  acceptor and, through its scope, every handler. It ends the listener's
  wait and a backoff's sleep, and the acceptor checks whether it is
  cancelled before each accept, so nothing is accepted after a cancel. It
  leaves the wait for admission, as it leaves a join, since a handler's end
  wakes that wait and the cancel hastens it. Direct-C tests cancel the
  acceptor while it waits for its listener and while it waits for
  admission. A `first:` branch can call `serve_at`, or `serve` on a listener
  it opens itself, as the e2e server does; `serve` on a lent listener waits
  for 5k's designation (§4). The e2e server's other branch reads a line of
  standard input, so the clients cancel its serve once they are done, and
  its strict binary returns and reports its allocations balanced.
- **Ownership:** every fiber borrows the callback's environment. emit's
  accept job holds it in the run function's frame and passes the job by
  address, or passes NULL when the callback borrows nothing, since C11 has
  no empty struct. The caller owns the environment until `tcp.accept_each`
  returns, after the last handler has ended.
- **The early release** of finished handlers' records,
  `blorp_scope_release_finished`, takes each finished start out of the
  acceptor's scope in one pass. It is `SCHEDULER_RELEASE_RUNTIME`, beside the
  scheduler as `SCHEDULER_POOL_RUNTIME` is, and only a program that calls
  `serve` emits it, so every other program emits the C it emitted before.
- **Still owed by N3 (N3b):**
  - the process-wide ceiling and `connection_ceiling` (§6);
  - the fallible fiber create and scope start: a handler fiber that
    cannot be made aborts today;
  - the capture diagnostic (§3, "Its diagnostic must change");
  - the free-port tests that race `serve` on a lent listener in `first:`,
    with `serve`'s designation and a pure `http_handler` (§4's addendum);
  - a test that a cancelled task's connect and receive end `Cancelled`
    through their submit's cancel ("Before N3").

  N3b brought all of it ("N3b's results").
- **Lines,** against `76464a6e0`: production +587 (the compiler +188, the
  runtime's C +310, the library +89), tests +1,156, and the READMEs +43.
  The first build's own path is gone: `accepted_handler`, the three-value
  handler's runtime type, `AcceptHandlerCall`, the `accept_jobs` inventory and
  `InvalidAcceptHandler`. Verify's signature is now a few lines over
  `fiber_each_signature`. The runtime's part grew by the two peer natives and
  by the early release, a scheduler fragment of its own.
- **Cost** (`self-compile-cost`, 3 rounds, from `76464a6e0`): on the fixed
  input, allocations +0.0000% and retired instructions +0.1278%, within
  +0.05% and +0.3%, with the compiler's C identical. On its own source,
  which grew, allocations +0.2402% and instructions +0.6247%. The host was
  loaded (load average about 6), and its instruction counts moved between
  runs: base's own-source median moved by 0.35% from one run to the next, and
  the build before the review's fixes, which the fixed input does not reach,
  measured +0.0452% and +0.2683%.
- **`SERVER_CEILING`** is corrected on the new base (2026-12-14, re-measured
  at the coordinator's request). The e2e server fixture, which now also
  answers `peer` and stops through `first:` and a line of standard input,
  compiles with 220,692 allocations, so its ceiling, the measurement plus
  15%, is 253,796, where it was 226,057.
- **C:** hello world, the four `concurrent_list` fixtures and the two
  parallel filter fixtures emit C byte-identical to `76464a6e0`'s, so
  `piece_call`'s change leaves every list job's text as it was.
- **Bite:** with the limit ignored, the direct-C admission case fails (more
  than 2 handlers live at once), the cancel-during-admission case hangs to
  its alarm, and the e2e admission check fails.

**N1's results** (2026-12-10):
- **Lines:** `network/ip_address.brp` 389, against a ceiling of 400;
  `test_ip_address.brp` 244, against 550; the two READMEs +45.
- **Gates:** the format check; the `ip_address` suite, 11 of 11; the
  `http` suite, 76 of 76; and the whole-library suite.
- **Cost:** hello world (`effects/hello.brp`, each side's test compiler,
  `BLORP_LEAK_CHECK=strict`) compiles with 55,385 to 55,386 allocations
  with and without N1, to byte-identical C. A hello world that also reads
  and writes an address compiles with 131,381, against 55,383: the
  `String`, `List` and `split` code it pulls in. No ceiling applies.
- **Choices the plan left open:**
  - text containing `:` is read as IPv6;
  - `::` stands for at least one group, so `1:2:3:4:5:6:7:8::` is
    refused;
  - only IPv4-mapped addresses are written with an IPv4 tail, so
    `::13.1.68.3` is written `::d01:4403` (RFC 5952, section 5).
- **Review:** 0 blockers, 1 should-fix (`.not()` for `== False`) and 3
  nits (a written prefix derived from its constant, no sentinel defaults,
  no flag parameter), all taken. 29 more inputs, including the sign bit
  and ties, came out right.

## Testing

Tests use loopback only, and ports the system chooses. Each landing runs
`make -C blorp test` and the Linux lanes through `scripts/ci`. N2 to N4
also run TSan.

- **N1:**
  - RFC 4291's and RFC 5952's examples, and the round trip of each;
  - every refused form: a leading zero, five parts, 256, `:::`, two `::`,
    a zone, and an IPv4 tail in the wrong place.
- **N2 in direct C,** as 4c's suites link the blocking runtime, since
  nothing cancels a native before 5f and nothing accepts before N3:
  - the receive body: data sent before a cancel is delivered, then
    `Cancelled`; `NothingYet` at a short deadline; `EndOfInput` on a FIN;
  - the connect body: `Cancelled`, and its deadline;
  - the send body: its deadline against a peer that never reads;
  - each failure to start a helper gives `OutOfResources` with no abort,
    both injected (`calloc`, `pipe`, `pthread_create`) and under a lowered
    thread or descriptor limit;
  - a cancel racing a failed start leaves no helper without a thread,
    shown by a later job that runs.
- **N2 in Blorp,** as a client against C fixture servers:
  - echo;
  - `Refused` on a closed port, and `Reset` on a reset (`SO_LINGER` 0);
  - no SIGPIPE on a send after the peer is gone;
  - `AddressInUse` and `InvalidPort`;
  - `IPV6_V6ONLY` on an `ANY_IPV6` listener;
  - every descriptor closed after each scope, by counting open
    descriptors;
  - the C of programs without networking unchanged.
- **N3:**
  - an echo server raced against its client in `first:`;
  - the server's side of the receive cases N2 tested in C;
  - admission: with a limit of 2, a third client waits until one closes,
    shown by the fixture's timestamps;
  - two serves sharing a small ceiling, under a ceiling the suite defines,
    as suites define `BLORP_HELPER_IDLE_MILLISECONDS`;
  - a drain: a handler mid-send finishes, and an idle one ends;
  - a `serve` in a task already cancelled accepts nothing;
  - each accept errno, injected, retried or faulting as §3 says,
    including an unlisted one (EPERM);
  - a client that resets before its accept is retried, never a fault, on
    macOS and on Linux;
  - a cancel during a backoff sleep returns at once;
  - with a ceiling of 1, a client in the same process that holds a
    connection to its own server does not stop the program;
  - a handler fiber that cannot be made, by `mmap` and by the guard's
    `mprotect`, closes its connection while `serve` goes on;
  - no descriptor leaks after `serve` returns;
  - the capture diagnostic's exact message, help and span;
  - `serve`'s designation, as §4's addendum lists (revision 6);
  - the reserve with and without each capped helper's fragment.
- **N4:**
  - SIGTERM and SIGINT each end the wait;
  - a second signal ends the process, so its status is a signal;
  - a signal before the call is remembered;
  - with no call, both signals act as before;
  - a signal to a forked child before its `exec` does not wake the parent;
  - an inherited ignore stays;
  - Ctrl-C during `process.run` reaches the child;
  - inside a terminal scope, on a pty, the terminal comes back when the
    scope leaves;
  - on a pty, a second signal while the terminal is held gives it back
    before the process ends, with the scope entered before the first
    signal and after it.
- **N5,** with a raw-HTTP C client fixture:
  - `GET` and `HEAD`;
  - two requests on one connection, and two pipelined in one packet;
  - one byte per packet through both steps, with its allocations;
  - `Expect: 100-continue`, and 413 before 100 for a body that is too
    large;
  - every rejection, each answered, reported to `on_rejection` and closed;
  - a head that never ends, closed after `request_timeout`, and an idle
    connection, closed after `idle_timeout`;
  - a head and a body that each arrive within `request_timeout`, but
    together pass it, closed when it passes;
  - a kept connection that the client closes between requests, and a head
    cut off by the client's FIN: each closed with nothing sent, and
    neither reported to `on_rejection`;
  - a reader of one byte every few seconds, cut off at `send_timeout`;
  - a drain on SIGTERM that answers a request in flight with
    `connection: close`, and lingers with unread input;
  - `peer` in `Request`.
- **Bites,** as in earlier plans: each landing names the mutations that
  its tests must catch. Examples:
  - a receive that drops buffered bytes when cancelled;
  - `EndOfInput` given for a cancel;
  - a request deadline that starts again between the head and the body;
  - a 400 sent when the client closes between requests;
  - a `serve` that admits past `limit` or the ceiling;
  - a retried errno that faults instead;
  - a handler's connection left open;
  - a default action not restored after the first signal.

## Decisions for Keith

- **NW1. How accepted connections fan out.**
  - **(a)** A scheduler native behind `serve(listener, limit, handler)`:
    one accept in flight, a fiber per connection under the bound and the
    ceiling, and a drain on cancel (§3). `serve_at` wraps it for the
    common case.
  - **(b)** `limit` worker fibers that each accept. This needs decision 6
    relaxed for the listener, and holds `limit` helpers while idle.
  - **(c)** Wait for channels: an acceptor and workers, with descriptors
    passed over a channel. A descriptor in a channel is a resource outside
    any scope, and leaks if the channel is dropped.
  - **Recommended:** (a).
- **NW2. How a server stops.**
  - **(a)** An explicit `wait_for_termination()` in `termination.brp`, for
    SIGTERM and SIGINT, raced in `first:` (§4). Programs that never call
    it keep both defaults.
  - **(b)** In every program with fibers, SIGTERM cancels `main`'s
    outermost scope, as the domains plan proposed. This changes SIGTERM
    for programs that never asked, and a program not written for
    cancellation dies slowly.
  - **(c)** `serve` returns on SIGTERM by itself, which hides a
    process-wide signal inside a library call.
  - **Recommended:** (a), under `Process`.
- **NW3. Bounds on a connection's waits.**
  - **(a)** `receive`, `send`, `discard_input` and `with_connection` each
    take a `timeout: Duration`, as `read_input` does. A send's timeout
    bounds the whole send. A send cannot be a `first:` branch, so only an
    argument bounds it (§8 explains this beside decision 13).
  - **(b)** Bounds only through `first:`, decision 13's rule for
    `Command`. That leaves sends unbounded, and costs a fiber and a timer
    for every receive.
  - **Recommended:** (a).
- **NW4. A `first:` branch that serves a lent listener.**
  - **(a)** 5k's addendum admits `serve`, designated by its exact path, on
    §4's bar: the backlog is untouched, and each accepted connection was
    served or closed. This is needed only for free-port tests and for
    programs that want the listener first.
  - **(b)** No. Programs use only `serve_at`, and a test that needs a
    free port waits for channels, to pass the port to its client.
  - **Recommended:** (a).
- **NW5. Ports.**
  - **(a)** An `Int`, which the operation that already returns a `Result`
    refuses with `InvalidPort`. A free port has its own scope.
  - **(b)** The legacy's `Port` type, through `to_port`, which makes every
    literal an `Option`: the friction `to_field` has.
  - **Recommended:** (a).
- **NW6. Module names.**
  - **Proposed:** `ip_address`, `tcp`, `termination` and `http_server`.
    Later, `dns`, `udp` and `http_client`.
  - **The alternative:** one `net` module, as Go has.
  - **Recommended:** the small modules, named for what they hold, as
    the library is laid out today.
  - **Keith, 2026-12-10:** they go under `standard_library/network/`, to
    keep network code from sprawling across the library's top level.
- **NW7. When landing 8 comes.**
  - **(a)** Before N5, if SN1 shows that the helper model holds fewer
    than 4,000 idle connections, or costs more than 128 KiB resident per
    idle connection, on either platform at default limits.
  - **(b)** Before N5, whatever SN1 shows.
  - **(c)** Only for a user's named workload, the concurrency plan's rule.
  - **Recommended:** (a). The numbers are a starting point, which SN1's
    results may revise.
- **NW8. Two serves on one listener in one `first:`** (revision 6). 5k's
  notes asked N3 for "mutual-exclusion enforcement for `Listener`, since
  `serve` is not serialized by console admission" (`FIBERS_PLAN.md`, 5k
  addendum, 1).
  - **(a)** Admit it, on §4's proof: a listener has no state in user
    space, each serve's state is its own, and the kernel hands each
    connection to one acceptor.
  - **(b)** Refuse a second branch that calls `serve` in one `first:`,
    whatever it serves. Two lent listeners could then not be served at
    once; two `serve_at` calls still could.
  - A rule by name would not be sound: a function given one listener as
    two parameters would serve it twice under two names.
  - **Recommended:** (a).
  - **Keith, 2026-12-17:** "Allow it (a)".

## Risks and unknowns

- **Exhaustion beyond `serve`.** §6 guarantees no abort through `serve`'s
  own work. Fibers or blocking jobs that a handler starts itself can still
  reach today's aborts. The ceiling's reserve and the README are the
  mitigation, and landing 8 shrinks the problem.
- **One carrier.** A CPU-heavy `answer` stalls every connection (§7).
  Landing 7 removed this on 2026-12-21 (`29206aa56`).
- **macOS `select`** costs grow with the largest descriptor: 3.6 to
  7.5 µs a wait at the helper model's limit ("SN1 results"). Landing 8
  removed it on 2026-12-21 (`29206aa56`).
- **One signal handler for two owners.** The terminal's restore and N4's
  record must compose (§4). Both run in signal context, so N4 gets its own
  soundness review.
- **macOS's accept errors** for a connection reset before its accept are
  not documented. N3's test confirms them before EINVAL stays a fault.
- **The submit's undo** (§6) changes a path that every fiber program's
  blocking jobs take, though only `tcp` jobs use the undo. N2 gets TSan
  and the race test for it.
- **N3b's addendum** (§4) extends 5k's proof to `serve`. It changes what
  check admits, so it gets its own soundness review.
- **Linux mappings.** About 32,700 live fibers (4b) can be reached before
  the thread limit, so the ceiling counts mappings.
- **No TLS for servers.** The client speaks TLS 1.3 (`TLS_PLAN.md`); a
  server runs behind a proxy that ends TLS.

## Not in this plan

Each comes later, on a named need:
- **DNS and connecting by name:** done by `HTTP_CLIENT_PLAN.md`'s
  `network/dns`, a lookup on a thread its waiter can leave (HC2).
- **UDP,** for games.
- **The HTTP client:** done, `HTTP_CLIENT_PLAN.md`, with HTTPS by
  `TLS_PLAN.md` and `CERTIFICATES_PLAN.md`.
- **Streaming and chunked bodies,** as lent resources.
- **WebSockets.** `sha1` and `base64` already cover the handshake.
- **A public receive helper:** a fold over received bytes, or a driver for
  a parser that reads a value a part at a time. It waits for a second
  protocol reader, such as the HTTP client's response reader. That reader
  came, and the loop both share is the private `network/_reading.brp`; a
  public helper still waits for a named need. Its step
  would follow `fold_lines`, `scoped (t, Bytes) -> Result[t, e]`, so that
  it can capture the connection and send. Its endings would keep
  `Received`'s names (revision 5, "Reviews").
- HTTP/2, TLS for servers, `SO_REUSEPORT`, Unix domain sockets, and
  several carriers (landing 7).

## Acceptance criteria

- [x] A second soundness round checked the three blocker fixes, and its
      findings are taken (revision 3).
- [x] Keith's answers to NW1 to NW7 are recorded under "Decisions", and
      NW8's (2026-12-17).
- [x] SN1's results are recorded, with the ceiling's formula and NW7's
      outcome under each reading of its memory threshold.
- [x] Keith says which reading NW7's memory threshold meant: a cost per
      connection (2026-12-10).
- [x] `NEXT.md` has an entry that points here.
- [ ] The goal program, two listeners with a drain on SIGTERM and SIGINT,
      runs as an e2e test on macOS and Linux against a C client.
- [ ] Each landing meets its line and cost ceilings, or the coordinator
      corrects them, with the record.

## Reviews

**Revision 1, soundness** (3 blockers, 12 should-fix, 4 nits). The
blockers, all taken:
- **B1. A client could abort the server through `accept`.** Revision 1
  faulted on any errno outside a short list. But EAGAIN after a client's
  abort, and Linux's pending network errors, come from the peer. Fixed in
  §3, step 4, with injected tests.
- **B2. `wait_for_termination` in `process.brp` needed a seed rotation,**
  since `src/run/run_command.brp` imports `process`. It moved to
  `termination.brp` (§4).
- **B3. "A client must never abort the server" was false.** A count of
  connections cannot bound what handlers start, and the formula missed
  cgroup limits. The claim is narrowed to `serve`'s own work, backed by
  network jobs and handler fibers that fail softly (§6).

The should-fixes, all taken:
- **The writability wait** is a fragment of its own (§2).
- **The receive body tries `recv` before waiting** (§2).
- **`Cancelled` is not `EndOfInput`** (§2).
- **NW4's bar:**
  - restated, consistent with the close after a cancel;
  - `serve` is designated by path, not by a free-form mark;
  - `http_handler` returns the handler (§4, §7).
- **N4's guards:** `getpid`, an inherited ignore, and the pipe's flags
  (§4).
- **No 408:** a timeout closes without an answer, so `http` is unchanged
  (§7).
- **Lingering** goes through `discard_input`, which is not cancelled (§7).
- **A send's timeout** bounds the whole send, and the request clock's
  start is stated (§2, §7).
- **Memory:** the worst case is stated, and the append's allocations are
  measured (§7).
- **N2's tests** move to direct C where nothing can reach them yet
  ("Testing").
- **`serve`** is specified in a cancelled task; the admission park is a
  FIFO; the ceiling is at least 1 (§3).
- **The cost claims** are restated for the embedded library, and N3 is
  re-estimated from 5g ("Landings").
- **`accept_each`** uses the `scheduler` authority (§3).

The nits, all taken:
- EINTR is retried at once;
- 413 comes before 100;
- accept is not a table row;
- no servers run under `simulate`.

**Revision 2, soundness, a second round on the blockers.** The verdicts:
- **B1** fixed, except that errnos outside the lists were undefined. Now
  any other errno is retried after the sleep (§3, step 4).
- **B2** fixed. The seed parses only `src`'s import closure, the embedding
  generator's (`files`, `path` and `bool`) and test fixtures, so the
  embedded library's labels never reach it.
- **B3** partly fixed: the backstops did not match the runtime.

The should-fixes, all taken in revision 3:
- **S1. The soft failure missed a window and several aborts.** The helper
  starts outside the pool's lock after the job is handed over, so a cancel
  could leave a helper without a thread on the idle list. §6 now lists
  every abort on the path and specifies the undo under the lock.
- **S2. The fiber fallback had no landing.** `blorp_fiber_create` never
  fails today, and `mprotect` fails before `mmap` on Linux. N3 now owns a
  fallible create and scope start (§6, "Landings").
- **S3. The terminal composition could not work.** The handler restored
  the default action, so nothing ran on the second signal. It now stays
  installed and takes the terminal's ending path (§4).
- **S4. A client's connection could fill the ceiling** and park `serve`
  with nothing pending. Only admitted connections are counted (§3,
  step 2).
- **S5. The backoff sleep** is now a cancellable timer wait (§3).

**Revision 1, ergonomics** (0 blockers, 8 should-fix, 7 nits).

The should-fixes taken:
- **F1. The goal program** is 13 lines, through `serve_at` and
  `http_handler`, and needs no 5k.
- **F3. The `first:` typing** is stated and probed.
- **F4. The ceiling** is visible through `connection_ceiling()`, and
  documented beside `limit`.
- **F5. Ctrl-C** drains too.
- **F6. `Request`** carries `peer`.
- **F7. `answer`'s permissions** are stated (§7).
- **F8. Refused requests** reach `on_rejection`.

The nits taken:
- `timeout` everywhere, as `read_input` names it;
- `Chunk` and `EndOfInput`;
- the variant names shared across unions, probed;
- teaching `Stringable` texts;
- `Clock` documented;
- the outcome matched in the goal program;
- an "Errors" note and a "What the README must teach" section.

**Changed beside the reviews:** listen and close run in place (§2),
since neither waits on a socket. That takes two kinds of helper out of
§6's count.

**Declined:**
- **F2. A body without `on_error` for `with_listener`.** It would differ
  from `with_reader`, `with_atomic_writer` and the terminal scopes, which
  all take a converter. `serve_at` removes the identity converter from
  the goal program. The scopes remain for tests, which can share one
  converter. If the identity converter proves common across the library,
  the change belongs to every scope at once.
- **Nit: `with_free_port_listener`.** "Any port" is the usual term, as
  binding to port 0 is described, and the name keeps `with_listener`
  first, where completion finds it.

**Revision 5, receive helpers** (a proposal Keith brought, 2026-12-10).

**The proposal.** It would add to N2, in `network/tcp`, a fold over
received bytes: `fold_received`, with a pure step that returns
`Step[state]` (`Continue` or `Stop`), and a `FoldEnd` union. It would add
to N5, or to N2 if generic, `receive_parsed`: a driver that receives until
a `parse: pure (Bytes) -> ReadOutcome[value, rejection]` completes, with
one deadline. Its case was that every handler writes its own receive loop,
and hand-written loops get the subtle cases wrong: `NothingYet` taken for
the end, `Cancelled` for `EndOfInput`, a pipelined request's bytes dropped,
and a deadline lost across receives.

**Taken:**
- **The goal,** as one private helper in N5 (§7): every subtle case is
  handled once, for the one reader this plan has.
- **The whole-request deadline,** with N5's new test and bite.
- **A shorter loop.** §2's receive loop is one function with `break`
  (probed).

**Declined:**
- **`fold_received`, `Step` and `FoldEnd` in N2.**
  - The echo, the proposal's example, is one short function with `break`.
  - A public fold waits for a second consumer, as the library's other
    general APIs have ("Not in this plan").
  - `FoldEnd` restates `Received` under new names. `PeerFinished` is
    `EndOfInput`, and `TimedOut` is `NothingYet`. And `TimedOut` would
    mean something other than `ConnectionError`'s, a send that did not
    finish.
- **The generic `receive_parsed`.**
  - `read_request_head` takes `start` and the `previously_received`
    hint. A `parse` given only the bytes would rescan the head at every
    call. That cost grows with the square of the head's length, which is
    the one-byte-per-packet case N5 tests.
  - `ReadOutcome[t]`'s rejection is `http`'s own.
  - The body is many steps, not one: `read_body_part` gives one part per
    call until `End`.
  - A deadline per call would start again at each call. The helper
    takes one `elapsed()` reading instead.

**The proposal's questions:**
1. **Impure steps.** One form would do. A `scoped` step may be impure and
   may capture the connection, as `fold_lines`'s step can capture a
   `Writer` (`README.md`, "Lent resources"). The pure step the proposal
   gave cannot send, which is why it needed a second form.
2. **Placement.** N5, private to `http_server`. The step's arguments,
   `start` and the hint, and its rejection are HTTP's own.
3. **`Step`'s home.** No new type. `fold_lines`, today the library's one
   fold that can stop early, stops by returning `Err`.
4. **A generic `ReadOutcome`.** No. The private helper names `http`'s
   `ReadOutcome[t]` as it is.

**Review of revision 5** (0 blockers, 3 should-fixes, 4 nits, all taken):
- **The idle wait** had no place in the helper's one deadline. Step 1 now
  makes it a receive of its own, before the helper, which steps first.
- **`EndOfInput` meant two things:** a client's clean close between
  requests, and a cut-off request. The idle wait now sees the first, so
  the helper's ending is `CutOff`.
- **N5's tests** gain both closes, and a bite for a 400 sent on a clean
  close.
- **Nits:** `fold_lines` is named as the one fold that stops early; the
  body's `content_read` is bound per part; N5's estimate is stated as
  kept, not shown unchanged; `CutOff` replaces a name shared with
  `Received`; one status bullet was rewrapped.

**Review of revision 6** (2026-12-17, Opus, soundness; 0 blockers, 6
should-fixes, 5 nits, all taken). It confirmed against the code that a
program's own `./network/tcp.brp` cannot be designated, that every way for
a listener to reach a branch other than a direct call is refused, that a
pure `http_handler` compiles and an impure one is refused by condition 5,
that the by-name exclusion would not be sound, and that two acceptors on
one listener are safe in the runtime. It also checked §6's arithmetic and
N5b's signatures.
- **The proof cited an accept after the cancel** that the runtime cannot
  make: it asks whether it is cancelled before each accept. §3's steps 3
  and 5 still described N3a's discarded accept job. Both now state what
  `TCP_ACCEPT_RUNTIME` does.
- **NW8 (b)** lacked its message, cost and effect on the tests; (a) lacked
  an e2e case. Both added.
- **Docs that change with the code** were not named. Each landing now
  names them.
- **The ceilings** misread 5k's growth (+55% production, +81% tests).
  They are now +700 and +1,700, and the checker estimate is +350.
- **NW8 is a precondition of N3b,** and the server's warning, which
  neither README carried, lands with N5b.
- **Nits:** the help gives a reason that fits `serve`, and the change to
  5k's asserted text is named; §6's wording (each serve, any program that
  fetches, the formula above, why the caps are subtracted); `_clock.brp`'s
  imports; the Problem table's `Date` row; the `NEXT.md` client note.
- **Kept:** the help still lists every designated call whatever the
  resource, as 5k's does, so a misused `Connection` is also pointed at
  `tcp.serve`. A help per resource type would be new machinery for one
  line.

## Decisions

**Keith, 2026-12-09:** "Approve as recommended": NW1 to NW7, each as
"Decisions for Keith" recommends.
- **NW1 (a):** a scheduler native behind `serve(listener, limit,
  handler)`, with `serve_at` for the common case.
- **NW2 (a):** an explicit `wait_for_termination()` in `termination.brp`,
  for SIGTERM and SIGINT, under `Process`.
- **NW3 (a):** each connection wait takes a `timeout: Duration`.
- **NW4 (a):** 5k's addendum admits `serve` by its exact path, on §4's bar.
  The addendum is written before N3.
- **NW5 (a):** ports are `Int`s, refused with `InvalidPort`.
- **NW6:** the modules `ip_address`, `tcp`, `termination` and
  `http_server`.
  - **Keith, 2026-12-10:** "Let's put network code under /network in the
    standard library", and "Move http too".
  - **Reading:** the modules are `network/ip_address`, `network/tcp` and
    `network/http_server`, and later `network/dns`, `network/udp` and
    `network/http_client`. `http` moved to `network/http` the same day.
    `termination` stays at the top level, since any long-running program
    waits for SIGTERM and SIGINT. `url` and `media_type` stay too: they are
    text formats, and `media_type` also names a file's type by its
    extension.
- **NW7 (a):** landing 8 comes before N5 if SN1 shows fewer than 4,000
  idle connections, or more than 128 KiB resident per idle connection, on
  either platform at default limits.
  - **SN1, 2026-12-10** ("SN1 results"): the helper model holds 8,191
    idle connections on macOS and 79,526 on Linux. Read as a cost per
    connection, its memory is under 128 KiB: up to 35 KiB on macOS, and 78
    to 111 KiB on Linux from 1,000 connections up. Read as the idle total
    over N, Linux's 100-connection run averages 979 KiB, because of a
    fixed 94 MiB of malloc arenas. Landing 8 comes before N5 on the second
    reading only.
  - **Keith, 2026-12-10:** "Per connection". The threshold is a cost per
    connection, so NW7 (a) does not trigger and landing 8 does not come
    before N5. The throughput finding ("SN1 results") stays on record as
    the case for revisiting NW7 if busy servers with thousands of
    connections matter sooner.

**Keith, 2026-12-17:** "Allow it (a)": NW8 (a). Two branches of one
`first:` may serve the same lent listener, with no exclusion, on §4's
proof. N3b's tests are the (a) cases, and it has no (b) message.
