# `postgres` package

A Postgres client in three modules:

- **`postgres`**: `pgsql"..."` statements that keep every value apart from
  the code as a bound parameter, and a single-connection `Session`
  (`session`) used by one task without TLS.
- **`postgres/pool`**: a pooled multi-task `PostgresPool` (`postgres_pool`) built
  on a declared `service`, with a fixed worker pool, optional idle `SELECT 1`
  keepalives, managed transactions and nested savepoints with automatic
  `ROLLBACK` on early return or task cancellation, automatic worker recycling
  on disconnect, and pure-Blorp TLS 1.3 via Postgres `SSLRequest`.
- **`postgres/values`**: what a program reads rows with: `Row`, `DecodeError`
  and the readers `int`, `float`, `text`, `boolean`, `bytes`, `uuid`, `json`
  and `optional`.

Import what a program uses, as in the examples below.

## Installing

Declare `postgres` in `blorp.toml` using the URL and pinned `sha256:` hash from
the [`postgres` GitHub Releases](https://github.com/kablorp/blorp/releases?q=postgres-v)
(or the repository's [package catalog](https://github.com/kablorp/blorp/blob/main/packages/README.md)):

```toml
[dependencies]
postgres = { from = "https://github.com/kablorp/blorp/releases/download/postgres-v0.0.1/postgres-0.0.1.blorpkg", hash = "sha256:<digest-from-release>", restrict_to = ["Network(network/tcp.connection)", "Certificates(certificates.system_trust)", "Clock(time.elapsed, time.now, time.sleep)", "Random(random.random_bytes)"] }

[programs.app]
main = "src/main.brp"
dependencies = ["postgres"]
restrict_to = ["Network(network/tcp.connection)", "Certificates(certificates.system_trust)", "Clock(time.elapsed, time.now, time.sleep)", "Random(random.random_bytes)"]
```

Then fetch the verified archive once and build or run offline:

```sh
blorp dep install
blorp run --program app
```

## The literal

```blorp
name = "O'Brien"
ids = [1, 2, 3]

query = pgsql"SELECT id FROM orders WHERE customer = ${name} AND id = ANY(${ids})"
```

A hole is never code: `name` above is parameter `$1` whatever it holds. A
`PgSql` is its own type, so a `sql"..."` query (the `sql` module's
database-neutral `Sql`) cannot be passed where a `PgSql` is wanted. Add two
with `+`, and `trusted_pgsql(code)` vouches for a String as code.

## What fills a hole

| Hole | Becomes |
| --- | --- |
| `Int`, `Float`, `String`, `Bool`, `Bytes` | one parameter, of a type the server infers |
| `Uuid` | one `uuid` parameter |
| `Json` | one `jsonb` parameter |
| `Option` of one of those | that parameter, or NULL for `None`; a `Uuid`'s or `Json`'s NULL keeps its type |
| `List` of `Int`, `Float`, `String`, `Bool` or `Bytes`, or of their `Option`s | **one array parameter** |
| `List[Uuid]` | one `uuid[]` parameter; the empty List is still a `uuid[]` |
| `PgSql` | code, with its own parameters renumbered |
| `Identifier` (from `sql`) | a quoted table or column name |

`Int32`, `UInt8` and `Float32` are not holes, and neither are Options or Lists
of them: map to `Option[Int]` or `Option[Float]` first. A `List[Json]` is not
a hole either: pass one `Json` array and use `jsonb_array_elements(${docs})`.
Nor is a `List[Option[Uuid]]`: pass a `Json` array of strings and nulls and use
`jsonb_array_elements_text(${ids})::uuid`, where a null is NULL. An empty List
is a valid, empty array. This
differs from the `sql` module,
whose `IN (${ids})` takes a `NonEmptyList` and writes one parameter for each
element: here you write `= ANY(${ids})` with a plain List.

```blorp
pgsql"SELECT id FROM orders WHERE id = ANY(${ids})"   -- postgres: any List
sql"SELECT id FROM orders WHERE id IN (${ids})"       -- sql: a NonEmptyList
```

A `Uuid` and a `Json` are declared to the server as `uuid` and `jsonb`, so
`->>`, `@>` and the like need no cast:

```blorp
pgsql"SELECT ${document}->>'name'"
pgsql"SELECT id FROM orders WHERE details @> ${filter}"
```

Every other parameter travels as text and the server infers its type from the
statement, so a date or a decimal is a `String` hole. An array element is
written in double quotes with `\` and `"` escaped, so a hostile element stays
one element, and `None` is the bare word `NULL`.

### What a declared type changes

A `Json` is declared `jsonb`, which also inserts into a `json` column. A
declared type is not converted to fit where it sits in an expression, so these
are refused:

- comparing a `Uuid` with a `text` column (42883);
- comparing a `List[Uuid]` with one, through `= ANY`;
- mixing a `Json` with a `json` column, as in `coalesce(note, ${doc})` (42846).

The fix is a cast on the hole, `${id}::text`, `${ids}::text[]` or
`${doc}::json`, and the error says so. Insertion still converts, so a `Uuid`
inserts into a `text` column and a `Json` into a `json` column. The server
refuses a `Json` whose strings hold `\u0000` (22P05, `unsupported Unicode
escape sequence`), and the session stays usable.

## Columns

| Server type | Reader |
| --- | --- |
| `int2`, `int4`, `int8`, `oid` | `int` |
| `float4`, `float8` | `float` |
| `bool` | `boolean` |
| `bytea` | `bytes` |
| `uuid` | `uuid` |
| `json`, `jsonb` | `json` |
| any other | `text`, as Postgres prints it |

`optional` over any of them reads NULL as `None`. A reader of another type is a
`WrongType` that names the right one, so `text` on a `uuid`, `json` or `jsonb`
column is refused. A local binding cannot share its name with an imported
reader, so import only the readers you pass by name, as `uuid` to `optional`,
and call the rest as methods (`row.uuid("id")`).

`json` parses the column's text when the column is read. A `json` column keeps
text as written, so it can hold what `json.parse` refuses, a repeated object
name or nesting past 512 levels: that read is `UnreadableJson`, whose message
says what to select instead, and the session is unaffected.

A `uuid[]` column reads as `Text`: select `jsonb_agg(id)` and read it with
`json`. A `timestamptz` column reads as `Text` in a form that `time.to_instant`
does not take: select `extract(epoch FROM created_at)::int8`, read it with
`int`, and pass it to `time.from_unix_seconds`.

## Casts

An untyped parameter is text, so `SELECT ${5}` returns the text `'5'`, not an
`Int`, and a statement that needs a number says so:

```blorp
pgsql"SELECT ${n}::int8 + 1"
pgsql"SELECT SUM(total)::int8 FROM orders"
```

The second cast is there because Postgres sums a `bigint` column into
`numeric`, which a result reads back as text, not as an `Int`.

## Writing a statement

`statement()` is what a session sends: the code with `$1`, `$2`, ... and
the parameters in order, for logging or tests.

```blorp
match query.statement():
    Ok(written): print(written.code)
    Err(error): print("${error}")
```

It refuses what `sql.statement` refuses: a hole inside quotes or a comment,
joined to a name, or followed by a digit. It also refuses a text parameter
that holds a NUL byte, which Postgres text cannot hold (send binary data as
`Bytes`), and a NUL in the statement's own code, where the server would cut it
short (a value belongs in a hole). Its error is a `PgStatementError`, which prints the fix.

## A session

```blorp
import:
    console/output: print
    network/ip_address: LOOPBACK_IPV4
    postgres:
        Encryption(Unencrypted),
        PostgresError,
        Session,
        Settings,
        execute,
        pgsql,
        query,
        session
    postgres/values: DecodeError, Row, text
    time: seconds


record Order {
    id: Int,
    customer: String,
    note: Option[String]
}


pure func to_order(row: Row) -> Result[Order, DecodeError]:
    id ?= row.int("id")
    customer ?= row.text("customer")
    note ?= row.optional("note", text)
    Ok({ id = id, customer = customer, note = note })


pure func same_error(error: PostgresError) -> PostgresError:
    error


func orders_of(
    pg: Session,
    customer: String,
    ids: List[Int]
) -> Result[List[Order], PostgresError]:
    pg.query(
        pgsql"SELECT id, customer, note FROM orders WHERE customer = ${customer} AND id = ANY(${ids})",
        to_order,
        seconds(5)
    )


func rename_order(pg: Session, id: Int, customer: String) -> Result[Int, PostgresError]:
    pg.execute(
        pgsql"UPDATE orders SET customer = ${customer} WHERE id = ${id}",
        seconds(5)
    )


func report(pg: Session) -> Result[Void, PostgresError]:
    moved ?= pg.rename_order(7, "ada")
    found ?= pg.orders_of("ada", [7, 8])
    print("renamed ${moved}, found ${found.length()}")
    Ok(void)


func main() -> Int:
    settings: Settings = {
        address = LOOPBACK_IPV4,
        port = 5432,
        user = "app",
        password = None,
        database = "shop",
        encryption = Unencrypted,
        timeout = seconds(5)
    }

    allow Console, Network, Random:
        match session(settings, same_error, report):
            Ok(_):
                0
            Err(error):
                print("could not use the server: ${error}")
                1
```

`session` connects, logs in, runs its body with the `Session`, says goodbye and
closes. One call is one connection and one login; a program that wants a query
for each request calls it for each request. The `Session` is lent to the body
and cannot be returned, stored or used by another task.
It is marked `@with_compatible`: `with session(settings) as connection:` opens
it, and a direct call is `session(settings, on_error, body)`.

- `query(session, statement, reader, timeout)` returns each row the statement
  returns, read by `reader` (a `pure` function from a `Row` to a `Result`);
  the first row the reader refuses is `Undecodable`. Pass a reader that returns
  the row to keep the rows as they are.
- `execute(session, statement, timeout)` returns the number of rows the server
  says the statement changed. Rows it returns (`RETURNING`) are dropped.

`timeout` bounds each wait for the server, not the whole statement: a server that
sends a byte every few seconds can keep a statement running far past it, and only
a silence as long as `timeout` is a `Timeout`. `Settings.timeout` bounds the
connect, the login's waits and the goodbye in the same way.

### What the program grants

The package may not `allow`: the program does.

- A single-connection `Session` (`session`) needs `Network(network/tcp.connection)`
  to connect and `Random(random.random_bytes)` for the SCRAM login nonce.
- A pooled `PostgresPool` (`postgres/pool.postgres_pool`) propagates the
  underlying primitive gateways:
  `allow Network(network/tcp.connection), Certificates(certificates.system_trust), Clock(time.elapsed, time.now, time.sleep), Random(random.random_bytes):`.
  Because `postgres_pool` supports both `Encryption.Unencrypted` and
  `Encryption.Tls`, static permission checking requires `Certificates` and
  `Random` even when opening an unencrypted pool. A predicate given to
  `Network(network/tcp.connection if ...)` receives the server's `IpAddress`
  and port; a call it refuses returns
  `on_error(PostgresError.CannotConnect(ConnectError.PermissionDenied))` without
  opening a socket.

A program that denies `network/tcp.connection` via a predicate gets
`CannotConnect(ConnectError.PermissionDenied)`.

### `Encryption`: `Unencrypted` and `Tls(host)`

Settings must name encryption explicitly:

- `Encryption.Unencrypted`: statements and rows cross the network readable; a
  password is still protected by SCRAM-SHA-256, which proves it without
  sending it. Use only on loopback or a trusted network.
- `Encryption.Tls(host)`: supported by `postgres/pool.postgres_pool`. Before
  Postgres startup, each worker sends Postgres `SSLRequest`, expects `'S'`
  (returning `TlsRefused` on `'N'`), and completes a pure-Blorp TLS 1.3
  handshake verifying the server's certificate against `host` without HTTP
  ALPN (`alpn = None`). Single-connection `session` refuses
  `Encryption.Tls` with `InvalidSettings` before connecting.

### Logging in

The server may trust the user (`password = None`), or ask for SCRAM-SHA-256,
which this package speaks and checks both ways: the server must prove that it
knows the password, or the login is `ServerNotVerified`. It refuses, with the fix
in its message, a request for the password in cleartext, an MD5 login, a server
that offers only SCRAM with channel binding, and a password that is not ASCII
(SASLprep is not implemented). Every String the server sends is UTF-8: the
login asks for it and refuses a server that says otherwise. The login also
sets `standard_conforming_strings` on, so that a backslash in `'...'` is plain
text, and a server that reports it off, at login or after a `SET`, is a
`ProtocolViolation`.

### Errors

`PostgresError` prints its fix. `Rejected(sqlstate, message)` is the server's
refusal of a statement, and the session is still usable. **`Timeout` and
`ConnectionLost` mean the outcome is unknown**: the statement may have run.
Do not retry a write after either unless it is safe to run twice. Both end the
session, and so do a connection that closes mid-reply and a message the protocol
does not allow (`ProtocolViolation`): every later call on that session returns
`ConnectionLost` without sending anything, so a reply that arrives late can
never be read as another call's. Open a new session with `session`.

A server that sends an error and then closes the connection (an administrator
ending the session, say) is `ServerEnded` with that error.

A reply is read whole: the call is `Ok` only if no error came before the server
said it was ready, since an error can follow the command's completion.

### Limits

A message from the server larger than 16 MiB (one row, so a value near that size)
ends the session with `MessageTooLarge`: select a slice of the value instead.
A statement that starts a COPY is `CopyNotSupported` and ends the session. A
statement has at most 65,535 parameters; a `List` is one parameter. There is no
`COPY`, `LISTEN`/`NOTIFY`, streamed rows or binary results, and the server's
address is an IP address: resolve a host name with `network/dns`.

### Transactions and pooling (`postgres/pool`)

Single-connection `Session` does not run transactions: a statement that leaves
a `Session` inside a transaction (`BEGIN`) ends the session and returns
`TransactionOpen`, so the server rolls the transaction back.

For concurrent tasks, transactions, keepalive, or TLS 1.3, use `postgres/pool`:

```blorp
import:
    network/ip_address: LOOPBACK_IPV4
    postgres: Encryption(Tls), PostgresError, Settings, pgsql
    postgres/pool: PoolSettings, PostgresPool, execute, postgres_pool, transaction
    time: seconds


func transfer(tx: PostgresPool, from_id: Int, to_id: Int, cents: Int) -> Result[Void, PostgresError]:
    _ ?= tx.execute(pgsql"UPDATE accounts SET balance = balance - ${cents} WHERE id = ${from_id}", seconds(5))
    _ ?= tx.execute(pgsql"UPDATE accounts SET balance = balance + ${cents} WHERE id = ${to_id}", seconds(5))
    Ok(void)


func main() -> Int:
    settings: PoolSettings = {
        connection = {
            address = LOOPBACK_IPV4,
            port = 5432,
            user = "app",
            password = Some("secret"),
            database = "shop",
            encryption = Tls("db.internal"),
            timeout = seconds(5)
        },
        workers = 4,
        keepalive = Some(seconds(30))
    }

    allow Network, Certificates, Clock, Random:
        outcome = with (
            postgres_pool(settings) as pool,
            pool.transaction(seconds(5)) as tx
        ):
            transfer(tx, 1, 2, 500)

        match outcome:
            Ok(_): 0
            Err(_): 1
```

Both `postgres_pool` and `pool.transaction` / `tx.savepoint` also accept explicit
`on_error` and `body` callbacks directly, `on_error` first (or `else Mapper` in a `with` block to
convert `PostgresError` into an application error union).

Key guarantees and rules of `postgres/pool`:

- **Settings validation before connecting:** `postgres_pool` checks
  `workers >= 1`, `port` in `1..=65535`, positive `timeout`, positive
  `keepalive` (when `Some`), non-empty `Tls(host)`, and NUL-free user/database
  before opening any socket.
- **Shared across concurrent tasks:** `PostgresPool` is a lent handle that can be
  shared across `serve_http` handlers and `WorkerGroup` tasks; each `query` or
  `execute` runs on one pooled worker.
- **Keepalive and recycling:** when `keepalive = Some(period)`, idle workers
  run `SELECT 1` on that interval and reconnect automatically if the probe
  fails. Any connection loss or protocol error on a worker recycles that
  worker with a fresh connection.
- **Transactions and `savepoint`:** `pool.transaction(timeout, on_error, work)`
  pins one worker, sends `BEGIN`, runs `work`, and sends `COMMIT` on `Ok` or
  `ROLLBACK` on `Err`. Transaction lifecycle errors (`BEGIN`, `COMMIT`, or a
  lost worker) are mapped through `on_error`, so `work` can return a domain
  error type to roll back cleanly. If `work` returns early (`?=`) or the
  calling task is cancelled mid-transaction, the pool's `on release` handler
  automatically sends `ROLLBACK` before another task can use that worker. If
  the worker's connection drops mid-transaction, the held handle is invalidated
  so subsequent statements return `Err(ConnectionLost)` and the final `COMMIT`
  returns `Err(on_error(ConnectionLost))` rather than silently running on a new
  connection.
  `tx.savepoint(timeout, on_error, work)` creates a nested `SAVEPOINT`,
  releasing it on `Ok` or rolling back to it and releasing it on `Err`.
- **Rule H inside `transaction` and `savepoint`:** `work` has a `held`
  parameter (`held (PostgresPool) -> Result[t, err]`). To prevent pool
  exhaustion deadlocks, the compiler rejects waiting on channels, worker
  groups, or other services inside `work`; do that work outside the
  transaction and pass plain values in.
- **Unknown outcomes (`ConnectionLost` / `Timeout`):** as with `Session`,
  `ConnectionLost` and `Timeout` mean the statement or commit may or may not
  have taken effect on the server. Do not blindly retry a non-idempotent write.

### Testing without Postgres (`fake_postgres_pool`)

`postgres/pool` includes an in-memory scripted `PostgresPool` for tests that needs
no sockets and **no permissions** (not even `Clock` or `Network`), and runs
deterministically under `first.simulate`:

```blorp
import:
    postgres/pool:
        FakeOutcome(FakeAffected, FakeRows),
        fake_postgres_pool,
        fake_row,
        fake_rule,
        fake_statements,
        once,
        with_params
    postgres/values: PgParameter(Value), PgValue(Integer, Text)

test "create_user inserts and commits":
    with fake_postgres_pool([
        fake_rule("FROM users WHERE email = $1", FakeRows([]))
            .with_params([Value(Text("ada@example.com"))])
            .once(),
        fake_rule("INSERT INTO users", FakeAffected(1)),
        fake_rule("FROM users WHERE email = $1", FakeRows([fake_row([("id", Integer(7))])]))
    ]) as pool:
        assert create_user(pool, "ada@example.com") == Ok(7)
        assert pool.fake_statements().length() == 3
```

- `fake_rule(sql_contains, outcome)` matches written SQL (`$1`, `$2`, ...);
  refine with `.with_params([...])`, the statement's `PgParameter`s, and
  `.once()`. Unmatched statements fail
  with `PostgresError.Rejected("42601", ...)` showing the SQL and parameters.
- `FakeOutcome` covers `FakeRows(List[Row])` (build rows with `fake_row`),
  `FakeAffected(Int)`, `FakeRejected(sqlstate, message)` (which aborts an
  active transaction with `25P02`, recoverable by rolling back a `savepoint`),
  and `FakeDisconnect` (which returns `ConnectionLost` and poisons an active
  transaction's held handle until it ends without erasing recorded events or
  consumed `.once()` rules).
- `fake_events(pool)` and `fake_statements(pool)` inspect recorded `Begin`,
  `Executed(Statement)`, `Commit`, `Rollback`, `Savepoint`, `ReleaseSavepoint`,
  and `RollbackSavepoint` events (including automatic `Rollback` when a fiber
  holding a transaction is cancelled).

### Trying it against a server

`examples/session.brp` logs in, runs a query with a reader, an `execute`, a
refused statement and a count read back. It needs a
scratch server on this machine and the table `orders`:

```sh
initdb -D scratch --auth-local=trust --auth-host=scram-sha-256
pg_ctl -D scratch -o "-p 54329 -k $PWD" -l scratch.log start
psql -h $PWD -p 54329 postgres -c "CREATE TABLE orders (id bigint PRIMARY KEY, \
    customer text NOT NULL, total_cents bigint, note text)"
psql -h $PWD -p 54329 postgres -c "CREATE ROLE app LOGIN PASSWORD 'secret'"
echo secret > password.txt
# with a blorp.toml declaring postgres as a dependency:
blorp run --program session 54329 app password.txt
```

It is a by-hand check: CI has no Postgres, and the package's tests run against
scripted servers on loopback instead
(`blorp/test/test_packages/postgres_session.test.brp` and
`blorp/test/test_compile/postgres.test.brp`).
