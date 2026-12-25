# Program Manifests and Finer-Grained Permissions

Status: revision 10 (2026-12-22): L1 to L5 landed, L5 adding runtime predicate guards (see "L5 Results"). The plan is complete.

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

- **Permissions (`docs/PERMISSIONS_PLAN.md`, C0–C4):** `src/common/syntax/permissions.brp` defines 12-`Bool` `PermissionSet` (12 B). `src/common/analysis/check/permissions.brp` runs `CheckScopeStructure` → `InferSummaries` → `VerifyPermissions` (including generic/trait `ActiveMock` discharge from `55ec0d9de`) and erases permission scopes before `specialize`.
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

As built in L5:

- **Targets in the signature (`signatures.brp`):** a gateway's target is a `GatewayTarget`: `NoGatewayTarget`, `TargetParameters(positions)` or `RejectedTarget(error)`, read from the leading `_ ?= check_permission(Domain, target, denial)` (one parameter or a tuple of distinct parameters), or all parameters of a `builtin(..., deny = ...)` gateway. A target of a type parameter's type or a resource is rejected, and so is a check after the first statement, so that a guarded `allow` naming its gateway reports the misplaced check. A check inside an `allow`, `disallow` or `mock` block is not seen here: it is found on demand, when a predicate is given to a function with no check of its own (`misplaced_check_error`). Signatures and `bodies` recognise a check with one test, `bare_check_call`. `bodies` reports a rejected target after its placement errors, at the check statement of a reached gateway and where a guarded `allow` names it. Every gateway's check is its first statement, its denial is pure, and it is not `@tail_recursive`.
- **Predicates in the enclosing scope (`bodies.brp`):** a predicate is checked against `pure (targets) -> Bool` in the scope around the `allow`, an untyped lambda takes the target types, and it is evaluated into a fresh binding before the frame is pushed, in the statement, value and `?=` forms alike. Static meaning is unchanged: `allow FileRead(read_text(in_etc))` grants what `allow FileRead(read_text)` grants.
- **One frame scope in every phase:** `FrameBindings[mock, guard] = MockBindings(List[mock]) | GuardBindings(List[guard])` and one `GuardBinding[predicate] {gateway: FunctionId, predicate, span}` run from `check` to `own`; `PushFrame` / `PopFrame` replace `PushMocks` / `PopMocks`, and `verify` checks a guard frame's predicate is live to its pop, has the gateway's predicate type, and names a gateway with a guard test.
- **Two guarded sets:** `check` collects every gateway a guarded `allow` names (`guarded_gateways`); `specialize` gives a gateway instance a guard test only when a reached guarded `allow` names it, elides bindings and frames otherwise, and reports a reached binding outside the named set as an internal error. A guarded `deny =` gateway is exempt from direct-builtin specialization (`61bfabe21`). The guard test is checked IR: a match on `PermissionGuardsAllow` whose refused arm is the denial.
- **One runtime frame stack (`runtime/frames.brp`):** `struct blorp_frame {kind, id, ops, environment, prev}` replaces `struct blorp_mock_frame`; the mock lookup skips guard frames, and each guarded gateway's walker visits frames oldest first and stops at the first `False`. Every task inherits the one slot. The frame runtime is emitted only when a frame or a guard test remains.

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

**In scope:** `blorp.toml` (`toml.brp` + `sha256.brp`), `blorp compile/run --program`, `blorp test [--target]`, `DependencyModule`, coarse/gateway `restrict_to`, anti-smuggling, synthesized `_test_runner` exemption + `verify_with_policy`; 16 B `CapabilitySet`, narrowing nested `allow`, standalone/coarse-only/idempotent `disallow`; `check_permission`/`deny =`, `allow` gateways + `allow (...):`/`disallow (...):`; runtime predicates on one frame stack + dead-guard elision; formatter, LSP, `grammar.ebnf`, `README.md`.

**Non-goals (separate plans):**
- Test-only function mocking (`mock` — already landed on `main` in `6f9996c0c`, `55ec0d9de`, `f6538f2e1`).
- Network fetcher/registry/transitive solver (Phase 1 verifies local/cached directories); kernel `Directory` (`openat`/`O_NOFOLLOW`), `detach` heap-cloned guard chains, audit sinks, `ForeignCall` verification (`FFI_PLAN.md`).

## Testing & acceptance criteria

Every landing uses TDD, writes `.test.brp` tests (`test "..."` + `assert`), checks exact diagnostic text/help/spans, and passes `format-check`, `test-compiler`, `test-target-components`, `test-e2e-platform`, `test-e2e-language`, `blorp doc --check`, `scripts/blorp-fixpoint --prove`, and `self-compile-cost`.

- [x] **L1 (on `52cc2d1a0`):** `blorp.toml` (`[dependencies]`, `[programs.*]` with `entry`, `[tests.*]` with `paths`) rejects unknown keys, symlinks/bad hashes, dep shadowing, and `dep.restrict_to ⊄ target.restrict_to`; rejects a dep adding `FileRead` (direct, closure, constant, trait) with manifest + call-chain notes; `verify_with_policy` rejects forged out-of-ceiling `RuntimeFunction`s and escaped closures while respecting `PushMocks`/`PopMocks` (including generic/trait mocks) and exempting `_test_runner.report_event` on synthesized test entries; `blorp test --target` and plain `blorp test` with `[tests.*]` run with default `restrict_to = []`; `README.md` updated; fixed-input self-compile allocs ≤ +0.2%, insns ≤ +0.5%.
- [x] **L2 (on `a3023be4d`):** 16 B `CapabilitySet` + 24 B `ScopeBound`, narrowing nested `allow`, standalone/idempotent coarse-only `disallow`, parenthesized `allow (...):`/`disallow (...):`, gateway/predicate syntax, `check_permission`/`builtin(..., deny = ...)` checked and 100% erased in `check`, flat gateway sealing & ban, manifest `"Domain(mod/path.func)"` parsing & ceilings, integrated with `55ec0d9de` generic/trait `ActiveMock`, LSP completion/tokens, `grammar.ebnf` + `README.md`, `PermissionDenied` variants on `ConnectError`/`FindProgramError`/`LookupError`/`HttpError`.
- [x] **L3 (on `e8fad17d6`):** Seed rotation pinning `blorp-seed-e8fad17d6300` in `blorp/bootstrap.env` (hosting L2 `6808ddd3e` plus `e8fad17d6`; all three platforms emit identical compiler C `e5d1e589e268c6b4...`).
- [x] **L4 (on `5431a3946`):** Split internal `network/_dns` & `network/_tcp`, annotate all 23 target-bearing stdlib gateways (`files/*`, `network/http_client`, `network/dns`, `network/tcp`, `process`, `terminal.run`) with 5 thin wrappers inheriting automatically (`fold_lines`, `serve_at`, `get`, `send_following`, `output`), update `permissions_audit.test.brp`, permission check suites, and `standard_library/README.md`.
- [x] **L5 (on `91356b31d`):** Runtime `Bool` predicates on gateways in `allow`, checked in the enclosing scope against targets recorded in the signature; one frame scope (`PushFrame`/`PopFrame`) for mocks and guards from `check` to `emit`; one runtime frame stack; two-set elision with a guarded `deny =` exemption from direct builtins; teaching errors for predicates and gateway rules; strict leak check, `test-runtime-tsan` at 1 to 8 threads, LSP navigation inside predicates, `README.md`.

## Release strategy

| Landing | Content | Prod-line budget | Fixed-input cost ceiling |
| :--- | :--- | ---: | :--- |
| **L1** | `manifest.brp`, `DependencyModule`, `blorp compile/run --program`, `blorp test [--target]`, constant/Pass-2 dep checks, `_test_runner` exemption, `verify_with_policy` (mock- & callable-flow-aware), `README.md` | +3,900 (corrected from +2,600 -> +3,200 -> +3,900; actual +3,821 net prod) | +0.2% allocs, +0.5% insns |
| **L2** | 16 B `CapabilitySet` (M1), narrowing `allow` + standalone/coarse-only/idempotent `disallow`, `check_permission`/`deny =`, syntax/format/LSP/manifest gateways, `ActiveMock` integration, `PermissionDenied` variants | +3,800 (corrected from +3,700; actual +3,774 net prod) | +0.2% allocs, +0.5% insns |
| **L3** | Seed rotation pinning L2 (`blorp/bootstrap.env`) | `bootstrap.env` | N/A |
| **L4** | Internal `network/_dns` & `network/_tcp` split, annotate 23 stdlib gateways (`files/*`, `network/*`, `process`, `terminal.run`), `permissions_audit.test.brp` | +200 (actual +184 net prod) | +0.3% allocs, +0.5% insns |
| **L5** | Runtime `Bool` checks with targets in the signature, `PushFrame`/`PopFrame` for mocks and guards, one runtime frame stack, two-set elision, `specialize` direct-builtin guard exemption, G1, `README.md`, LSP navigation | +1,176 (corrected from +900 -> +1,000 -> +1,175 -> +1,176; actual +1,176 net prod) | +0.2% allocs, +0.7% insns (corrected from +0.5%) |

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

## L5 Results (2026-12-22)

- **Line-budget corrections:**
  - Routine adjustment (`+900` -> `+1,000`, coordinator delegation): `+900` was G1's compiled `+810` with no allowance for what its review added and the spike lacked: predicate and gateway-rule errors, guarded `deny =` gateways, `verify` checks of guard frames and the two-set elision. They were estimated at about +200, less about 100 that one frame stack saves.
  - Keith's correction (`+1,000` -> `+1,175`, 2026-12-22): the first build was `+1,209` after `blorp format`, on the same basis as G1's formatted `+810`. A growth audit placed the overage:
    - building guard tests in `specialize` after expansion, the second blocker's fix: +324 there, against +54 in G1;
    - carrying the frame kind as a type through `lower`, `own`, `verify` and `recursion`: +165, against +70;
    - teaching errors: about +100.

    Five cuts (one generic `GuardBinding`, no copy of the placement rules in `signatures`, each guard query derived once, the callable-type renderer reused, one frame-push helper) brought it to `+1,149`. The formatter's wrapping of the longer generic names ate part of their saving. The code review's fixes brought it to `+1,174`, where round 5's allocation fixes leave it.
  - Keith's instruction-ceiling correction (`+0.5%` -> `+0.7%`, 2026-12-22): the final commit measures +0.6835% on macOS and +0.2203% exactly on Linux. A 24-byte lowered step, which the compiler's by-value layout of one-field records forces, is most of it. Keith chose to land L5 with the cost recorded and to remove it with compiler layout work ("Where the fixed-input instructions go"); on 2026-12-23 he dropped that work, so the cost stays.
  - Routine adjustment (`+1,175` -> `+1,176`, coordinator delegation): rebasing onto `66800e073` added two lines L5 did not write. Main's `76fb5b891` put `bodies.brp`'s `./signatures` import on one line, and L5's longer import still wraps. A review nit's comment fix saved one of them.
- **Line counts (`66800e073..HEAD`, separated, after `blorp format`):**
  - Production (`blorp/src`): 27 `.brp` files, `+2,402 / -1,228` (**+1,174 net lines**); `blorp/standard_library` and `blorp/packages` unchanged.
  - Tests (`blorp/test`): 51 files, `+2,535 / -154` (**+2,381 net lines**): suites, drivers and helpers 27 files `+1,422 / -104` (+1,318), fixtures 24 files `+1,113 / -50` (+1,063).
  - Docs (`blorp/README.md`): `+53 / -4` (+49): gateway rules (check first, target parameters, `deny =` receives every parameter, pure denial, no `@tail_recursive`) and runtime predicates. `grammar.ebnf` unchanged: `gateway_entry` already admits `Gateway(expression)`.
- **From G1 to L5:** the spike (`22d79d517`) proved one frame stack for mocks and guards. Its review's two blockers are fixed as built: a predicate is checked and evaluated in the scope around the `allow`, before the frame is pushed, so it cannot use the permissions its block grants; and elision uses two sets, the gateways `check` finds named and the gateways `specialize` finds reached. Keith's two decisions are built as decided: a target is one or more of the gateway's own parameters (never a type parameter's type or a resource), and a guard lasts for its block's dynamic extent instead of a no-escape rule, so a closure made in a guarded block and called after it is not refused, while its permissions are still required wherever it runs.
- **Deviations from the brief, accepted by the coordinator:** a gateway's denial must be pure, since a refused call evaluates it; in the `?=` form a predicate's own permission needs propagate to the caller like any call's and are reported where they must be granted; `PushMocks`/`PopMocks` became `PushFrame`/`PopFrame` and the mock frame runtime the frame runtime; mocks and guards share one frame collector in `lower` and `own`; no gateway can be `@tail_recursive`, since a guard test would have to run again before every self call; a `scoped pure` callable target is accepted with no new rule, and a predicate calling an impure callable target is rejected by purity checking; the TSan suites run with `BLORP_E2E_COMPILER`, so a TSan suite can compile a Blorp program (`e2e_runner.brp`).
- **Code review (round 4):** 0 blockers, 3 should-fix, 9 nits, all fixed. A guarded `allow` is placed as an `allow`, not reported as `mock`; a guard naming a gateway whose check comes late reports the misplaced check; a builtin's target is admitted only when it declares `deny =`. One recogniser of the check statement serves `signatures` and `bodies`, and one `guard_predicate_type` serves `verify` and `emit`. Two follow-ups remain:
  - naming the gateway a thin wrapper reaches in the wrapper's help, which the permission solve knows only after bodies are checked;
  - recording a `check_permission` nested inside a block as misplaced in `signatures`. Today a guard naming such a function says it is not a permission gateway before the body reports the misplaced check.
- **Tests:** `permission_guards.test.brp` (20 check tests: placement, target and predicate errors with their help, the `?=` forms, callable targets, a guarded `allow` in a pure function and in a package), `guards.test.brp` (verify), `direct_builtin_calls.test.brp` (a guarded `deny =` gateway keeps its instance and its refused arm returns the denial), `server.test.brp` (definition and hover inside a predicate), `permission_guards_e2e.test.brp` (22 programs run normally and under the strict leak check, with compile-allocation ceilings 15% over measured, as `network` does), and `guard_tsan.test.brp` (a threaded refusal program under ThreadSanitizer at 1, 2, 4 and 8 threads).
- **Round 5 (allocations):** round 4 added about 99,000 allocations per self-compile, all on paths every function takes: emit's parameter list became `enumerate`, `translated_list`, `join` and closures; admitting a gateway target built closures for functions with no target; and the late-check search built a binder list and a closure per statement, and checking bodies a closure per `?=`. Now the parameter list is appended in place as before (`append_parameter_list`, which the guard walker shares), only a gateway's target positions are admitted, the search keeps one Bool for whether a binding shadows `check_permission`, and `bare_check_call` leaves the shadowing test to its callers. Lambdas that only wrapped a frame's bindings in a constructor pass the constructor instead, which pays for the in-place loop's lines. Messages and emitted C are unchanged.
- **Gates on `aa7597344`** (round 5; production identical to the final commit): `make -C blorp`; `format-check`; `test-target-components` with `permission_guards`, `gateway_permissions` and `permissions` (53 passed, 0 failed, 0 leaks); `test-target-e2e` with `permission_guards_e2e` and `permissions_e2e` (42 passed, 0 failed, 0 leaks). Every fixture compiles to the same C as before round 4 (251 compiled, 154 rejected by both).
- **Gates on `832a00739`** (the review's fixes; production identical to the final commit): `make -C blorp`; `format-check`; `test-target-components` (whole selection, 4,168 passed, 0 failed, 0 leaks); `test-target-e2e` with `permission_guards_e2e`, `mock_e2e` and `permissions_e2e` (52 passed, 0 failed, 0 leaks).
- **Gates on `14213fd7d`, before the review:** `blorp doc --check ./blorp/src ./blorp/standard_library ./blorp/packages`; `test-target-e2e` with those three suites and `mock_suite`, `scheduler_suite`, `fiber_suite`, `concurrency`, `network` and `files` (210 passed, 0 failed, 0 leaks); `test-runtime-tsan` (11 suites, 174 passed, 0 failed, no ThreadSanitizer reports).
- **C identity against `91356b31d`:** every e2e fixture outside `permission_guards` compiled by the base and the candidate compiler (384 fixtures): 181 byte-identical, 51 identical after `clang -E -P` (programs on the fiber runtime, whose only differences are renames inside `#ifdef BLORP_FRAME_RUNTIME` blocks, formerly `BLORP_MOCK_RUNTIME`), 0 different, 152 rejected by both (suite modules, internal imports, intended errors), 0 status mismatches. A program with no predicate or mock emits no frame runtime. The review's fixes leave the C unchanged: every fixture, `permission_guards` included, compiles to byte-identical C before and after them (251 compiled, 154 rejected by both).
- **Matched self-compile cost:**
  - Host: Darwin `25.6.0` `arm64`, `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
  - Revisions: base `91356b31d`, candidate `c77ac48fa` (production identical to `54b76e1ae`; the review's fixes after it are measured below for allocations only).
  - Commands: `blorp/scripts/self-compile-cost 91356b31d c77ac48fa --rounds 3 --stage2`, then `--rounds 5` without stage 2.
  - Raw samples: `blorp/build/self-compile-cost/91356b31d-c77ac48fa/run-bqc7i2yz/` (3 rounds) and `run-umk5az1h/` (5 rounds).
  - Fixed-input allocations: `20,927,412` -> `20,932,808` (**+0.0258%**); peak heap `332,630,167` -> `333,945,695` B (**+0.3955%**).
  - Fixed-input instructions (3 rounds): base `[23,077,893,790, 23,171,424,897, 23,194,905,051]` (median `23,171,424,897`) -> candidate `[23,323,538,723, 23,279,169,296, 23,301,642,256]` (median `23,301,642,256`, **+0.5620%**). 5 rounds: base median `23,178,838,970` -> candidate median `23,314,479,824` (**+0.5852%**); every candidate sample is above every base sample.
  - Own-source allocations: `20,927,412` -> `21,172,465` (+1.1710%); peak heap `332,630,166` -> `336,434,633` B (+1.1438%); instructions (3 rounds): base `[23,162,399,749, 23,133,103,106, 23,173,524,847]` (median `23,162,399,749`) -> candidate `[23,604,276,760, 23,590,053,701, 23,567,575,510]` (median `23,590,053,701`, +1.8463%).
  - Stage-2 allocations: `20,927,412` -> `20,927,412` (**+0.0000%**); peak heap `332,630,170` -> `332,630,170` B (**+0.0000%**); instructions (3 rounds): base `[23,073,602,521, 23,088,193,347, 23,096,859,998]` (median `23,088,193,347`) -> candidate `[23,087,885,185, 23,050,578,203, 23,152,764,403]` (median `23,087,885,185`, **-0.0013%**).
  - Output identity: fixed-input C identical (`2bc623c03fe1ae74`); stage-2 fixed-input C identical (`2bc623c03fe1ae74`).
  - Final commit `aa7597344`, `blorp/scripts/self-compile-cost 91356b31d aa7597344 --rounds 1` (raw samples `blorp/build/self-compile-cost/91356b31d-aa7597344/run-w4nm7t94/`): fixed-input allocations `20,927,412` -> `20,931,976` (**+0.0218%**), peak heap `333,945,695` B (+0.3955%), C identical. Round 4's `f9f919444` was `21,031,694` (+0.4983%). With `--rounds 5` (raw samples `run-s7gkxdrc/`), fixed-input instructions are base `[23,210,394,731, 23,188,767,959, 23,178,244,874, 23,193,490,813, 23,168,644,648]` (median `23,188,767,959`) -> candidate `[23,368,638,640, 23,347,255,510, 23,321,354,723, 23,361,595,031, 23,331,439,279]` (median `23,347,255,510`, **+0.6835%**, within the corrected `+0.7%` ceiling); own-source instructions +1.9604%. The final commit differs from `aa7597344` only by a comment and the rebase.
- **Where the fixed-input instructions go:** `blorp/scripts/instruction-profile 91356b31d <candidate>` counts both compilers' instructions exactly under cachegrind (Linux arm64, CI image plus valgrind, the Makefile's clang at `-O2`, compiling the base's source; emitted C identical every time). Raw output: `blorp/build/instruction-profile/91356b31d-*/` in the worktree that ran it.
  - Round 4 (`f9f919444`): `19,568,732,330` -> `19,658,708,261` (+0.4598%). Round 5 (`aa7597344`): -> `19,611,843,854` (**+0.2203%**). Round 5's allocation fixes removed about 47M instructions, mostly in `malloc`, `free` and emit's parameter list.
  - The rest is mainly a wider lowered step. `LoweredStep.PushFrame` and `BlockEntry.FramePushEntry` hold the two-case `FrameBindings` union inline, where main held one list pointer. So every step is 24 bytes, not 16, and its drop switches twice. The cost shows in the runtime helpers (+30M net: record drops up, union drops and copies down), and in walks over steps whose code is unchanged (`lower.step_reads` +8.9M, `own.block_uses` +5.2M, `own.reached_parameters` +4.9M). `-O2 -fno-inline` gives the same total (+0.4615% on round 4), so this is not inlining variation. `callgrind --separate-callers=1` attributes the helper costs to those walks.
  - A width probe isolates the cost: main `91356b31d` with nothing changed but `LoweredStep.PopMocks` holding a two-case union, so every step is 24 bytes (`b29913583`, not for landing). Linux exact: +0.1997%, about 90% of L5's +0.2203%. macOS `self-compile-cost --rounds 5` (a noisier host, base samples spread 0.5%): `23,214,026,560` -> `23,314,151,416` (+0.4313%), about two-thirds of L5's +0.6835%. The remaining macOS +0.25% has no Linux counterpart, and macOS cannot count instructions per function to place it.
  - The design is kept, as root `AGENTS.md` asks. A box that keeps a step 16 bytes would need a record the compiler stores in a cell, and a one-field record is stored by value (`ValueFields`). One push variant per kind would bend the IR around that layout cost. **Dropped (2026-12-23):** Keith dropped the compiler layout work that would have removed the cost: a variant whose one field is a union shares its owner's tag, so a step is 16 bytes again. A spike gave stage 2 -0.75% instructions (stage 1 +0.20%, so -0.71% net after a seed rotation) for about 460 production lines and a permanent second tag encoding in emit, which was not worth it. L5's +0.2% stays; boxing the record had been rejected on allocation.
- **Before the exact profiler (round 3):** scratch compilers built from both trees with the seed and `clang -O2`, compiling the base source, interleaved 5 to 7 rounds, every output identical to the base's:
  - By phase (compilers that stop after a phase): `check` about 0; `specialize` +50M to +87M (expansion +12M, translation +31M); `lower` and `own` +49M; `verify`, `evaluate` and `emit` about -9M.
  - The work is nearly the same: `-fprofile-instr-generate` counters show +0.037% region executions and +0.045% function entries; allocations +5,396 (+0.026%), bytes requested +0.65%. The absolute increase holds without inlining (`-O2 -fno-inline` +114M, `-O1` +103M, `-O2` +130M), so it is not only inlining variation.
  - Three changes measured and rejected, each with no effect beyond noise: boxing the frame bindings in a one-field record (+0.577% against +0.562%), which did not test the idea: a record with one counted field is laid out by value (`ValueFields`), so `LoweredStep` stayed 24 bytes; skipping the guarded-gateway test in `selected_builtin` when no gateway is guarded (+0.529% against +0.551%); making `GuardQuery` a counted record so `RuntimeOperation` stays 48 bytes rather than 56 (+0.572% against +0.557%).
  - Scripts, per-run samples and profile dumps: `blorp/build/l5-attribution/`.

## Help for a missing permission (2026-12-23)

A help that told the user to write `allow FileWrite(files/write.write_text):` gave a parse error: `module/path.func` is the `blorp.toml` spelling (D2), and an `allow` item is a function name as the module's own imports name it (`write_text`, or `write.write_text` through an alias). The help is wrong and the grammar is right: a second source spelling would be two forms for one job, and the renderer cannot know which name, if any, the caller has (`through_helper_bad` in `permissions.test.brp`: a gateway reached through a helper in another module is unknown to the caller). So the helps that say what to write in an `allow` header name the domain, as `PERMISSIONS_PLAN.md` C3 first specified (`allow FileWrite:`): "wrap this call in", "add ... to the enclosing `allow`" (outside, inside and nested). Messages and notes keep the gateway's canonical name, and the `restrict_to` helps are unchanged.

- **Trade-off:** a missing gateway permission now suggests the whole domain, a wider grant than the one gateway the message names. The call it wraps limits it, and the message still names the exact gateway for a user who wants the narrow form.
- **Follow-up landing (2026-12-23):** three helps now say something the user can write.
  - A thin wrapper listed in an `allow` ("`fold_lines` is not a permission gateway; it calls `files/read.with_reader`") now says "list every gateway it calls in `allow FileRead(...)`, spelled as your imports name it, or write `FileRead` for the whole domain" ("every": a wrapper of `connect` and `listen` needs both listed). It does not print a spelling: the renderer has no namespace, so it cannot know the caller's name for the gateway (`with_reader`, or `files.with_reader` through an alias). Splitting the canonical name into "import `with_reader` from `files/read`" was tried and dropped: a program that already imports `files/read` gets "module imported more than once" from following it.
  - The parser's help for `allow FileWrite(files/write.write_text):` says what an operation is: a function name as the imports name it, with `http.send` as the alias form.
  - When the enclosing `allow` already lists operations of the missing domain (`allow FileWrite(rename):`), `PermissionDeniedInAllow`, `InternalAllowEscalation` and `NestedAllowEscalation` say "replace the `FileWrite` operations in the enclosing `allow` with `FileWrite`" (and "add `FileRead`" for a domain it does not list), since `allow` rejects a domain beside its operations as overlapping.
- **Follow-up landing cost:** diagnostic code that self-compile never runs, so the ceilings were: allocations no increase, instructions at most +0.05%, production at most +45 net lines. Production is `+49 / -6` (+43 net; an earlier design that carried each called gateway's module to the renderer was `+107` net and was cut for the "import ... from" help it taught, which fails when the module is already imported). Tests `+213 / -38`. `blorp/scripts/instruction-profile 00073fdfe CANDIDATE` (exact, Linux, `-O2`, compiling the base source): `18,774,445,576` -> `18,774,445,717` (+141, **+0.0000%**), emitted C identical. `blorp/scripts/self-compile-cost 00073fdfe CANDIDATE --rounds 3` (macOS): allocations `20,624,952` identical, peak heap identical, fixed-input C identical (`5cc68ea1c6df45be`); fixed-input instructions +0.0132% and +0.1328% in two runs of sources that differ only in a string literal and a parameter type, so that spread is macOS noise. Raw samples stay under `blorp/build/`.
- **Second follow-up landing (2026-12-24):** a nested `check_permission` is reported as misplaced.
  - **What was wrong:** `?=` is admitted only in a function's own statements and in the `allow`, `disallow` and `mock` blocks written there, as a statement, as the value a binding or `?=` takes, or as the function's last value (the parser rejects it in loops, `if` and `match` blocks, lambdas and nested values). A gateway whose check sat in such a block was reported as "`open_bad` is not a permission gateway" when a predicate was given to it, and as "`check_permission` can only be used in a public module function" when reached, though the function is public.
  - **What changed:** both now say "`check_permission` must be the gateway's first statement". The seam is the one recommended above, searched where it is needed: `signatures` still scans only the function's own statements, and `resolve_guard_predicate` asks `misplaced_check_error` only for a function that a predicate was given to and that has no check of its own. The search runs the same scan over `with_block_statements` (`syntax.brp`: each statement followed by the statements of the block it opens, source order), so a nested check is at a position after the first and takes the existing rejection. `resolve_check_permission_statement` no longer lets a check in a block fall into the non-public-function message (`CheckPermissionInPrivateOrNested` is now `CheckPermissionInNonPublicFunction`).
  - **Cost:** ceilings set before implementing: fixed-input allocations no increase, instructions at most +0.05%, production at most +45 net lines. `blorp/scripts/instruction-profile 3b5c8ad97 6647f5de5` (exact, Linux, `-O2`, compiling the base source): `18,376,466,471` -> `18,376,475,650` (+9,179, **+0.00005%**), emitted C identical; `signatures.written_gateway_target` +9,161 is the inlined `check_statement_target` taking its new `statements` parameter, and `bodies` +60 the second condition on the not-first test. `blorp/scripts/self-compile-cost 3b5c8ad97 6647f5de5 --rounds 3` (macOS): fixed-input allocations `21,127,372` identical, peak heap identical, fixed-input C identical (`54c96eb800b69990`); fixed-input instructions -0.5116% (a noisy median: the base side ran slower, and the exact profile above is the evidence); compiling the candidate's own, larger source allocates +9,192 (+0.0435%), as more source does. Production is `+83 / -15` (+68 net, 16 of the added lines comments): syntax `+38`, signatures `+23`, bodies `+7`. **That exceeds the line ceiling by 23** and is a growth audit for Keith: the first design, a recursive scan with an `inside_blocks` mode, was `+86` in signatures alone, and flattening the blocks into the unchanged scan is the smallest design found that is correct for every form that opens a block (statement, `?=` initializer, binding and tuple-binding initializer, value, `mock`; the code review found the last three missing from the first cut). `bodies.brp` keeps a second list of those forms (`statement_has_propagation`) that could use the same helper; it is not part of this landing. Landing only the `bodies` half (a check in a block says "must be first" when reached) would be `+7`, and leave the guarded message as it was. Tests `+106 / -1`.
- **A `disallow` between the missing permission and the enclosing `allow` (2026-12-24):** `PermissionDeniedInAllow`, `InternalAllowEscalation` and `NestedAllowEscalation` told the user to "add `FileRead` to the enclosing `allow`" for a domain that `allow` already lists whole, where only a `disallow` between holds it back, so following the help changed nothing. A missing domain the enclosing `allow` lists whole gets "remove `FileRead` from `disallow`", beside "add" for a domain it does not list and "replace" for one it lists operations of (`reallow_mixed`: "add `FileWrite` to the enclosing `allow` and remove `FileRead` from `disallow` or remove them from the nested `allow`"). The error's notes already point at the `disallow`. Diagnostic code that self-compile never runs; no ceiling was set before the edit, production is `+21 / -13` (+8 net), tests `+47 / -1`.
- **Open follow-ups:**
  - **A thin wrapper's predicate help (needs Keith).** `PredicateWithoutCheck` says "give the predicate to the gateway that `open_twice` calls" and cannot name it: `resolve_guard_predicate` raises it while the caller's body is checked, before the callee's body exists, and the failure never reaches the permission solve that names a wrapper's gateways for `NotPermissionGateway`. Options: (1) leave the help (five standard library wrappers, a rare rejection; recommended); (2) check the callee first so the renderer can scan its body, an ordering change in `bodies`; (3) move the rejection into the solve, which needs a "pending" guard state and surfaces the error after every body error. Options 2 and 3 each need a spike.
  - A wrapper imported on its own (`files/read: fold_lines`): listing `with_reader` gives "unknown operation" ("import `with_reader` (or its module alias)"), and a second import line then gives "module imported more than once". The chain ends in a compiling program, but `UnknownGateway`'s help could say to add it to the existing import of that module.
  - The same help still misleads when the enclosing `allow` lists only operations of the domain and a `disallow` holds it back (`allow FileWrite(remove_file): disallow FileWrite: tidy()`, with `tidy` also needing `Console`): it says to replace the operations with `FileWrite`, which the `disallow` still refuses. The renderer infers the held-back domain from what the `allow` lists, whereas `report_in_allow_violation` already knows it (`disallowed_hit`, which fills the `DisallowedHereNote`); passing it on would make the help exact.
  - `capability_phrase` joins two or more missing permissions with "which is not allowed here" (`tidy` requires permissions `Console`, `FileWrite(...)`, which is not allowed here); the verb should agree.
  - `NestedAllowDisallowed`'s help still says "remove `FileWrite(files/write.write_text)` from `allow`", a canonical name the user cannot paste.

## Gateway clause (2026-12-25)

A gateway's check was a first statement, `_ ?= check_permission(Domain, target, denial)`, which looks like a call to a function that does not exist, is a signature fact written in the body, and showed in neither `blorp doc` nor hover. Keith asked for the hole a caller's predicate fills to be obvious. Five reviewers (ergonomics, parser, permission model, documentation, a skeptic) compared six forms and then three layouts, and agreed on a clause on the first line under a free function's colon, parsed into the header and never a statement:

```blorp
func read_text(path: Path) -> Result[String, ReadError]:
    guarded by FileRead(path) else ReadError.PermissionDenied

    path.to_string().native_read_text().map_err(decode_read_error)
```

- **Rejected:** `requires` (every impure function requires a permission), an `@gateway(...)` annotation (the denial is code that runs in the function's scope, written above it), a `guard` statement (reads as a `Bool` test and stays in the body), marks on parameters (one fact in two places), the clause before the colon (same indent as the body, and the only construct to break a line before its colon) and an eight-space continuation (the lexer reports inconsistent indentation). Keith accepted the clause over the annotation.
- **Three landings**, because the pinned seed compiles the standard library and cannot parse the clause:
  1. **Compiler (this landing).** The clause is accepted, `blorp doc` prints it under the signature, and hover (its own commit) adds the predicate type and the denial. `builtin("label", Domain, deny = expr)`, which the library never used, is deleted. `check_permission` is unchanged and a function may not have both.
  2. **Seed rotation** to a seed that parses the clause.
  3. **Library.** The 23 gateways move to the clause, and `check_permission` goes with its body scan: in `check/signatures.brp` `written_gateway_target`, `check_statement_target`, `misplaced_check_error`, `bare_check_call`, `target_positions`, `admit_gateway_target` and the `TargetParameters` and `RejectedTarget` variants (`GatewayTarget` can become `Option[AcceptedGateway]`); in `check/bodies.brp` `check_permission_owner`, `check_permission_domain`, `resolve_check_permission_statement` and the check branch of `resolve_scoped_propagation`; the bare-call rejection in `check/expressions.brp`; the statement-only variants in `check/errors.brp` with their arms in `check/permission/render.brp`; `check_permission_word` in `syntax/names.brp`. About 305 lines of functions were measured in the first two files. Until then `render_predicate_type_mismatch` reads the clause from the function row while resolution reads `gateway_target`; landing 3 leaves one source.
- **Budget corrections (coordinator, under the standing delegation).** The clause commit's production ceiling was +60 net lines, estimated from reading and counting only the happy-path parse; compiled, with the diagnostics the brief required, it was +335. After an audit it became +230, with two cuts: one message for every wrong position instead of separate wording for methods and lambdas, and no quoting of the clause in diagnostics. Hover moved to its own commit at +65, corrected to +71 when review required that it show nothing unless every named parameter resolves and show the denial only when it is on one line. Actual: +222 and +71 production, +879 and +96 tests. The three landings together are expected to remove about 140 production lines, not the 400 the reading estimates implied.
- **Reviews:** soundness and ergonomics, no blockers; the fixes were an invariant error where a target not in scope was skipped, the all-or-nothing hover fact, neutral wording for messages both forms share ("a gateway's target cannot be a resource"), README corrections, and tests for token colouring and for the uses a clause's names record.
- **Cost** (Mac16,12, Darwin arm64, Apple clang 21.0.0, seed `blorp-seed-e8fad17d6300`, `-O2`; base `263c59a5d`, candidate the hover commit as it stood on that base, before two unrelated landings it was rebased over):
  - `blorp/scripts/instruction-profile BASE CANDIDATE`: retired instructions `18,659,074,550 -> 18,666,251,879` (`+0.0385%`), emitted C identical. The increase is `parse.at_word` and its callers: every line is tested for a misplaced `guarded by`, which review judged the cheapest correct place.
  - `blorp/scripts/self-compile-cost BASE CANDIDATE --rounds 3` (raw samples `blorp/build/self-compile-cost/263c59a5d-0fb13c4ac/run-8jabw0ut`): fixed-input allocations `21,455,347 -> 21,460,141` (`+0.0223%`), peak heap `304,567,141 -> 304,646,469` (`+0.0260%`), instructions median of 3 `22,877,184,568 -> 22,852,463,364` (`-0.1081%`, within native noise), fixed-input C identical (`82499daaec7c4325`). Own source: allocations `+0.4286%`, instructions `+0.4270%`, for the larger source.
  - **Per compile:** hello world `59,709 -> 59,766` allocations (`+57`). The first version cost `+378`: `BLORP_ALLOCATION_SITES` on `fixtures/record/update/owned_updates.brp` put 322 of 384 added allocations on one `ParsedItem[Option[ParsedGateway]]` built for every parsed function; `consume_gateway_clause` now returns `Option[ParsedItem[ParsedGateway]]` and a function without a clause builds nothing. What remains is one tuple per checked body (42 on that fixture) and a `take` of the parameter bindings per builtin body (19), left because removing them would bend the code for a few dozen allocations. Six e2e compile ceilings that `263c59a5d` had set to exactly its own cost rise to their measured cost (the commit lists them).
- **Not covered:** hover on a clause that names a non-parameter (checking rejects it before hover runs), and a references request inside a clause (references answer only in the root document, where a clause cannot stand).
