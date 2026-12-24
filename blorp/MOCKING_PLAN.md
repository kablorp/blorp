# Test-only stateless function mocking (`mock`)

## Problem

Blorp tests cannot intercept arbitrary function calls (stdlib I/O like `files/read.read_text` or `http.send`, app helpers, or dependencies) during `--test-suite` runs without touching host resources or threading callback parameters through production signatures.

Reproduction (`billing.brp` calls `http.send`):

```blorp
-- billing.brp
import:
    http: HttpError, HttpRequest, HttpResponse, send

func fetch_charge(url: String) -> Result[HttpResponse, HttpError]:
    send(request_for(url))
```

A unit test wants to exercise `fetch_charge` offline with a pure replacement for `http.send` without granting real `Network`:

```blorp
-- test_billing.brp
import:
    billing: fetch_charge
    http: HttpError, HttpRequest, HttpResponse, send
    test: TestSuite

private pure func fake_send(request: HttpRequest) -> Result[HttpResponse, HttpError]:
    Ok(fake_response_200(request))

private func test_fetch_charge_offline() -> Bool:
    mock send = fake_send:
        result = fetch_charge("https://api.example.com/charges/1")
        result.is_ok()

TESTS: TestSuite = {
    description = "billing",
    tests = [("returns parsed charge offline", test_fetch_charge_offline)]
}
```

```bash
blorp/build/blorp compile --test-suite test_billing.brp -o /tmp/test_billing
```

Actual output: parse error (`mock` is unknown). Without mocking, tests must grant `allow Network:` or inject callbacks manually.

Expected output: in `--test-suite` builds, `mock send = fake_send:` intercepts every dynamic call to `http.send` inside its body (transitive callees, callbacks, `concurrent:`/`first:` fibers, and pure `concurrent:`/`parallel` worker tasks), discharges permissions no longer needed while still requiring permissions for unmocked I/O, and restores prior behavior on every exit. Non-test builds reject `mock` at compile time and emit zero code.

---

## Background

- **Reference documents:** `AGENTS.md`, `blorp/AGENTS.md`, `blorp/MANIFEST_PERMISSIONS_PLAN.md` (`main` at `f9d295abc`; Phase 3 `check_permission` has not landed yet).
- **Owning source (`f9d295abc`):**
  - `blorp/src/common/syntax/{syntax,lex,parse}.brp`, `blorp/src/format/{flat,layout}.brp`, `blorp/{grammar.ebnf,README.md}`
  - `blorp/src/common/analysis/{load/load,assemble}.brp`, `blorp/src/lsp/{server,completion,tokens}.brp`
  - `blorp/src/common/analysis/check/{check,model,callables,errors,render,render_permissions,expressions,bodies,resource_scopes,permissions}.brp`
  - `blorp/src/common/codegen/{specialize/specialize,lower/lower,own/own,verify/verify,evaluate/evaluate,emit/emit,runtime/{mock,join,scheduler}}.brp`

### Decisions taken (Keith, 2026-12-13)

1. **Direct function targeting:** `mock` targets concrete functions directly, not permission domains or gateway markers.
2. **Keyword `mock`:** Reserved; zero collisions in `blorp/`.
3. **D1:** Inside `mock`, omit permissions no longer needed (direct or inside callee `allow`); remaining unmocked I/O still requires its permissions.
4. **D2:** Concrete targets only in v1 — reject generic functions, trait/default methods, locals/params, constants, variants, `RuntimeTarget` update builtins (`callables.brp:180–190`), `resource`/`scoped` params (Decision 4), and impure-callable-returning functions (D3 soundness).
5. **D3:** Strictly `pure` replacements with exact matching parameter and return types.
6. **D4:** Standalone `MOCK_RUNTIME` now, with a Phase 3 `check_permission` hook comment at function entry.
7. **Orthogonal to `allow`/`disallow` narrowing:** Do not modify `ActiveScope` or `enter_scope_nesting`.

---

## Proposed solution

### 1. Syntax, grammar, and formatting (`lex`, `parse`, `format`, `grammar.ebnf`, `README.md`)

- Reserve `MockKeyword` (`mock`) in `syntax.brp` and `lex.brp` in all modes so `blorp format` works on test files without `--test-suite`.
- Concrete EBNF (`blorp/grammar.ebnf`, updating `identifier` exclusion, `control`, and statement/propagation comments):

```ebnf
mock_target   = [ value_name "." ] value_name ;
mock_binding  = mock_target spaces "=" spaces expression ;
mock_bindings = mock_binding { spaces "," spaces mock_binding } ;
mock_header   = required_spaces mock_bindings
              | spaces "(" spaces mock_binding { spaces "," spaces mock_binding } trailing_comma spaces ")" ;
mock_body     = { function_statement } [ expression NEWLINE ] ;
mock_block    = "mock" mock_header spaces ":" NEWLINE INDENT mock_body DEDENT ;
```

- Parse `mock` in `consume_mock_block` beside `consume_permission_block` (`parse.brp:3122`), preserving `FunctionBody` (`?=`). Wire all 3 parser dispatch sites matching `AllowKeyword`/`DisallowKeyword`: `consume_operand` (`parse.brp:2828`), `consume_initializer_value` (`parse.brp:4751`), and `consume_loop_control_or_value_line` (`parse.brp:5237`).
  - Parse `ident "." ident` unconditionally as `QualifiedMockTarget` (like `parse.brp:4035`, so implicit prelude aliases like `debug` parse without needing an import-alias table). Also accept `CompletionHoleToken` in `mock ¦` / `mock alias.¦` target position for LSP.
  - **Unparenthesized `mock f = h, g = k:`:** reject empty `mock:`, reject trailing `,` before `:`, reject block-bodied or indented-chain replacements (`ending != InlineEnding` or `owed > 0`) with help ``wrap multi-line mock bindings in parentheses: `mock (...):` ``, and on missing `:` after a binding hint both `:` and `mock (...):` for inline lambdas.
  - **Parenthesized `mock (...):`:** enter `with_enclosure(Bracketed)` and parse with `consume_parenthesized_items` (`parse.brp:824`), rejecting empty `mock ():`. Verify `consume_parenthesized_items` round-trips `emit_broken_list`'s next-line `,` after a non-final block-bodied lambda (`layout.brp:499–531`).
- **Canonical formatting (`format/flat.brp`, `format/layout.brp`):** Add `MockExpression(_)` to both `holds_block` (`flat.brp:152`) and `base_text` (`flat.brp:562`). Emit one canonical layout: unparenthesized `mock f = h, g = k:` when comment-free, every replacement is flat, and the header fits within 100 columns; otherwise parenthesized multiline `mock (\n    ...\n):` (matching `emit_header_value` at `layout.brp:1555–1592`).

### 2. Explicit `CompilationMode` and LSP (`assemble`, `load`, `check`, `lsp`)

- Publish `fixed union CompilationMode: ApplicationBuild | TestSuiteBuild` in `assemble.brp` (named union avoids boolean-argument blindness across `assemble`/`load`/`check`/`permissions`, like `Purity`/`Enclosure`) on `ParsedContents`, keeping `synthesized_entry: Bool` separate. `load_program` sets `ApplicationBuild`; `load_test_program` sets `TestSuiteBuild`.
- **LSP test-file detection (`check.brp`):** `check` strictly enforces `parsed.compilation_mode`. For `analyze` and `analyze_completion`, when `parsed.compilation_mode == ApplicationBuild`, inspect the root module's constant headers (already resolved before `resolve_functions` at `check.brp:431`): if the root module declares a constant named `TESTS` (**public or `private`**, matching `assemble.brp:192–194` and `README.md:2537`) whose resolved nominal `RecordId` is the stdlib `test.TestSuite` record (never a filename heuristic), treat checking as `TestSuiteBuild`. Document standalone shared test-helper files (no `TESTS`) as a known v1 single-root LSP limitation in `README.md`.
- **LSP editor features (`bodies.brp`, `lsp/completion.brp`):**
  1. Record `NameUse` for every valid `mock` target (`FunctionReferent(target_id)` and `ModuleReferent(module_id)` for qualified targets) when `context.collect_uses == True` so semantic tokens, go-to-definition, hover, and find-references work automatically.
  2. Add `in_test_suite: Bool` to `CompletionFacts`; gate `"mock"` in `keyword_allowed_in_scope` (`completion.brp:386`) so it is offered only in impure user bodies in `TestSuiteBuild`.
  3. Support completion at `mock ¦` / `mock alias.¦` (module aliases + mockable concrete functions), `mock f = ¦` (value hole), and inside `mock` bodies (preserve `completion_scope` across `MockFrame`).

### 3. Type checking, diagnostics, `?=` preservation, and permission discharge (`check`)

#### Checked IR & validation (`model.brp`, `callables.brp`, `bodies.brp`, `resource_scopes.brp`, `errors.brp`, `render.brp`)

- Add boxed `CheckedMockBinding { target: FunctionId, handler: BindingId, span: Span }`, `CheckedMockScope { bindings, setup: List[CheckedStatement], statements, value, span }`, and `CheckedMockStatements { bindings, setup: List[CheckedStatement], statements, span }` (no widening of `CheckedForm`/`CheckedStatement`).
- `mock` is valid in the 6 statement/value-block positions, rejected in sub-expressions/conditions (`MockInExpression`, `bodies.brp:670, 1689`, `expressions.brp:1877`), constants (`MockInConstant`), and value-position empty blocks (`MockBlockWithoutValue`, mirroring `PermissionBlockWithoutValue` at `errors.brp:550`). Update `discard_tail_value` (`bodies.brp:4967`) to turn tail `MockScope` into `MockStatements` preserving `setup`.
- **Target validation (`bodies.brp`):** Resolve `UnqualifiedMockTarget` / `QualifiedMockTarget` with exact diagnostics:
  - Reject capitalized `Type.Variant` (as variant, never `"unknown module alias"`), bare module alias (`mock http = ...:`), locals, callable parameters, constants, and variants.
  - On unknown unqualified target, check receiver method scope and hint importing the function by name or module alias (matching `render.brp:3133`).
  - Reject generic functions (`type_parameters` non-empty, D2), trait/default methods (D2), `is_direct_runtime_target(accepted)` update builtins (`callables.brp:180–190`, shared single source of truth), functions with `scoped` or `resource`-carrying params, and functions whose return type satisfies `type_contains_impure_callable` (D3 soundness tightening: prevents a mock handler from smuggling an impure callable into a callee's `allow`/`disallow` scope).
  - Reject duplicate `FunctionId` targets in the same header (including mixed `send` / `http.send`) with a `PreviousMockTarget(first_span)` note pointing at the first binding.
  - Reject direct self-replacement `mock f = f:` (`MockSelfReplacement`; document indirect self-call recursion in `README.md`).
  - Standardize target spelling across all mock diagnostics using the qualified declaration name (`module.name` or root `name`).
- **Replacement validation (`callables.brp`, `expressions.brp`, `errors.brp`, `render.brp`):** Add `MockTargetCallee(FunctionId)` to `CallbackOwner` and `MockReplacement(FunctionId)` to `ExpectedTypeSite`, plus `ImpureMockLambda(FunctionId)` and `ImpureMockReplacement(FunctionId, Option[ImpureCallee])`. Check each `replacement` in the outer scope against `CallableType(Pure, target_params, target_return)` so inline `pure func(x): ...` lambdas infer param/return types from `target`, while impure lambdas, impure named/readonly functions, impure locals, wrong lambda arity, and signature mismatches render dedicated mock-specific diagnostics (never `"pure callback"` / `"for loop"` / `"make the expected callable type impure"`).
- **`?=` single-evaluation & propagation (`bodies.brp:3057–3990`):** Update `block_has_propagation`, `value_has_propagation`, and `propagating_permission` to handle `ParsedMockBlock`; generalize `OuterScopeSave` with `OuterScopeKind = PermissionFrame(PermissionScopeInfo) | MockFrame(List[CheckedMockBinding], Span)`. Non-`?=` mocks store `[InitializeBinding(h_i, replacement_expr), ...]` in `setup`; `?=` mocks emit those initializations **once** into `outer.statements` before the first split `MockStatements` (`setup = []` on every split piece).
- **Propagation, erasure, reachability, recursion:**
  - Propagate `has_mock_scope` up through `TaskLambda` (`bodies.brp:2793`) so `mock` inside `concurrent:`/`first:` never bypasses Pass 0; track `mock_scoped_functions` and `mock_scoped_lambdas` on `CheckedBodies`.
  - Publish `mocked_declarations: List[FunctionId]` from `check` (empty in `ApplicationBuild`, no rescan in `specialize`).
  - `erase_permission_scopes` (`bodies.brp:5113–5387`): recurse into `MockScope`/`MockStatements` (`setup`, `statements`, `value`) in `erase_expr`/`erase_statement` so nested `PermissionScope`/`ScopedStatements` are flattened while mock nodes stay intact.
  - `resource_scopes.brp`: walk `MockScope`/`MockStatements` (`setup`, `statements`, `value`).
  - `recursion.brp`: `MockScope` is not a `Match`, so self-calls inside `mock` in `@tail_recursive` functions are rejected as `NonTailSelfCall`.
  - `calls_of`: do not mark `CheckedMockBinding.target` as reached (unused targets stay dead).

#### Pass 0, Pass 1, and Pass 2 (`permissions.brp`, validated by Spike 1 + Soundness B1–B3/S1/S4)

- **Pass 0 (`CheckScopeStructure`):** Walk both `permission_scoped_*` and `mock_scoped_*` (deduplicated). Reject `mock` in `ApplicationBuild` (`MockInApplicationBuild`, help naming `blorp compile --test-suite`), readonly modules (`MockInLibraryModule` / `MockInPackageModule`), and `pure` bodies (`MockInPureBody`, rendering `PureTaskScope` explicitly as `` "`mock` cannot be used in a `pure` `concurrent:` task" ``).
- **Precomputed mock-env cache (S1):** Because D2/D3 tightening guarantees every mockable target's return type contains no impure callable, an active mock set is simply a sorted unique `List[FunctionId]` (`active_mocks: List[FunctionId]`, no `handler_returned` needed!). When `has_mocks`, `build_mock_plans` collects the reachable static mock-target sets (including cross-function nesting) once after Pass 0, computes `infer_summaries(..., mocks)` once per set into `ProgramEnv.mock_envs`, and shares it across Pass 1 and Pass 2 (`mock_env_for` fails loudly with `InvalidInferenceWorklist` on any miss rather than silently recomputing). When `has_mocks == False`, skip completely (zero extra allocations).
- **Pass 1 (`infer_summaries(..., active_mocks: List[FunctionId])`):**
  - Seed every `f ∈ active_mocks` with `fn_perms[f] = EMPTY_FUNCTION_PERMISSIONS` and `fn_active[f] = False`; guard `activate_function` so `f ∈ active_mocks` is never re-activated.
  - When `active_mocks != []`, save/restore `BodyState.scoped_used` per `AllowScope` (`begin_allow_scope` / `finish_allow_scope`) so `internal_allows` keeps only `intersect(allow_set, scoped_used)`. In `apply_scoped_param`, `apply_param_flows` (`immediate == True` and `False`), and `instantiate_trait_calls` (`ScopedTo`), charge `intersect(inner_bound, pair_total)` as an `internal_allows` effect so `ScopedTo` callbacks, deferred closures, and generic traits never escalate inside `allow`/`disallow`.
- **Escape soundness (B2):** On both `MockScope` and `MockStatements`, whenever `block.value.value_type` satisfies `type_may_carry_callable` (for `MockScope`) **or** `state.bindings.is_empty().not()` (O(1) exact indicator that the body has callable-carrying locals/vars/`?=` sources), run a summary-only (`InferSummaries`) escape walk of `statements`/`value` under outer `context.env` (discarding its `direct`/`internal_allows`), union its returned `ExprSummary` and `bindings` into the mocked result, **and merge `escape_state.activated_functions`/`activated_lambdas` into `state`** so polymorphic wrappers activate on the next Pass 1 iteration.
- **Error trace (`find_trace_in_stack`, S4):** Handle `MockScope`/`MockStatements` under the inner mocked env (skipping mocked targets), and for `want_allow == True` only return `AllowHit` when the `allow` block's body actually requires `target` under `env`.

### 4. Specialization, lowering, ownership, verification, evaluation, and C emission

#### Specialization (`specialize.brp`, Soundness B4 & S3)

- Consume `mocked_declarations: List[FunctionId]` from `check` (empty in `ApplicationBuild`).
- **Concrete mocked HOFs (`prepare_user_call:4815–4990`, `translate_call_operands:6407–6504`):** When calling `UserFunction(callee_id, [])` with `mocked_declarations.contains(callee_id)`:
  - In `prepare_user_call`, prepare every `CallableOperand` via runtime-closure preparation (identical to `MakeCallable`: request `runtime_key` + call `mark_closure_environment` for capturing `LambdaCallable` and `StaticCallable` `ForwardedCallable`) while binding the callee parameter to `RuntimeCallable(written_parameter)`.
  - In `translate_call_operands`, translate every `CallableOperand` with `translate_callable_choice` (emitting `FreeCallable` / `CapturedCallable` / `ReadBinding`) instead of `translate_callable_operand`.
- Translate `MockScope`/`MockStatements` into boxed `ConcreteMockScope`/`ConcreteMockStatements`, looking up each target with `find_runtime_instance -> Result[Option[FunctionInstanceId], Diagnostic]`; omit unreachable targets (`None`). Walk `ConcreteMockScope`/`ConcreteMockStatements` (including `setup`) in `admit_scalar_*` (`7009–7124`) and `expression_steps`/`statements_steps` (`7523–7610`).
- Publish `mocked_functions: List[FunctionInstanceId]` (`M`), the runtime instance of each checked mock target, on `SpecializedFunctions` (empty in `ApplicationBuild`).

#### Lowering (`lower.brp`, Soundness B5 & B7)

- Add `MockPushBinding { target: FunctionInstanceId, handler: ValueId, span: Span }` and zero-value steps `PushMocks(List[MockPushBinding])` / `PopMocks(List[ValueId])` (`step_value_count = 0`; both return handler `ValueId`s from `step_reads()`). Storing the 8-byte `List` pointers directly keeps both `LoweredStep` and `BlockEntry` at 16 bytes (avoiding the 3x widening that inline 40-byte `OneCount` `ValueRecord` payloads would otherwise cause in `lower` and `own`).
- When `ConcreteMockScope`/`ConcreteMockStatements` has `bindings.is_empty()` (all targets unreachable), **elide `PushMocks`/`PopMocks` completely** (preventing C11 zero-length `blorp_mf_0[0]`) while still lowering `setup`, `statements`, and `value`.
- Normalize `ConcreteMockStatements` and `DiscardExpression(ConcreteMockScope)` in `prepare_source_block` (`lower.brp:1652–1691`).
- Store `active_mocks: Option[List[List[ValueId]]]` on `SourceLoopContext` (snapshotted automatically into `PendingJoin`/`PendingLoopMatch`, and `None` in `complete_while` and `complete_for`) so `BreakSourceLoop`/`ContinueSourceLoop` emit LIFO `PopMocks` for frames inside the target loop before `TransferLoop`. Carry `mocked_functions` on `LoweredFunctions`.

#### Ownership (`own.brp`, Soundness B6)

- In `inserted_instances`, set `pinned = pinned.set(target.function_number(), True)` for every `target ∈ contents.mocked_functions`, aligning parameter ABI 1-to-1 with `CallableType` borrowed `ops->invoke`.
- In `block_uses`, skip value-ID checks for `PushMocks`/`PopMocks` while still recording `step.step_reads()`.
- In `insert_steps`, keep a single flat `match step:` producing `Result[Option[ResultOwnership], Diagnostic]` and append to `sources` **only** on `Ok(Some(available))`, returning `Ok(None)` for `PushMocks`/`PopMocks` (avoiding extra COW copies on carried mutable `var` lists).
- Handle `PushMocks`/`PopMocks` in `step_span`, `ownership_blocks`, `cell_pairings`, `reused_operations`, `reached_parameters`, and `scan_function`. Add `PushMocks(OwnedMockPush)` / `PopMocks(OwnedMockPop)` to `OwnershipOperation` (handlers borrowed) and carry `mocked_functions` on `OwnershipProgram`.
- Assign function-wide unique LIFO frame IDs (and copy each frame's `Span` onto its matching `PopMocks`) in `assign_owned_mock_frames`, gated on `contents.mocked_functions.is_empty().not()` so `ApplicationBuild` pays zero cost.

#### Verification & Evaluation (`verify.brp`, `evaluate.brp`, Soundness S6)

- `verify.brp` keeps `VerificationState` (32 bytes) and `VerificationFacts` (64 bytes) at their exact base layouts:
  - Inside `verify_operations`, `PushMocks`/`PopMocks` verify non-empty bindings/handlers, non-negative frame ID, `has_mocks`, target `borrowed_contract`, handler `CallableType` matching target, and live-owner/borrow validity (`verify_argument`) at both push and pop.
  - A dedicated structural pass (`verify_mock_frames_in_ops` / `verify_mock_frames_in_tail`), gated on `program.mocked_functions.is_empty().not()`, verifies function-wide unique frame IDs, target membership in `program.mocked_functions`, strict LIFO `(frame, handlers)` push/pop matching, exact mock-stack equality across yielding join arms and loop exits (`ExitLoop`/`TransferLoop`), and empty mock stack at function return.
  - Reject `PushMocks`/`PopMocks` in `verify_selection_edge`; handle exhaustively in `verify_entry`; verify `borrowed_contract` on every `target ∈ program.mocked_functions`.
- `evaluate.brp` rejects `PushMocks`/`PopMocks` (`UnsupportedConstantOperation`).

#### C Emission & Runtime (`runtime/mocking.brp`, `runtime/join.brp`, `runtime/scheduler.brp`, `emit.brp`, Soundness S5)

- **`M = ∅`:** Emit zero mock code; byte-identical to `main`.
- **`M ≠ ∅` (`TestSuiteBuild` only):**
  - Append `CallableType(fn.parameters.map(parameter_type), fn.return_type)` for every `f ∈ M` to `inventory.types` before `callable_types()`.
  - Emit `mock_header_runtime(has_head, has_swap)` before `JOIN_RUNTIME`/`SCHEDULER_RUNTIME`: `#include <stddef.h>`, `<stdio.h>`, `<stdlib.h>`, `#define BLORP_MOCK_RUNTIME 1`, `#ifndef BLORP_NOINLINE` portable definition, `struct blorp_mock_frame`, and forward decls for `blorp_mock_head` (if `thread_pool || fibers`) and `blorp_mock_swap` (if `thread_pool`).
  - Under `#ifdef BLORP_MOCK_RUNTIME`: `join.brp` adds `mocks` to `blorp_join_task`, snapshots `blorp_mock_head()` in `JOIN_FORK_RUNTIME`, and saves/swaps/restores in `blorp_join_execute` strictly before release-storing `done`; `scheduler.brp` adds `mocks` to `blorp_task` and snapshots `blorp_mock_head()` in `blorp_scope_start` (covering `concurrent:`, `first:`, and `blorp_simulate`).
  - Emit `mock_body_runtime(fibers, thread_pool)` after `SCHEDULER_RUNTIME`: `blorp_mock_root` (`_Thread_local` iff `thread_pool`), `blorp_mock_slot` (checking `blorp_task_running` iff `fibers`), `BLORP_NOINLINE` `blorp_mock_push`, `blorp_mock_pop` (with LIFO abort check), `blorp_mock_find`, plus `blorp_mock_head` (iff `thread_pool || fibers`) and `blorp_mock_swap` (iff `thread_pool`).
  - Declare `struct blorp_mock_frame blorp_mf_<frame>[<n>];` at `PushMocks`, initialize before push, pop in reverse at `PopMocks`.
  - In `append_function` (`emit.brp:4464`), ONLY for `f ∈ M`, emit the entry trampoline (omitting the comma after `blorp_mf->env` when `parameters.is_empty()`, with the Phase 3 `check_permission` hook comment).

---

## Code

### 1. Explicit `CompilationMode` (`assemble.brp:107–126`)

Current:
```blorp
record ParsedContents {
    names: NameTable,
    entrypoint: NameId,
    synthesized_entry: Bool,
    foundation: FoundationModules,
```

After:
```blorp
-- Named two-tag mode avoids boolean-argument blindness across assemble/load/check.
fixed union CompilationMode:
    ApplicationBuild
    TestSuiteBuild

record ParsedContents {
    names: NameTable,
    entrypoint: NameId,
    compilation_mode: CompilationMode,
    synthesized_entry: Bool,
    foundation: FoundationModules,
```

### 2. Syntax AST (`syntax.brp:311–314, 415–417, 1342–1350`)

```blorp
fixed union ParsedMockTarget:
    UnqualifiedMockTarget(WrittenName)
    QualifiedMockTarget(ParsedQualified)

record ParsedMockBinding {
    target: ParsedMockTarget,
    replacement: ValueExpression,
    span: Span
}

record ParsedMockBlock {
    bindings: List[ParsedMockBinding],
    close_paren: Option[Int],
    body: ParsedBlock,
    header_end: Int,
    span: Span
}
```

### 3. Target Diagnostics (`render.brp`, `render_permissions.brp`)

```text
error: `mock` blocks are only allowed in test builds
  --> src/billing.brp:12:5
   |
12 |     mock http.send = fake_send:
   |     ^^^^
   = help: move this `mock` block into a test file compiled with `blorp compile --test-suite`, or pass a function parameter in production code
```

```text
error: mock replacement for `http.send` must be a `pure` lambda
  --> test/test_billing.brp:14:17
   |
14 |     mock send = func(req): Ok(fake_response_200(req)):
   |                 ^^^^
   = help: write `pure func` (lambda purity is never inferred)
```

```text
error: mock replacement for `http.send` must be a `pure` function
  --> test/test_billing.brp:14:17
   |
14 |     mock send = impure_send:
   |                 ^^^^^^^^^^^
   = help: mark `impure_send` `pure func`, or pass a `pure` function
```

### 4. Pinning mocked functions (`own.brp:5289–5295`) and emitted C trampoline (`emit.brp:4464–4495`)

```blorp
    for target in contents.mocked_functions:
        pinned = pinned.set(target.function_number(), True)
```

```c
/* billing.send */ blorp_u_12 blorp_f_41(blorp_r_8 blorp_p_0){
/* Phase 3 (MANIFEST_PERMISSIONS_PLAN.md) hook: run check_permission before blorp_mock_find on permission gateways. */
{const struct blorp_mock_frame*blorp_mf=blorp_mock_find(0u);if(blorp_mf!=NULL){return ((const struct blorp_co_r8_u12*)blorp_mf->ops)->invoke(blorp_mf->environment,blorp_p_0);}}
/* ... real body ... */
}
```

---

## Scope and non-goals

- **In scope:** `mock` syntax/format/docs/`grammar.ebnf`, `CompilationMode`, checking + transitive permission discharge, `specialize`/`lower`/`own`/`verify`/`evaluate`/`emit`, standalone `MOCK_RUNTIME` + `#ifdef BLORP_MOCK_RUNTIME` hooks in `join.brp`/`scheduler.brp`, LSP support, and tests.
- **Non-goals (v1):** Generic/trait targets (D2), impure replacements or `with []` spying (D3), `resource`/`scoped`/`RuntimeTarget`/impure-callable-returning targets, production mocking, or `allow`/`disallow` nesting changes.
- **Bootstrap:** Never use `mock` in `blorp/src/` or `blorp/standard_library/` (no seed rotation).

---

## Risks, Spike 1 results, and pre-implementation ceilings

### Spike 1 results (`permissions.brp` transitive discharge, 2026-12-13)

Executed on throwaway branch `spike/mock-permissions` (`dc928d7b9`, deleted after recording) vs `main` (`f9d295abc`), host macOS arm64:
- **Functional:** All 5 Spike 1 test groups (20+ positive/negative/escape cases) and all 24 existing `test_permissions.brp` tests passed with 0 leaks.
- **Self-compile cost (`blorp/scripts/self-compile-cost --rounds 3 f9d295abc dc928d7b9`, raw samples in `blorp/build/self-compile-cost/f9d295abc-dc928d7b9/run-uul08qm3`):**
  - Fixed-input allocations: `16,422,671` -> `16,422,676` (`+0.0000%`, `+5` allocs)
  - Fixed-input peak heap: `232,785,747` -> `232,785,747` bytes (`+0.0000%`)
  - Fixed-input retired instructions (median of 3): `16,400,225,113` -> `16,388,751,607` (`-0.0700%`)
  - Fixed-input emitted C: **identical** (`57d9477098f57e25`)
- **Spike 1 growth audit:** Compiled formatted diff in `permissions.brp` was `+526` net lines; with B1(a) tightening removing `ActiveMock.handler_returned` / `mock_param_flows` / `bindings_may_escape`, expected `permissions.brp` delta shrinks to ~`+380` lines with `+0` fixed-input allocations.

### Pre-implementation ceilings (per `AGENTS.md`)

- **Fixed-input self-compile allocations:** `<= +0.05%` vs `f9d295abc`
- **Fixed-input self-compile peak heap:** `<= +0.05%` vs `f9d295abc`
- **Fixed-input self-compile retired instructions (median of 3; 5 if within 0.05%):** `<= +0.50%` vs `f9d295abc`
- **Fixed-input emitted C:** byte-identical to `f9d295abc` (`57d9477098f57e25`)
- **Production line count (`blorp/src/`, net added lines, excluding tests and docs):** `<= 5,700` lines (updated from `2,500` uncompiled sketch estimate after growth audit; approved by Keith 2026-12-13).

### Implementation measurements & growth audit (2026-12-14, rebased onto `e0e83cb9c`)

- **Host & toolchain:** `Darwin 25.6.0 arm64`, `Apple clang version 21.0.0 (clang-2100.3.34.2)`, pinned bootstrap seed `blorp-seed-5f21337a4db2`.
- **Revisions & command:** `blorp/scripts/self-compile-cost --rounds 3 --stage2 e0e83cb9c 47bf0b364`
- **Raw samples:** `blorp/build/self-compile-cost/e0e83cb9c-47bf0b364/run-fhlncl3f`
- **Individual instruction samples:**
  - Fixed input base: `17,016,039,674`, `17,020,432,394`, `17,036,854,852` (median `17,020,432,394`)
  - Fixed input candidate: `17,060,908,414`, `17,075,164,924`, `17,075,230,571` (median `17,075,164,924`)
  - Own source base: `17,002,146,568`, `17,004,340,013`, `17,006,779,583` (median `17,004,340,013`)
  - Own source candidate: `17,881,942,403`, `17,893,359,206`, `17,895,027,027` (median `17,893,359,206`)
  - Stage-2 base: `17,015,939,316`, `17,017,055,082`, `17,032,797,022` (median `17,017,055,082`)
  - Stage-2 candidate: `17,014,692,519`, `17,018,316,030`, `17,032,921,486` (median `17,018,316,030`)
- **Summary table:**
  - Fixed-input allocations: `17,006,658` -> `17,006,660` (`+0.0000%`, `+2` allocs — **PASS**, ceiling `<= +0.05%`)
  - Fixed-input peak heap: `239,922,161` -> `239,922,169` bytes (`+0.0000%`, `+8` bytes — **PASS**, ceiling `<= +0.05%`)
  - Fixed-input retired instructions (median of 3): `17,020,432,394` -> `17,075,164,924` (`+0.3216%` — **PASS**, ceiling `<= +0.50%`)
  - Own-source allocations / peak heap / instructions: `+4.8165%` / `+3.4267%` / `+5.2282%` (grows with added compiler source; reported, not held)
  - Stage-2 allocations / peak heap / instructions: `+0.0000%` / `+0.0000%` / `+0.0074%`
  - Output identity: fixed-input C **identical** (`b6c9ec18cdc6f941`); stage-2 fixed-input C **identical** (`b6c9ec18cdc6f941`).
- **Compiler-layout note from profiling:** Initial `40`-byte `OneCount` `ValueRecord` payloads (`MockPush`/`MockPop`) widened `LoweredStep` and `BlockEntry` from 16 bytes to 48 bytes (`+1.17%` instructions in `lower` and `own`). Representing `PushMocks`/`PopMocks` as 8-byte `List` pointers and moving structural mock-frame verification out of `VerificationState` (48 -> 32 bytes) cut fixed-input instructions from `+1.17%` to `+0.3216%` (`+0.2920%` pre-rebase on `f9d295abc`). Future compiler work on size-aware boxing for `OneCount` records inside unions would remove this hazard globally.
- **Line-count growth audit (`e0e83cb9c..HEAD`, reported separately):**
  - **Production (`blorp/src/`):** `+6,327 / -627` (net **`+5,700`** across 29 files; within the updated `<= 5,700` ceiling approved by Keith 2026-12-13 after growth audit, up from the `2,500` uncompiled-sketch estimate). Includes `+54` net lines added during rebase onto `e0e83cb9c` for `first:` race integration (`parse.brp`, `permissions.brp`, `resource_scopes.brp`, `lsp/syntax_tokens.brp`) and landing `5j` fiber-parking pool offload hooks (`join.brp`, `scheduler.brp`).
  - **Tests (`blorp/test/`):** `+4,529 / -16` (net **`+4,513`** across 28 files).
  - **Docs (`blorp/README.md`, `blorp/grammar.ebnf`):** `+64 / -7` (net **`+57`** across 2 files).
  - **Production breakdown by subsystem:**
    - `permissions.brp` (`+1,491`): transitive permission discharge + reachability-scoped `MockPlan` worklist (eliminated factorial hang on independent sibling mock blocks, ~600 lines) + B2 escape walk + B3 `ScopedTo` + S4 trace filtering + `RaceTasks` reachability.
    - `bodies.brp` (`+1,009`): target resolution/validation, LSP `NameUse`/completion probes, `?=` propagation & `MockFrame` splitting, `collect_mocked_declarations`, permission erasure recursion.
    - `verify.brp` (`+527`): operand/borrow checks + gated structural `verify_mock_frames_in_ops` pass.
    - `parse.brp` + `syntax.brp` + `lex.brp` (`+421`): `MockKeyword`, single-line & parenthesized multiline headers, `in_header` tracking, diagnostics.
    - `render.brp` + `render_permissions.brp` + `errors.brp` (`+407`): dedicated mock error variants, help hints, and S4 trace notes.
    - `lower.brp` (`+367`), `specialize.brp` (`+365`), `own.brp` (`+256`): concrete mocked HOF `RuntimeCallable` lowering, zero-value `PushMocks`/`PopMocks`, loop unwinding, parameter pinning, LIFO frame numbering.
    - `runtime/{mocking,join,scheduler}.brp` + `emit.brp` + `evaluate.brp` (`+302`): standalone `MOCK_RUNTIME`, fiber/pool/5j-offload hooks, C trampolines, CTFE rejection.
    - Remaining 12 files (`check`, `model`, `format/{flat,layout}`, `lsp/{completion,syntax_tokens}`, `expressions`, `load`, `resource_scopes`, `callables`, `assemble`, `completion_facts`: `+560` total).
  - **Audit finding:** Growth across 29 files (11 compiler phases + formatter + LSP + runtime, canonical 100-col `blorp format` line wrapping) reflects the full vertical slice plus the reachability-scoped `MockPlan` worklist required to avoid exponential blowup in multi-test suites; no dead code or gratuitous abstractions remain. Budget update from `2,500` (uncompiled sketch) to `5,700` approved by Keith (2026-12-13).

---

## Testing

All tests are self-hosted Blorp `TestSuite`s registered in `blorp/test/driver/driver.brp`. Write failing tests first.

- **Syntax, format, grammar (`test_lex/test_keywords.brp`, `test_parse/`, `test_format/syntax_nodes.brp`, `test_grammar/test_conformance.brp`):** Single-line, multi-binding, >100-col wrap, `mock (f = h):`, multiline `mock (...):` with non-final block-bodied lambda + comments + trailing comma; rejections (empty `mock:`/`mock ():`, unparenthesized trailing comma/block lambda, missing `=`/`:`, unindented body, `mock` as identifier); `blorp format` without `--test-suite`; `grammar.ebnf` parity.
- **Checker & permissions (`test_check/test_mock.brp`):** Exact message/help/span for every rejection (`ApplicationBuild` including `concurrent:`, readonly module, `pure` func/lambda/task, constant, `MockInExpression`, `for`/`if` header, `MockBlockWithoutValue`, unknown target + UFCS hint, `debug.log`, `Option.Some`, bare alias `http`, local/param/variant/generic/trait/`string.append_int`/`resource`/`scoped`/impure-return target, duplicate target + `PreviousMockTarget` note, `mock f = f:`, inline lambda missing `pure`, impure named/readonly/local replacement, wrong lambda arity, signature mismatch, `@tail_recursive` self-call). Positive/negative oracles: inferred inline lambdas, `Void`-tail, generic/constructor (`Ok`) replacements, direct/transitive/sibling + trace, HOF callbacks, mutual recursion, full/partial `internal_allows`, B3 counterexamples (`ScopedTo` callback, `immediate == False`, generic trait in `allow`), B2 counterexamples (returned callable, `?=` `Err(impure_cb)`, polymorphic `wrap[t]`, nested mock escape; note `var` cannot hold impure callables in Blorp), interleaved `allow`/`mock` + `?=`.
- **Verification (`test_verify/`):** Unbalanced `PushMocks`/`PopMocks`, empty bindings/handlers, duplicate frame ID, early drop before `PopMocks`, selection-edge `PushMocks`, mismatched `TransferLoop` stack, unpinned mocked params.
- **Native e2e, ARC & C (`test_compile/`):** User + stdlib I/O; 0-param, `Void`-return, concrete HOFs with all 6 `CallableChoice` kinds; nested shadowing + restoration across `?=`, `if`/`match`, loops (`if: break`/`continue`, all-abrupt `if`, nested loops, unconditional `break` tail); side-effect-once replacement across `?=`; shared handler (`mock f = h, g = h:`); capturing `pure` closures + heap `String`/`List` under `BLORP_LEAK_CHECK=strict`; all-unused targets (no `blorp_mf_0[0]`); minimal `Int`-only mocked program; zero `blorp_mock` symbols in `ApplicationBuild` and unmocked functions.
- **Concurrency (`test-runtime-tsan`):** Impure `concurrent:`/`first:` (`fibers && !thread_pool`), `simulate(seed, ...)`, `parallel.map` inside an impure fiber (carrier leapfrogging), and pure `concurrent:`/`parallel.map`: inheritance, sibling isolation, parent survival, zero races.
- **LSP (`test_lsp/`):** Public and `private TESTS: TestSuite` (0 diagnostics), non-test file (`MockInApplicationBuild`), tokens/definition/hover/references on targets, scoped keyword & `mock ¦`/`mock alias.¦` completion.

### Commands

```bash
make -C blorp test-compiler
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=blorp/test/test_common/test_analysis/test_check/test_mock.brp
blorp/build/blorp-test format <changed .brp files> && make -C blorp format-check
make -C blorp test
make -C blorp test-runtime-tsan
blorp/scripts/self-compile-cost --rounds 3 --stage2 e0e83cb9c HEAD
```

---

## Acceptance criteria

- [x] `blorp/MOCKING_PLAN.md` approved by `plan-reviewer-soundness` and `plan-reviewer-ergonomics` (0 blockers).
- [x] `mock` lexes, parses, and formats canonically; `grammar.ebnf` and `README.md` updated; `make -C blorp format-check` passes.
- [x] All invalid placements/targets/replacements fail with exact tested message/help/span; LSP supports public & `private TESTS`, tokens, definition, hover, references, and scoped completion.
- [x] Transitive permission discharge passes all positive, negative, `internal_allows`, `ScopedTo`, generic-trait, and escape tests.
- [x] `verify.brp` rejects all malformed mock-IR cases.
- [x] `ApplicationBuild` C has zero `blorp_mock` symbols and is byte-identical on self-compile; `TestSuiteBuild` instruments only `f ∈ M`.
- [x] Native e2e (`BLORP_LEAK_CHECK=strict`) passes with 0 leaks; TSan passes with 0 races.
- [x] `self-compile-cost --rounds 3 --stage2` meets ceilings (allocs/heap/instructions/C PASS against `e0e83cb9c`); production (`+5,700`, ceiling `<= 5,700` approved by Keith 2026-12-13) and test (`+4,513`) lines reported separately.
- [x] `code-reviewer` approved on `e0e83cb9c` (round 3: 0 blockers, 1 should-fix in `parse.brp` fixed and verified, 0 nits); ready to land via `scripts/land`.

---

## Release strategy

- **Landing 1 (`feat/test-mocking`, single vertical slice):** `CompilationMode`, `mock` syntax/format/docs, checking + permission discharge, codegen/runtime, LSP, and tests.
- **Backout:** No seed rotation; revertible with one `git revert`.
