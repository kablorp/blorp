# Program Manifests, Finer-Grained Permissions, and Test-Only Mocking

Status: revision 2 (approved by soundness and ergonomics/parser reviews), 2026-12-13, written against `main` (`d385f8c1c`). Awaits Keith's sign-off on D1–D3 before L1.

## Problem

Blorp has coarse twelve-domain static permissions (`PERMISSIONS_PLAN.md`) and trusted first-party packages (`PACKAGES_AUDIO_PLAN.md`), leaving three coupled gaps:

1. **No formal program or dependency manifest:** A repo cannot set per-program ceilings (read-only `blorp lsp` vs write-capable `blorp compile`) or pin third-party deps with deny-by-default grants:

```sh
blorp compile --program billing
```

```text
blorp: error: unknown option `--program`
```

Expected: `blorp.toml` pins dependency sources and SHA-256 hashes once at top level, declares each program's `restrict_to` and per-dep grants (`grant ⊆ restrict_to`, default `[]`), checks app `allow` and dep functions/lambdas/constants against those ceilings, and verifies coarse `restrict_to` in `verify`.

2. **All-or-nothing runtime permissions:** Inside `allow Network:`, a compromised dependency can redirect requests to `evil.com` or drop to raw `tcp.with_connection`:

```blorp
allow Network(http.send(check_stripe)):
    stripe_sdk.charge(token, cents)
```

```text
main.brp:1:14: error: expected `:` after permissions
help: separate multiple permissions with `,` and end the header with `:`
```

Expected: `allow`/`disallow` narrow statically to declared stdlib/package gateways (default-denying unlisted ops), and `allow` attaches `pure (...) -> Bool` predicates whose `False` returns the gateway's explicit `PermissionDenied` error without touching the OS.

3. **No offline unit testing for I/O-calling code:** Tests cannot exercise `allow`-protected I/O without real temp files or sockets:

```blorp
mock FileRead(read_text = fake_read), Network(http.send = fake_send):
    fetch_charge(CONFIG_PATH, EVIL_URL)
```

Expected: in test builds (`--test <name>` / `--test-suite`) only, `mock` replaces value gateways with stateless `pure` handlers, runs *after* production `allow` checks, discharges only mocked gateways statically, and emits zero mock code in application binaries.

## Background

- **Permissions (`blorp/PERMISSIONS_PLAN.md`, C0–C4):** `src/common/syntax/permissions.brp:43-56` defines 12-`Bool` `PermissionSet` (12 B). `src/common/analysis/check/permissions.brp:211-280` runs a three-pass fixed-point (`CheckScopeStructure` → `InferSummaries` → `VerifyPermissions`) over `ValuePermissions` (72 B), `ParamPermissionFlow`, and `GenericTraitCall`; `check.brp:502` erases all permission scopes before `specialize`.
- **Constant attribution & Pass 2 gating (`permissions.brp:5275, 5361, 5391`):** Constants currently hardcode `module_role = UserModule` (`CheckedConstant` carries `id`, whose module lives in `parsed.declarations.inventory_constants()`), and Pass 2 skips un-scoped bodies when `check_all_bodies == False`.
- **Builtins (`src/common/analysis/namespace/builtins.brp:478-545`, `signatures.brp:1357`):** Every impure `RuntimeOperation` maps via `runtime_effect` to `Requires(PermissionSet)`, `LentResource`, `RuntimeFault`, or `RuntimeScheduler`. `signatures.brp:1357` still permits `PureEffect` `builtin(...)` in all modules. `test_permissions_audit.brp` pins all 48 permission-bearing stdlib functions (+ 2 in `packages/audio`). All 10 filesystem error unions already decode wire code `2` into `PermissionDenied`; `tcp.ConnectError` (`network/tcp.brp:81`) and `process.FindProgramError` (`process.brp:94`) lack `PermissionDenied`, and `ListenError.PermissionDenied` hardcodes `<1024` text.
- **Trust tiers (`source.brp:18-61`, `load.brp:174-475`, `NEXT.md:637`):** `PackageModule`/`InternalPackageModule` hold trusted first-party packages (`blorp/packages/audio`). Third-party dependencies are one flat, content-addressed, source-only layer pinned in the app manifest with no solver or build scripts.
- **TOML, hashes, fibers, `verify`, and tests:** `standard_library/toml.brp` parses TOML v1.0 (`Toml` values currently carry no source spans); `standard_library/sha256.brp` + `hex.brp` provide SHA-256. `struct blorp_task` (`codegen/runtime/scheduler.brp:61-89`) owns per-fiber state (`SCHEDULER_RUNTIME` is omitted when `requirements.fibers == False`, `emit.brp:6288`); `concurrent:`/`first:` tasks auto-join in `blorp_scope_wait`. `verify.brp:5430, 5494` walks all `program.functions` in `OwnershipProgram`, where OS calls are `RuntimeFunction(op)`. `LoadMode` (`load.brp:1321-1324`) separates `ApplicationInput` from `TestSuiteInput`, and `assemble.brp:258-270` synthesizes `allow Console: test.write_test_line(line)` around test callbacks.
- **Settled by Keith (2026-12-13):** `Bool` checks (`True` = allow, `False` = deny); no magic policy combinator DSLs; `Network(http.send(check_stripe), tcp.with_connection)` syntax (multi-line lambdas permitted) with `http.send` as the single HTTP gateway taking `pure (HttpRequest) -> Bool`; explicit denial error on checkable gateways; top-level `[dependencies]` in `blorp.toml` (with aliased multi-version coexistence) plus per-program grants; keyword `mock` (`replace` collides with `string.replace`), stateless `pure` handlers on value gateways only in v1 (pure `Bytes`/DI + integration tests for streaming `resource union`s).

## Proposed solution

Deliver all three pillars over one 16-byte bitwise `CapabilitySet` and flat stdlib/package gateways across four decoupled phases, keeping zero runtime overhead when unused.

### Phase 1: Program & Dependency Manifest (`blorp.toml`) — coarse permissions

- **Manifest & CLI (`load/manifest.brp`, `src/main.brp`):** Parse `blorp.toml` strictly via `toml.brp` (extending `toml.brp` or adding a key-locator helper for `blorp.toml:line:col` notes; rejecting unknown keys, duplicate aliases, invalid hashes, and grants exceeding `restrict_to`). Verify SHA-256 (`"sha256:<64-hex>"` via `sha256.brp`) on `from` dependencies; `hash` is optional on local editable `path` dependencies and verified when present. Add `blorp compile --program <name>`, `blorp run --program <name>`, and `blorp compile --test <name>` (retaining ad-hoc single-file compiles and `--test-suite FILE...`).
- **Trust tier (`source.brp`, `load.brp`, `signatures.brp`):** Add `DependencyModule | InternalDependencyModule` (included in `is_readonly_module`, excluded from `is_standard_library` and `is_package_module`). Third-party dependencies cannot declare any `builtin(...)` (pure or impure, fixing `signatures.brp:1357`), gateway hooks, `foreign func`, `allow`, `disallow`, or `mock`; cannot import `_base`, internal stdlib/package modules, `UserModule`, or (under D1) other third-party dependencies; and cannot shadow stdlib or first-party package names. Only dependencies listed in `[programs.<name>.dependencies]` are importable by `<name>`.
- **Static checks (`check/permissions.brp`):**
  1. Look up each constant's declaring `ModuleKind` and `owner_dependency` via `inventory_constants()` instead of hardcoding `UserModule`.
  2. Enforce `dep_grant ⊆ program.restrict_to` at manifest load and every app `allow A ⊆ program.restrict_to` in Pass 0.
  3. Walk every elaborated `DependencyModule` function, lambda, and constant unconditionally in Pass 2 (ignoring `check_all_bodies`) and enforce `(direct ∪ returned.invoked.direct ∪ returned.nested.direct) ⊆ dep_grants[D]`, closing direct-call, `NamedCallable` re-export, lambda, exported-constant, and concrete trait-instantiation smuggling while keeping `param_flows` uncharged for valid app callback delegation.
  4. **Unit test `restrict_to = []` & runner output:** Put a private non-gateway `test.write_line` builtin (authority `RuntimeTestOutput`) in internal `standard_library/_test_output.brp` (`InternalLibraryModule`, unimportable by user/dep code) referenced solely by `assemble.brp`'s `synthesized_entry`, keeping public `test.write_test_line`/`run_suite` on `Console`. Enforce in `permissions.brp` and `verify.brp` that `RuntimeTestOutput` is reachable only from the synthesized test-harness writer, never from test callbacks or dependencies.
- **Defense-in-depth (`verify/verify.brp`):** Pass `Option[PermissionSet]` (`restrict_to`) to `verify`, walk reachable functions from `entrypoint` (+ constants), and assert every reached `RuntimeFunction(op)`'s coarse `runtime_effect(op)` lies within `restrict_to` (exempting `RuntimeTestOutput` only on the synthesized harness writer in `TestSuite` builds).

### Phase 2: Compact `CapabilitySet`, Flat Gateways, and Static Narrowing

- **Exact bitwise 16-byte `CapabilitySet` (`syntax/permissions.brp`):** Replace 12-`Bool` `PermissionSet` inside `check/permissions.brp` with `fixed record CapabilitySet { residual: Int, gateways: Int }` (16 B; 6-set `ValuePermissions` grows 72 → 96 B). Bit `D` (`0..11`) of `residual` represents un-gatewayed raw builtins in domain `D`; `gateways` holds up to 64 dense per-gateway bits assigned during `check`. Whole-domain `D` expands to `{ residual = 1 << D, gateways = DOMAIN_GATEWAYS[D] }`. Because `residual` does **not** dominate `gateways`, `⊆`, `∪`, `∩`, `\`, and `==` form an exact bitwise Boolean algebra (`allow Network: disallow Network(tcp.with_connection):` is plain `effective & ~bit`).
- **Explicit flat stdlib/package gateways (`signatures.brp`, `bodies.brp`):**
  - Only `LibraryModule` and `PackageModule` (never `DependencyModule` or `UserModule`) may declare gateways.
  - **Checkable fallible gateways:** Public stdlib/package functions invoke the stdlib-only contextual intrinsic `_ ?= check_permission(Domain, target_expr, denial_expr)` (e.g., `check_permission(FileRead, path, ReadError.PermissionDenied)`, `check_permission(Network, (address, port), on_error(ConnectError.PermissionDenied))`, `check_permission(Process, command, CaptureError.LaunchFailed(SystemCallError.PermissionDenied))`). If a public function directly wraps a typed builtin, `builtin("label", Permission, deny = ErrExpr)` (`deny =` avoids colliding with multi-permission commas in `parse.brp:5779`) provides the shorthand.
  - **Infallible static/mock-only gateways:** Public infallible I/O functions mark static/mock-only gateway status via `builtin("string.print", Console, mockable)` (for direct `builtin_body` functions like `print`/`random_seed`) or `mockable_gateway(Console)` (for Blorp-bodied infallible ops like `print_bytes`). They support static narrowing (`allow Console(print):`) and Phase 4 `mock`, while `allow Console(print(pred)):` is rejected because infallible ops have no `Result` error return.
  - **Flat-gateway sealing:** Pass 1 seals a gateway's transitive private helpers (e.g., `listen_on → native_listen`) in the same domain `D` into `single_gateway(D, G)` while leaving cross-domain permissions and `param_flows` unsealed, and forbids calling another public gateway in domain `D`. Thin wrappers (`fold_lines → with_reader`, `http.get → http.send`) stay ordinary functions inheriting their underlying gateway automatically.
- **Syntax, formatter & manifest (`parse.brp`, `format/`, `manifest.brp`):**
  - Store structured gateway/predicate nodes and optional outer paren spans on `ParsedPermissionBlock` (`syntax.brp:1343`). Lift `parse.brp:3132` to permit `allow (...):` / `disallow (...):` with trailing commas inside `(...)`; `disallow` rejects `(pred)`.
  - Replace `emit_permission_block`'s unbreakable `HeaderConstruct` / `permission_list_text` (`layout.brp:1594-1606`) with `emit_list` (`hug = True`) + `emit_value(..., InBrackets)` so comments and multi-line lambdas format cleanly.
  - Resolve gateway references in `.brp` via normal imports and in `blorp.toml` via canonical `module/path.func` strings (D2, e.g., `"Network(network/http.send)"`). Phase 2 remains **100% erased** in `check.brp:502`.
  - Add `PermissionDenied` to `tcp.ConnectError` and `process.FindProgramError`; generalize `ListenError.PermissionDenied`'s `<1024` text. `network/dns.lookup` is a gateway too (`Network`, `check_permission(Network, name, LookupError.PermissionDenied)`), so `dns.LookupError` gains it then (HTTP_CLIENT_PLAN.md, section 4).

### Phase 3: Runtime `pure (...) -> Bool` Checks in `allow`

- **Parsing & checking (`parse.brp`, `check/permissions.brp`, `resource_scopes.brp`):**
  - Parse predicates inside `gw(pred)` with `.with_enclosure(Bracketed)` and nested-value context (blocking `?=`/`break` leaks while permitting multi-line `pure func` via existing `lex.brp:2127-2214` bracketed blocks).
  - Type-check each predicate against `pure (Target...) -> Bool`; emit teaching diagnostics on non-callable values, non-`pure` predicates, `allow` using `=` (mock syntax), unimported/wrapper gateways (`http.get` → `http.send`), and infallible gateways given a predicate.
  - Reject `scoped` captures in predicates (`resource_scopes.brp:admit_expression == Ok(False)`).
  - **Guarded-closure no-escape:** Reject escaping any value whose `ValuePermissions` (`invoked ∪ nested`) intersects a guarded gateway via block tail, `?=` `Err`/`None` payloads, or generic `var` reassignment.
  - Same-body syntactic `NestedAllow` remains banned (`permissions.brp:1592`); cross-function `allow` guards compose **outer-before-inner AND**.
- **Lowering, ownership, verification & C runtime (`specialize`, `lower`, `own`, `verify`, `emit`, `runtime/guard.brp`):**
  - **Dead-guard elision:** Unguarded scopes still erase in `check.brp:502`. If a program has zero guarded scopes for gateway `G`, `check_permission` folds to `Ok(void)` before `lower`, and `GUARD_RUNTIME` is omitted (**0 bytes, 0 instructions, 0 allocations**).
  - **Fiber-local + fiberless runtime:** Store `const struct blorp_guard_frame *guards;` on `struct blorp_task` (`scheduler.brp:61`) when `requirements.fibers` is true, plus a `_Thread_local` (or `static` when single-threaded) root head when fibers are absent (`emit.brp:6288`), accessed through `BLORP_NOINLINE` helpers. `blorp_scope_start` initializes child tasks with `task->guards = blorp_guard_head()`.
  - **C11 & ARC safety:** Declare `struct blorp_guard_frame blorp_gf_N` in a C scope dominating all exits, initialize all fields *before* calling `blorp_guard_push(&blorp_gf_N)`, and emit `PopGuard(id, pred)` on every exit (`Yield`, `?=` `Err`/`None` arms, `TransferLoop`), adding `pred` to `LoweredJoin.reads` and `LoweredLoop.body_reads` so `own.brp` drops `pred` strictly *after* `PopGuard`. `verify.brp` asserts empty guard stacks at all returns/transfers. Gateways walk matching frames outer-before-inner using the borrowed callable ABI (zero refcount writes, TSan-clean).

### Phase 4: Test-Only Stateless `mock`

- **Mode & keyword (`lex.brp`, `load.brp`, `assemble.brp`, `permissions.brp`):** Reserve `mock`; promote `LoadMode` (`load.brp:1321`) to `CompilationMode` (`Application | TestSuite`) on `ParsedContents`. Parser accepts `mock` everywhere (so `blorp format` needs no flag); Pass 0 rejects `mock` in all `Application` builds and all stdlib/package/dependency modules.
- **Stateless value-gateway semantics:**
  - `mock FileRead(read_text = fake_read), Network(http.send = fake_send):` (plus multi-line `mock (...):`) takes `pure` handlers matching each value gateway's exact signature (`pure (Args...) -> ReturnType`, including infallible `print`/`random_seed`). Rejects `resource union` acquisition gateways (`with_reader`, `with_connection`) in v1, pointing to pure `Bytes`/DI or integration tests.
  - Track `active_mocks` orthogonally to `ActiveAllow`: `mock` may wrap production functions containing `allow`/`disallow` and may nest (innermost `mock` wins); `disallow G:` inside `allow` still statically forbids calling `G` even under an outer `mock G`.
  - **Strict two-phase gateway execution:** Phase 1 runs active `allow` `Bool` checks outer-to-inner (`False` → `Err(PermissionDenied)` before any `mock` runs); Phase 2 (emitted in `TestSuite` builds only, wrapping the gateway entry *after* Phase 1) dispatches to the innermost matching `mock` frame and returns its value directly.
  - **Offline Pass 2 & `specialize` elision:** In `TestSuite` builds, Pass 0 waives `allow G ⊆ restrict_to` for mockable gateways and Pass 2 enforces `(direct ∪ internal_allows) ⊆ (test.restrict_to ∪ active_mocks)` at every test callback root. Before/during `specialize`, any mocked gateway whose capability is *not* in `test.restrict_to` replaces its OS body with an unreachable trap so `native_*` (`SystemCall`) is never specialized and `verify.brp` still verifies `restrict_to = []`. `Application` builds emit zero mock code.
  - **LSP:** Detect `TESTS: TestSuite` modules and manifest `[tests.*]` entries in `blorp lsp` so `mock` blocks do not false-error.

## Code

**1. `blorp.toml` schema (Phases 1 & 2, canonical `module/path.func` gateway spellings per D2):**

```toml
[dependencies]
stripe_v1 = { from = "https://pkgs.example/stripe-1.4.0.blorpkg", hash = "sha256:133abf19e40c7a219a01b2c3d4e5f60718293a4b5c6d7e8f90123456789abcde" }
stripe_v2 = { from = "https://pkgs.example/stripe-2.0.0.blorpkg", hash = "sha256:9d12ab4401ef88128a7b6c5d4e3f201908172635445362718091a2b3c4d5e6f7" }
json_utils = { path = "vendor/json_utils" }

[programs.billing]
entry = "src/billing/main.brp"
restrict_to = ["Console", "Network(network/http.send)"]
[programs.billing.dependencies]
stripe_v2 = ["Network(network/http.send)"]
json_utils = []

[programs.migration]
entry = "src/migrate/main.brp"
restrict_to = ["Console", "Network(network/http.send)"]
[programs.migration.dependencies]
stripe_v1 = ["Network(network/http.send)"]
stripe_v2 = ["Network(network/http.send)"]

[tests.unit]
entry = "test/billing_test.brp"        # restrict_to defaults to []

[tests.integration]
entry = "test/net_test.brp"
restrict_to = ["FileRead", "Network(network/tcp.with_listener, network/tcp.with_connection)"]
```

**2. Compact bitwise `CapabilitySet` (Phase 2):**

Current (`blorp/src/common/syntax/permissions.brp:43-56`):

```blorp
fixed record PermissionSet {
    console: Bool,
    terminal: Bool,
    ...
    foreign_code: Bool
}
```

After Phase 2 (16 bytes; whole-domain `D` sets `residual = 1 << D` and `gateways = DOMAIN_GATEWAYS[D]`):

```blorp
fixed record GatewayId {
    permission: Permission,
    bit_index: Int -- 0..63 in `gateways`
}

fixed record CapabilitySet {
    residual: Int, -- bits 0..11: un-gatewayed raw builtins per domain
    gateways: Int  -- bits 0..63: dense registered stdlib/package gateways
}
```

**3. Constant attribution fix (Phase 1):**

Current (`blorp/src/common/analysis/check/permissions.brp:5269-5279`, repeated at `5385-5395`):

```blorp
const_ctx: BodyContext = {
    ...
    module_role = UserModule,
    ...
}
```

After Phase 1: look up `constant.id`'s declaring module via `parsed.declarations.inventory_constants()` and `parsed.modules`, then check `(const_value.invoked.direct ∪ const_value.nested.direct) ⊆ dep_grants[D]` unconditionally in Pass 2 for every `DependencyModule`.

**4. Stdlib gateway contracts (Phase 2):**

```blorp
-- Blorp-bodied checkable gateway (`standard_library/files/read.brp`):
func read_text(path: Path) -> Result[String, ReadError]:
    _ ?= check_permission(FileRead, path, ReadError.PermissionDenied)
    native_read_text(path.to_string()).map_err(decode_read_error)

-- Polymorphic `with_*` gateway (`standard_library/network/tcp.brp:345-351`):
func with_connection(
    address: IpAddress,
    port: Int,
    timeout: Duration,
    body: scoped (Connection) -> Result[t, e],
    on_error: pure (ConnectError) -> e
) -> Result[t, e]:
    _ ?= check_permission(Network, (address, port), on_error(ConnectError.PermissionDenied))
    ...

-- Direct typed builtin shorthand (when no Blorp wrapper is needed):
func send(request: HttpRequest) -> Result[HttpResponse, HttpError]:
    builtin("http.send", Network, deny = HttpError.PermissionDenied)
```

**5. Surface `allow` / `disallow` / `mock` syntax (Phases 2–4):**

```blorp
-- Production (multi-line allow with inline lambda; Url.authority holds host):
allow (
    Console,
    Network(
        http.send(pure func(req: HttpRequest) -> Bool:
            req.target.authority
                .map(pure func(auth): (auth.host == "api.stripe.com").and(req.method == "POST"))
                .get_or(False)
        )
    ),
    FileRead(read_text(in_assets)),
):
    stripe_v2.charge(token, cents)

-- Test build only (--test unit / --test-suite; restrict_to = []):
mock FileRead(read_text = fake_read), Network(http.send = fake_send):
    blocked = fetch_charge(CONFIG_PATH, EVIL_URL)
    allowed = fetch_charge(CONFIG_PATH, STRIPE_URL)
    (blocked == Err(NetworkFailed(HttpError.PermissionDenied))).and(allowed == Ok("ch_ok"))
```

**6. Runtime guard frame C layout (Phase 3; emitted only when guarded `allow`s exist):**

```c
/* Added to struct blorp_task (scheduler.brp:61) when fibers are emitted;
 * fiberless builds use a static/_Thread_local root head via BLORP_NOINLINE helpers. */
struct blorp_guard_frame {
    uint32_t gateway_id;
    const void *ops;   /* const struct blorp_co_<sig>* */
    void *env;         /* borrowed; owned by enclosing allow's OwnerId */
    const struct blorp_guard_frame *prev;
};

/* Guarded allow entry (declared in C block dominating all PopGuards): */
struct blorp_guard_frame blorp_gf_0;
blorp_gf_0.gateway_id = BLORP_GW_NETWORK_HTTP_SEND;
blorp_gf_0.ops        = (const void *)blorp_v_pred.ops;
blorp_gf_0.env        = blorp_v_pred.environment;
blorp_gf_0.prev       = blorp_guard_head();
blorp_guard_push(&blorp_gf_0);
/* On EVERY exit path (normal, ?= Err arm, break/continue; verified by verify.brp): */
blorp_guard_pop(&blorp_gf_0);
blorp_callable_drop_...(blorp_v_pred);
```

Outer-before-inner evaluation walks `blorp_guard_head()` via a tiny helper so outer guards run first and short-circuit on `0` (`False`) without exposing rejected requests to inner guards.

**7. Target diagnostics:**

```text
<dep:json_utils>/src/decode.brp:42:9: error: dependency `json_utils` requires permission `Network(network/http.send)`, which is not granted in `blorp.toml`
help: audit this dependency update; if intended, add "Network(network/http.send)" to [programs.billing.dependencies].json_utils
blorp.toml:12:1: note: `json_utils` is granted no permissions ([]) for program `billing`

main.brp:3:24: error: expected a pure predicate `(HttpRequest) -> Bool` for `http.send`, got `String`
help: pass a pure function or lambda, such as `http.send(pure func(req): ...)`

main.brp:3:15: error: `print` does not return a `Result`, so it cannot take a runtime permission check
help: write `Console(print)` for static narrowing, or use `mock` in a test build

main.brp:3:15: error: `http.get` is not a permission gateway; it calls `network/http.send`
help: guard `http.send` instead

main.brp:2:5: error: `mock` can only be used in test builds
help: compile with `blorp compile --test <name>` or `blorp compile --test-suite`, or remove `mock`
```

*(Analogous teaching messages reject `gw = fn` inside `allow`, `gw(pred)` inside `mock`, non-`pure` predicates, and `(pred)` inside `disallow`.)*

## Scope and non-goals

**In scope:** `blorp.toml` via `toml.brp` + `sha256.brp` and CLI `--program`/`--test`; `DependencyModule` trust tier; coarse and gateway `restrict_to` and per-dep grants; function/lambda/constant/trait anti-smuggling; coarse `verify.brp` check; 16-byte bitwise `CapabilitySet`; explicit `check_permission` / `deny =` / `mockable_gateway` contracts; `allow`/`disallow` gateway syntax and multi-line `allow (...):`; runtime `Bool` checks via `blorp_guard_frame` with dead-guard elision; stateless test-only `mock` on value gateways; formatter, LSP, `grammar.ebnf`, and `README.md`.

**Non-goals (separate plans):** stateful `mock` spying (`with []`) and virtual-FD streaming `resource union` mocks; network package fetcher/registry/transitive solver (Phase 1 verifies local/cached directories); kernel `resource union Directory` (`openat`/`O_NOFOLLOW`) — pure `Path -> Bool` is lexical; `detach` heap-cloned guard chains; out-of-band denial audit sinks; `ForeignCall` verification (waits on `FFI_PLAN.md`).

## Risks and unknowns

- **Spike M1 (before L2, ≤ 2 h, throwaway branch):** Swap `PermissionSet` (12 B) for 16-byte `CapabilitySet` in `permissions.brp`; run `blorp/scripts/self-compile-cost --rounds 3`. Continue if fixed-input allocs ≤ +0.2% and insns ≤ +0.5%; else keep coarse `PermissionSet` fast path beside an optional sparse gateway map.
- **Spike G1 (before L5, ≤ 3 h, throwaway branch):** Prototype `PushGuard`/`PopGuard` across `?=`, `break`/`continue`, cross-function `allow`, fiberless builds, and `concurrent:` under `BLORP_LEAK_CHECK=strict` and `test-runtime-tsan`. Confirm 0 leaks, 0 races, and balanced pops in `verify.brp`.
- **Seed rotation:** L2 adds `check_permission`/`deny =`/`mockable_gateway`, requiring L3 before L4 adopts them in `standard_library/`. No seed rotation is needed after L6 unless `blorp/src/` or `standard_library/` uses `mock`.
- **Gateway capacity & lexical/HTTP limits:** One 64-bit `gateways` word holds 64 gateways (~30 today; a second `Int` expands locally later). Pure `Path -> Bool` is lexical; future `network/http.send` must re-check `3xx` redirects and pin DNS/TLS.
- **Nearby work:** `TEST_SPEED_PLAN.md` T5c refactors `load.brp`; keep `manifest.brp` pure and pass dependency roots into `load.brp`.

## Dependencies

Existing `standard_library/toml.brp`, `sha256.brp`, and `hex.brp`; seed rotation L3 between L2 and L4. `network/http.send` lands independently; L1–L6 test on existing `files/*`, `network/tcp`, `process`, `environment`, `console`, and `random`.

## Testing

Every landing uses TDD, verifies exact diagnostic text/help/spans, and proves each oracle by breaking the protected rule:

- **L1:** `test_load/test_manifest.brp` (schema, unknown keys, duplicate aliases, version coexistence, SHA-256 on `from`/optional `path`, `grant ⊄ restrict_to`, program import isolation); `test_check/test_dependency_permissions.brp` (direct call, `NamedCallable`, lambda, constant `LEAK`, impure trait, pure `builtin` ban, valid callback delegation); `test_verify/test_restrict_to.brp` (forged `SystemCall` rejected, `RuntimeTestOutput` exempted only in `TestSuite`).
- **L2 / L4:** `test_parse/test_permissions.brp` (gateways, `allow (...):`, trailing commas, header comments, `disallow` rejecting predicates); `test_check/test_gateway_permissions.brp` (bitwise `CapabilitySet` including `allow D: disallow D(gw):`, helper sealing, flat-gateway ban, infallible `print(pred)` rejected, `ConnectError`/`FindProgramError` `PermissionDenied`); `test_format/fixtures/permission_blocks.*`; `test_permissions_audit.brp`.
- **L5:** `test_check/test_permission_guards.brp` (predicate typing, teaching errors, `pure`, no `scoped` capture, guarded-closure no-escape across tail/`?=`/generic `var`); `test_verify/test_guard_balance.brp` (missing `PopGuard` rejected); e2e `test_compile/permission_guards.brp` (allow/deny, outer-before-inner AND, `?=`/`break`/`continue` under strict leak check, fiberless + `concurrent:` under `test-runtime-tsan`, dead-guard C elision).
- **L6:** `test_check/test_mock.brp` (`mock` banned in `Application` and readonly modules, `resource union` gateway rejected, `disallow` dominates `mock`, Pass 2 root check under `restrict_to = []`); e2e `test_compile/mock_io.brp` (offline `read_text`/`print`/`random_seed`, Phase 1 before Phase 2, zero OS `SystemCall` in emitted C under `restrict_to = []`, zero mock code in `Application`); `test_lsp/test_tokens.brp` & `test_completion.brp`.

Narrow loop:

```sh
make -C blorp test-compiler
make -C blorp format-check
make -C blorp test-target-components TEST_SHARDS=1 TARGET_COMPONENT_SOURCES="<owning suites>"
make -C blorp test-runtime-tsan   # L5 & L6
```

Final gate: `scripts/land` from each reviewed worktree (plus `scripts/blorp-seed-qualify` and `test_bootstrap.sh` on L3).

## Acceptance criteria

- [ ] **L1:** `blorp.toml` (`restrict_to = ["Console"]`, `json_utils = []`) rejects a dep adding `FileRead` (direct, returned closure, or constant) with manifest + call-chain notes; `verify.brp` rejects forged out-of-ceiling `SystemCall` IR; `tests.unit` defaults to `restrict_to = []` while printing pass/fail lines; self-compile allocs ≤ +0.2%.
- [ ] **L2 / L4:** `allow Network(tcp.with_connection):` compiles `with_connection`, rejects `with_listener`, supports `allow Network: disallow Network(tcp.with_connection):`, erases 100% in `check` (identical C to `allow Network:`), and matches `blorp.toml` `"Network(network/tcp.with_connection)"`; `test_permissions_audit.brp` passes.
- [ ] **L5:** `allow FileRead(read_text(in_assets)):` returns `Ok` for allowed paths and `Err(ReadError.PermissionDenied)` without OS calls for denied paths; cross-function `allow` runs outer-before-inner AND; `?=`/`break`/`continue` and `concurrent:` pass with 0 leaks and 0 TSan races; unguarded builds emit zero `blorp_guard_frame` C (≤ +0.2% allocs, ≤ +0.5% insns).
- [ ] **L6:** `mock FileRead(read_text = fake_read):` fails in `blorp compile` and passes in `blorp compile --test unit` / `--test-suite`; Phase 1 `allow` runs before `mock`; emitted C for a `restrict_to = []` test has zero OS `SystemCall`s; `Application` binaries emit zero mock symbols.

## Release strategy

| Landing | Content | Prod-line ceiling | Fixed-input cost ceiling |
| :--- | :--- | ---: | :--- |
| **L1** | `manifest.brp`, `toml.brp` spans, `DependencyModule`, `--program`/`--test`, constant/Pass-2 fix, `_test_output.brp`, coarse `verify.brp` | +700 | +0.2% allocs, +0.5% insns |
| **L2** | 16 B `CapabilitySet` (after M1), `check_permission`/`deny =`/`mockable_gateway`, `allow`/`disallow` gateway & `allow (...):` parse/format/`grammar.ebnf`, manifest gateways, `ConnectError`/`FindProgramError` `PermissionDenied` | +750 | +0.2% allocs, +0.5% insns |
| **L3** | Seed rotation pinning L2 (`blorp/bootstrap.env`) | `bootstrap.env` | N/A |
| **L4** | Annotate stdlib/package gateways (`files/*`, `network/tcp`, `process`, `environment`, `console`, `random`), `test_permissions_audit.brp` | +130 | +0.3% allocs, +0.5% insns |
| **L5** | Runtime `Bool` checks, `blorp_guard_frame` (fiber + fiberless), `lower`/`own`/`verify`/`emit` push/pop & elision, no-escape (after G1), `README.md` | +850 | +0.2% allocs, +0.5% insns |
| **L6** | Reserve `mock`, `CompilationMode`, stateless value `mock`, `specialize` offline OS elision, `grammar.ebnf`/`README.md`, LSP test mode | +650 | +0.2% allocs, +0.5% insns |

Each landing is independently green and reverts cleanly (reverting across L3 restores the prior `bootstrap.env` commit first). Line ceilings are pre-spike audit triggers per `AGENTS.md`.

## Decisions

**Settled (Keith, 2026-12-13):** see [Background](#background).

**Open choices for sign-off before L1:**
- **D1. Transitive third-party deps (Phase 1):** Recommend one flat third-party layer (`NEXT.md:637`: deps import only stdlib and first-party packages). *Alternative:* allow transitive deps pinned and explicitly granted in root `blorp.toml` (adding per-function diamond-dep tests).
- **D2. Manifest gateway spelling:** Recommend canonical module-path strings (`"Network(network/http.send)"`, `"FileRead(files/read.read_text)"`) matching `import:` paths with zero ambiguity. *Alternative:* short leaf names (`"Network(http.send)"`) backed by a closed compiler table.
- **D3. Multi-arg gateway predicate shape:** Recommend positional inspectable arguments (`pure (IpAddress, Int) -> Bool` for `tcp.with_connection`, `pure (Path, Path) -> Bool` for `files/rename.rename`) rather than wrapper records. *Alternative:* mint a request record per multi-arg gateway.

## Handback

Each landing (L1–L6) and spike (M1, G1) returns: branch/commit, test and `self-compile-cost` evidence, emitted-C checks (L5–L6), and untouched adjacent findings. Stop and ask the coordinator (or Keith for design choices) if M1/G1 misses its ceiling, a `blorp.toml` or gateway rule turns out ambiguous, or a landing exceeds its line ceiling.
