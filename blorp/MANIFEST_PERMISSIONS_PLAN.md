# Program Manifests and Finer-Grained Permissions

Status: revision 9 (2026-12-21, aligned with `main` `5431a3946`: L1, L2, and L3 landed, and **L4** splits internal `network/_dns` & `network/_tcp` helpers and annotates all 23 target-bearing stdlib gateways across `files/*`, `network/*`, `process`, and `terminal.run`). Next: **L5** runtime predicate guards.

## Problem

Blorp has coarse twelve-domain static permissions (`PERMISSIONS_PLAN.md`) and trusted first-party packages (`PACKAGES_AUDIO_PLAN.md`), leaving two coupled gaps:

1. **No formal program or dependency manifest:** A repository cannot set per-program ceilings (read-only `blorp lsp` vs write-capable `blorp compile`) or pin third-party dependencies with deny-by-default ceilings:

```sh
blorp compile --program billing
```

```text
blorp: error: unknown option `--program` for blorp compile
help: run blorp help compile to list its options
```

Expected: `blorp.toml` pins dependency sources, SHA-256 hashes, and `restrict_to` ceilings (default `[]`) at top level, declares each program's `entry` and each test target's `paths` along with `restrict_to` and `dependencies` (`dep.restrict_to ⊆ target.restrict_to`), enforces app `allow` and dependency ceilings statically, and verifies coarse `restrict_to` in `verify`.

2. **All-or-nothing runtime permissions:** Once an app places a dependency inside `allow Network:`, a compromised update can redirect requests to `evil.com` or drop to raw `tcp.with_connection`:

```blorp
allow Network(http.send(check_stripe)):
    stripe_sdk.charge(token, cents)
```

```text
main.brp:1:14: error: expected `:` after permissions
help: separate multiple permissions with `,` and end the header with `:`
```

Expected: `allow` narrows statically to declared stdlib/package gateways (including narrowing nested `allow B:` with `B ⊆ outer.effective`) and attaches `pure (...) -> Bool` predicates whose `False` returns the gateway's `PermissionDenied` without OS calls; `disallow` is coarse-only, standalone, and idempotent.

## Background

- **Permissions (`blorp/PERMISSIONS_PLAN.md`, C0–C4):** `src/common/syntax/permissions.brp` defines 12-`Bool` `PermissionSet` (12 B). `src/common/analysis/check/permissions.brp` runs `CheckScopeStructure` → `InferSummaries` → `VerifyPermissions` (including generic/trait `ActiveMock` discharge from `55ec0d9de`) and erases permission scopes before `specialize`.
- **Constant attribution & Pass 2 gating:** `permissions.brp` previously hardcoded constant `module_role = UserModule` (`CheckedConstant` carries `id`, whose module lives in `parsed.declarations.inventory_constants()`), and Pass 2 skips un-scoped bodies when `has_scoped_flows` is `False`.
- **Tests (`TEST_RUNNER_PLAN.md`):** Tests live in `*.test.brp` (`ModuleKind.TestModule`), discovered and run by `blorp test` (`src/test/test_command.brp`). `assemble.brp`'s `prepare_test_entry` synthesizes `<test entry>` with an `event_reporter` lambda wrapping `allow Console, FileWrite: _test_runner.report_event(ARGUMENTS, EVENT)` (`_test_runner.brp` uses `console/output` and `builtin("test.record", FileWrite)`). `mock` is governed strictly by lexical place (`place_may_mock`: only inside `test` or `test func`).
- **Trust tiers (`src/common/syntax/source.brp`, `src/common/analysis/load/load.brp`):** `ModuleKind` has exhaustive `is_user_code`, `is_readonly_module`, and `opens_private_of` (`TestModule` opens privates of `UserModule` only). `PackageModule`/`InternalPackageModule` hold trusted first-party packages (`blorp/packages/audio`). Third-party dependencies form one flat, content-addressed, source-only layer with no solver or build scripts.
- **Networking, builtins & TOML:** `standard_library/network/http_client.brp` (`send`, `get`, `send_following`), `network/dns.brp`, `network/http_server.brp`, `network/tcp.brp`, and `termination.brp` are in `standard_library/`. `61bfabe21` specializes direct calls to builtin-bodied functions straight to their `RuntimeOperation` (unless mocked). `standard_library/toml.brp` parses TOML v1.0; `sha256.brp` + `hex.brp` provide SHA-256 (already compiled by `test_command.brp` under `blorp-seed-7257b3dfca82`).
- **Settled by Keith (2026-12-13 & 2026-12-19):**
  - `Bool` checks (`True` = allow, `False` = deny); no policy DSLs; `Network(http.send(check_stripe), tcp.with_connection)` syntax; explicit gateway denial errors; top-level `[dependencies]` with multi-version aliases and `restrict_to` directly on each dep (D4, `snake_case`, default `[]`); flat third-party deps (D1); canonical `module/path.func` manifest gateway spelling (D2); positional multi-arg predicates (D3); decoupled test-only mocking; narrowing nested `allow B:` replacing static `effective` while AND-composing runtime predicates; coarse-only, standalone, idempotent `disallow`.
  - Split and land **L1** first on `52cc2d1a0`, then re-port **L2** onto landed L1 + `55ec0d9de`.
  - `[programs.<name>]` keeps `entry = "..."`, owned by `blorp compile --program <name>` and `blorp run --program <name>`.
  - `[tests.<name>]` uses `paths = [...]` (non-empty list of files/directories walked for `*.test.brp`), owned solely by `blorp test` (`blorp test --target <name>`, plus plain `blorp test` with no paths/target running all `[tests.*]` targets when `./blorp.toml` defines `[tests.*]`; explicit `blorp test PATH ...` walks those paths directly). Drop `--test` from `blorp compile` and `blorp run`.
  - Keep flat-gateway rule (`GatewayCallsOtherGateway`) and split internal `network/_dns` / `network/_tcp` helpers in L4 so `http_client.send`, `dns.lookup`, and `tcp.with_connection` are independent `Network` gateways.

## Proposed solution

Deliver manifests and finer-grained permissions over one 16-byte bitwise `CapabilitySet` and flat stdlib/package gateways across three decoupled phases, preserving zero runtime overhead when unused.

### Phase 1: Program & Dependency Manifest (`blorp.toml`) — coarse permissions (L1)

- **Manifest & CLI (`src/common/analysis/load/manifest.brp`, `compile_command.brp`, `run_command.brp`, `test_command.brp`):**
  - Parse `blorp.toml` strictly via `toml.brp` with byte-offset span lookup for `blorp.toml:line:col` diagnostics/notes; reject unknown keys, duplicate aliases, invalid hashes, and `dep.restrict_to ⊄ target.restrict_to`.
  - `[dependencies.<alias>]` declares `from`/`path`, `hash` (`"sha256:<64-hex>"`, required on `from`, optional/verified on `path` via deterministic sorted-DFS `directory_sha256` rejecting symlinks/special files), and `restrict_to` (default `[]`).
  - `[programs.<name>]` declares `entry`, `restrict_to` (default `[]`), and `dependencies = [...]`; used via `blorp compile --program <name>` and `blorp run --program <name>`.
  - `[tests.<name>]` declares `paths = [...]` (non-empty list of `.test.brp` files and/or directories), `restrict_to` (default `[]`), and `dependencies = [...]`; used via `blorp test --target <name>` and plain `blorp test` (when `./blorp.toml` defines `[tests.*]` and no `PATH` is given). Explicit `blorp test PATH ...` walks those paths directly without a manifest target.
- **Trust tier (`source.brp`, `load.brp`, `signatures.brp`, `permissions.brp`):**
  - Add `DependencyModule | InternalDependencyModule` to `ModuleKind` (`is_user_code == False`, `is_readonly_module == True`, `is_dependency_module == True`, `opens_private_of(TestModule, DependencyModule) == False`) and `PermissionInDependencyModule` / `MockInDependencyModule`.
  - Dependencies cannot declare any `builtin(...)`, gateway checks, `foreign func`, `test func`, `mock`, `allow`, or `disallow`; cannot import `_base`, internal stdlib/package modules, `UserModule`, `TestModule`, or other dependencies (D1); and cannot shadow stdlib/packages. Targets may import only their listed `dependencies`.
- **Static checks (`src/common/analysis/check/permissions.brp`):**
  1. Resolve each constant's `ModuleKind` via `inventory_constants()` instead of hardcoding `UserModule`.
  2. Enforce `dep.restrict_to ⊆ target.restrict_to` at manifest load and app/test `allow A ⊆ target.restrict_to` in Pass 0.
  3. Walk every elaborated `DependencyModule` function, lambda, and constant unconditionally in Pass 2 and enforce `(direct ∪ returned.invoked.direct ∪ returned.nested.direct) ⊆ dep_restrict_to[D]` (closing direct, `NamedCallable`, lambda, constant, and trait smuggling while leaving `param_flows` uncharged for app callbacks).
  4. **Unit test `restrict_to = []` & `_test_runner`:** Exempt `AllowExceedsRestrictTo` solely for `synthesized_entry`'s compiler-synthesized `event_reporter` lambda (`lambda.root == FunctionRoot(synthesized_entry)`), never for user `test` or `test func` bodies.
- **Defense-in-depth (`src/common/codegen/verify/verify.brp`, `specialize.brp`, `generate_c.brp`):**
  - Pass `restrict_to: Option[PermissionSet]` and `test_harness_reporter: Option[FunctionInstanceId]` (set only when `parsed.synthesized_entry`, identifying `_test_runner.report_event`) to `verify_with_policy`.
  - Walk reachable functions from `entrypoint` (+ constants), tracking active lexical `PushMocks` / `PopMocks` frames so mocked targets (`UserFunction(id)`) are skipped while active and escaped closures (`FreeCallableDefinition` / `CapturedCallableDefinition`) remain checked with empty active mocks. Skip `UserFunction(reporter_id)` only for `test_harness_reporter`, and assert every reached `RuntimeFunction(op)`'s coarse `runtime_effect(op)` lies within `restrict_to` (keeping the zero-cost `List[Bool]` fast path when `mocked_functions` is empty, and skipping policy BFS completely when `restrict_to.is_none()`).

### Phase 2: `CapabilitySet`, Scope Rules, and Flat Static Gateways (M1 + L2 + L3 + L4)

- **16 B bitwise `CapabilitySet` (`src/common/syntax/permissions.brp`):** Replace 12-`Bool` `PermissionSet` inside `check/permissions.brp` with `fixed record CapabilitySet { residual: Int, gateways: Int }` (16 B) and 3-variant `ScopeBound` (`Unscoped | DisallowedOnly(CapabilitySet) | ScopedTo(CapabilitySet)`), integrated cleanly with `main`'s generic/trait `ActiveMock` engine (`55ec0d9de`).
- **Narrowing nested `allow` & standalone, coarse-only, idempotent `disallow`:** Replace `NestedAllow` with `NestedAllowEscalation`/`NestedAllowDisallowed`; remove `DisallowOutsideAllow`/`DisallowInactivePermission`; enforce all 5 `ScopeBound.DisallowedOnly` soundness rules (`violated_in_bound`, split `constrain_params_scope` vs `mark_params_invoked`, `GenericTraitCall.ambient`, `ScopedParamBound.bound`, `has_scoped_flows`).
- **Explicit flat stdlib/package gateways (`signatures.brp`, `bodies.brp`):** `_ ?= check_permission(Domain, target, denial)` and `builtin("label", Permission, deny = ErrExpr)` checked and 100% erased in `check` in L2; flat sealing (`GatewayCallsOtherGateway` ban) + thin wrapper inheritance + manifest `"Domain(mod/path.func)"` ceilings; formatter + LSP + `grammar.ebnf` + `README.md`.
- **L3 (seed rotation):** Pin L2 in `blorp/bootstrap.env` so the bootstrap seed parses `check_permission` and `deny =`.
- **L4 (stdlib gateway annotations):** Split internal helpers (`network/_dns`, `network/_tcp`) so `network/http_client.send`, `network/dns.lookup`, and `network/tcp.with_connection` are independent flat `Network` gateways (with `http_client.get` / `send_following` inheriting `http_client.send` across every `3xx` redirect, and `tcp.serve_at` inheriting `tcp.with_listener`); annotate target-bearing `files/*`, `network/*`, and `process` gateways; add `PermissionDenied` to `ConnectError`, `FindProgramError`, `LookupError`, and `HttpError`; update `permissions_audit.test.brp`.

### Phase 3: Runtime `pure (...) -> Bool` Checks in `allow` (Spike G1 + L5)

- **Parsing, checking & scope handling:** Type-check `gw(pred)` predicates against `pure (Target...) -> Bool`; reject `scoped` captures; enforce guarded-closure no-escape; compose outer-before-inner AND predicates across nested and cross-function `allow` blocks.
- **Lowering, specialization, ownership, verification & C runtime:**
  - **Dead-guard elision:** Unguarded scopes erase in `check`; gateways with zero guarded scopes fold to `Ok(void)` before `lower` (**0 B, 0 insns, 0 allocs**).
  - **Direct-builtin interaction (`61bfabe21`):** Exempt guarded `builtin(..., deny = ...)` gateways from direct-builtin inlining in `specialize.brp` (alongside `is_mocked_target`) so their runtime guard check always runs.
  - **Frame push/pop & verification:** Mirror `main`'s proven `PushMocks` / `PopMocks` + `assert`/`?=` scope-splitting and `verify.brp` stack-balance verification for `PushGuard` / `PopGuard` frames (`blorp_guard_frame` on `struct blorp_task` when fibers exist, `_Thread_local`/`static` head when fiberless, verified under `BLORP_LEAK_CHECK=strict` and `test-runtime-tsan`).

## Code

**`blorp.toml` schema (L1 coarse; L2 extends `restrict_to` with `"Domain(mod/path.func)"`):**

```toml
[dependencies]
stripe_v1 = { from = "vendor/stripe-1.4.0", hash = "sha256:133abf19e40c7a219a01b2c3d4e5f60718293a4b5c6d7e8f90123456789abcde", restrict_to = ["Network"] }
json_utils = { path = "vendor/json_utils" }  # restrict_to defaults to []

[programs.billing]
entry = "src/billing/main.brp"
restrict_to = ["Console", "Network"]
dependencies = ["stripe_v1", "json_utils"]

[tests.unit]
paths = ["src"]                              # restrict_to defaults to []
dependencies = ["json_utils"]

[tests.integration]
paths = ["tests/integration"]
restrict_to = ["FileRead", "Network"]
dependencies = ["stripe_v1", "json_utils"]
```

```sh
blorp compile --program billing -o billing.c
blorp run --program billing -- --port 8080
blorp test --target unit --filter "billing" --verbose
blorp test                                   # runs [tests.unit], then [tests.integration]
blorp test src                               # raw directory walk without manifest target
```

## Scope and non-goals

**In scope:** `blorp.toml` (`toml.brp` + `sha256.brp`), `blorp compile/run --program`, `blorp test [--target]`, `DependencyModule`, coarse/gateway `restrict_to`, anti-smuggling, synthesized `_test_runner` exemption + `verify_with_policy`; 16 B `CapabilitySet`, narrowing nested `allow`, standalone/coarse-only/idempotent `disallow`; `check_permission`/`deny =`, `allow` gateways + `allow (...):`/`disallow (...):`; `blorp_guard_frame` + dead-guard elision; formatter, LSP, `grammar.ebnf`, `README.md`.

**Non-goals (separate plans):**
- Test-only function mocking (`mock` — already landed on `main` in `6f9996c0c`, `55ec0d9de`, `f6538f2e1`).
- Network fetcher/registry/transitive solver (Phase 1 verifies local/cached directories); kernel `Directory` (`openat`/`O_NOFOLLOW`), `detach` heap-cloned guard chains, audit sinks, `ForeignCall` verification (`FFI_PLAN.md`).

## Testing & acceptance criteria

Every landing uses TDD, writes `.test.brp` tests (`test "..."` + `assert`), checks exact diagnostic text/help/spans, and passes `format-check`, `test-compiler`, `test-target-components`, `test-e2e-platform`, `test-e2e-language`, `blorp doc --check`, `scripts/blorp-fixpoint --prove`, and `self-compile-cost`.

- [x] **L1 (on `52cc2d1a0`):** `blorp.toml` (`[dependencies]`, `[programs.*]` with `entry`, `[tests.*]` with `paths`) rejects unknown keys, symlinks/bad hashes, dep shadowing, and `dep.restrict_to ⊄ target.restrict_to`; rejects a dep adding `FileRead` (direct, closure, constant, trait) with manifest + call-chain notes; `verify_with_policy` rejects forged out-of-ceiling `RuntimeFunction`s and escaped closures while respecting `PushMocks`/`PopMocks` (including generic/trait mocks) and exempting `_test_runner.report_event` on synthesized test entries; `blorp test --target` and plain `blorp test` with `[tests.*]` run with default `restrict_to = []`; `README.md` updated; fixed-input self-compile allocs ≤ +0.2%, insns ≤ +0.5%.
- [x] **L2 (on `a3023be4d`):** 16 B `CapabilitySet` + 24 B `ScopeBound`, narrowing nested `allow`, standalone/idempotent coarse-only `disallow`, parenthesized `allow (...):`/`disallow (...):`, gateway/predicate syntax, `check_permission`/`builtin(..., deny = ...)` checked and 100% erased in `check`, flat gateway sealing & ban, manifest `"Domain(mod/path.func)"` parsing & ceilings, integrated with `55ec0d9de` generic/trait `ActiveMock`, LSP completion/tokens, `grammar.ebnf` + `README.md`, `PermissionDenied` variants on `ConnectError`/`FindProgramError`/`LookupError`/`HttpError`.
- [x] **L3 (on `e8fad17d6`):** Seed rotation pinning `blorp-seed-e8fad17d6300` in `blorp/bootstrap.env` (hosting L2 `6808ddd3e` plus `e8fad17d6`; all three platforms emit identical compiler C `e5d1e589e268c6b4...`).
- [x] **L4 (on `5431a3946`):** Split internal `network/_dns` & `network/_tcp`, annotate all 23 target-bearing stdlib gateways (`files/*`, `network/http_client`, `network/dns`, `network/tcp`, `process`, `terminal.run`) with 5 thin wrappers inheriting automatically (`fold_lines`, `serve_at`, `get`, `send_following`, `output`), update `permissions_audit.test.brp`, permission check suites, and `standard_library/README.md`.
- [ ] **L5:** Runtime `Bool` checks, `PushGuard`/`PopGuard` aligned with `PushMocks`/`PopMocks` & `assert`/`?=` splitting, `specialize.brp` direct-builtin exemption for guarded gateways, `blorp_guard_frame` (fiber + fiberless), dead-guard elision (0 overhead when unused), strict leak check + `test-runtime-tsan`, `README.md`, LSP polish.

## Release strategy

| Landing | Content | Prod-line budget | Fixed-input cost ceiling |
| :--- | :--- | ---: | :--- |
| **L1** | `manifest.brp`, `DependencyModule`, `blorp compile/run --program`, `blorp test [--target]`, constant/Pass-2 dep checks, `_test_runner` exemption, `verify_with_policy` (mock- & callable-flow-aware), `README.md` | +3,900 (corrected from +2,600 -> +3,200 -> +3,900; actual +3,821 net prod) | +0.2% allocs, +0.5% insns |
| **L2** | 16 B `CapabilitySet` (M1), narrowing `allow` + standalone/coarse-only/idempotent `disallow`, `check_permission`/`deny =`, syntax/format/LSP/manifest gateways, `ActiveMock` integration, `PermissionDenied` variants | +3,800 (corrected from +3,700; actual +3,774 net prod) | +0.2% allocs, +0.5% insns |
| **L3** | Seed rotation pinning L2 (`blorp/bootstrap.env`) | `bootstrap.env` | N/A |
| **L4** | Internal `network/_dns` & `network/_tcp` split, annotate 23 stdlib gateways (`files/*`, `network/*`, `process`, `terminal.run`), `permissions_audit.test.brp` | +200 (actual +184 net prod) | +0.3% allocs, +0.5% insns |
| **L5** | Runtime `Bool` checks, `PushGuard`/`PopGuard`, `specialize` direct-builtin guard exemption, `blorp_guard_frame` + elision, G1, `README.md`, LSP polish | +900 | +0.2% allocs, +0.5% insns |

## L1 Results (2026-12-19)

- **Line-budget correction (coordinator delegation):**
  - First adjustment (`+2,600` -> `+3,200`): absorbed `[tests.*].paths` schema + `blorp test --target` + multi-target default `blorp test` + per-target `.blorp-cache` scoping (`test_command.brp` +246, `manifest.brp` +220, `load.brp` +65) and mock-stack-aware `verify_restrict_to_policy` (+150), partially offset by dropping `_test_output.brp` / `RuntimeTestOutput` (-133).
  - Second adjustment (`+3,200` -> `+3,900`): absorbed code-review soundness and false-positive fixes — local callable-value flow tracking + `type_may_hold_callable` + `ExecuteLoop` fixed-point + selection-edge propagation in `verify.brp` (+601), unhashed `path` dep `verify_dependency_src_tree` + keyword alias rejection in `manifest.brp` (+43), dependency root rejection in `load.brp` (+27), and shared `validate_exclusions` across `source_walk.brp` / `test_command.brp` (-13).
- **Line counts (`main..HEAD`, separated):**
  - Production (`blorp/src`, `blorp/standard_library`, `blorp/packages`): 21 files, `+4,102 / -281` (**+3,821 net lines**; within `<= +3,900`).
  - Tests (`blorp/test`): 13 files, `+2,644 / -35` (**+2,609 net lines**).
- **Matched self-compile cost:**
  - Host: Darwin `25.6.0` `arm64`, `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
  - Revisions: base `52cc2d1a0` (`main`), measured candidate code revision `7f0dcc98a` (`feat/manifest-permissions-l1-main`; zero `.brp` diff to the final docs-amended commit).
  - Command: `blorp/scripts/self-compile-cost main HEAD --rounds 3 --stage2` (default `-O2`, `-DBLORP_MEMORY_DIAGNOSTICS=1` for diagnostic pass).
  - Raw samples: `blorp/build/self-compile-cost/52cc2d1a0-7f0dcc98a/run-mydr13py/`.
  - Fixed-input allocations: `19,672,990` -> `19,672,991` (**+0.0000%**, ceiling `<= +0.2%`).
  - Fixed-input peak heap: `270,763,733` -> `270,763,797` B (**+0.0000%**).
  - Fixed-input instructions (3 rounds): base `[19,944,588,712, 19,959,512,510, 19,970,442,552]` (median `19,959,512,510`) -> candidate `[20,001,026,307, 19,958,700,221, 19,962,343,815]` (median `19,962,343,815`, **+0.0142%**, ceiling `<= +0.5%`).
  - Own-source allocations: `19,672,990` -> `20,619,207` (+4.8097%); peak heap `270,763,732` -> `281,020,943` B (+3.7883%); instructions (3 rounds): base `[19,955,109,528, 20,003,764,231, 19,976,542,078]` (median `19,976,542,078`) -> candidate `[20,903,479,550, 20,919,206,781, 20,941,301,509]` (median `20,919,206,781`, +4.7189%).
  - Stage-2 allocations: `19,672,990` -> `19,672,990` (**+0.0000%**); peak heap: `270,763,736` -> `270,763,736` B (**+0.0000%**); instructions (3 rounds): base `[20,028,172,305, 19,992,322,871, 19,993,935,427]` (median `19,993,935,427`) -> candidate `[20,019,074,664, 19,964,626,756, 19,990,769,451]` (median `19,990,769,451`, **-0.0158%**).
  - Output identity: fixed-input C identical (`53fc92d3393937e2`); stage-2 fixed-input C identical (`53fc92d3393937e2`).

## L2 Results (2026-12-21)

- **Line-budget correction (coordinator delegation):**
  - Routine adjustment (`+3,700` -> `+3,800`): the original `+3,700` ceiling was estimated from pre-split `3416c7e8e` (`+3,666` net prod lines). The `+74`-line delta reflects `+65` lines of module header/import overhead for the new 9th module `check/permission/gateways.brp` (matching `main`'s 8-module `check/permission/` split), `+10` lines for `LookupError.PermissionDenied` and `HttpError.PermissionDenied` (added to `main` after `3416c7e8e`), `55ec0d9de` generic/trait `ActiveMock` integration, and code-review fixes (`check_erased_scopes`, pipe-string `deny =` formatting, iterative `reach_scoped_body_gateways`).
- **Line counts (`main..HEAD`, separated):**
  - Production (`blorp/src`, `blorp/standard_library`, `blorp/packages`): 34 `.brp` files, `+4,751 / -977` (**+3,774 net lines**; within `<= +3,800`).
  - Tests (`blorp/test`): 22 files, `+2,195 / -78` (**+2,117 net lines**; includes `gateway_permissions.test.brp` and the `lookup_errors/append_modules` compile-allocation ceiling refresh from `2,107,188` to `2,488,490` after L2's `+961` net lines in the compiler's own `syntax`/`parse`/`assemble` modules that fixture compiles; runtime allocations unchanged at `1,091`).
  - Docs and grammar (`blorp/README.md`, `blorp/grammar.ebnf`, `blorp/standard_library/README.md`): 3 files, `+65 / -31` (**+34 net lines**).
- **Code review & verification:**
  - `permission-code-reviewer`: 0 blockers, 3 should-fixes (lambdas inside erased `deny =`/`check_permission` arguments now checked via `check_erased_scopes`, multi-line pipe-string `deny =` formatting in `emit_builtin_body`, iterative `reach_scoped_body_gateways` + rejoined `resolve_functions` doc comment), 2 nits (module docstrings, `TooManyGateways` test + `help:` text assertions); all addressed and re-verified.
  - Passed `format-check`, `blorp doc --check ./blorp/src ./blorp/standard_library ./blorp/packages`, `test_doc` (24/24), `test_grammar` (89/89), `test-target-components` (all 7 shards, 0 leaks), `test-e2e-language` (all 4 shards, 0 leaks), `test-e2e-platform` (all shards, 0 leaks), and `scripts/blorp-fixpoint --prove` (A/B/C source identity `fc6b93156e88ebdb0e93a9024eeafcd3d5ab43a19bd0b1bbdc6ed1345008fb33`, 389/389 fixtures identical).
- **Matched self-compile cost:**
  - Host: Darwin `25.6.0` `arm64`, `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
  - Revisions: base `a3023be4d` (`main`), measured candidate code revision `fc3628695` (`feat/manifest-permissions-l2-main`; zero `.brp` diff to the final docs-amended commit).
  - Command: `blorp/scripts/self-compile-cost main HEAD --rounds 3 --stage2` (default `-O2`, `-DBLORP_MEMORY_DIAGNOSTICS=1` for diagnostic pass).
  - Raw samples: `blorp/build/self-compile-cost/a3023be4d-fc3628695/run-uw3ns3a_/`.
  - Fixed-input allocations: `20,483,207` -> `20,483,275` (**+0.0003%**, ceiling `<= +0.2%`).
  - Fixed-input peak heap: `279,649,336` -> `279,654,339` B (**+0.0018%**).
  - Fixed-input instructions (3 rounds): base `[20,604,991,726, 20,669,224,550, 20,660,850,785]` (median `20,660,850,785`) -> candidate `[20,700,464,898, 20,702,328,669, 20,696,295,642]` (median `20,700,464,898`, **+0.1917%**, ceiling `<= +0.5%`).
  - Own-source allocations: `20,483,207` -> `21,003,994` (+2.5425%); peak heap `279,649,335` -> `331,279,030` B (+18.4623%, crossing a power-of-two capacity boundary on the larger compiler source; fixed-input peak heap is +0.0018% and stage-2 peak heap is +0.0000%); instructions (3 rounds): base `[20,663,584,748, 20,675,782,269, 20,677,718,058]` (median `20,675,782,269`) -> candidate `[21,232,568,328, 21,220,859,733, 21,239,269,046]` (median `21,232,568,328`, +2.6929%).
  - Stage-2 allocations: `20,331,383` -> `20,331,383` (**+0.0000%**); peak heap: `279,649,339` -> `279,649,339` B (**+0.0000%**); instructions (3 rounds): base `[20,465,944,538, 20,458,057,555, 20,451,016,874]` (median `20,458,057,555`) -> candidate `[20,469,247,639, 20,462,035,610, 20,452,395,189]` (median `20,462,035,610`, **+0.0194%**).
  - Output identity: fixed-input C identical (`5a72ee5a8d8de4f6`); stage-2 fixed-input C identical (`5a72ee5a8d8de4f6`).

## L3 Results (2026-12-21)

- **Seed pinned:** `blorp-seed-e8fad17d6300` (`e8fad17d630090ee996e5c82aabcf584752e64cd`, containing L2 `6808ddd3e` plus `environment/` split and `testing.skip` / sharded e2e runner).
- **Qualification & cross-platform identity:**
  - Linux (`scripts/land release e8fad17d6300`, run `20261221-154132-e8fad17d6300-release-Y3PB`): `seed-arm64` passed (654 s), `seed-amd64` passed (1,329 s), published to `mac-studio:~/blorp-releases/blorp-seed-e8fad17d6300/`.
  - macOS (`scripts/blorp-seed-qualify` on clean `git archive e8fad17d6300`, `aarch64-apple-darwin`): passed (15m58s, `390/390` fixtures identical, 0 leaks).
  - Cross-platform compiler C SHA-256: identical across all three targets (`e5d1e589e268c6b46286af41a28c64a65184704e87ff8883df630fe2e1921bbe`).
  - Digests installed in `~/blorp-seeds`, `~/.cache/blorp/seed`, and `mac-studio:~/blorp-seeds`:
    - `aarch64-apple-darwin`: `3cb68cc47932419dc12c879e5ceb37b862878d0757c9e8a987a3a8807083e872`
    - `x86_64-unknown-linux-gnu`: `ec20229576a788dc1732b4584d81ded03f0ce7bd0dffffdd72dcb80adb62629e`
    - `aarch64-unknown-linux-gnu`: `0f8bafdae3bb5fd8d0555bcc5f25f6fef59cc6b2b128a3658e006d3680a16b2e`

## L4 Results (2026-12-21)

- **Line counts (`main..HEAD`, separated):**
  - Production (`blorp/standard_library/**/*.brp`): 18 `.brp` files, `+215 / -31` (**+184 net lines**; within `<= +200`).
  - Tests (`blorp/test/`): 6 files, `+398 / -96` (**+302 net lines**; audits all 62 permission-bearing public stdlib functions, 23 unique gateway bits + residuals, 5 thin wrappers, black-box gateway isolation/teaching diagnostics, and updates `gateway_permissions`, `permissions`, `mock`, `concurrent_list`, and `dependency_permissions` for gateway-specific diagnostics).
  - Stdlib docs (`blorp/standard_library/README.md`): 1 file, `+10 / -6` (**+4 net lines**).
- **Code review & verification:**
  - `permission-code-reviewer`: 0 blockers, 2 should-fixes (stale `HttpError.PermissionDenied` wording in `standard_library/README.md` / `http_client.brp`, and preserving `BuiltinCallStepNote` coverage in `permissions.test.brp`), 2 import nits (`_tcp.brp`, `http_client.brp`); all 4 addressed and re-verified.
  - Passed `format-check`, `blorp doc --check ./blorp/src ./blorp/standard_library ./blorp/packages`, `test_doc` (24/24), `test-target-components` (0 leaks), `test-e2e-language` (0 leaks, all compile-allocation ceilings unchanged), `test-e2e-platform` (0 leaks), and `scripts/blorp-fixpoint --prove` (A/B/C source identity `3430d348a4083faa23001d3bf906f472ba7b54e05023fc738282a60d41489ff8`, `390/390` fixtures identical).
- **Matched self-compile cost:**
  - Host: Darwin `25.6.0` `arm64`, `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
  - Revisions: base `5431a3946` (`main`), measured candidate code revision `4430412b7` (`feat/manifest-permissions-l4-stdlib`; final amended commit differs only by comment/import cleanup and docs/test assertions, zero generated-code diff).
  - Command: `blorp/scripts/self-compile-cost main HEAD --rounds 3 --stage2` (default `-O2`, `-DBLORP_MEMORY_DIAGNOSTICS=1` for diagnostic pass).
  - Raw samples: `blorp/build/self-compile-cost/5431a3946-4430412b7/run-ml04ll_z/`.
  - Fixed-input allocations: `20,909,403` -> `20,909,403` (**+0.0000%**, ceiling `<= +0.3%`).
  - Fixed-input peak heap: `332,432,226` -> `332,432,226` B (**+0.0000%**).
  - Fixed-input instructions (3 rounds): base `[21,153,095,396, 21,141,818,825, 21,128,880,417]` (median `21,141,818,825`) -> candidate `[21,147,751,890, 21,123,347,070, 21,155,030,938]` (median `21,147,751,890`, **+0.0281%**, ceiling `<= +0.5%`).
  - Own-source allocations: `20,909,403` -> `20,914,017` (**+0.0221%**); peak heap `332,432,225` -> `332,480,493` B (**+0.0145%**); instructions (3 rounds): base `[21,139,672,792, 21,179,754,767, 21,116,777,176]` (median `21,139,672,792`) -> candidate `[21,175,737,590, 21,164,709,419, 21,167,851,906]` (median `21,167,851,906`, **+0.1333%**).
  - Stage-2 allocations: `20,909,403` -> `20,909,403` (**+0.0000%**); peak heap: `332,432,229` -> `332,432,229` B (**+0.0000%**); instructions (3 rounds): base `[21,137,482,219, 21,109,169,139, 21,154,421,205]` (median `21,137,482,219`) -> candidate `[21,164,326,280, 21,138,780,107, 21,129,738,138]` (median `21,138,780,107`, **+0.0061%**).
  - Output identity: fixed-input C identical (`1c922813f617a5ee`); stage-2 fixed-input C identical (`1c922813f617a5ee`).
