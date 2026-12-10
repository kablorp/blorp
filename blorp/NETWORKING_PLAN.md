# Networking: sockets, `serve` and an HTTP server

Status: approved by Keith on 2026-12-09 ("Approve as recommended"), NW1 to
NW7 as recommended ("Decisions"). Revision 3, written against main
`c7067c774`. Next: spike SN1, and N1.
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

This plan owns the networking domain of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md) (step 5, "Networking").
It works within that plan's decisions:
- **LD2:** sockets are runtime natives in `system_job`, and every wait
  stays under the scheduler;
- **LD3:** no TLS;
- **LD4 (a):** a `first:` branch may be one call on a lent resource, and
  accepted connections fan out through a library function;
- **LD7:** the legacy's algorithms are ported, and its OS boundary is
  redesigned;
- **Keith, 2026-12-08:** HTTP uses resources only for streaming bodies and
  held connections.

## Problem

No Blorp program can open a socket. The HTTP message layer is done: `http`
reads requests and writes responses over `Bytes`, with `url` and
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
| write `Date` | There is no wall clock yet (domains plan, step 3), so the writer gets `None`. |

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
  - `Cancellable(body)`: a C body that waits beside its helper's cancel
    pipe. It uses `READINESS_RUNTIME`'s `blorp_wait_readable`, which is
    `select` on macOS and `poll` on Linux, with an optional deadline. That
    wait watches only for reads (`POLLIN`), and a cancel wins over input
    that arrives with it;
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
    http_server: DEFAULT_SERVER_SETTINGS, http_handler
    ip_address: ANY_IPV4, LOOPBACK_IPV4
    tcp: ListenError, serve_at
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

### 1. Addresses are values (`ip_address.brp`, N1)

`ip_address.brp` is pure Blorp, porting the legacy's C builtins:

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

### 2. TCP (`tcp.brp`, N2 and N3)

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
    var open = True
    while open:
        open = echo_once(connection)
    void


-- Echoes one chunk; False once the connection is done.
func echo_once(connection: Connection) -> Bool:
    match connection.receive(seconds(30)):
        Ok(Chunk(data)): connection.send(data, seconds(30)).is_ok()
        _: False
```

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
- `send` and `discard_input` are not cancelled, and their timeouts bound
  them. This is so a drain finishes the responses it owes (§5).

**Ports are `Int`s** (NW5). The operation that already returns a `Result`
refuses one outside 1 to 65535 with `InvalidPort`. "Any port" is its own
scope, never a magic 0.

**Job kinds,** one table row per operation in `system_job`:

| Operation | Kind | How it waits |
| --- | --- | --- |
| listen (`socket`, `bind`, `listen`), close | `InPlace` | None of them waits: with no `SO_LINGER`, a socket's close returns at once. So neither needs a helper (§6). |
| connect | `Cancellable("blorp_tcp_connect_body")` | For writability, with the timeout as the deadline. |
| receive | `Cancellable("blorp_tcp_receive_body")` | It tries a nonblocking `recv` first, and waits for readability only if nothing is buffered. So a cancel can never drop bytes the kernel holds, though "cancel wins" in the shared wait. |
| send | `Unbounded` | For writability, with the timeout as the deadline for the whole send. |
| `discard_input` | `Unbounded` | For readability, with the timeout as the deadline. |
| `finish_sending`, `local_port`, `peer_address`, `peer_port` | `InPlace` | `shutdown` and `getsockname` never wait, and the peer is in the record. |

**Two parts are not table rows.**
- **Accept** is not a system operation. Its body belongs to `serve`'s
  scheduler native (§3), which submits it as a `Cancellable` job.
- **The writability wait** (`blorp_wait_writable`) is a new fragment of
  its own, beside `READINESS_RUNTIME`. So programs without networking keep
  identical C.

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
3. **Accept.** It submits one accept job. On a descriptor, it starts a
   fiber that runs `each(socket)` as a child of `serve`'s scope, and
   counts it live. If that fiber cannot be made (§6), it closes the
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
5. **Cancellation.** The accept job is withdrawn or cancelled, and a
   backoff sleep in progress ends. A descriptor the accept returned anyway
   is closed, with no handler. Every live handler is a
   child of `serve`'s scope, so each continues cancelled. `serve` returns
   when the last one ends.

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

> `this handler captures upstream, a resource, but serve keeps the
> handler past this call` / `open what the handler needs inside it, or
> pass it plain values`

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

**Why this needs 5k.** `listener.serve(...)` is a call on a lent resource
inside a `first:` branch, so it needs LD4 (a)'s rule, which 5k brings.
5k's rule is that a losing call consumes nothing from its resource. Under
NW4 (a), 5k's addendum admits `serve` on a stated bar:
- connections still in the kernel's backlog are untouched;
- each connection `serve` accepted was either served by a handler that
  ended before the branch did, or closed unserved.

`serve` is designated by its exact path, as `First`'s home is (FIBERS
decision 11). No mark that a library author could put on any function is
involved, and check infers nothing from a body. HTTP tests pass
`http_handler(...)` to `serve`, so `serve` is the only designated
function. The goal program uses `serve_at`, an ordinary call, and needs
none of this.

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
- **The wait** is a `Cancellable` job on the pipe. It returns at once if a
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

**What each open connection holds:**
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
    `blorp_idle_init` and `pthread_create`. The submit then returns a
    status.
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

**The ceiling's formula.** It is computed once, at the first `serve`, and
`connection_ceiling()` returns it. It is the least of these, less a reserve
for the program's other work, and at least 1:
- **threads:** macOS's `kern.num_taskthreads`; Linux's `RLIMIT_NPROC`,
  `kernel.threads-max` and the cgroup's `pids.max`;
- **descriptors:** `RLIMIT_NOFILE`, three per connection (the socket and
  a helper's pipe);
- **mappings,** on Linux: `vm.max_map_count`, four per connection (a fiber
  stack and its guard, and a helper's stack and its guard).

The reserve is a named configuration point, `BLORP_CONNECTION_RESERVE`.
SN1 sets it, and checks the formula against each platform's real failure
point.

**Landing 8** replaces "a helper per waiting read" with one kqueue or
epoll poller that parks fibers on descriptors. The ceiling then counts only
descriptors and fiber stacks. Nothing above changes for programs: connect,
accept and receive become a readiness wait on the carrier. NW7 decides
whether that comes before N5.

### 7. The HTTP connection handler (`http_server.brp`, N5)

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
func http_handler(settings: ServerSettings, answer: (Request) -> Response) -> (Connection) -> Void:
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
1. **The head.** Receive until `read_request_head` completes. The first
   byte gets `idle_timeout`, and every later receive gets what is left of
   `request_timeout`, measured with `elapsed()`.
   - **A timeout closes the connection without an answer,** as Go's
     server does. RFC 9110 allows 408 there but does not require it, and
     `http` has no way to write one without a parsed head.
   - **On `Rejected`,** it sends `write_rejection`, calls `on_rejection`,
     and closes.
2. **`Expect: 100-continue`.** A `Length` framing over
   `limits.body_bytes` is answered 413 at once, before any 100. Otherwise,
   when `expects_continue` is set, it sends `write_continue()`.
3. **The body.** It reads parts until `End`, within `request_timeout`,
   appending each in place: `Bytes` is its own builder when uniquely owned
   (`BYTES_PLAN.md`, B2). `Limits.body_bytes` bounds the whole.
4. **The answer.** It calls `answer(Request { head, body, peer })`, and
   sends `write_response` with `Exchange { head, body_read = True, closing
   = cancelled() }`, within `send_timeout`. The time is `None` until the
   wall clock lands.
5. **The next request.** If `keeps_connection` holds, it keeps the bytes
   after this request, which may be a pipelined one, and goes back to
   step 1. Otherwise it closes.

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

### 8. What the README must teach

- **The goal program,** and the free-port test shape.
- **`serve` and `serve_at` return only when cancelled,** so they go in a
  `first:`. Code after a bare `serve` never runs.
- **Why socket waits are arguments,** when a process's is a `first:`
  block (decision 13). A `first:` branch must be safe to lose: a read is,
  and a send is not. So a send's bound can only be an argument, and the
  read's matches it, as `read_input`'s does.
- **The receive loop,** with every `Received` case.
- **Draining,** including the request cut off mid-upload.
- **Ctrl-C and SIGTERM** both drain, and a second signal ends the process.
- **The ceiling and memory beside `limit`:** `connection_ceiling()`, the
  worst-case request memory, and keeping handlers light.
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
- **`echo.brp`:** the receive loop in §2. A `Void` function that ends in a
  loop needs a final `void`.
- **`capture.brp`:** a handler that captures a resource is refused, with
  today's help that §3 replaces.

`first:`, `timeout(...)` and `wait_for_termination` cannot be compiled until
5e and N4. The examples that use them follow `FIBERS_PLAN.md`'s grammar and
typing rules.

## Landings

| Landing | What | Needs | Production lines, estimate (ceiling) | Test lines, estimate (ceiling) |
| --- | --- | --- | ---: | ---: |
| SN1 | the spike | 5c, landed | none | none |
| N1 | `ip_address.brp` | nothing | +330 (+400) | +450 (+550) |
| N2 | TCP natives; `tcp.brp`'s scopes, `receive`, `send`, `finish_sending`, `discard_input` and ports; the writability wait; network jobs that fail softly, with the submit's undo; `Network` made live | SN1 | +1,150 (+1,350) | +1,100 (+1,300) |
| N3 | `serve`, `serve_at` and `connection_ceiling`: the `tcp.accept_each` native through specialize, own, verify and emit, as `FiberEach` goes; admission, the ceiling, accept's errors and the drain; the fallible fiber create and scope start; the capture diagnostic | N2, 5e, 5g, and 5k under NW4 | +780 (+940) | +950 (+1,150) |
| N4 | `termination.brp`, with one signal handler shared with the terminal | 5e; N3 for its e2e test | +200 (+250) | +300 (+380) |
| N5 | `http_server.brp` and the README's server | N3, N4 | +450 (+550) | +1,000 (+1,200) |
| 8 | readiness I/O, only if NW7 says so | SN1, N3 | `CONCURRENCY_PLAN.md`'s own | |

**Ceilings.** The line ceilings come from uncompiled sketches. Under
AGENTS.md, passing one stops the landing for a growth audit. N3's estimate
is set from 5g's: +470 production lines for `concurrently`, whose native
goes through the same phases.

**Order.**
- **N1** can land at any time, beside landing 5.
- **N2** needs SN1, and nothing that has not landed: `Cancellable` bodies
  exist, though nothing cancels them before 5e.
- **N3** waits for 5e, 5g and 5k, since its free-port tests race a lent
  listener (NW4).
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
- **Importers.** A hello world that imports `tcp` pays at most 10,000 more
  compile allocations. One that imports `http_server` pays at most 45,000
  (`http` alone is +31,744, `WEB_FOUNDATIONS_PLAN.md`).
- **N5 reports, but holds to no ceiling,** requests per second and
  allocations per request for a kept-alive `GET` on loopback. It measures
  them with a C load generator written for the test fixtures, since no
  third-party tool is used.

## Testing

Tests use loopback only, and ports the system chooses. Each landing runs
`make -C blorp test` and the Linux lanes through `scripts/ci`. N2 to N4
also run TSan.

- **N1:**
  - RFC 4291's and RFC 5952's examples, and the round trip of each;
  - every refused form: a leading zero, five parts, 256, `:::`, two `::`,
    a zone, and an IPv4 tail in the wrong place.
- **N2 in direct C,** as 4c's suites link the blocking runtime, since
  nothing cancels a native before 5e and nothing accepts before N3:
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
  - the capture diagnostic's exact message, help and span.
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
  - a reader of one byte every few seconds, cut off at `send_timeout`;
  - a drain on SIGTERM that answers a request in flight with
    `connection: close`, and lingers with unread input;
  - `peer` in `Request`.
- **Bites,** as in earlier plans: each landing names the mutations that
  its tests must catch. Examples:
  - a receive that drops buffered bytes when cancelled;
  - `EndOfInput` given for a cancel;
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
- **NW7. When landing 8 comes.**
  - **(a)** Before N5, if SN1 shows that the helper model holds fewer
    than 4,000 idle connections, or costs more than 128 KiB resident per
    idle connection, on either platform at default limits.
  - **(b)** Before N5, whatever SN1 shows.
  - **(c)** Only for a user's named workload, the concurrency plan's rule.
  - **Recommended:** (a). The numbers are a starting point, which SN1's
    results may revise.

## Risks and unknowns

- **Exhaustion beyond `serve`.** §6 guarantees no abort through `serve`'s
  own work. Fibers or blocking jobs that a handler starts itself can still
  reach today's aborts. The ceiling's reserve and the README are the
  mitigation, and landing 8 shrinks the problem.
- **One carrier.** A CPU-heavy `answer` stalls every connection (§7).
- **macOS `select`** costs grow with the largest descriptor. SN1 measures
  it, and landing 8 removes it.
- **One signal handler for two owners.** The terminal's restore and N4's
  record must compose (§4). Both run in signal context, so N4 gets its own
  soundness review.
- **macOS's accept errors** for a connection reset before its accept are
  not documented. N3's test confirms them before EINVAL stays a fault.
- **The submit's undo** (§6) changes a path that every fiber program's
  blocking jobs take, though only `tcp` jobs use the undo. N2 gets TSan
  and the race test for it.
- **5k's addendum** is not yet written. NW4 (a) asks it to admit `serve`
  by path.
- **Linux mappings.** About 32,700 live fibers (4b) can be reached before
  the thread limit, so the ceiling counts mappings.
- **No TLS** (LD3). A server runs behind a proxy that ends TLS.

## Not in this plan

Each comes later, on a named need:
- **DNS and connecting by name.** `getaddrinfo` cannot be cancelled, so a
  `first:` timeout around it would wait for it to return. It needs a job
  that its waiter can abandon, a question for its own plan.
- **UDP,** for games.
- **The HTTP client,** with its own brief, after DNS.
- **Streaming and chunked bodies,** as lent resources.
- **WebSockets.** `sha1` and `base64` already cover the handshake.
- HTTP/2, TLS, `SO_REUSEPORT`, Unix domain sockets, and several carriers
  (landing 7).

## Acceptance criteria

- [x] A second soundness round checked the three blocker fixes, and its
      findings are taken (revision 3).
- [x] Keith's answers to NW1 to NW7 are recorded under "Decisions".
- [ ] SN1's results are recorded, with the ceiling's formula and NW7's
      outcome.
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
- **NW7 (a):** landing 8 comes before N5 if SN1 shows fewer than 4,000
  idle connections, or more than 128 KiB resident per idle connection, on
  either platform at default limits.
