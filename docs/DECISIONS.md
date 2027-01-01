# Design Decisions

A concise record of lasting architectural and language decisions. Keep entries
short (a few lines each) and focused on *why* things are shaped as they are.
Current behavior belongs in [`docs/README.md`](README.md) and module docstrings
(`blorp doc`).

## Language and Type System

- **Value semantics, ARC, and COW:** Assignment copies, closures capture by
  value, and records/unions cannot form reference cycles. Memory is reclaimed
  deterministically via atomic reference counts with in-place copy-on-write
  updates when uniquely owned—no GC, no cycle collector, no shared mutable
  state.
- **No runtime panics for language operations:** Division by zero yields `0`,
  integer overflow wraps, and there is no `null`. Use `Option`/`Result` only for
  genuinely fallible operations.
- **Purity and immutability by default:** `pure func` is compiler-enforced
  (local `var` mutation is permitted inside pure functions; closures cannot
  capture `var`s). Plain functions carry explicit static permission sets.
- **Fixed value types (`fixed record` / `fixed union`):** Small, non-recursive,
  pure-data aggregates may be marked `fixed` to stay unboxed on the stack
  without reference-counted heap cells.
- **Private construction (`private_create record` & private variants):**
  Modules enforce invariants at construction boundaries without wrapper types;
  external callers inspect fields/variants without forging invalid instances.
- **Scoped resources (`resource union`, `@with_compatible`, `with`):** OS
  handles and lent resources are scoped to callback openers marked
  `@with_compatible`, flattened by `with` blocks, and statically prevented from
  escaping their scope or leaking into closures.
- **No `alias.Union.Variant`:** Pattern heads have at most two segments; import
  the union directly instead.
- **Template literals (`html"..."`, `sql"..."`, `pgsql"..."`):** Dedicated
  `template` declarations let libraries parse literal pieces statically at each
  hole site (context-aware HTML escaping, parameterized SQL/Postgres queries)
  without string-concatenation injection risks.
- **First-class tests and mocks (`test`, `test func`, `mock`):** Tests live in
  `*.test.brp` files (siblings for stdlib, mirrored under `blorp/test/` for the
  compiler). `assert` reports `TestFailure`; `?=` is allowed in `test func`
  helpers and disallowed directly inside `test` blocks. `mock` is restricted to
  tests and compiled with zero overhead in production builds.

## Permissions and Packages

- **Static capability domains and gateways:** Every OS effect belongs to a
  closed capability domain (`Console`, `Clock`, `Environment`, `FileRead`,
  `FileWrite`, `Network`, `Process`, `Random`, `Terminal`, `Certificates`,
  `AudioOutput`, plus reserved `AudioInput` and `Foreign`). Public library
  functions calling primitives declare `guarded by Domain(...) else ...`;
  callers grant narrow domains or predicate-filtered gateways via `allow` /
  `disallow`.
- **Bottom-up OS permissions:** Internal modules never hide or override an OS
  domain; a caller sees every OS capability reachable from a library call.
- **Manifests (`blorp.toml`) and standalone packages (`packages/`):** Third-party
  and official unbundled packages (`postgres`, `routing`, `yaml`) are
  source-only, content-addressed `.blorpkg` archives pinned by SHA-256 with
  per-dependency `restrict_to` permission ceilings and no build scripts.
- **Primitive isolation:** Only `blorp/standard_library/` may declare
  `builtin(...)` bodies; user code and packages cannot. Planned `foreign func`
  FFI is restricted to application code (disallowed in dependencies), while
  first-party device interfaces (such as `audio`) stay core stdlib builtins
  with narrow permissions.

## Concurrency and Runtime

- **Structured concurrency (`concurrent:`, `first:`, `pipeline:`, `ensemble:`):**
  Tasks are scoped to their enclosing block and joined or cancelled before exit.
  `concurrent:` runs pure or fiber tasks; `first:` races tasks/deadlines and
  cancels losers; `pipeline:` gives deadlock-free streaming; `ensemble:`
  provides general channels with C-runtime deadlock detection returned as a
  value.
- **M:N migratable fibers and shared readiness poller:** Impure tasks run on
  guard-paged fibers over a `BLORP_THREADS` work-stealing carrier pool with
  per-carrier stack caches (bound 1,024) and a shared `kqueue`/`epoll` poller
  for socket/terminal/pipe waits. Blocking OS syscalls offload to a bounded
  helper pool; pure work offloads via `blorp_scope_start_pool`.
- **Declared `service` and `WorkerGroup`:** Multi-task stateful resources (such
  as pooled database connections) use declared `service` over `@with_compatible`
  openers with a 2-source kernel (calls + optional timer); bounded parallel
  fan-out uses `workers.WorkerGroup` instead of `List.concurrently`.
- **Deterministic simulation (`first.simulate`):** Concurrent tests run under a
  seeded deterministic scheduler without real sleeps.
- **Final FIFO EOF:** Once a FIFO read returns EOF in `console/` or `files/`,
  subsequent refills report EOF immediately rather than blocking on a new
  writer.

## Standard Library and Codecs

- **Topic-grouped modules and non-converting getters:** Modules group by topic
  rather than purity (`pure func` vs `func` signals effects). Payload extractors
  use `get_*` (never `as_*`, which implies coercion) and never implicitly
  convert.
- **No validation framework:** Programs write their own domain error unions and
  `private_create` validated types using small stdlib predicates (`is_blank`,
  `is_between`, `result.errors`).
- **Code-point `String` semantics:** `length` and `slice` operate on Unicode
  code points (cached per `String`); byte operations are explicit (`byte_*`).
- **Per-operation filesystem errors:** Each module under `files/` defines its
  own minimal error union with fixed platform-independent wording and
  `OtherOs(Int)` for unmapped errnos. `console/` owns standard streams;
  `terminal/` owns interactive TTY modes/events; `process` captures output
  while `terminal/run` hands over the controlling terminal.
- **Strict, spec-compliant pure codecs:** `json` (RFC 8259, exact-spelling
  `JsonNumber`), `toml` (v1.0.0), `csv` (RFC 4180), `url` (RFC 3986),
  `network/http` (RFC 9112) + zero-permission `network/http_test`, pure-Blorp
  TLS 1.3 (`network/tls`, `certificates`, ChaCha20-Poly1305, AES-128-GCM,
  X25519, P-256), `wav` (RIFF/WAVE), and standalone `packages/yaml` (strict
  YAML 1.2.2 Core Schema), `packages/postgres`, and `packages/routing`.
- **Streamed HTTP handlers are lent an exchange:** `serve_http_streamed` lends
  each handler an `HttpExchange` that cannot leave it, so content is read and a
  response sent in parts in bounded memory, a request is answered at most once,
  and a slow client is bounded by a timeout and a lowest rate. Connection
  progress is a lock-free, generation-checked handle used by one fiber.

## Compiler, Tooling, and CI

- **One-way pure pipeline:** `lex -> parse -> load -> namespace -> check ->
  specialize -> lower -> own -> verify -> evaluate -> emit`. After loading,
  every phase (including diagnostic rendering) is pure and communicates via
  immutable sealed products; identities (`NameId`, declaration IDs) replace raw
  spellings after lex/parse.
- **Compile-time evaluation (CTFE):** Pure module constants evaluate once at
  compile time with fixed deterministic bounds (7.5M ops, 1M elements, depth
  10,000), canonical `NAN`, and exact-only float operations (host-dependent
  `libm` transcendentals stay runtime-only).
- **Lazy library checking:** `check` elaborates standard library bodies only
  when reached by the program (`whole_library.test.brp` checks every library
  body in CI).
- **Documentation and LSP:** `---` doc blocks plus folder `README.md` pages
  drive `blorp doc` (`--check`, `--undocumented`, `--json`) and `blorp lsp`
  hover/completions; library files are served via `workspace/textDocumentContent`
  from the embedded library table.
- **Self-hosted bootstrap:** `blorp/bootstrap.env` pins an immutable SHA-256
  verified seed release built and published by `.github/workflows/after-landing.yml`.
