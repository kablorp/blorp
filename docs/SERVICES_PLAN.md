# Services: one handle that many tasks may call

**Status: plan, revision 4, 2026-12-26, against main at `4a3c1f3f0`. Every
design decision is taken, and Keith approved it for building on 2026-12-26
("Approve, start spike"). Landing 0, the cost spike, has run: two of its
ceilings were missed, and Keith accepted both ("The landing sequence",
landing 0). Landing 1, the service core in C, has landed ("Landing 1
results"); no compiler path reaches it yet. Landing 2 is next.** It turns revision 2 of the services draft (local branch
`claude/services-draft`, `blorp/SERVICES_DRAFT.md` at `dab2f57e6`) into a plan
a coordinator can dispatch from, as
[`STREAMS_AND_CHANNELS_PLAN.md`](STREAMS_AND_CHANNELS_PLAN.md) ("the streams
plan") did for landing 6. It is written against the code as landed: all of
landing 6, with the channel block and its deadlock detector
(`blorp/src/common/codegen/runtime/region.brp`), 6h's designation of
`concurrently`'s callbacks, and the lent types of
`blorp/src/common/analysis/check/resource_types.brp`. Where the draft and the
code disagree, the code won and the design changed; "Where this departs from
the draft" lists each change.

**Keith's decisions, taken and not reopened here:**
1. **A service of workers,** not a pool that lends connections (2026-12-23:
   "1. Service").
2. **Inside a hold, a call on the outer handle is a compile error** (rule H,
   2026-12-25: "Yes C"), shown its cost: a held body calls no other service
   and sends over no channel.
3. **The worker side is `receive` and `answer`,** not a fold (2026-12-23:
   "3. receive and answer").

He also asked that the design keep "the spirit of blorp", and said that "It's
also OK to suggest changes to how resources are managed today." This plan
suggests one: a `resource union` may wrap one `Service` ("The lent wrapper").

**His rulings on revision 1, also not reopened:**
4. **Rule H stays a plain compile error.** The body's parameter does not take
   over the outer handle's name: "the exception to shadowing is weird. And we
   shouldn't force lambdas to have specific parameter names." Nothing in this
   plan depends on what a binding or parameter is called; every message names
   what the user wrote, and the examples call the body's parameter `session`.
5. **The ergonomics are to be as good as rule H allows.** Where a refusal has
   a workable rewrite, the plan shows it and the help says it ("What rule H
   costs").
6. **The four plan decisions take the recommended option** (2026-12-25, asked
   "Take the recommended option on all four plan decisions?": "Yes, all
   four"): D1 (A), the `held` word on the parameter; D2 (a), all six
   landings; D3 (a), `serve_http` replaces `http_handler` in landing 5; D4
   (a), the runtime serves a held handle to its holder only ("Decisions
   taken").

**Reviews folded in.**
- The draft's soundness review (evidence E1 to E6 in the coordinating
  session's notes, `services-soundness-evidence.md`) and its ergonomics
  review (`services-ergonomics-review.md`), cited by number where they shaped
  a rule.
- **Revision 1's soundness review, with a model.** Verdict: build after its
  changes; 0 blockers, 2 soundness findings, 1 major, 5 minor. The model
  explored 4,895,594 states and found no hang: every program that obeys W, H
  and the stream rules passed every property on every schedule, with cancels
  at every point, and every rule mutant failed ("The model check"). The model
  is `services/review/model.py` with its runner and outputs in the
  coordinating session's notes, cited as the streams plan cites 6i's model
  (`STREAMS_AND_CHANNELS_PLAN.md:633`). Its findings are
  S1, S2, M1 and m1 to m5 below, each stated where it changed the plan.
- **Revision 2's delta check,** a bounded model of its fixes and of D4 (a).
  Verdict: S1, S2, M1, m1 and m2 fixed as written; D4 (a) closes the
  savepoint fault and adds no hang; 0 blockers, 0 soundness, 1 major, 4
  minor, over 3,219,357 states. Its major finding, M-D1, is that D4's holder
  test refused a service body opened inside a held body; "a service's body
  acts for its opener" fixes it. Its findings are stated where they changed
  the plan.
- **Revision 1's ergonomics review.** Verdict: right in shape, wrong at the
  edges; 1 blocker (the HTTP server, D3), 7 major, 7 minor. Each is taken
  where it applies, or "Where this departs from the reviews" says why not.

**No question is open.** "Decisions taken" keeps each decision's options,
code and reasons: D1, how rule H reaches a body a package passes through to
`hold`; D2, what the first version builds; D3, how the HTTP server reaches a
service; D4, what stops a held handle that a helper passes to another task.

## The case

A web server wants every request handler to query one database. Today a
handler cannot use anything opened outside it. A data engineer writes the
server the standard library's README teaches (`blorp/standard_library/README.md:2420`),
with `database` a `Connection`. This is `services/probes/http_shared.brp` in
the coordinating session's notes, where every probe this plan cites lives,
compiled at `84196f979`:

```blorp
import:
    network/http: OK, Response
    network/http_server: DEFAULT_SERVER_SETTINGS, Request, http_handler
    network/tcp: Connection, Listener, serve

func show_user(database: Connection, request: Request) -> Response:
    { status = OK, fields = [], body = request.body }

func share(listener: Listener, database: Connection) -> Void:
    listener.serve(64, http_handler(DEFAULT_SERVER_SETTINGS, func(request: Request) -> Response: show_user(database, request)))

func main() -> Void:
    void
```

```bash
blorp/build/blorp compile http_shared.brp --library-root blorp/standard_library -o http_shared.c
```

```text
http_shared.brp:10:62: error: this answer captures database, a resource, but http_handler may keep the answer past this call or run it on another fiber
help: open what the answer needs inside it, or pass it plain values
```

The message is right, and three rules stand behind it:
- **A resource is used by one task** (`CONCURRENCY_PLAN.md:5677`, decision
  6). A `Connection` is an ordered byte stream; two tasks writing to it at
  once would interleave their messages.
- **A handler shares nothing.** `serve`'s handler is an unscoped parameter
  (`blorp/standard_library/network/tcp.brp:401`), so a closure that captures
  any lent value is refused as one the callee may keep
  (`resource_scopes.brp:1309`, `admit_operand`, rendered at
  `render.brp:5879`). The same program written on `serve` directly, with a
  handler `func(client: Connection) -> Void` that writes its own response,
  gets the same refusal naming `serve` (`services/shared.brp:9:23`).
  The streams plan left state across handlers out of landing 6 ("Not in
  landing 6").
- **`http_handler` keeps its `answer`.** It is a pure function that returns
  the handler, a closure holding `answer`
  (`blorp/standard_library/network/http_server.brp:109`). So even once
  `serve`'s handler may capture a service, an `answer` passed to
  `http_handler` may not: the closure it returns is a plain value that could
  be stored. D3 replaces it with a `serve_http` that runs `answer` itself.

So every handler opens its own database connection per request. For
Postgres that is a TCP connect, a TLS handshake and a password exchange,
which is why every database library keeps a pool. A protocol session also
carries state beside its connection (server parameters, prepared statements,
whether a transaction is open), as TLS threads its state today, so a pool
must keep each connection's state with that connection.

**Expected once this plan is built:** the program
of "What a program writes" compiles, and all its handlers call one
`Database`.

## The surface

A **service** is a handle that any task under its body may call. Behind it a
fixed number of **workers** run, each a task that owns its own resources and
state, and each call is answered by one of them. A caller sends a value and
waits for a value. No connection leaves the task that opened it, so decision
6 holds as it stands, and the pool is invisible to the package's users.

### What a program writes

A stand-in for the package (`Database` as a plain union, every operation a
stub), a stand-in for `serve_http_at` (D3) with the signature below, and this
program compile at `84196f979` (`services/probes/site_http/`). The stand-ins
are only what makes it compile today; the program is the one a user writes
once this plan lands. `from` is a reserved word
(`site.brp:44:37: error: `from` is a reserved keyword and cannot be used as a
name`), so the accounts are `payer` and `payee`.

```blorp
import:
    bytes: String methods
    console/output: print
    network/http: INTERNAL_SERVER_ERROR, OK, Response
    network/http_server: DEFAULT_SERVER_SETTINGS, Request, serve_http_at
    network/ip_address: LOOPBACK_IPV4
    network/tcp: ListenError
    postgres: Database, DatabaseError, Rows, Settings, query, sql, transaction, with_database
    time: seconds


SETTINGS: Settings = { workers = 4, patience = seconds(5) }


union ServerError:
    Listening(ListenError)
    Querying(DatabaseError)


func main() -> Void:
    allow (Console, Network):
        outcome = with_database(
            SETTINGS,
            func(database: Database) -> Result[Void, ServerError]: run_site(database),
            pure func(error: DatabaseError) -> ServerError: ServerError.Querying(error)
        )

        match outcome:
            Ok(_): void
            Err(Listening(error)): print("listen: ${error}")
            Err(Querying(error)): print("database: ${error}")


func run_site(database: Database) -> Result[Void, ServerError]:
    served = serve_http_at(LOOPBACK_IPV4, 8080, 64, DEFAULT_SERVER_SETTINGS, func(request: Request) -> Response: show_user(database, request))
    served.map_err(pure func(error: ListenError) -> ServerError: ServerError.Listening(error))


-- Each request is answered on its connection's task, and all of them call the one database.
func show_user(database: Database, request: Request) -> Response:
    match database.query(sql"select name from users where path = ${request.head.target.path}"):
        Ok(rows): { status = OK, fields = [], body = rows.names.join("\n").to_bytes() }
        Err(error): { status = INTERNAL_SERVER_ERROR, fields = [], body = "${error}".to_bytes() }


func move_money(database: Database, payer: Int, payee: Int, cents: Int) -> Result[Void, DatabaseError]:
    database.transaction(func(session: Database) -> Result[Void, DatabaseError]: move_within(session, payer, payee, cents))


func move_within(session: Database, payer: Int, payee: Int, cents: Int) -> Result[Void, DatabaseError]:
    _ ?= session.query(sql"update accounts set cents = cents - ${cents} where id = ${payer}")
    _ ?= session.query(sql"update accounts set cents = cents + ${cents} where id = ${payee}")
    Ok(void)
```

`SETTINGS` says how many connections to keep and how long a query may wait;
the count is the only place the pool shows. A real program builds its
`Settings` in `main`, since a password read from the environment cannot be a
constant (a constant is pure); the package's README shows that.
`with_database` logs in before it runs its body, so a wrong password is an
`Err` with its cause, and it takes an `on_error` as `with_connection` and
`with_listener` do, so the program declares one error union and matches once.
Inside `transaction` the body gets a `Database` too, bound to one connection
until it returns, so a function that takes a `Database` works in either
place. The body's parameter needs a name of its own: `database` is already
bound, and Blorp has no shadowing, so the README shows `session`.

### What the package writes

The worker below compiles today with a stand-in `Requests`
(`services/probes/worker_shape.brp`, a `while` loop over `receive`
where this plan has `for`). Three changes from the draft: `with_connection`'s
body is a named function, as the library's own examples write a body longer
than one line (`blorp/standard_library/README.md:1769`); `with_database`
takes an `on_error`, as `with_connection` does; and `transaction` declares
its body `held` (D1).

```blorp
---
A pool of sessions with one server. Call `query` for one statement and
`transaction` for several that commit together; open it with `with_database`.
---
resource union Database:
    private Underlying(Service[Query, Reply])


---
Why a statement failed. `ConnectionLost` means the outcome is unknown: the
statement was not sent, or it was and no answer came, so it may have run. Do not
retry a write on it unless the write is idempotent.
---
union DatabaseError:
    Rejected(String, String)
    Timeout
    ConnectionLost


-- Starts the workers, waits for the first to log in, and runs `body` only if it could.
func with_database(
    settings: Settings,
    body: scoped (Database) -> Result[t, e],
    on_error: pure (DatabaseError) -> e
) -> Result[t, e]:
    with_service(
        settings.workers,
        func(requests: Requests[Query, Reply]) -> Void: keep_session(settings, requests),
        func(service: Service[Query, Reply]) -> Result[t, e]: when_ready(service, body, on_error)
    )


func when_ready(
    service: Service[Query, Reply],
    body: scoped (Database) -> Result[t, e],
    on_error: pure (DatabaseError) -> e
) -> Result[t, e]:
    match service.call(Ping):
        Some(Ready): body(Database.Underlying(service))
        Some(Refused(error)): Err(on_error(error))
        _: Err(on_error(DatabaseError.ConnectionLost))


-- One worker's whole life, as a sketch. It answers every request with the cause
-- when it cannot connect, so that a wrong host is an error, not a silent pool. A
-- real worker does that only until with_database's Ping is answered; after it, a
-- worker that loses its connection reconnects with a delay and does not receive
-- while it has none, so a server at its connection limit does not fail a share
-- of a healthy pool's calls.
func keep_session(settings: Settings, requests: Requests[Query, Reply]) -> Void:
    outcome = with_connection(
        settings.address,
        settings.port,
        CONNECT_PATIENCE,
        func(connection: Connection) -> Result[Void, ConnectError]: serve_session(connection, settings, requests),
        pure func(error: ConnectError) -> ConnectError: error
    )

    match outcome:
        Ok(_): void
        Err(error): refuse_all(requests, error)


func serve_session(connection: Connection, settings: Settings, requests: Requests[Query, Reply]) -> Result[Void, ConnectError]:
    var session = log_in(connection, settings)

    -- run answers Release with Reply.Released, after rolling back what is still
    -- open; nobody waits for that reply, and answer drops it.
    for query in requests:
        (next, reply) = session.run(connection, query)
        session = next
        requests.answer(reply)

    session.say_goodbye(connection)
    Ok(void)


func transaction(database: Database, body: held (Database) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
    match database:
        Database.Underlying(service):
            service.hold(Release, func(one: Service[Query, Reply]) -> Result[t, DatabaseError]: within(one, body))


-- The first call is Begin, so that a hold given an empty handle runs none of body.
func within(one: Service[Query, Reply], body: held (Database) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
    _ ?= one.asked(Begin)
    outcome = body(Database.Underlying(one))
    _ ?= one.asked(if outcome.is_ok(): Commit else: Rollback)
    outcome
```

`asked` is the package's own `call` whose `None` becomes
`Err(DatabaseError.ConnectionLost)`, so a commit that got no answer is an
`Err` (ergonomics finding 1), and the error's docstring says what a caller
may do about it: a `None` from `call` means the outcome is unknown, so
`ConnectionLost` must not read as "it did not happen". The worker's session
counts depth: a `Begin` while a transaction is open is a savepoint, so a
helper that calls `transaction` on a held handle nests (E5). On `Release` the
worker rolls back whatever is still open (E4).

**Three traps for a package author,** each stated where the author meets it:
- **A worker that cannot log in must stop taking requests** once the pool
  has started (`keep_session`'s comment). Answering each with the cause is
  right only before `with_database`'s first `Ping` is answered.
- **A deadline bounds the caller, not the work.** `Settings.patience` is
  built as a `first:` race of the call against `timeout`, the language's one
  way to put a deadline on a wait; `call` takes no timeout. A call that loses
  the race gives `None` and detaches; the worker finishes the statement and
  its answer is dropped ("What a user can rely on").
- **The end waits for every worker.** `with_service` returns only once each
  worker has returned, so a worker blocked in a read with no deadline keeps
  `with_database` from returning after its body has. `network/tcp`'s
  `receive` takes a timeout; `with_service`'s docstring says to use one.

### The library surface

A `service` module, imported explicitly as `channel` is (the streams plan's
decision B1), so no prelude row and no seed rotation:

```blorp
---
Services: one handle that many tasks may call, answered by workers that each
own their resources.
---
import:
    _base: Int, Option, Void
    channel: Sendable


---
The callers' end. Lent: a task, a callback, a handler or a worker may capture
it, and nothing stores, returns or sends it.
---
type Service[q: Sendable, a: Sendable] = builtin


---
One worker's end. Lent to that worker's task alone.
---
type Requests[q: Sendable, a: Sendable] = builtin


---
Starts `workers` tasks, each running `worker`, runs `body` as a task of its own
with the service, and when `body` returns ends the service: each worker's next
`receive` gives None, and `with_service` returns once every worker has. So give
every wait a worker makes a deadline, or a worker blocked in it keeps
`with_service` from returning.
---
func with_service[q: Sendable, a: Sendable, t](
    workers: Int,
    worker: (Requests[q, a]) -> Void,
    body: scoped (Service[q, a]) -> t
) -> t:
    builtin("service.with_service", scheduler)


---
Waits for a free worker, hands it `request`, and waits for its answer. None
when no answer came: every worker has finished, the worker that took it moved
on or finished without answering, or this task was cancelled. None means the
outcome is unknown, not that the request failed: the worker may have acted, so
do not retry a request that changes something unless doing it twice is safe.
---
func call[q: Sendable, a: Sendable](service: Service[q, a], request: q) -> Option[a]:
    builtin("service.call", scheduler)


---
Keeps one worker for `body`: every call on the handle `body` gets goes to it,
one at a time. The handle serves this task only, and the body of a service this
task opens, which acts for it: from any other task `body` starts, a call on it
gives None and a hold on it gets an empty handle. However `body`
ends, cancelled included, the worker receives `release` before it serves anyone
else. On a handle that is already held, `body` runs with that handle and
`release` is not sent. When no worker is left, or this task is cancelled while
waiting, `body` runs with an empty handle whose calls give None: so start
`body` with a call, and stop if it gives None.
---
func hold[q: Sendable, a: Sendable, t](service: Service[q, a], release: q, body: held (Service[q, a]) -> t) -> t:
    builtin("service.hold", scheduler)


---
The next request, or None once the service has ended or this task is
cancelled. `for request in requests:` loops over it.
---
func receive[q: Sendable, a: Sendable](requests: Requests[q, a]) -> Option[q]:
    builtin("service.receive", scheduler)


---
Answers the request `receive` gave last. When nobody waits for the answer,
since the request was answered already, its caller has gone, or it was a
release, the reply is dropped.
---
func answer[q: Sendable, a: Sendable](requests: Requests[q, a], reply: a) -> Void:
    builtin("service.answer", scheduler)
```

`receive` shares its name with `channel.receive` and `network/tcp.receive`;
UFCS tells same-named functions apart by receiver type (`docs/README.md:2761`).

**Why `answer` gives `Void`,** where `send` gives `Bool`
(`blorp/standard_library/channel.brp:41`). A sender acts on `False`: its
readers have gone, so it stops producing. A worker cannot act on an answer
nobody received: the work is done, and a caller that gave up while a hold was
open is covered by the release. A `Bool` nobody can use would be bound to a
name nobody reads in every worker of every package, since `_ = value` is
refused (`discard binding requires '?='`, `services/probes/discard.brp`).

### What a user can rely on

| Form | Value | Behaviour |
| --- | --- | --- |
| `service.call(request)` | `Option[a]` | waits for a free worker, then for its answer; `None` as above |
| `service.hold(release, body)` | `body`'s value | waits for a free worker, then runs `body` on this task; the worker receives `release` once `body` returns |
| `requests.receive()` | `Option[q]` | a release first, if one waits; else the next call; `None` once the service has ended |
| `requests.answer(reply)` | `Void` | the reply is dropped when no caller waits for it |
| `for request in requests:` | a loop | receives until `None` |

- **At most one answer per request.** If a worker receives again or
  finishes without answering, that call gives `None`. A reply slot belongs to
  one call and is never reused.
- **First come, first served.** Calls and holds wait in one queue, first in,
  first out; calls on a held handle wait in their own.
- **A service with no worker left** answers `None` to every waiting and later
  call, and a hold then runs its body with a handle whose calls give `None`.
  A count of zero or less is a service with no workers.
- **Holds are reentrant.** A hold on a held handle uses the same worker and
  sends no release.
- **A held handle is its holder's.** Only the task that holds a worker uses
  its handle, so a transaction runs one statement at a time, in the order its
  body makes them. A service's body acts for the task that opened it, so a
  `with_service` opened in the body may use the handle in its body. Any other
  task the body starts cannot capture the handle ("H"), and one that reaches
  it through a helper gets `None` from its calls (D4).
- **A deadline bounds the caller, not the work.** A call that loses a `first:`
  race gives `None` and detaches; the worker finishes the request, and its
  answer is dropped.
- **The end is graceful.** When the body returns, `receive` gives `None`, so
  a worker can close its session. Workers are cancelled only when the task
  around `with_service` is.
- **Authority is the opener's.** A worker starts with the guard frames of the
  task that called `with_service`, as every task does
  (`blorp/src/common/codegen/runtime/frames.brp:15`); a call carries none. A
  caller under `disallow Network:` may call a service whose worker uses the
  network, as a channel's reader may act on what it receives. A `mock` in a
  caller does not reach the worker. The README says both. This is
  consistent with passing a capability, but a program that wraps untrusted
  code in `disallow Network:` will not expect it; Keith should read this
  bullet once with the permission design in mind.

## The rules

Each rule lives in the check phase's loan admission
(`blorp/src/common/analysis/check/resource_scopes.brp`), which already
decides what each closure may capture. Its messages extend today's wording.
Every message is tested with its help and span ("Tests").

### What "captures" means, and why it is enough

A closure's captures are the bindings of the enclosing body that it, or any
lambda or task inside it, reads: a block line's captures include every
nested lambda's (`bodies.brp:5685`, `line_captures`), and R4 is computed
from them (`bodies.brp:5716`, `one_sender`). That lexical set reaches every
lent value a closure can touch, because a lent value cannot be anywhere
else:
- not in a constant (`constants.brp:50`), a field, a result, a `var` or a
  type argument (`resource_types.brp:145`, `admit_resource_type`), so not in
  a channel's element either;
- not in an unscoped callable, since a closure that captures one is scoped
  and only a scoped parameter receives it (`resource_scopes.brp:1309`).

A call passes only values the closure can name, so a call adds nothing to
what the closure reaches. Each rule below is therefore a check on one
closure's captures, classified by what each captured value is.

### Classes of lent value

`LentType` (`errors.brp:230`) gains a variant for the two new types,
mirroring `ChannelEnd`:

```blorp
-- What makes a type lent: a declared resource, an end of a channel, or an end
-- of a service.
union LentType:
    DeclaredResource(AggregateId)
    ChannelEnd(ChannelDirection, TypeRef)
    -- Service[q, a] or Requests[q, a], by its end, the request type and the answer type.
    ServiceEnd(ServiceSide, TypeRef, TypeRef)


fixed union ServiceSide:
    -- Service[q, a]: any task under the service's body may hold it.
    Calling
    -- Requests[q, a]: one worker's own, used by one task at a time.
    Answering
```

Who may capture what is one table. A row is the kind of closure
(`ClosureRunner`, `resource_scopes.brp:78`); a column is the class of the
captured value. A resource union that wraps a `Service` is in the `Service`
column ("The lent wrapper"). A **held handle** is a `Service`-class parameter
of a held body: `hold`'s body's own parameter, or `session` in
`database.transaction(func(session: Database) -> ...: ...)`. A `held`
callable is a scoped callable in every row but the held one.

| Closure | resource | channel end | `Service` | held handle | `Requests` | scoped callable |
| --- | --- | --- | --- | --- | --- | --- |
| `concurrent:` task, `first:` branch, stream or channel line (`BlockWork`) | no | yes | yes | no | no | no |
| `concurrently`'s callbacks (`JoinedCallback`) | no | yes | yes | no | no | no |
| a worker; a handler of `serve`, `serve_at`, `serve_http` or `serve_http_at` (`ServiceTask`, new) | no | no | yes | no | no | no |
| argument to a `held` parameter (rule H) | yes | no | no | no | no | only a `held` one |
| any other argument to a `scoped` parameter | yes | yes | yes | yes | yes | yes |
| argument to an unscoped parameter (`KeptArgument`) | no | no | no | no | no | no |

The `Requests` column is new: it is a worker's own end, used by one task,
so it is refused wherever a resource is, except in a scoped closure, as
`keep_session`'s body passed to `with_connection`.

**`with_service`'s body may capture a `Requests`.** The body is a scoped
argument, so the last row admits it, and it is the first scoped closure that
runs on a task other than its caller's. A worker that opens an inner service
may therefore let B(inner) receive and answer its requests. That is sound:
the worker only joins while B(inner) runs, so one task uses the `Requests` at
a time, and B(inner) is under the worker (L2). The runtime must not assume
that the task in `receive` is the worker, so it keys on the receiving task
("Structs"). Refusing it in check instead would be a row for one parameter
that still misses a scoped callable capturing a `Requests`, which
`with_database` shows a body passing along; and refusing scoped callables
there would refuse `with_database`. It is not simpler, so check admits it and
the runtime handles it.

**The held-handle column is new.** A held handle is lent to the task that
holds the worker, as a resource is, for decision 6's reason: a session is one
ordered conversation. Two tasks in one held body that each call `transaction`
on the handle would nest savepoints on one connection and interleave them,
so one task's rollback could undo the other's committed work, which is E5's
fault. Check refuses what it can see: a task, callback, worker or handler
that captures a held body's `Service`-class parameter. A handle that a helper
receives as a plain `Database` is beyond check's sight, since a held handle
and a pool handle have one type; the runtime closes that case (D4). Check
admits a held handle in `with_service`'s body, a scoped argument; that body
runs on its own task but acts for its opener, which only joins while it runs,
so the runtime serves it too (M-D1).

### W. A worker is a task that reaches no channel

**Rule.** The closure passed as `with_service`'s `worker` may capture plain
values and `Service`s, and nothing else lent: no resource, no channel end, no
held handle, no `Requests`, no scoped callable. A function named as the
worker captures nothing; a forwarded unscoped parameter captured nothing
lent; a stored closure that captures a `Service` is refused as a scoped
argument, as a stored closure holding an end is refused by `concurrently`
today (the streams plan, 6h's follow-ups).

**Every `Service` a worker can capture is outside its own.** The worker's
closure is evaluated at the call of `with_service`, before the new service
exists, and its handle reaches only `body`. So W needs no check of which
service a capture belongs to.

**What it extends.** `ClosureRunner` gains `ServiceTask`. Today
`runner_of` (`resource_scopes.brp:1372`) designates by the callee's
function, since `each` and `map` have one callable parameter each;
`with_service` has two, of which only `worker` is a task. So the designation
becomes per parameter:

```blorp
-- The library parameters check designates, resolved once from their modules.
record DesignatedFunctions {
    -- Called with the first resource of a race branch, which they may take.
    race_safe_resources: List[FunctionId],
    -- Callbacks run as tasks that join before the call returns: they may capture an end.
    joined_callbacks: List[CallableParameterId],
    -- Run as tasks that join before the call returns and reach no channel: a
    -- service's worker, and a server's handler.
    service_tasks: List[CallableParameterId]
}
```

`designated_functions` (`check.brp:554`) resolves them as it resolves `each`
and `map` today, by module home, function name and parameter name:
`service`'s `with_service` `worker`; `network/tcp`'s `serve` and `serve_at`
`handler`; and `network/http_server`'s
`serve_http` and `serve_http_at` `answer`. `captured_kind`
(`resource_scopes.brp:757`) answers from the table above. Sound only while
none keeps its callable, which a comment at each declaration says, as
`concurrent_list.brp:27` says of `each`.

Every message below follows landing 6's form: what the closure captured, why
the callee forbids it, and a help that names a rewrite. Names in the messages
are whatever the user's program wrote: the binding, the callee and, where a
help needs it, the lambda's own parameter.

| They write | Message | Help |
| --- | --- | --- |
| a worker capturing `database_connection`, a `Connection` | `this worker captures database_connection, a resource, but with_service runs each worker as a task of its own` | `open what the worker needs inside it, or pass it plain values` |
| a worker capturing `out`, a `ChannelSender[Int]` (E2b) | `this worker captures out, a sender, but a worker may use no channel: a send could wait for a task that is waiting for this worker` | `answer with what the worker computes, and let the caller send it` |
| a worker capturing `rows`, a `ChannelReceiver[Row]` | `this worker captures rows, a receiver, but a worker may use no channel: a receive could wait for a task that is waiting for this worker` | `let the caller receive, and pass each value in a request` |
| an inner service's worker capturing `requests`, the outer worker's | `this worker captures requests, a worker's requests, but only that worker may receive and answer them` | `pass the values the inner worker needs in its requests, or call the outer service` |
| a worker capturing `log`, a `scoped` parameter | `this worker captures log, a scoped callable, but with_service runs each worker as a task of its own` | `give worker a function that captures only plain values and services` |
| a worker opened in a held body, capturing `session`, that body's handle | `this worker captures session, the handle transaction gives its body, but only the task that holds a worker may use its handle` | `call session from the body itself, one statement after another` |

| Accepted | Why |
| --- | --- |
| `func(requests: Requests[Query, Reply]) -> Void: keep_session(settings, requests)` | `settings` is plain |
| `func(requests: Requests[Key, Page]) -> Void: render_pages(cache, requests)`, `cache` an outer `Service` | services outside its own |
| `with_service(2, run_worker, body)`, `run_worker` a top-level function | it captures nothing |

### H. A held body reaches only the handle it is given

**Rule.** A `held` parameter is a promise, as `scoped` is
(`syntax.brp:385`, `scoped_qualifier`; `grammar.ebnf:743`): the closure it
receives, a **held body**, may capture plain values, resources, unscoped
callables and `held` parameters of the enclosing function, and nothing else:
- **no `Service`,** including a wrapper over one and an enclosing hold's
  handle: a call on it could wait for a worker while this body holds one of
  the same service (E3);
- **no channel end:** a send or receive could wait on a task that waits for
  the held worker (E1);
- **no `Requests`:** receiving would wait for a caller while holding a
  worker, and the caller may be waiting for that worker;
- **no scoped callable unless it is `held`:** a plain scoped callable's
  captures are unknown here, and may include any of the above.

The body's own parameter is not a capture, and nothing it creates is: a
service, a stream block or a channel block opened inside the body is its
own. A task started inside the body captures only what the body has, so H
covers it, and its own row of the table applies as well: it may not capture
the held handle or a `held` callable, which are the holding task's. A closure that captures the held handle is scoped
and cannot be returned, so no handle outlives the body.

A held body is also scoped: an argument to a `held` parameter may go
wherever a `scoped` one may. A `held` parameter may be forwarded to a
`held` parameter; a `scoped` one may not.

**What check must track.** One more fact per binding in the admission's
walk. `Facts.bindings` (`resource_scopes.brp:88`) is `List[Bool]`, whether
a binding holds a scoped callable. It becomes:

```blorp
-- What a binding holds that a closure capturing it would carry.
private fixed union BindingLoan:
    -- Nothing lent and no scoped callable.
    PlainBinding
    -- A scoped callable, whose captures are unknown here.
    ScopedBinding
    -- A held callable: its captures obey rule H, and only its task may call it.
    HeldBinding
    -- A held body's Service-class parameter: only the holding task may use it.
    HeldHandleBinding
```

`seed_parameters` reads each parameter's promise, and a held body's lambda
seeds its `Service`-class parameters as `HeldHandleBinding`. `admit_operand`
(`resource_scopes.brp:1309`) applies `admit_held_body` to a lambda passed to
a `held` parameter: each capture's lent class from the table, and each
captured binding's `BindingLoan`. The task rule in `admit_closure`
(`resource_scopes.brp:657`) refuses a `HeldBinding` or `HeldHandleBinding`
capture. The first capture a rule refuses is reported at its first use, as
task captures are (`refuse_capture`, `resource_scopes.brp:792`).

**Its messages.** The reason is pool exhaustion, which is what a reader
needs to hear: with every worker kept by a body that waits for one more, none
is free. Which wording a captured `Service` gets is decided by identity, not
name: the first row when the captured binding is the one the held call is
made on (`database` in `database.transaction(...)`, the first argument of
`transaction` or `hold`), the "another service" row otherwise, since the
compiler cannot tell two services of one type apart and the first row's
reason is false for a different one. `session` in a help is the lambda's own
parameter; when the body is a named function, the help reads `call the
Database this body is given`.

| They write | Message | Help |
| --- | --- | --- |
| the outer `database` in the body | `transaction keeps one of database's workers for this body, so the body cannot call database: with every worker kept this way, the call would wait forever` | `call session, the Database this body is given, or move the call before or after transaction` |
| a sender, `rows.sender` (E1) | `transaction keeps a worker for this body, so the body cannot use rows.sender, a sender: a send could wait for a task that is waiting for that worker` | `send after transaction returns, and return from the body what it needs to send` |
| a receiver, `rows`, from outside the body | `transaction keeps a worker for this body, so the body cannot use rows, a receiver: a receive could wait for a task that is waiting for that worker` | `receive into a List before transaction and use the List inside it, or read the file or socket inside the body` |
| inside a worker, `requests` in `cache.hold(...)`'s body | `hold keeps a worker for this body, so the body cannot use requests: receiving could wait for a caller that is waiting for that worker` | `answer after hold returns` |
| another service, `reports` (a cache, a logger) | `transaction keeps a worker for this body, so the body cannot call reports, a service: its answer could depend on a task that is waiting for that worker` | `call reports before or after transaction` |
| a scoped parameter `log` | `transaction keeps a worker for this body, so the body cannot call log: log is scoped, so it might use a service or a channel` | `declare log held, as log: held () -> Void, if it uses neither, or call it before or after transaction` |
| a scoped local `log = func...` | the same message | `call log before or after transaction` |
| `with_retry` passing its scoped `body` on | `body is scoped, but transaction's body is held: a held callable may capture only plain values, resources and other held callables` | `declare body held, as body: held (Database) -> Result[t, DatabaseError]` |
| a local `work = func...` passed as the body | the same message, naming `work` | `write the function inside the call to transaction, or name a top-level function` |
| a `concurrent:` task in the body capturing `session` (S2) | `this task captures session, the handle transaction gives its body, but only the task that holds a worker may use its handle` | `call session from the body itself, one statement after another: a transaction runs one statement at a time` |
| a `concurrent:` task in `within` calling `body`, a `held` parameter | `this task captures body, a held callable, but a held callable runs only on the task that holds the worker` | `call body from the function itself` |

One reason is imprecise: in a nested transaction, `session.transaction(func(inner: Database) -> ...: uses(session))`
gets the first row, and "would wait forever" is not true of a reentrant hold.
The help (`call inner`) is right, the form is rare, and telling the cases
apart needs the instance identity check lacks; the plan accepts it.

| Accepted | Why |
| --- | --- |
| `database.transaction(func(session: Database) -> ...: copy_rows(session, client))`, `client` a `Connection` | a resource; the holding task's own |
| a body calling `pay_fee(session)`, which calls `session.transaction(...)` | a reentrant hold on the holding task: same worker, no wait (E5) |
| a body loading a file with `fold_lines`, whose step calls `session` | a scoped closure on the holding task ("What rule H costs") |
| a body that opens its own `stream` block whose lines compute, then calls `session` with what they bound | the block is the body's own; its lines do not use the handle |
| `within(one, body)` in the package's `transaction`, capturing `body: held ...` | a `held` parameter |

**Who writes `held`.** Anyone whose function passes its own callable into a
hold, directly or through a function that does: a package's `transaction`,
and a user's `with_retry`. A user who passes a lambda to `transaction` writes
nothing new; the refusals above are what they meet.

```blorp
func with_retry(database: Database, attempts: Int, body: held (Database) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
    outcome = database.transaction(body)
    match outcome:
        Err(Timeout): if attempts > 1: with_retry(database, attempts - 1, body) else: outcome
        _: outcome
```

### What rule H costs

Ordinary work inside a transaction is allowed. What is refused, against the
work a data engineer does:

| Work inside a transaction | Verdict |
| --- | --- |
| read, then write | allowed: `session.query(...)` twice, `?=` between |
| call a helper that takes a `Database` | allowed when the body passes `session`; refused when it passes the outer `database` (the first row above) |
| log | allowed through `print`, a plain or unscoped function, or a `Writer` resource; a `scoped` logger is refused unless declared `held`. An audit row that must survive a rollback goes after: `outcome = database.transaction(...)`, then `database.query(audit)` |
| retry | allowed around the transaction (`with_retry` above) |
| load a file or a socket into one transaction | allowed: the body opens and reads it, as below |
| a stream block opened inside the body | allowed; its lines compute and the body calls `session` with what they bind, since a line may not use the held handle |
| read a large result in batches | allowed when the package's batch reader takes a `held` callback, which the package must declare |
| write an HTTP response as rows arrive | allowed when the sink is a `Connection` or a `Writer`; refused when it is a channel sender |
| receive rows from a channel opened outside the body | refused. Bounded: receive into a `List` first. Unbounded: one transaction per batch, which is not atomic over the whole |
| call a second database, a cache, a mailer or a logging service | refused. Read before, write after; no rewrite keeps the work atomic across both |

A file loads into one transaction on the holding task: `fold_lines`
(`blorp/standard_library/files/read.brp:247`) reads it a line at a time and
its `step` is a scoped closure, so it may call `session`:

```blorp
func load_names(database: Database, path: Path) -> Result[Int, DatabaseError]:
    database.transaction(func(session: Database) -> Result[Int, DatabaseError]: insert_lines(session, path))


func insert_lines(session: Database, path: Path) -> Result[Int, DatabaseError]:
    path.fold_lines(
        0,
        func(count: Int, line: String) -> Result[Int, DatabaseError]: insert_name(session, count, line),
        -- A read error rolls the whole load back; 58030 is SQLSTATE's io_error.
        pure func(error: ReadError) -> DatabaseError: DatabaseError.Rejected("58030", "${error}")
    )


func insert_name(session: Database, count: Int, name: String) -> Result[Int, DatabaseError]:
    _ ?= session.query(sql"insert into names (name) values (${name})")
    Ok(count + 1)
```

A socket loads the same way, reading the `Connection` in the body. What has
no atomic rewrite is work that needs a second service or a channel from
outside the body: any facility built on a service (a second database, a
cache, a logging or metrics service) is out of reach inside a transaction.
The package's README says so before the user meets it, and the receiver
message's help points at the rewrite.

### Servers' handlers are service tasks

`serve` and `serve_at` designate their `handler` parameter as a
`ServiceTask` (rule W's row). `serve` joins every handler before it returns:
its state lives in `blorp_tcp_accept_each`'s frame, "which outlives its
acceptor and every handler" (`blorp/src/common/codegen/runtime/tcp.brp:678`).
So a handler may capture a `Service`, and a raw handler that writes its own
response compiles once `Database` wraps one. A handler still may not capture
a resource or a channel end. `network/http_server` gets the same through
`serve_http` and `serve_http_at`, which replace `http_handler` (D3): it
returns a closure that keeps `answer`, so it could not be designated.

The resource message changes, since `serve` no longer "may keep" the handler:

| They write | Message | Help |
| --- | --- | --- |
| `shared.brp` | `this handler captures database, a resource, but serve runs each handler as a task of its own` | `open what the handler needs inside it, pass it plain values, or share it through a service (a task or handler may capture one)` |
| a `serve_http` answer capturing a `Connection` | `this answer captures database, a resource, but serve_http runs each answer on a connection's task of its own` | the same help |

**Why not channel ends.** `serve`'s acceptor waits for a place at the
connection ceiling (`BLORP_TASK_WAIT_PLACE`, `scheduler.brp:66`, described
at `scheduler.brp:58`), a wait the deadlock detector does not record. A
handler that sends on a channel block's channel could complete a knot
through that wait, which the detector would not see. That is a separate
change ("Not in this plan").

### The lent wrapper

**Rule.** A `resource union` whose one variant's one payload is a
`Service[q, a]` is a **service wrapper**: lent, and in the `Service` column
for every capture rule, so tasks, handlers and workers may capture a
`Database` and held bodies may not. Today's shape rules for a resource union
(one private variant, matched only in its module, no `==`) already rule out
the rest. A `match` in the declaring module binds the payload as a lent
`Service`, under the loan rules.

Today the payload must be plain: `plain_annotation`
(`declarations.brp:1002`) refuses it, as the probe shows:

```blorp
resource union Outbox:
    private Underlying(ChannelSender[Int])
```

```text
wrap_lent.brp:5:24: error: the channel end ChannelSender[Int] cannot be stored
help: pass the sender to the functions that send on it
```

**Narrower than the draft.** The draft let a wrapper hold any lent value,
taking its kind. This plan allows only a `Service`. R4 counts a line's
senders by matching each capture's type against `ChannelEndType(Sending, _)`
(`bodies.brp:5716`), so a wrapper over a sender would pass R4 unseen, and a
wrapper over a resource has no use. A wrapper over a channel end stays
refused with today's message.

**What check computes.** Whether a union is a resource union is the
namespace's fact (`ids.brp:493`, `is_resource_union`), and the payload's type
is the checked union's. The storage, result and type-argument rules need only
"lent", which `as_resource` (`resource_types.brp:60`) already answers for any
resource union. Only the capture rules need the class, so the admission
carries a derived index of service wrappers, built once from the checked
unions after declarations resolve, read-only after, and documented as
derived from them:

```blorp
private record Admission {
    inventory: DeclarationInventory,
    functions: List[AcceptedFunction],
    traits: AcceptedTraits,
    designated: DesignatedFunctions,
    -- Derived from the checked unions: the resource unions whose payload is a Service.
    service_wrappers: List[UnionId],
    lambdas: List[model.LambdaRow],
    lent_self: Option[LentSelf]
}
```

### Messages for what a newcomer tries first

The draft's table named the package's own functions in compiler messages.
The compiler cannot know a package's names (`blorp/AGENTS.md`, principle 4),
so its messages stay generic and the package's README teaches the rest:

| They write | What they see |
| --- | --- |
| a module-level `DATABASE = connect(...)` | today's message, `the resource type Database cannot be stored`, with a help for a service wrapper (below) |
| a `Connection` captured by a handler | the `serve` row above, whose help now names a service |
| `database.connect()`, `database.begin()` | today's unknown-method message, whose note lists the methods in scope; the `Database` type's docstring lists `query` and `transaction`, so hovering and the README show them |
| `session` returned from `transaction` | today's lent-result message for the wrapper type, `consume the resource inside its scope and return an ordinary value instead` (`render.brp:5966`), which already teaches the fix |

The storage help is wrong for a handle whose whole point is to be shared:
today it says `pass the resource directly to an impure function instead of
binding or wrapping it` (`render.brp:5968`). The compiler cannot name a
package's opener, but it knows the class from the service-wrapper index, so
`misused_declared` (`render.brp:5956`) gains a case for a wrapper's
`ResourceStorage` and `ResourceTypeArgument`:

```text
error: the resource type Database cannot be stored
help: open one around the code that uses it, with the function its module opens it with, and pass the Database to each function that needs it; a task or handler may capture it
```

## Why a service cannot hang

### Setting

As in the streams plan's "Why a stream block cannot deadlock", every task is
a line of a block or the program's root, and a line is a task with
everything it starts. A service S is opened by a call of `with_service`. Its
**scope** holds its body's task B(S) and its workers. A task is **under**
B(S) if it is B(S) or a task started, at any depth, by one under B(S),
including workers of services opened under B(S). A service T is **outer** to
S when S's `with_service` runs under B(T), and S's **depth** is the number of
services outer to it.

Beside the stream setting's waits, a task can wait:
- in a call or a hold on S's pool handle, for a free worker of S;
- in a call, for the answer of the worker that took it;
- in a call on a held handle, for the bound worker to answer that handle's
  earlier calls, then for its answer;
- as a worker of S, in `receive`.

Every queue is first in, first out. A hold on a held handle does not wait.

### Three facts the rules give

**L1 (who holds a handle).** Every task that holds a handle of S, pool or
held, is under B(S), and no worker of S is. A `Service` is lent, so it
reaches a task only as B(S)'s parameter, as an argument of a call made under
B(S), or as a capture of a task, callback, handler or worker started under
B(S) ("What captures means"). S's workers' closures were evaluated before S
existed.

**L2 (rule W).** A worker of S, and every task under it, waits only on
timers, I/O and the console; on joins of tasks under the worker; on channels
of blocks opened under the worker; on services opened under the worker; and
on services outer to S.

**L3 (rule H).** A holder of S, while in its body, and every task the body
starts, waits only on timers, I/O and the console; on joins of tasks under
it; on channels of blocks opened in the body; on services opened in the
body; and, the holder alone, on the held handle, which only the bound worker
serves. A task the body starts cannot capture the handle, except the body of
a service it opens, which acts for it and calls while the holder only joins;
any other that reaches it through a helper gets `None` without waiting (D4).

### The claim

**Claim.** If every timer, I/O and console wait ends, and every knot of a
channel block is resolved (the streams plan's C3 to C5), then every call
returns and every hold reaches its body.

**Proof sketch.** At any moment, say X waits for Y when X's wait can end only
through Y: a wait for a free worker of S waits for each busy worker of S and
for each holder of a bound one, or for nothing once no worker is unfinished
(then it returns `None` at once); an answer waits for the worker that took
the call; a held call waits for the bound worker; a join waits for the joined
tasks; a channel wait waits as the detector records it.

1. *No cycle passes through a service wait.* Suppose one does, and let S be
   the service of least depth whose wait lies on it. Its edge runs from some
   X to Y, a worker of S or a holder of one, and X is under B(S) (L1).
   - If Y is a worker W of S: by L2 every edge from W, or from a task under
     W, goes to a task under W or to a service outer to S. The second
     contradicts the choice of S, so the cycle stays under W, which is
     disjoint from B(S)'s tasks; it cannot return to X.
   - If Y is a holder H of S: by L3 every edge from H's body goes under H,
     to the bound worker (whose edges go under it or outward, as above), or
     to services opened in the body, whose workers are under H. So X is under
     H, since no task under the bound worker holds a handle of S (L1). But X
     waits for a free worker through S's pool handle, and the only
     handle of S under H's body is the held one, on which no hold waits and
     every call waits for the bound worker, not a free one. Contradiction.
2. *Cycles of joins and channel waits alone* are the streams plan's cases: a
   stream block's cannot exist, and a channel block's knot is resolved. By
   L2 and L3 no channel wait leaves a worker's or a holder's subtree
   through an end declared outside it, so a knot inside one is resolved
   without any task outside it.
3. *No starvation.* Each worker takes the head of its queue when it is
   free, a released worker takes its release and then the head, and every
   busy worker finishes its request by 1 and 2. So each waiter moves up its
   queue.

**What the stream claim gains.** Its setting lists the waits a line can
make. A call or hold joins the timers, I/O and console there: it ends by the
claim above, which assumes nothing about any channel declared outside a
worker or holder. The stream proof then holds unchanged.

**What the detector gains.** A task waiting in a call or a hold is
**moving**: its wait ends without its region's help, except through a knot
under a holder or worker, which the detector resolves on its own (step 2).

**Each rule is needed.** L1 needs the `Service` to be lent. L2 needs W's
refusal of ends, resources and `Requests`. L3 needs each of H's four
clauses. The held handle's lending to its holder is not needed against a
hang (the model's held-body configurations pass without it); it keeps a
session's statements in one order (S2). Step 1's second case needs reentrant holds; step 3 needs first in,
first out and the release handed first; the "no worker left" rule removes
the free-worker wait that no one can end (E6).

### The model check

Two runs check this plan; nothing in either breaks the claim. Revision 1's
soundness review built the model this section asked for, 4,895,594 states;
revision 2's delta check extended it for S1 and D4, 3,219,357 states. Both
live in `services/review/` in the coordinating session's notes. The first is
`model.py`, written from this plan's "The rules", this
section, "The C runtime" and "The detector", in the style of 6i1's model.
Rerun it there with `python3 -I run.py configs`, `run.py mutants` and
`run.py family`; `run.py NAME` prints one configuration with its trace.

**The model.** A step is one section of the runtime under the service's
shard: a call, a hold, a receive, an answer, a release, a worker's finish or
the end. The cancel walk is one tree-lock step that marks a subtree, then one
step per task that ends its wait under the task lock and then the shard.
Channels follow the landed core (`channel.brp`): capacity, the end,
abandonment and S2. Records are computed from the state, since the runtime
writes each in the section that changes it, and the detector acts on them as
`region.brp` does: the fixed point, the bottom components, then a natural end
(C3) or a cancel of the innermost channel block (C4, C5). The model also
builds the true wait graph, in which a call's wait is an edge to the busy
workers of its service and to the holders of its bound ones.

**Properties,** checked in every reachable state:

| Property | What it checks |
| --- | --- |
| P-stuck | every terminal state has every task done: no hang, no lost wake, and the service's end is reached |
| P-cycle | no true bottom component holds a service wait, and every true knot holds a channel wait (step 1 of the proof) |
| P-stream | no true knot lies in a stream block |
| P-exact | every knot the records give is a true bottom component: no false report |
| P-once | an answer is written only into the slot of a call whose caller still waits on it, and a task is woken at most once per wait |
| P-release | a worker that owes a release receives it before it takes a pool request or a new binding |
| P-inest | I-Nest holds (`region.brp:160`) |
| P-exit | at every park, a skipped evaluation (the first exit, `region.brp:279`, or the forward exit, `region.brp:356`, extended as "The evaluation" says) leaves no new knot holding the parker; and no step but a park, a binding or a finish creates a knot |

**What it explored.** 4,895,594 states, every property holding in each:
- **25 configurations, 1,625,403 states:** one and two workers; a hold
  beside pool calls; a reentrant hold; a held body whose tasks call the held
  handle; E1's shape with H obeyed; S2 cancelling a stream writer line in
  the middle of a hold's body; idle workers in a natural end (E2a) and in a
  deadlock, which gives `Err`; no worker left (E6); workers that finish
  after one answer or never answer; nested services, a service opened in a
  held body, a worker holding an outer service; a bound idle worker whose
  holder's own channel block knots, on receives and on sends; callers in a
  region the service is outside, and a service opened by a channel line;
  and a caller, a holder or the opener cancelled at every point, with one
  and with two workers.
- **A family of 360 programs, 3,051,933 states:** every program of one
  shape that obeys the rules. A service of one or two workers opened by the
  root; its body opens a stream or channel block of two lines over one
  channel of capacity 0 or 1; the first line runs one of six programs
  (call then send, send then call, hold{call} then send, send then
  hold{call, call}, hold{hold{call}} then send, or send twice), the second one
  of five (call then receive, receive then call, hold{call} then receive,
  receive then hold{call}, or receive); the worker does nothing or sleeps.
- **The mutants, 218,258 states,** below.

Two configurations predate S2's fix: the held body whose tasks call the
held handle, and the service opened in a held body whose worker captures the
handle. Both pass, since the bound worker serves such calls in turn; the
fault S2 found is in data, not in waiting, and the rule now refuses both.

**Rule mutants.** Each is a program a clause refuses; each hangs.

| Mutant | Smallest stuck program | Fails |
| --- | --- | --- |
| H's channel clause (E1) | a stream line holds S (one worker) and sends `rows` (capacity 0) in the body; the other line calls S, then receives | P-cycle, 669 states |
| H's service clause (E3) | T opened in S's body, T's worker calls S; B(T) holds S and calls T in the body | P-cycle, 160 |
| H's `Requests` clause | S1 opened in S2's body; S1's worker, serving B(S1)'s first call, holds S2 and receives in the body; B(S1) then calls S2 | P-cycle, 182 |
| H's scoped clause | B(S) holds S (one worker) and calls the pool handle in the body, as a captured plain scoped callable may | P-cycle, 18 |
| W's channel clause (E2b) | S's worker receives `c`, a channel of block X; one line calls S, then sends `d`; the other receives `d`, then sends `c` | P-cycle, 109 |
| holds not reentrant | a held body holds its handle again, one worker | P-cycle, 18 |
| the body on the opener's task | E2a with B(S) run by its opener | P-inest, 40 |

**Runtime mutants.**

| Mutant | Fails |
| --- | --- |
| the release delivered after queued calls | P-release: the worker takes a pool request first (1,384 states) |
| idle workers recorded as moving (E2a) | P-stuck: E2a hangs where C3 ends the channels (268) |
| a call recorded as parked on the workers | P-exit: a false knot at the call itself, which `region.brp` does not evaluate (20); P-exact would show it too |
| the end not waking idle workers | P-cycle: a worker idle forever (4,270) |
| a detached call's slot written by a late answer | P-once (8,447) |
| no "no worker left" rule (E6) | P-cycle: B(S) waits for a worker forever (11) |

Revision 1 also listed "a bound worker's waker left as B(S)". It passes in
both bound-idle configurations, with the same outcomes, so the narrowing it
tested does nothing, and this revision drops it ("The detector", m1).

**The delta check.** `delta.py` subclasses the model, unchanged, with its
configurations in `delta_run.py`; rerun with `python3 -I delta_run.py
[s1|d4|mutants|base|NAME]`, raw results in `d4.txt`, `delta_*.txt` and
`delta_base.txt`. It adds a body receiving on its opener's `Requests` (S1),
every idle record's waker as B(S) (m1), D4's holder test, and two
properties: **P-serial**, no held call served for one task while another has
a savepoint open on the same handle unless the first runs under the second
(E5's fault), and **P-refuse**, D4 never refuses a task whose use is serial
with the holder.

| Group | Programs | States | Result |
| --- | ---: | ---: | --- |
| S1: a body receiving and answering for its opener's worker, unanswered, bound by a hold, cancelled, in a channel block's knot natural and deadlocked | 8 | 705,785 | all pass |
| D4: the helper example on one and two workers, the holder cancelled, the release hand-off, a service opened in a held body, and its body holding again | 12 | 855,853 | pass with `acts_for` walked along the chain; with the holder compared to the task alone, 2 false refusals (M-D1) |
| mutants | 4 | 63,772 | each fails |
| the 25 configurations above under the revised runtime | 25 | 1,593,947 | no hang; `service_in_held_body` failed P-refuse before M-D1 |

Without D4, P-serial fails in 19 steps: a queued held call from one task is
served while another task's savepoint is open.

| Delta mutant | Fails |
| --- | --- |
| a wake sent to the worker instead of its receiving task (`receiver_is_worker`) | at once: a wake of a worker that is not waiting (10 steps) |
| the cancel walk treating the receiving task as the worker (`walk_casts`) | P-once in both cancel configurations: the body woken twice |
| the holder compared to the task alone, as revision 2 wrote it | P-refuse: B(T) of a service opened in a held body refused (`service_in_held_body`, 17 steps) |
| `acts_for` followed one step instead of the whole chain | P-refuse: U's body refused when B(T) is the holder (`d4_body_holds`, 15 steps) |

**What neither run models,** each with what covers it, is in "Risks".

## The C runtime

### Beside the channel core, not on it

A service is runtime C, as a channel is, so the cancel walk and the detector
read its waiters directly. It sits beside the channel core in
`src/common/codegen/runtime/service.brp` (`SERVICE_HEADER_RUNTIME` before
`SCHEDULER_RUNTIME`, `SERVICE_RUNTIME` after it), emitted only by a program
whose types name a `Service` or `Requests`. It shares the channel core's lock
shards, wait claims and wake protocol, but not its queues: a channel waiter
(`channel.brp:79`) carries a channel, a race commit and a value pointer, and a
channel's ends and abandonment are counted by its block's lines
(`channel.brp:92`). A service needs a reply slot per call, a binding per
hold, a release per worker and an idle list. Sharing the waiter would add
those to every send and receive and branches to the channel's hot path; a
queue of its own costs about forty lines. `serve`'s places queue
(`blorp/src/common/codegen/runtime/tcp.brp:697`) is the precedent for a
fragment that keeps its own queue.

### Structs

```c
/* What a service needs of its two types, one per (q, a) instance: emit's storage operations, NULL where a type has no
   count. */
struct blorp_service_type {
    size_t request_size,answer_size;
    void (*retain_request)(const void *value);
    void (*release_request)(void *value);
    void (*retain_answer)(const void *value);
};
/* A Service value: the pool's, in its service, or a hold's, in the holder's frame. Lent, so never counted. */
enum blorp_handle_kind {BLORP_HANDLE_POOL,BLORP_HANDLE_HELD,BLORP_HANDLE_EMPTY};
struct blorp_service_handle {
    struct blorp_service *service;
    enum blorp_handle_kind kind;
    struct blorp_worker *bound;          /* HELD only: the worker this hold keeps */
};
/* A call, or a hold waiting for a worker, on its task's fiber stack. Linked, unlinked and claimed only under its
   service's lock; its task stays parked, so its frame stays alive, until a claim ends its wait. */
enum blorp_call_state {BLORP_CALL_WAITING,BLORP_CALL_TAKEN,BLORP_CALL_ANSWERED,BLORP_CALL_UNANSWERED};
struct blorp_call {
    struct blorp_call *next,*previous;
    struct blorp_call_queue *queue;      /* where it is linked, or NULL */
    struct blorp_service *service;       /* set by call and hold: the cancel walk takes its shard */
    struct blorp_worker *worker;         /* set when a worker takes it: the walk detaches it from that worker */
    struct blorp_task *task;
    uint64_t generation;                 /* its task's wait */
    const void *request;                 /* a call's, borrowed until a worker copies it; NULL for a hold */
    void *answer;                        /* a call's slot; a hold's is the handle it is given */
    enum blorp_call_state state;
};
struct blorp_call_queue {struct blorp_call *head,*tail;};
/* One worker, in the storage blorp_service_open allocates. Its address is its Requests value. */
struct blorp_worker {
    struct blorp_task task;              /* its own task, which runs `worker` */
    struct blorp_service *service;
    struct blorp_task *receiver;         /* the task parked in its receive: its own, or a task it joins, such as the body
                                            of a service it opened (S1); NULL while none is */
    struct blorp_call *current;          /* the call it took and has not answered, or NULL */
    struct blorp_task *holder;           /* the task holding it, or NULL */
    struct blorp_call_queue held_calls;  /* calls on its hold's handle waiting for it */
    unsigned char *release;              /* request_size bytes in the same allocation */
    int release_waiting;                 /* a release is in `release`, to be received before anything else */
    void *slot;                          /* non-NULL exactly while it waits in receive: where a request goes */
    uint64_t generation;                 /* its receive's wait */
    struct blorp_worker *idle_next;      /* in its service's idle list, while unbound and waiting */
    int finished;
};
/* In with_service's frame, which outlives the body's task and every worker. */
struct blorp_service {
    const struct blorp_service_type *type;
    struct blorp_scope scope;            /* B(S) and the workers */
    struct blorp_task body;
    struct blorp_service_handle pool;
    struct blorp_worker *workers;        /* one allocation at open, freed at close */
    size_t worker_count,unfinished_workers;
    struct blorp_worker *idle;           /* unbound workers waiting in receive */
    struct blorp_call_queue waiting;     /* calls and holds waiting for a free worker, first in, first out */
    int ended;                           /* B(S) has returned */
    const struct blorp_site *site;       /* the with_service call, for a deadlock report; NULL without a channel block */
};
```

`struct blorp_task` (`scheduler.brp:92`) gains, under
`BLORP_SERVICE_RUNTIME`, `struct blorp_call *service_call`, read while its
wait is the new `BLORP_TASK_WAIT_CALL`, and `struct blorp_worker
*service_worker`, read while it is the new `BLORP_TASK_WAIT_REQUEST`. The
receiving task need not be the worker's own: `with_service`'s body may
receive on a `Requests` its opener captured ("Classes of lent value"), so the
walk reads `service_worker` and never casts a task to a worker, and the idle
record is written for the receiving task. The wait enum (`scheduler.brp:63`)
gains both kinds, and the switch in `blorp_task_cancel_locked`, the cancel's
end-wait (`scheduler.brp:907`, switch at `:914`), which has no default, gains
their cases, so `-Wswitch` finds it.

**Allocation.** One per `with_service`: the workers and their release
buffers. A call allocates nothing: its record is on the caller's stack, its
request is borrowed until the worker's `receive` copies it into the worker's
own slot, and its answer is copied into the caller's slot.

### Locks

Every field of a service, its workers and its queued calls is guarded by
one lock: the block-lock shard (`blorp_block_locks`, level 8 in
`scheduler.brp:24`) keyed by the service's region when its scope has one,
else by the service. In a region that is the region's lock, so a record
changes in the section that changes the state, as the detector requires. A
service operation holds only that shard, never with another level-8 lock.

A call always parks, to wait for its answer, so it takes its task lock
(level 7) and then the shard, as a channel park does, and writes its wait
under both. It checks for a cancel again once it holds both, as
`blorp_channel_park` does (`channel.brp:297`): the cancel walk marks a task
before it takes the task's lock, so a mark that lands between the first check
and `blorp_task_lock` finds no wait to end, and a call that did not look
again would queue or hand off and park uncancelled. A hold that queues, and
`receive`'s parking section, check again in the same place. A worker's
`receive` that would park takes both locks, after one try under the shard
alone, and in the parking section it reruns the whole of
`receive` (an unanswered call, a release, a held call, the pool, the end),
not only the link onto the idle list: a call, a release or the end can
arrive between the two sections, and a worker that only linked would park
idle with work waiting. The cancel walk takes the task lock, then
`call->service`'s shard, or for a receiving task its worker's service's,
which is the one leaf it may take (`scheduler.brp:905`). A wake is
claimed under the shard with the fiber's wait word and made ready after the
locks are released. Nothing in this fragment takes the tree lock (level 6)
except the scope's start and wait, which already do. The lock-order comment
names services beside channels.

### Operations

**A call,** in outline:

```c
int blorp_service_call(struct blorp_service_handle *handle,const void *request,void *answer){
struct blorp_task *const self=blorp_task_running;            /* never NULL: every caller is under B(S), a fiber */
if(blorp_task_cancelled(self)||handle->kind==BLORP_HANDLE_EMPTY){blorp_task_yield(self);return 0;}
struct blorp_service *const service=handle->service;
struct blorp_call call={.service=service,.task=self,.request=request,.answer=answer,.state=BLORP_CALL_WAITING};
blorp_task_lock(self);                                        /* level 7: the park writes self->wait */
blorp_service_lock(service);                                  /* level 8: the region's shard in a region */
if(blorp_task_cancelled(self)){blorp_service_unlock(service);blorp_task_unlock(self);return 0;}  /* again: a cancel marked
                                                     after the first check saw no wait to end (blorp_channel_park) */
struct blorp_worker *worker=NULL;
if(handle->kind==BLORP_HANDLE_HELD){
    worker=handle->bound;
    if(worker->finished||!blorp_service_holds(self,worker)){blorp_service_unlock(service);blorp_task_unlock(self);return 0;}  /* D4 */
    if(worker->slot==NULL||worker->current!=NULL||worker->release_waiting){blorp_call_link(&worker->held_calls,&call);worker=NULL;}
}else{
    if(service->unfinished_workers==0){blorp_service_unlock(service);blorp_task_unlock(self);return 0;}
    worker=blorp_service_take_idle(service);                  /* NULL when none waits */
    if(worker==NULL)blorp_call_link(&service->waiting,&call);
}
struct blorp_task *const woken=worker!=NULL?blorp_worker_hand(worker,&call):NULL;  /* copies and retains the request,
                                         sets current and call.worker, claims the receiver's wait; moves its record */
return blorp_service_park(self,&call,woken);                  /* arms the wait, unlocks both, wakes `woken`, parks;
                                                                 1 exactly when call.state is ANSWERED */
}
```

- **`answer`** takes the shard. With `current` NULL it drops the reply.
  Otherwise it copies and retains the reply into the call's slot, sets the
  state to `ANSWERED`, clears `current`, claims the caller's wait and wakes
  it after unlocking.
- **`receive`** takes the shard, and records its task as the worker's
  `receiver` and the worker as the task's `service_worker` while it waits. A call still in `current` is unanswered:
  its state becomes `UNANSWERED` and its caller wakes with `None`. Then, in
  order: a waiting release is moved into the slot (1, with no `current`); a
  bound worker takes the head of `held_calls`, or parks; an unbound worker
  takes the head of `waiting` (a call is taken; a hold binds the worker to
  its task, gives it the handle, wakes it, and the worker parks bound), or
  gives 0 once the service has ended, or parks on the idle list.
- **`hold`** on a held handle returns that handle and does nothing more
  (reentrance) when `blorp_service_holds` says this task holds the bound
  worker, and an empty handle otherwise (D4); on an empty handle it returns
  that handle. It reads `holder` under the shard, as `call` does; the field
  is also stable for any task that can reach the handle, since it is written
  before the body starts and cleared after the body has joined every task it
  started.
- **Who holds** is the task or a task it acts for. `struct blorp_task`
  gains, under `BLORP_SERVICE_RUNTIME`, `struct blorp_task *acts_for`, which
  `blorp_service_start` sets to the opener for B(S) and which is NULL for
  every other task. The test walks the whole chain, since a body may open a
  service inside a service's body:

  ```c
  static int blorp_service_holds(const struct blorp_task *self,const struct blorp_worker *worker){
  for(const struct blorp_task *task=self;task!=NULL;task=task->acts_for)if(task==worker->holder)return 1;
  return 0;                                    /* B(S) acts for its opener, which only joins while it runs (S1's argument) */
  }
  ```
  On the pool handle it binds an idle worker, or queues and parks; it fills the handle in its own frame `HELD`, or `EMPTY` when no
  worker is left or it was cancelled while waiting. The body then runs on the
  holder's task.
- **The release,** after the body returns however it ended, is done only by
  the hold that bound the worker. It clears `holder`; a finished worker's
  release is dropped; a worker waiting in `receive` gets the release in its
  slot and wakes; any other has it copied into `release` with
  `release_waiting` set. The holder does not wait for the worker.
- **A worker's finish,** run by its trampoline after its function returns
  and before the scheduler's own finish, marks it finished, wakes its
  `current` call and every held call with `None`, drops a waiting release,
  and counts down `unfinished_workers`. At zero it wakes every queued call
  with `None` and every queued hold with an empty handle.
- **The end,** run by B(S)'s trampoline after the body returns, sets
  `ended` and wakes every idle worker, whose `receive` gives 0. No call or
  hold can be queued then: every caller is under B(S) (L1), and B(S) has
  joined them. A queued one is a broken invariant, which stops the program as
  `blorp_scheduler_broken` does.
- **Open, start and close.** `blorp_service_open` allocates the workers
  (a negative count is 0); `blorp_service_start` starts B(S)'s task first and
  then each worker's, so that a worker that parks idle always has a recorded
  waker; the opener joins the scope with `blorp_scope_wait`; and
  `blorp_service_close` frees the workers.

### Cancellation at every point

| Who | Where | Outcome |
| --- | --- | --- |
| caller | already cancelled at the call, or marked before it holds its locks | yields once; `None`; nothing delivered (the check before the locks, or the one under them) |
| caller | queued for a free worker | the walk, under `call->service`'s shard, unlinks it from `call->queue`; `None`; nothing delivered |
| caller | taken, answer pending | the walk, under `call->service`'s shard, detaches it from `call->worker`: `current` cleared, `None`; the worker's `answer` drops the reply |
| caller | answered before the walk's claim | the answer's claim won: `Some(answer)` |
| holder | marked before it holds its locks | the check under them: the body runs with an empty handle; no release |
| holder | queued for a free worker | unlinked; the body runs with an empty handle; no release |
| holder | in the body | its calls give `None` from then; the body returns; the release is sent (E4) |
| worker, or a task receiving for it | waiting in `receive`, bound or not | found through `service_worker`; unlinked; `receive` gives `None` to the receiving task |
| worker | busy | its waits end as their own rules say; an `answer` still reaches a caller that waits |

The answer and the detach are each one section under the shard, so whichever
comes first decides, and the slot is written at most once.

## The detector

### What a service's tasks record

A service's scope takes its region from its opener, as every scope does
(`scheduler.brp:143`, `region`). So a service opened by a task of a channel
block's region records its B(S) and its workers there; one opened outside
every region records nothing, and neither do its callers.

| Task | Its record, in a region |
| --- | --- |
| a caller waiting for a free worker or an answer | moving (the claim) |
| a holder waiting for a free worker | moving |
| a worker serving a request | moving |
| a worker waiting in `receive` with nothing queued for it, bound or not, or a task receiving for it (S1) | parked, **idle**, with B(S) as its waker: only a task under B(S) can give it work |
| B(S) and any holder | whatever their own waits are |
| the opener of `with_service` | joining S's scope, as any opener |

`enum blorp_record_state` (`region.brp:29`) gains `BLORP_RECORD_IDLE`, and
`union blorp_record_wait` its waker, a task standing for its subtree. A wait
part (`region.brp:224`) gains `BLORP_PART_TASK`:

```c
enum blorp_record_state {
    /* ... the six states of region.brp:29 ... */
    BLORP_RECORD_IDLE      /* a task parked in a worker's receive with nothing queued for it: wait.task is B(S), the
                              one subtree whose tasks can give it work */
};
union blorp_record_wait {
    struct {struct blorp_channel *channel;const struct blorp_site *site;} channel;
    struct blorp_scope *scope;
    struct blorp_race *race;
    struct blorp_task *task;                                     /* IDLE */
};
```

**Exact, not approximate.** An unbound worker waits for a call or a hold,
which only a task under B(S) can make (L1), or for the end, which B(S)'s
finish makes; a task under B(S) that makes neither can still end the wait
by finishing, since B(S) finishes only after it. That is the same argument
that makes "any unfinished task under the writer line" exact for a receive
(the streams plan, "Who can end a wait").

**A bound worker's waker is B(S) too.** Revision 1 narrowed it to the
holder at binding, since only the holder can make a held call or the
release. The model shows the narrowing changes no outcome (its mutant passes
in both bound-idle configurations, 71,467 and 131,195 states), and the
reason is structural. The holder is under B(S), so by I-Nest B(S) is the
holder or joins a scope over it. Every edge into the idle worker comes from
a task that also reaches the holder, or from the join on S's scope, which
reaches the holder through B(S); so a mover under B(S) but outside the
holder already moves everything that waits on the worker. And the holder's
body never waits on the worker through a record, since held calls are
moving, so the worker is never in one component with the holder. Dropping
it removes the binding event, the per-holder list of bound idle workers,
activation's second admission and half of the finish exit's new case: about
30 lines of landing 2.

**Why the body is its own task.** If B(S) ran on the opener, as `body` would
in a plain call, the opener would park on its body's channels with the
workers under it, which breaks I-Nest, the invariant that a parked task's
only recorded tasks are those of the scope it waits on
(`region.brp:160`); the search's collapse of a subtree to its waited scope
rests on it. With B(S) a task of S's scope, the opener only joins.

### The events that write records

Each is under the service's lock, which in a region is the region's:
- **An idle park** records `IDLE` with its waker and evaluates, with the
  park's exits.
- **A hand-over** to an idle worker, a held call to a bound idle worker, a
  release into a waiting worker, and the end move the record of the task in
  the worker's receive, `worker->receiver`.
- **A worker's finish** is any task's finish. **The end** moves every idle
  record before B(S)'s finish is recorded, so no idle worker is ever
  recorded with a finished waker.
- **The cancel walk** moves an idle worker's record in the section that marks
  it, as `blorp_record_cancelled` does today.

### The evaluation

- **Activation** (`region.brp:332`, `blorp_region_activate`) walks up from a
  task that joins M. At a node that is some B(S), it admits S's idle
  records. An idle record gains a pointer to the service of the worker it
  receives for (S, even when B(T) receives for one of S's workers), under the
  region's lock.
- **Which task is a B(S).** B(S)'s record gains `serves`, the service whose
  body it runs. `blorp_scope_add` zeroes a task and records it inside its own
  section, so `blorp_service_start` writes `serves` in a section of its own
  under the region's lock, after B(S)'s start and before any worker's, so
  every idle record has a marked waker. About 5 lines; landing 0's prototype
  did this.
- **Which records are S's idle ones.** Activation walks S's workers and
  admits each `worker->receiver` whose record is idle, rather than keeping a
  list. `service->idle` holds only unbound workers, so a list of every idle
  record, bound or not, would need its own link and an update at every idle
  park, hand-over and release: the hot path, for the benefit of an
  evaluation that runs only at a park in a region. The walk costs
  O(workers) per activation that reaches a B(S), with the worker count fixed
  at `with_service` and the workers in one allocation. Landing 0's
  prototype walks them.
- **The search** (`region.brp:407`, `blorp_region_next_successor`) gives an
  idle worker's waker as its one successor, skipped once finished.
- **The park's exits** (`region.brp:279`, `region.brp:356`) test the waker's
  counts, as for a scope part. The forward exit's argument, that a bottom
  component holding the parker holds each of its wakers, holds for a task
  part as for a line, since the search reaches every unfinished task under
  the waker; the model confirms it with activation's admission at B(S)
  (P-exit).
- **The finish's exit** (`region.brp:385`) gains one case: when the
  finisher is a B(S), its idle records were moved by the end, before the
  finish.
- **The two outcomes.** An idle part names no channel, so
  `blorp_component_block` (`region.brp:455`) skips it as it skips a join. A
  cycle through an idle worker always holds a channel wait, since B(S) and a
  holder reach a worker only through a channel of the line around S. E2a's
  configuration is then a component of receives, joins and idle waits: the
  natural end, as C3 says.
- **A deadlock's cancel of an idle parker.** `blorp_region_cancel_self`
  (`region.brp:706`) gains an `IDLE` case. When a deadlock's component holds
  the parker and the parker is idle, the walk skips it, since it is running
  the evaluation. Moving its record, as the join case does, would leave it
  parked for good: a join ends once the tasks under it are cancelled, but an
  idle receive has none. So the case ends the receive itself, as the channel
  case does: it unlinks the worker from the idle list and wakes the
  receiving task with nothing, so `receive` gives `None`. `-Wswitch` finds the
  case; landing 0's prototype only moved the record, which no workload
  reached.
- **The report** names idle workers by the `with_service` site:
  `  PATH:LINE:COLUMN in FUNCTION: 2 workers wait for a call`, grouped as
  the report's other entries are.

### What the oracle must cover

The probe's oracle compares every record set with knots found by trying
every subset. It gains the idle state with B(S) as waker, and record sets
with: a service inside the region, idle workers unbound and bound; a body
receiving on its opener's `Requests` (S1); a holder
parked on a join or a channel of its own body; a caller moving in a call; a
knot through an idle worker (E2a, the natural end); a deadlock whose
component holds idle workers (the report); a bound idle worker whose holder
is in a knot (a hanger-on); and two services, one opened in the other's
body. Its event modes gain an idle park that completes a knot, the end
followed by B(S)'s finish, and a release that moves a worker. A binding writes
no record, so it has no mode. The probe gains a mode in which a worker's
idle park completes a deadlock, the first send of a knot made of a line's
send and B(S)'s join over an idle worker, so that the component holds the
idle parker and `blorp_region_cancel_self` takes its `IDLE` case; the mode
passes when the worker's `receive` gives `None` and the block gives `Err`.

## The design, by phase

### Syntax

`grammar.ebnf:743` becomes:

```ebnf
(* scoped and held are declaration-parameter promises; checking requires a callable type
   and rejects trait requirement promises. held implies scoped, and also limits what the
   closure may capture (rule H). held is a contextual word, not a reserved one: it is the
   promise only after a parameter's colon and only when the next token starts a
   function_type, `(` or `pure`. Anywhere else, `held` is an ordinary name, including a type
   parameter: func f[held](value: held). *)
parameter        = ( value_name | "_" ) spaces ":" spaces [ ( "scoped" | "held" ) spaces ] type_annotation ;
```

and `held` joins the grammar's list of words that "are names in the host
too" (`grammar.ebnf:24`), beside `fixed`. The lookahead is what makes the
word safe: a named type is never followed by `(` in a parameter list, so
`value: held` is a parameter of type `held` and `body: held (Database) -> t`
is a promise. It must not be reserved, since the library already has a
function named `held` (`blorp/standard_library/_big_numbers.brp:41`).

`ParsedParameter.scoped_qualifier: Option[Span]` (`syntax.brp:385`, 11 uses
across parse, assemble, check and format) becomes the written promise:

```blorp
-- A callable parameter's written promise about what its argument may capture.
union CallablePromise:
    ScopedPromise(Span)
    HeldPromise(Span)
```

`held` is a seeded word beside `fixed_word` (`names.brp:179`), and
`parse.brp:5276` tests `at_word(held_word)` with the one-token lookahead
where it tests `at_keyword(ScopedKeyword)`. Two diagnostics are new, and the
trait requirement refusal names `held` as it names `scoped`:

```text
error: `held` applies only to a declared function parameter
help: write it before the parameter's callable type, as in body: held (Database) -> Void
```

for `held (` or `held pure` where a type begins (a result, a field, a
lambda's parameter, a nested type), as `consume_type` refuses `scoped`; and

```text
error: `held` already includes `scoped`
help: write held alone, as in body: held (Database) -> Void
```

for `scoped held (...)` and `held scoped (...)`.

The formatter prints the promise it parsed, once, with one space before the
type. The language server colours the word from the parsed `HeldPromise`,
not the token, as it must for any contextual word; completion offers `held`
beside `scoped` after a parameter's colon, a case of its own since
`completion.brp:263` lists reserved words only; and hover on a `held`
parameter shows the README's sentence: `held means scoped, and more: the
callable runs while a worker is kept, so it may use only plain values,
resources and other held callables`. `for request in requests:` needs no
syntax.

### Load and namespace

- **The module's home.** `assemble.brp:473` resolves `channel_home`; a
  `service_home` follows it, read by namespace and by check's designation.
  An `http_server_home` follows `tcp_home`
  (`assemble.brp:476`), read only by the designation.
- **Heads.** `TypeHead` (`namespace.brp:95`) gains
  `ServiceEndHead(ServiceSide)` for `Service` and `Requests`, accepted only
  in the service home, as `ChannelEndHead` is in the channel home.
- **The operations.** `RuntimeOperation` (`builtins.brp:350`) gains
  `ServiceCall(ServiceOperation[variant], ServiceTypes[element])`, with
  `ServiceOperation` = `WithService`, `CallService(DesignatedOption)`,
  `HoldService`, `ReceiveRequest(DesignatedOption)` and `AnswerRequest`,
  which gives `Void`, beside `ChannelCall`
  (`builtins.brp:390`). The permission model's exhaustive match
  (`permission/model.brp:937`) gains their flows: `with_service`'s worker and
  body, and `hold`'s body, invoked as `accept_each`'s handler is
  (`permission/model.brp:925`); `call`, `receive` and `answer` need no
  permission.

### Check

- **The type.** `TypeRef` (`model.brp:147`) gains
  `ServiceEndType(ServiceSide, TypeRef, TypeRef)` beside `ChannelEndType`,
  with 6e1's audit of every `TypeRef`, `InferenceType` and `TypeHead` match as
  the model. 6e1 added `ChannelEndType` in 853 production lines.
- **Lent.** `as_resource` (`resource_types.brp:60`) gives
  `ServiceEnd(side, request, answer)`, so every loan rule applies with
  today's wording: never a result, field, `var`, constant or type argument;
  never a parameter of a pure function; a closure that captures one is
  scoped. `render.brp:5953` gains the misused-service rendering, naming "the
  service Service[Query, Reply]".
- **Captures.** `ClosureRunner` gains `ServiceTask`; `CapturedKind`
  (`errors.brp:251`) gains `CapturedService`, `CapturedRequests` and
  `CapturedHeldHandle`; `TaskRule` (`errors.brp:732`) gains `TaskRequests`,
  rendered `requests is a worker's requests, so a concurrent task cannot use
  it` / `receive and answer in the worker's own task`, and `TaskHeldHandle`
  and `TaskHeldCallable`, rendered as H's last two rows. `captured_kind` and
  the task rule in `admit_closure` (`resource_scopes.brp:657`) read the class
  table.
- **W, H, the servers and the wrapper,** as "The rules" says: the
  per-parameter designation, `BindingLoan`, `admit_held_body`, the
  service-wrapper index, the wrapper's storage help, and the declaration rule
  in `plain_annotation`'s caller for resource unions.
- **The wrapper's `match`.** `start_match` (`bodies.brp:642`) refuses a
  channel end as a scrutinee and checks a resource's module
  (`bodies.brp:676`). A wrapper's arm binds a `MatchCapture` of a lent type,
  which the admission seeds as it seeds a lent parameter.
- **The operations** resolve to declared targets with builtin bodies, as
  `channel.send` does, so a pure caller gets today's message.
- **The loop.** `CheckedIteration` gains `RequestsIteration`, beside
  `ChannelReceiverIteration` (`model.brp:2020`), and, as 6g2's follow-up
  fixed for a receiving loop, it records an impure call on its task.

### Specialize, own, verify and emit

- **Specialize:** `ServiceEndType` becomes concrete; each operation becomes
  a runtime call naming its `(q, a)` instance; `with_service`'s worker and
  body, and `hold`'s body, become direct or closure callbacks as
  `mapped_callback` and `simulated_body` make them today
  (`specialize.brp:6677`).
- **Own:** a `Service` and a `Requests` are lent pointers, never counted.
  `call` borrows its request, and the runtime retains its own copy when a
  worker takes it; a received request and an answer are their receiver's;
  `answer` borrows its reply; `hold` borrows its release value until the
  release copies it.
- **Verify:** both are unmanaged pointers; `with_service`'s callables take a
  `Requests` and a `Service` of one instance; a wrapper's erased payload is a
  pointer.
- **Emit:** a `struct blorp_service_type` per instance; `Service` is
  `struct blorp_service_handle *` and `Requests` is `struct blorp_worker *`;
  a wrapper is erased to its payload, as every union of one variant is;
  `RequestsIteration` is a loop that leaves on 0. In a program with a channel
  block each `with_service` passes a static site; elsewhere `NULL`.

`with_service(SETTINGS.workers, worker, body)` emits, for a body of result
type `t` (names illustrative):

```c
struct blorp_service service_12;
struct blorp_service_job_12 job_12={.environment=environment_12};   /* what the worker and body borrow, and t's slot */
blorp_service_open(&service_12,&blorp_service_type_3,workers_12,NULL);
blorp_service_start(&service_12,blorp_service_body_12,blorp_service_worker_12,&job_12);  /* B(S) first, then workers */
blorp_scope_wait(&service_12.scope);
blorp_service_close(&service_12);
result_12=job_12.result;
```

`service.call(Ping)` emits, with the `Option` built from the flag as
`receive`'s is:

```c
struct blorp_u_9 answer_4;                                  /* a's C type: Reply */
const int answered_4=blorp_service_call(service_7,&request_3,&answer_4);
```

Emit tests read this C for both forms, and for `hold`'s
`blorp_service_hold` before its body and `blorp_service_release` after it on
every path.

### New types and targets

| Name | Phase | Producer | Consumers |
| --- | --- | --- | --- |
| `CallablePromise` | syntax | parse | check, format, language server |
| `service_home`, `ServiceEndHead`, `ServiceCall` | load, namespace | assembly, builtins | check, specialize, permissions |
| `ServiceEndType`, `ServiceSide` | check | type resolution | every `TypeRef` match; specialize |
| `LentType.ServiceEnd`, `CapturedService`, `CapturedRequests`, `CapturedHeldHandle`, `TaskRequests`, `TaskHeldHandle`, `TaskHeldCallable` | check | `resource_types.brp`, the admission | the loan rules; render |
| `ServiceTask`, `DesignatedFunctions.service_tasks` | check | `designated_functions` | the admission |
| `BindingLoan`, the held-body refusals | check | the admission | render |
| the service-wrapper index | check | the checked unions | the admission |
| `RequestsIteration` | check | `resolve_for` | permissions, recursion, specialize, lower |
| `blorp_service*`, `blorp_worker`, `blorp_call`, the two wait kinds | C | emit; the service core | the scheduler; the detector |
| `BLORP_RECORD_IDLE`, `BLORP_PART_TASK` | C | the service core | the detector; the report |
| `service.brp` | library | the home | users and packages |
| `serve_http`, `serve_http_at`, `http_server_home` (D3) | library, load | `network/http_server`, assembly | users; the designation |

## Tests

### How the tests are shaped

As landing 6's were: few native programs, each with many cases; rules in
the check suites, compiled to no C; the runtime in one C probe run in many
modes and under ThreadSanitizer.

- **One new program,** `fixtures/services/services.brp`, created by landing 3
  and grown by 4 to 6. Each case prints one line and flushes it. It runs with
  `BLORP_THREADS` unset, 1, 4 and 8, each run printing the same stdout, with
  a balanced strict leak check.
- **Rows added to existing programs:** `nesting.brp` gains a service in and
  around each concurrency form; `channels.brp` gains the detector's service
  cases; the network suite's HTTP server fixture
  (`test/test_compile/fixtures/network/http_server.brp`) gains one case of
  `serve_http` answers calling a service over loopback.
- **Output never depends on scheduling:** sums, counts, sorted lists, or a
  report whose knot every schedule reaches; order-sensitive cases run under
  `simulate` with several seeds.
- **Compile ceilings** are each program's measured allocations plus 15%, as
  the concurrency suite's are.

### `services.brp`

| Case | What it checks |
| --- | --- |
| a pool of 4 over 1,000 calls from 16 tasks | every call answered once; the sum exact |
| one worker, 100 calls | first in, first out under `simulate`, seeds 1 to 5 |
| a hold of 10 calls among 100 plain calls | the held calls all reach the bound worker, in order |
| a nested hold through a helper | one worker; one release |
| a holder cancelled mid-body by a losing `first:` branch | the worker receives the release before the next call (E4) |
| a caller cancelled while its request is taken | `None`; the worker's `answer` drops the reply, released once |
| a worker that receives again without answering | that caller gets `None` |
| workers that all finish at once; zero workers; a negative count | every call `None`; a hold's body sees `None` (E6) |
| the end | each worker's after-loop step runs once; `with_service` returns |
| a worker of an inner service calling an outer one | answers flow through both |
| a hold body that passes its handle to a helper whose `concurrent:` tasks call it (D4) | each task's call gives `None`; the holder's own calls are answered; the release follows |
| a transaction whose body opens a `with_service` whose body calls the handle and holds it again (M-D1) | every call answered; one release |
| a worker that opens an inner service whose body receives and answers the worker's `Requests` (S1) | every call answered; the end reached |
| managed requests and answers | each released once |
| a package-shaped wrapper (landing 6) | `with_database`, `transaction` and a handler-shaped task over a stand-in session |

### Rows in existing programs

| Program | Rows |
| --- | --- |
| `nesting.brp` | a service in a stream line and a channel line; `concurrently` callbacks and `concurrent:` tasks calling a service; `simulate` around a service; a call in a losing `first:` branch; a service's body holding a stream block |
| `channels.brp` | E2a: the natural end through idle workers, `ok`; a deadlock whose knot holds idle workers, with the report's exact text; a caller in a channel line waiting on a busy worker, `ok`; a holder whose body's inner channel block knots, the inner `Err` |
| the HTTP server fixture | 32 loopback clients, each `serve_http` answer calling one service; every response correct |

### The component suites

- **check:** `services.test.brp` in
  `test/test_common/test_analysis/test_check/`: the types and their loan
  rules; every row of W, H, the servers' handlers and the wrapper, accepted
  and refused, with message, help and span; `held` forwarding;
  `RequestsIteration`; the wrapper's storage help; and the `first:` race
  admitting `serve_http` as it admits `serve`
  (`first_resources.test.brp:313`, which today races `http_handler`).
- **parse, format and the language server:** `held` as a promise and as an
  ordinary name (`held = 5`, `func(held: Database)`, `func f[held](value:
  held)`), both new diagnostics, its formatting, its token and its
  completion.

### The runtime probe

`service_probe.brp` and `service_suite.test.brp` in
`test/test_common/test_codegen/test_runtime/`, each mode a `test`, and
`service_tsan.test.brp`, the same probe under ThreadSanitizer at 2 to 8
carriers:
- **calls:** hand-over to an idle worker; queueing; first in, first out;
  answer once; receive without answering; answer with no caller; a call or
  hand-over landing between `receive`'s two sections (m2);
- **holds:** bind, held calls, reentrance, the release to a waiting worker
  and to a busy one, the release first; a call and a hold on a held handle
  from a task other than the holder (D4), and from a service's body opened
  by the holder, one and two services deep (`acts_for`);
- **foreign receive:** a task other than the worker parked in its
  `receive`, cancelled and woken (S1);
- **cancel:** each row of the cancellation table, with the injected-stall
  wrappers `AGENTS.md`'s C exception allows to force each interleaving;
- **finish and end:** a worker's finish with a taken call, a bound finish,
  the last finish waking calls and holds, the end waking idle workers;
- **the detector** (landing 2), in the channel probe's region modes: the
  oracle's new record sets and event modes;
- **under ThreadSanitizer:** a call storm from 64 tasks on 8 workers, answers
  racing cancels, and releases racing held calls.

## The landing sequence

**This plan lands with landing 1,** in the same commit as its first
production change, with its entry in `docs/NEXT.md`; there is no record-only
commit. Each later landing updates its status here and in `docs/NEXT.md` in
its own commit.

**Calibration.** Landing 6's sketches ran at about 1.65× for production and
1.6× for tests (6e2's 2.25× and 6c's 0.63× the extremes). Every ceiling below
is raw × 1.65 for production and raw × 1.6 for tests, rounded up to 5, and is
an estimate from uncompiled sketches: exceeding one triggers a growth audit
(root `AGENTS.md`). The raw figures were sized against the code named in
each landing.

**Self-compile ceilings** (`scripts/self-compile-cost`, fixed-input row):
allocations and peak heap +0.01%, instructions ±0.15%, except landing 3,
which adds a `TypeRef` variant to every phase as 6e1 did (±0.5%, measured
+0.19% for 6e1), and landing 4, which changes a parsed parameter (±0.3%). The
compiler imports `service` nowhere.

**E2E ceilings.** Every fixture compiled by the base and the candidate gives
the same status, stdout and stderr; each landing says which fixtures' C may
change. No landing rotates the seed.

| Landing | Raw production | Production | Raw tests | Tests |
| --- | ---: | ---: | ---: | ---: |
| 0. The spike: what a call costs | 0 | 0 | 0 | 0 |
| 1. The service core, in C | 455 | 755 | 670 | 1,170 |
| 2. The detector's service records, in C | 210 | 350 | 450 | 720 |
| 3. `Service` and `Requests` through every phase | 700 | 1,155 | 1,100 | 1,760 |
| 4. `hold`, the release, `held` and rule H | 440 | 730 | 680 | 1,090 |
| 5. Rule W, the servers' handlers and `serve_http` | 165 | 275 | 400 | 640 |
| 6. The lent wrapper | 210 | 350 | 360 | 580 |
| **Total** | **2,180** | **3,615** | **3,660** | **5,960** |

Landing 1's test ceiling was 1,075 as estimated; the coordinator corrected it
to 1,170 on 2026-12-26 ("Landing 1 results").

**What revision 2 changed,** in raw production lines against revision 1's
2,040 (3,375 factored): the bound worker's waker dropped (m1), −30 in
landing 2; the receiving task keyed in the runtime (S1), +10, the call's
service and worker (M1), +5, `receive`'s rerun (m2), +5, and the held
handle's holder check (D4), +5, and its `acts_for` chain (M-D1), +5, all in
landing 1; the held-handle refusal
(S2), +15, H's new message rows, +20, and `held`'s lookahead and two
diagnostics, +15, in landing 4; W's new rows, +10, and `serve_http` (D3), +45,
in landing 5; the wrapper's storage help, +10, in landing 6. Net +115 raw,
+195 factored; tests +230 raw, +380 factored. `answer` giving `Void` changes
no count. Landing 0's corrections then add 25 raw production lines: the
cancel check under the locks, +5 in landing 1; `serves`, the walk over S's
workers and `cancel_self`'s idle case, +20 in landing 2; and 30 raw test
lines.

**The honest size is about 1.6× landing 6i's** (6i1 and 6i2 came to 2,175
production lines). "Decisions taken", D2, records the smaller first version
Keith declined.

**0. The spike: what a call costs.** Before any production change: a
direct-C prototype of the call, hold and receive paths on today's
`SCHEDULER_RUNTIME`, in a scratch directory, at most two days.
- **Workloads,** at `BLORP_THREADS` 1, 4 and 8: 1,000,000 calls to one
  worker from one task; 64 tasks calling 8 workers; holds of 10 calls each;
  the same three inside a channel block's region, with the idle records
  written.
- **Baselines:** the same request and reply as two capacity-0 channels
  opened as a runtime block, requests one way and replies the other, with
  the channel block a program would write beside it for reference (4–14%
  dearer in instructions). A Blorp `stream` block cannot express it: a line
  reads only channels written above it, so the reply channel back to the
  caller is refused, and a pool would need one line writing 64 reply
  channels. And a loopback TCP round trip of 64 bytes.
- **Ceilings, set before it ran:** a call within 1.25× of the two-channel
  round trip; inside a region within 1.3× of outside; a call below 5% of the
  loopback round trip; ThreadSanitizer clean.
- **If one is missed,** its figures go to Keith before landing 1.

**Landing 0's results, as measured** (2026-12-26, an Apple M4 laptop,
main at `4a3c1f3f0`; a direct-C prototype, `service_spike.c`, of 890 lines;
5 interleaved samples per cell, 11 where a cell was wide; instructions lead
and elapsed time confirms). The evidence is `services/spike/RESULTS.md` in
the coordinating session's notes, with the prototype and scripts beside it;
the raw samples were not kept.

| | 1 carrier | 4 carriers | 8 carriers |
| --- | ---: | ---: | ---: |
| one caller, one worker: a call, instructions / ns | 2,644 / 183 | 12,913 / 986 | 35,334 / 3,316 |
| 64 callers, 8 workers: a call | 1,214 / 115 | 6,098 / 267 | 8,739 / 412 |
| a call within a hold of 10 | 2,117 / 199 | 5,832 / 268 | 12,587 / 480 |
| the two-channel round trip, one caller | 3,072 / 211 | 15,698 / 1,160 | 48,089 / 4,520 |
| the loopback round trip | 99,199 / 13,929 | 169,145 / 14,570 | 167,392 / 14,357 |

| Ceiling | Measured | Verdict |
| --- | --- | --- |
| a call within 1.25× of the two-channel round trip | 0.52–0.91× in every cell, on both metrics | pass |
| inside a region within 1.3× of outside | 0.98–1.08× in every cell but one: the hold at 4 carriers, 1.31× in instructions, 1.16× elapsed | marginal miss |
| a call below 5% of the loopback round trip | 0.8–3.5% for 64 callers and for holds; one caller 1.3% at 1 carrier, but 6.8% at 4 and 22.7% at 8 | miss |
| ThreadSanitizer clean | 10 of 10 workloads at 4 carriers; the negative control reported | pass |

Both misses are in the scheduler and the lock, not the service's own work.
With one caller at 4 or 8 carriers, the scheduler wakes an idle carrier at
every hand-off, so the call is a cross-thread wake; the two-channel baseline
misses by more, 8.0% and 31.0%. In the hold at 4 carriers, half the samples
of both builds are the one service lock's spin and yield; the region's
record writes lengthen two of its sections, while the region's own code
takes 0.5% of samples. Landing 0 also found the five places where this
plan's runtime did not work as written, corrected above: the cancel check
under the locks, `serves`, the walk over S's idle records,
`cancel_self`'s idle case, and this baseline's wording.

**Keith's decision on landing 0's two misses:** accepted, and landing 1
starts (2026-12-26, asked "Accept the two ceiling misses and start landing
1?": "Accept, start landing 1"). He was shown that a call is cheaper than
the channel round trip in every cell, that the loopback miss is the
scheduler waking an idle carrier at every hand-off, which channels pay
today, and that the region miss is one cell on instructions (1.31×, 1.16×
elapsed). The scheduler change that would remove the first, a next slot on
the waker's carrier, is not part of this plan and is unmeasured.

**1. The service core, in C.** `SERVICE_HEADER_RUNTIME` and
`SERVICE_RUNTIME`: the structs, open, start, close, call, hold, release,
receive, answer, a worker's finish, the end, the two wait kinds and the
cancel walk's case. No region hooks.
- **Raw production 455:** structs 75, call 67, hold, release, reentrance
  and the holder test 82, receive and answer 76, finish and end 60, wait kinds and the walk's
  case 45, open, start and close 50. Against the channel core, whose 6c came
  to 377 without races and 6g1 added 217 for them.
- **Tests:** the probe's call, hold, cancel, finish and foreign-receive
  modes; the ThreadSanitizer storms.
- **Bites:** answer twice (the at-most-once mode fails); release after the
  queued calls (the release-first mode fails); skip the walk's detach (the
  cancel mode's late answer is written, and the sanitizer or the leak check
  reports it); give a taken call nothing when its worker receives again (the
  unanswered mode hits its time limit); keep queued calls when the last
  worker finishes (the no-worker mode hits its time limit); only link onto
  the idle list in `receive`'s parking section (the two-section mode hits its
  time limit); cast a receiving task to a worker (the foreign-receive mode
  fails under the address sanitizer); serve a held call from a task other
  than the holder (the D4 mode gets an answer where it expects `None`);
  follow `acts_for` one step (the two-deep `acts_for` mode gets `None` where
  it expects an answer); drop the cancel check under the locks in `call`,
  `hold` or `receive` (the cancel mode that stalls between the first check
  and the locks hits its time limit).
- **Fixtures:** `SCHEDULER_RUNTIME`'s wait enum and walk change, so every
  fiber fixture's C changes inside it; nothing else.
- **Leaves:** no compiler path reaches the core.

**Landing 1 results.** Landed 2026-12-26: `blorp/src/common/codegen/runtime/service.brp`, the two
wait kinds and the cancel walk's cases in `scheduler.brp`, and the probe
with its two suites (`service_suite.test.brp`, `service_tsan.test.brp`,
fixture `fixtures/service_test.c`).

- **Size.** Production 570 lines against a ceiling of 755. Tests 1,154
  against a ceiling the coordinator corrected from 1,075 to 1,170 under
  Keith's standing delegation: the first build came to 1,145, its growth
  audit and the code review found nothing to cut (the suite is one-assert
  tests over the probe's modes, and the cases live in the C fixture), and
  the review asked for two more ThreadSanitizer tests.
- **Where the code differs from "The C runtime".** A worker's `receiver`,
  `slot` and `generation` are one `struct blorp_parked_receive`, set and
  cleared together, and its `task` being non-NULL is the receiving signal.
  A call record carries an explicit kind, `BLORP_CALL_REQUEST` or
  `BLORP_CALL_HOLD`. The service has `run_body`, `run_worker` and `frame`,
  which emit's trampolines will fill in landing 3. There is no `site`
  field and the lock is found through `blorp_service_lock_of`, keyed by the
  service: both wait for the region's records in landing 2. A held call
  links onto its worker's queue when no receive is parked there, which is
  the three-part test of "Operations" in one condition.
- **Bites.** Twelve, the ten above with the last counted once per
  operation; each fails the probe and was reverted. Casting a receiving
  task to a worker ends on the probe's time limit, not on an address
  sanitizer report as written above, and so does dropping `receive`'s
  cancel check; keeping a taken call, keeping queued calls at the last
  finish and linking only in the parking section stop on the scheduler's
  every-fiber-waits check, which is stronger than a time limit.
- **Probe.** Every mode at 1, 4 and 8 carriers under the strict leak
  check, twenty runs in a row, sanitized and optimized; the cancel rows and
  both storms under ThreadSanitizer at 2 to 8 carriers. The stalls that
  force an interleaving need two carriers, so the suite runs them at 4 and
  8. The suite compares the allocation count across carrier counts and
  pins no number.
- **Self-compile cost** (`blorp/scripts/self-compile-cost 4a3c1f3f0
  CANDIDATE`, an M4 laptop with other sessions running, median of 3; the
  candidate was the first build, before the review's fixes, which touch only
  the runtime's text):

  | Row | Base | Candidate | Change |
  | --- | ---: | ---: | ---: |
  | Fixed input allocations | 20,441,550 | 20,441,550 | +0.0000% |
  | Fixed input peak heap, bytes | 307,941,204 | 307,941,204 | +0.0000% |
  | Fixed input instructions | 20,666,230,064 | 20,677,344,979 | +0.0538% |
  | Stage 2 allocations | 20,441,550 | 20,441,550 | +0.0000% |
  | Stage 2 instructions | 20,681,783,030 | 20,695,475,507 | +0.0662% |

  The fixed-input C is identical (`31beb87f6d183e07`) in both rows. Every
  ceiling holds. The new task fields and wait kinds sit under
  `BLORP_SERVICE_RUNTIME`, which no program defines yet, so no fiber
  fixture's runtime behaviour changes.
- **Linux.** The arm64 clang, arm64 GCC and ThreadSanitizer jobs pass in
  Docker. GCC's first run refused the header's `#error` line, whose
  unquoted text held an apostrophe; the message is a string now, as
  `fiber.brp`'s are.
- **Follow-ups.** `channel_suite` still pins literal allocation counts,
  the precedent this suite dropped. `make test-target-components` does not
  run the runtime suites; they run through `make -C blorp test-target-e2e
  TARGET_E2E_SUITES=PATH`.


**2. The detector's service records, in C.** `BLORP_RECORD_IDLE`,
`BLORP_PART_TASK`, the record writes at each event, activation of bodies and
holders, the exits' cases, the report's entries and the site.
- **Raw production 210:** the state and part 30, activation 25, `serves`
  and its section 5, the walk over S's workers 5, the record writes 50, the
  exits 25, `cancel_self`'s idle case 10, the report and site 60. Against
  6i1's 1,045 for the whole detector.
- **Tests:** the oracle's new record sets; the event modes, with the idle
  parker's cancel; the report.
- **Bites:** record an idle worker as moving (E2a's oracle set hangs); drop
  activation's admission of idle records at B(S) (the forward exit skips an
  evaluation, and the idle-park mode that completes a knot misses it); record
  the end after B(S)'s finish (the finish exit's mode fails); record a call as
  parked (the oracle reports a false knot); leave `serves` unwritten (the
  idle-park mode never admits B(S)'s records and hangs); move the idle
  parker's record without ending its receive (the cancel-self mode hits its
  time limit).
- **Leaves:** still no compiler path.

**3. `Service` and `Requests` through every phase.** The `service` module
without `hold`; the head, the type, `LentType.ServiceEnd`, the operations,
`RequestsIteration`, specialize through emit and the permission flows. The
worker is checked as a kept argument, so it captures nothing lent: a strict
form of W that lands sound before W does.
- **Raw production 700:** the module 60; namespace (home, heads, operations)
  90; the type through every match 200; lent, kinds and messages 60; the
  loop 70; specialize 80; own and verify 40; emit 100.
- **Tests:** `services.brp` created with the pool, order, end, finish and
  managed-value cases; the check suite's types and loan rules; emit tests of
  `with_service` and `call`; `nesting.brp`'s and `channels.brp`'s rows.
- **Bites:** run B(S) on the opener (`channels.brp`'s E2a case stops at the
  I-Nest check); let a `Service` be a field (its refusal compiles); treat a
  closure capturing a `Service` as unscoped (the scoped-parameter case is
  refused); drop the release of an unanswered request (the leak check fails).
- **Leaves:** no `hold`; a worker cannot capture a service; a handler cannot
  capture one.

**4. `hold`, the release, `held` and rule H.** The promise through parse,
format and the language server; `BindingLoan`; `admit_held_body`; `hold`
through specialize and emit.
- **Raw production 440:** syntax, format and the language server 125; the
  admission 135; messages 90; `hold` through the phases 60; the library 30.
- **Tests:** H's rows; `services.brp`'s hold, reentrance, release and
  cancelled-holder cases; the parse and format suites.
- **Bites:** drop each of H's four clauses in turn (its refusal compiles);
  seed a held body's parameter as plain (the S2 row compiles); drop the
  lookahead (`func f[held](value: held)` fails to parse);
  make holds not reentrant (the nested-hold case hits its time limit);
  forget the release on the cancelled path (the cancelled-holder case reads a
  stale transaction).
- **Leaves:** workers and handlers still capture no service.

**5. Rule W, the servers' handlers and `serve_http`.** `ServiceTask`, the
per-parameter designation, the messages, and
`serve_http` and `serve_http_at` in place of `http_handler`, with every call
site in the library's README, `docs/README.md:2050`, two network fixtures
and the `first:` check suite.
- **Raw production 165:** the role and designation 50 (6h came to 70), the
  messages 50, `serve`'s changed wording 20, `serve_http` 45 (the library
  20, `http_server_home` 12, the designations and race-safe entry 8, the
  module docstring 5).
- **Tests:** W's rows; the handler rows; the HTTP fixture's case;
  `services.brp`'s inner-calls-outer case; the `first:` row for
  `serve_http`.
- **Bites:** admit an end in a worker (its refusal compiles); designate by
  name without the module (a user's own `serve` accepts a service); designate
  `with_service`'s body as a task (a body capturing a `Connection` is refused);
  leave `serve_http` out of the race-safe list (the `first:` row is refused).
- **Leaves:** a package still has no named handle.

**6. The lent wrapper.** The declaration rule, the index, the `match`
binding and the erased representation.
- **Raw production 210:** the declaration rule 50, the index and class 60,
  the storage help 10, the `match` 50, own, verify and emit 40.
- **Tests:** the wrapper rows; `services.brp`'s package-shaped case, whose C
  is read for the erased handle.
- **Bites:** classify a wrapper as a resource (the handler case is refused);
  allow a wrapper over a sender (R4's two-sender refusal compiles through
  it).
- **Leaves:** nothing of this plan; the Postgres package can start.

## Decisions taken

Keith took the recommended option of each (2026-12-25, asked "Take the
recommended option on all four plan decisions?": "Yes, all four"). Each
keeps its options, their code and the reasons, so a later reader can see
what was weighed.

### D1. How rule H reaches a body passed through a package

`transaction` passes its caller's closure to `hold`. Unless H also governs
that closure, a user's body could capture `database` and E1 returns. Both
ergonomics and soundness reviews recommended (A).

**(A) A `held` promise, written on the parameter. Chosen (Keith, 2026-12-25: "Yes, all four").** As
`scoped` is today, it says in the signature what the argument may capture,
and check needs nothing beyond the function being checked:

```blorp
func transaction(database: Database, body: held (Database) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
    match database:
        Database.Underlying(service):
            service.hold(Release, func(one: Service[Query, Reply]) -> Result[t, DatabaseError]: within(one, body))
```

Anyone who forwards a callable into a hold writes `held`: the package's
`transaction`, and a user's `with_retry` ("Who writes `held`"). Forgetting it
is an error at the forwarding call, in the forwarder's own code: `body is
scoped, but transaction's body is held`. A user who passes a lambda writes
nothing new. Cost: a contextual word in the grammar, parser, formatter and
language server with its lookahead and two diagnostics ("Syntax"), about 125
raw lines of landing 4's 440.

**(B) Inferred.** `body` stays `scoped`, and check works out that it is
called inside a held body, then holds every argument to it to rule H:

```blorp
func transaction(database: Database, body: scoped (Database) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
    match database:
        Database.Underlying(service):
            service.hold(Release, func(one: Service[Query, Reply]) -> Result[t, DatabaseError]: within(one, body))
```

```text
error: transaction keeps one of database's workers for this body (it passes body to hold), so the body cannot call database: with every worker kept this way, the call would wait forever
```

Nothing new to write, but the rule is invisible in the signature: a
package's `transaction` would change meaning for its callers the moment its
body starts reaching a hold, a source-breaking release with no signature
change, and a user's `with_retry` caller would be told about a chain it did
not write. Check would need a summary per function of which scoped
parameters reach a held body, solved over the call graph to a fixed point
for recursion, before any argument is admitted: a new interprocedural pass
in check, about 250 raw lines in place of (A)'s 125, and the first of its
kind there.

### D2. What the first version builds

**(a) All six landings. Chosen (Keith, 2026-12-25: "Yes, all four"), as the ergonomics review also
recommended:** about 3,615 production and 5,865 test lines, after landing
0's corrections.

**(b) A first version without `for request in requests:` and without
workers capturing services:** a worker writes the `while` loop the probe
compiled, and captures only plain values. It saves about 180 production and
300 test lines, and nothing the Postgres package needs; `for` can follow.

```blorp
func serve_session(connection: Connection, settings: Settings, requests: Requests[Query, Reply]) -> Result[Void, ConnectError]:
    var session = log_in(connection, settings)

    while True:
        match requests.receive():
            Some(query):
                (next, reply) = session.run(connection, query)
                session = next
                requests.answer(reply)
            None:
                break

    session.say_goodbye(connection)
    Ok(void)
```

Against (b): `for value in receiver:` already exists for channels, so without
it the language has a receive loop for one end and not the other, and every
package's worker is written twice as long and rewritten when `for` lands.
Every other part is needed for soundness or for the case: the detector's
records for a service in a channel block (E2a), reentrant holds for H (step 1
of the proof), and the wrapper so that a package's `Query` stays private.

### D3. How the HTTP server reaches a service

`http_handler` (`blorp/standard_library/network/http_server.brp:109`) is a
pure function that returns the handler, a closure that keeps `answer`. So it
cannot be designated a `ServiceTask`: that would let a closure capturing a
service escape as a plain value. Without a change, the README's web server
cannot reach a `Database`, and its user gets the kept-argument message whose
help sends them back to a connection per request ("The case").

**(a) `serve_http` replaces `http_handler`, in landing 5. Chosen (Keith, 2026-12-25: "Yes, all four").**
The HTTP counterparts of `serve` and `serve_at`, which run `answer`
themselves and keep it no longer than they serve:

```blorp
---
Serves HTTP/1.1 on `listener` as `serve` does, at most `limit` connections at
once, calling `answer` once per request on the connection's own task. Since
it keeps `answer` no longer than it serves, `answer` may capture a service.
---
func serve_http(listener: Listener, limit: Int, settings: ServerSettings, answer: (Request) -> Response) -> Void:
    listener.serve(limit, func(connection: Connection) -> Void: exchange(connection, settings, answer))


---
Listens on `port` of `address` and serves HTTP/1.1 there, as `serve_http` does;
an `Err` says why it could not listen.
---
func serve_http_at(
    address: IpAddress,
    port: Int,
    limit: Int,
    settings: ServerSettings,
    answer: (Request) -> Response
) -> Result[Void, ListenError]:
    serve_at(address, port, limit, func(connection: Connection) -> Void: exchange(connection, settings, answer))
```

`answer` of each is designated a `ServiceTask`, and `serve_http` joins the
race-safe list beside `serve` (`check.brp:560`), so it may be a `first:`
branch as `listener.serve(4, http_handler(...))` is today. `http_handler`
goes, by rule 14, and its five call sites change: the library README's
server (`blorp/standard_library/README.md:2420`), whose `public =
http_handler(DEFAULT_SERVER_SETTINGS, answer)` and `serve_at(..., public)`
become `serve_http_at(LOOPBACK_IPV4, 8080, 64, DEFAULT_SERVER_SETTINGS,
answer)`; `docs/README.md:2050`; the fixtures
`test/test_compile/fixtures/network/http_server.brp:88` and
`race_serve.brp:227`; and `first_resources.test.brp:313`. Cost: about 45 raw
production lines (75 factored) and 100 raw test lines (160), included in
landing 5's figures.

**(b) The same, as a landing of its own after 5.** The same code and sizes,
reviewed apart from W. It keeps landing 5 to the compiler, at the price of a
release in which `serve` reaches a service and `http_handler` does not.

**(c) Left out.** `http_handler` stays, and "Not in this plan" says that its
`answer` cannot capture a service. A Postgres-backed web server then writes a
raw `serve` handler and its own HTTP, since `exchange` is private: in
practice there is none. Saves 45 raw production and 100 raw test lines.

**Why (a).** Landing 5 is where a server's handler becomes a service
task; `serve_http` is two more entries in the same designation and a thin
library function. The Postgres package's first user is a web handler, and
two ways to serve HTTP with different capture rules would be two forms for
one job.

### D4. What stops a held handle that a helper passes to another task

S2's refusal stops a task in a held body from capturing the body's handle.
It cannot stop a helper that receives the handle as a plain `Database` and
starts tasks with it, since a held handle and a pool handle have one type:

```blorp
func move_both(database: Database) -> Result[Void, DatabaseError]:
    database.transaction(func(session: Database) -> Result[Void, DatabaseError]: pay_both(session))


func pay_both(session: Database) -> Result[Void, DatabaseError]:
    concurrent:
        first_fee = pay_fee(session, 1)      -- session.transaction(...): a savepoint
        second_fee = pay_fee(session, 2)     -- session.transaction(...): another, interleaved
    _ ?= first_fee
    second_fee
```

With both tasks served, one task's commit releases the other's savepoint and
the other's rollback undoes the first's committed work.

**(a) The runtime serves a held handle to its holder only. Chosen (Keith, 2026-12-25: "Yes, all four").**
A call on a held handle from any other task gives `None` at once, and a hold
on it gets an empty handle (`hold`'s docstring; "Operations"). The holder
includes a service's body it opens, which acts for it (M-D1): that body runs
while the holder only joins, so its use is serial. Here each
`pay_fee` gets `Err(ConnectionLost)` from its `Begin`, nothing is sent, and
the transaction rolls back: the data is safe. The same `pay_both` works
outside a transaction. Cost: about 5 raw lines in landing 1; it removes waits
only, so it adds no hang the model could have missed. Against it: a helper
that fans out inside a transaction fails at run time with an error that says
"outcome unknown", where Blorp prefers a compile error; `hold`'s docstring and
the package README say so.

**(b) A type for the held handle.** `hold` gives its body a distinct lent
type, and the package's `transaction` gives a `Session`:

```blorp
func transaction(database: Database, body: held (Session) -> Result[t, DatabaseError]) -> Result[t, DatabaseError]:
```

Check then refuses `pay_both(session)` at compile time, through any helper.
But a function written for a `Database` no longer works inside a
transaction: each is written twice, or generic over a trait the package
declares. Cost: estimated from landing 3, about 250 raw lines for a third
service type through every phase and its column, plus the package's doubled
operations.

**(c) Inferred.** Check summarizes, for each function, which `Service`-class
parameters reach a task, over the call graph to a fixed point, and refuses a
held handle passed to such a parameter. The same interprocedural pass as
D1's (B), about 250 raw lines, with messages that name a chain of calls.

**Why (a).** It closes the data fault for every program modelled at the
smallest cost, adding no hang (the delta check), check still refuses every case it can see, and (b) would give
up the property that one `Database` works in and out of a transaction.

## Where this departs from the draft and the reviews

From the draft:
1. **The body runs as its own task,** so that a with_service opener only
   joins (I-Nest, `region.brp:160`).
2. **H also refuses `Requests` and plain scoped callables,** each with a
   configuration that hangs without it, and reaches through a package by a
   `held` promise (D1).
3. **W is a new role,** not 6h's: 6h's `JoinedCallback` admits channel ends,
   and W refuses them.
4. **A wrapper holds only a `Service`,** since R4 reads capture types
   directly (`bodies.brp:5716`).
5. **Calls and holds waiting for a worker are moving,** and every idle
   worker's waker is B(S).
6. **A hold cancelled while it waits for a worker** runs its body with an
   empty handle, as one with no worker left does.
7. **Compiler messages stay generic;** package-specific help goes in the
   package's README.
8. **The servers' handlers are designated,** `serve_at` beside `serve` and
   `serve_http` in place of `http_handler` (D3); channel ends in handlers
   stay out.
9. **Examples:** `from` is reserved; `with_connection`'s long body is a named
   function; `answer` gives `Void`.

From revision 1's reviews, where this plan does not do as a finding asked:
- **S2's refusal does not reach through a helper,** as the finding expected
  it to with one fact per binding: check cannot tell a held handle from a
  pool handle once it is a plain parameter. D4 closes the rest.
- **A stream block inside a held body is allowed, but its lines cannot use
  the handle** (S2). The ergonomics review's table had a body's own blocks
  calling it; under S2 a file or socket loads on the holding task instead
  ("What rule H costs").
- **`with_service`'s body may capture a `Requests`** (S1): admitted, with
  the runtime keyed on the receiving task, rather than refused in check,
  which would miss a scoped callable.
- **The ergonomics review asked only that `serve_http` be named as a
  follow-up;** the plan made it D3, and Keith chose it for landing 5.
- **Nested transactions get an imprecise reason** (ergonomics m12), since
  check cannot tell a reentrant hold's handle from another service's.
- **The authority bullet** (ergonomics m8) is left for Keith to read with
  the permission design; **a fake `Database` for tests** (m7) and **building
  `Settings` in `main`** (m13) go to the package's plan.

## Risks

| Risk | Discharged by |
| --- | --- |
| a call costs too much beside a channel round trip | landing 0 ran: within 0.52–0.91× of it; its two misses, against the loopback and in a region, are with Keith |
| the claim is wrong in a configuration not checked | the model and the delta check: 4,895,594 and 3,219,357 states, every mutant failing; rerun both if a rule or the runtime protocol changes before landing 4 |
| the detector misses or invents a knot through a worker | landing 2's oracle and event modes; `channels.brp`'s rows |
| a reply written twice, or into a gone caller's frame | landing 1: the answer and the detach in one section; the probe's cancel modes under ThreadSanitizer |
| a worker returned to the pool inside a transaction | landing 4: the release on every path; the cancelled-holder case |
| a lock taken twice | landing 1: one shard per operation, the task lock first; the probe |
| a designated function that keeps its callable | a comment at `with_service`, `serve`, `serve_at`, `serve_http` and `serve_http_at`; landing 5's bites |
| resources captured by B(S) used off the opener's fiber | the opener only joins while B(S) runs, so one task uses them at a time; a `services.brp` case uses a `Connection` in the body |
| the erased wrapper's representation | landing 6 reads the C |
| a helper that fans out inside a transaction fails at run time (D4) | `hold`'s docstring and the package README; `services.brp`'s D4 case |

**What the two runs do not cover,** and what does instead:

| Not modelled | Covered by |
| --- | --- |
| the finish exit's new case (`region.brp:385`): the model evaluates at every finish, so a finish that creates a knot uncounted is not checked | landing 2's oracle mode "the end followed by B(S)'s finish" and the bite that records the end late; nothing exhaustive |
| memory ordering and fiber permits: every section is atomic and sequentially consistent | the probe under ThreadSanitizer at 2 to 8 carriers; nothing proves it |
| `receive`'s two sections (m2): the model's is one | the probe's two-section mode, with injected stalls, and landing 1's bite |
| more than two workers, two services, or holds two deep | `services.brp`'s pool of 4 and the storm of 64 tasks on 8 workers; no exhaustive check |
| the servers' handlers as service tasks, `simulate`, races around calls, `concurrently` | `nesting.brp`'s rows and the HTTP fixture's case; no exhaustive check |
| values, types and check's capture analysis: rule-breaking programs were written by hand, one per clause | the check suite's accepted and refused rows for every clause, and landings 4 and 5's bites |
| the 360-program family under the revised runtime (S1, m1, D4, M-D1): the delta check did not rerun it | the family has no S1 or D4 shape, and m1 is covered by the bound-idle configurations the delta reran; rerun it before landing 2 |
| the C read of `holder` in `hold` and `blorp_service_holds`: the model's sections are atomic | both read it under the service's shard, as `call` does; the probe's D4 and `acts_for` modes under ThreadSanitizer |
| the `acts_for` chain more than two services deep | the probe's `acts_for` mode at one and two deep and `services.brp`'s case; the walk is a loop with no depth special case |
| concurrent receivers that break the column table | check's rows refusing a `Requests` in tasks, callbacks and workers, which make two receivers at once unreachable; nothing at run time |

## Not in this plan

- **Channel ends in servers' handlers.** It needs the acceptor's wait for a
  place recorded by the detector, a change of its own.
- **A held body calling a service that cannot be held,** such as a shared
  logger or cache inside a transaction. It was put to Keith with rule H and
  not taken up; it is unmodelled; and lifting a refusal later breaks no
  program.
- **TLS for a package.** Postgres needs a public call that upgrades an open
  `Connection`; the TLS stack is the internal `network/_tls`.
- **The Postgres package itself:** the wire protocol, SCRAM (which needs
  PBKDF2 and a secure nonce source), row decoding, timeouts, reconnect and
  the error variants the ergonomics review listed. Its plan carries the
  three traps above, a `held` callback on every streaming operation, a
  `with_fake_database` built on `with_service` whose worker answers canned
  replies so that a handler can be tested without a server, and a README
  that builds `Settings` in `main` from the environment.
- **Sizing by demand,** idle timeouts and a count of busy workers.
- **Rule H for `simulate`:** a `simulate` body may not capture a `Service`,
  by today's kept-argument rule; nothing changes there.

## Found, not fixed

- **The kept-argument message misdescribes `serve` today.** It says `serve`
  "may keep the handler past this call", which its runtime never does
  (`blorp/src/common/codegen/runtime/tcp.brp:678`); landing 5 fixes it in
  passing. For `http_handler` the same message is accurate, since it does
  keep its `answer`.
