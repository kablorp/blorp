# Capabilities and Permissions

Status: revision 3, 2026-12-03, written against origin/main `72e69277c`.
- **Revision 1:** initial design, 47-module standard library survey, and decisions C1–C4.
- **Revision 2:** Keith confirmed C1–C4 and C5 (application-only `foreign func`, core Blorp builtin device libraries).
- **Revision 3:** parser review (2 blockers, 5 should-fixes, 4 nits), soundness review (8 blockers, 6 should-fixes, 2 nits), and ergonomics review (2 blockers, 5 should-fixes, 3 nits); second-round checks confirmed all blockers closed (see "Process").

## Problem

Blorp distinguishes `pure` from impure (`func`), but every impure function carries full ambient OS authority:

1. Deleting files, reading disk, spawning processes, or printing requires no opt-in:

```blorp
import:
    files/remove_tree: remove_directory_tree
    path: to_path

func main() -> Int:
    match "/tmp/work".to_path():
        Ok(path): ignored = remove_directory_tree(path)
        Err(_): void
    0
```

2. A read-only subcommand (`blorp lsp` in `src/main.brp:151-152`) cannot statically prove it never writes files or spawns processes when `blorp run` in the same binary does.
3. The parser rejects capability scopes:

```blorp
func main() -> Int:
    allow Console:
        print("ok")
    0
```

```text
main.brp:2:11: error: expected a newline after the return expression
help: put each declaration on a new line
```

4. Once packages arrive, an app has no compile-time proof that a dependency stays out of the network, filesystem, environment, or native C.

Expected: only pure computation (and `debug`, handled separately) is permitted by default; app code scopes OS permissions explicitly with `allow`/`disallow`; libraries and dependencies cannot write `allow` or `foreign func`; every stdlib/compiler OS primitive carries an exhaustive, checked authority contract with zero runtime cost.

## Background

- **OS operations (`syntax.brp:569-616`):** closed `fixed union SystemOperation` (41 variants), all returning `Result[S, E]` (`builtins.brp:656-662`, `emit.brp:1958`). Legacy `StringPrint`/`StringPrintError` (`builtins.brp:453-458`) return bare `Void` with lightweight runtime flags (`emit.brp:4209-4212`); all other `RuntimeOperation`s are `Pure`.
- **Stdlib survey (47 `.brp` files):** 26 pure modules; 21 impure modules with 43 impure builtins and 3 `resource union`s (`Reader`, `Writer`, `Terminal`).
- **`process.fault` (`_native_errors.brp:88-101`):** internal abort called by `time`, `random`, `terminal`, and `process` on impossible protocol defects—must not require `Process`. Currently `load.brp:580-615` lets user modules import `_native_errors`.
- **LD9 (`LIBRARY_DOMAINS_PLAN.md:314-328`, `FFI_PLAN.md:22-48`):** `builtin(...)` is stdlib-only (`evaluate.brp:578-606`, `emit.brp:439` still hold 9 compiler builtins to migrate first).
- **Check (`check.brp:360-395`):** `validate_signatures` → `resolve_functions` (`resource_scopes`, `check_execution`) → `validate_recursive_instantiation` → `finalize_trait_instances` → `validate_supertrait_implementations`. Later phases ignore purity and resources.
- **Mutable callables (`bodies.brp:2243-2253`):** `CallableAssignment` bans parameter reassignment; local impure `var` appears in 4 tests (`string_suite.brp:217`, `test_resource_scopes.brp:406, 1296, 1321`), while `deep_closure_chain.brp:4` uses `pure` `var` and `list.brp`/`dict.brp` use generic `var`.
- **Test entrypoints (`assemble.brp:400-445`):** `--test-suite` synthesizes `main` calling `run_suite_result(TESTS)`.
- **Bootstrap (`bootstrap.env`):** pinned seed `blorp-seed-e4d3b98d9e2f` predates `allow`/`disallow` and 2-arg `builtin(...)`. Zero identifiers in `src/`, `standard_library/`, `scripts/`, or `test/` use `allow` or `disallow`.
- **Warnings & decisions:** Blorp has no warning pipeline; clear mistakes are errors and lints are deferred. Keith settled the core design and C1–C5 on 2026-12-03 ("Decisions recorded").

## Proposed solution

### 1. Permissions and `OperationAuthority`

Ten permissions—eight active today, two reserved for planned domains:

| Permission | Current builtins | Planned |
|---|---|---|
| `Console` | `string.print`, `string.print_error`, `console.write`, `console.write_error`, `console.flush`, `console.read_line`, `console.read_exact` | — |
| `Terminal` | `terminal.enter_raw_mode`, `terminal.enter_alternate_screen`, `terminal.enter_screen_modes`, `terminal.size` | — |
| `FileRead` | `fs.read_text`, `fs.read_bytes`, `fs.entry_kind`, `fs.list_directory`, `fs.open_read` | — |
| `FileWrite` | `fs.write_text`, `fs.write_bytes`, `fs.writer_begin`, `fs.create_directory`, `fs.create_directories`, `fs.remove_file`, `fs.remove_directory`, `fs.rename`, `fs.remove_directory_tree`, `fs.create_temporary_directory` | — |
| `Process` | `process.capture`, `process.run`, `process.find_program`, `process.exit_interrupted` | — |
| `Environment` | `system.current_directory` | `get_env` |
| `Clock` | `clock.elapsed`, `clock.sleep` | wall clock, `first: timeout(...)` |
| `Random` | `system.random_seed` | — |
| `Network` | *(none yet)* | TCP, UDP, DNS |
| `Foreign` | *(none yet)* | application-only `foreign func` |

*(Future core device libraries—windows, audio, gamepads—add their own narrow permissions such as `Window` and `Audio` alongside their builtins and Policy 1 lent resources.)*

Every impure builtin maps to one of three explicit authorities:
- **`Requires(PermissionSet)`:** ambient OS access required active at the call site.
- **`LentResource`:** strictly bounded to one unforgeable stdlib `resource union` fixed at acquisition (`fs.read_chunk`, `fs.next_lines`, `fs.close`, `fs.writer_write_all`, `fs.writer_finish`, `fs.writer_discard`, `terminal.read_input`, `terminal.leave`; future `tcp.read`/`write`). Operations able to address a new arbitrary target (`udp.send_to(addr, data)`, `with_temporary_directory(parent)` yielding a plain `Path`) use `Requires(...)`; arbitrary C (`foreign func`) always uses `Requires([Foreign])`. Lent-resource ops remain impure `func` (D35).
- **`RuntimeFault`:** internal abort (`process.fault`). Never requires a user permission.

### 2. Forcing mechanisms

1. **Self-consistent `RuntimeEffect` on `RuntimeContract` (`builtins.brp:330`):** keep `StringPrint`/`StringPrintError` as bare-`Void` `RuntimeOperation`s (avoiding `Result` ABI and `BUILTIN_LABEL_HELP` churn in C0), and replace `purity: Purity` with `effect: RuntimeEffect` (`PureEffect` | `ImpureEffect(OperationAuthority)`). `SystemCall(op, _)` uses `ImpureEffect(op.system_authority())` (exhaustive over `SystemOperation`); `StringPrint`/`StringPrintError` use `ImpureEffect(Requires(single_permission(Console)))`. No impure `RuntimeOperation` can exist without an authority.
2. **Explicit stdlib `builtin(...)` contract:** every impure builtin declares its authority unbracketed (`builtin("fs.read_text", FileRead)`, `builtin("fs.read_chunk", resource)`, `builtin("process.fault", fault)`); pure builtins keep `builtin("int.add")`. `check/signatures.brp` verifies exact equality with `runtime_contract(op).effect`.
3. **Sealing stdlib internals (LD9 + `_`-module guard):** LD9 rejects `builtin(...)` outside loader-designated library modules, and `load.brp:580-615` rejects `UserModule` imports of `_`-prefixed internal library modules other than `_base` (blocking direct user imports of `_native_errors: fault`).
4. **Whole-library permission audit test:** beside `test_whole_library.brp`, reads `Analysis`'s read-only capability accessor to assert exact computed permission sets for all 47 stdlib modules.
5. **Defense-in-depth in `verify` (when manifest `restrict-to` lands):** independently asserts reached `SystemOperation`/`ForeignCall` ops lie within the manifest ceiling.

### 3. Surface syntax, grammar, and formatting

**Keywords & contextual words:** reserve `allow` and `disallow` in `lex.brp`, `syntax.brp`, and both reserved-word lists of `grammar.ebnf:18-22, 362-365`. Keep `resource` reserved (`lex.brp:839`). Seed `fault` as a contextual word in `names.brp:16-30, 185` (never reserve it: `_native_errors.brp:95` declares `func fault`).

```ebnf
permission_name      = type_name ;   (* closed capability namespace *)
permission_list      = permission_name { spaces "," spaces permission_name } ;
permission_body      = { function_statement } [ expression NEWLINE ] ;
permission_block     = ( "allow" | "disallow" ) required_spaces permission_list spaces ":" NEWLINE
                       INDENT permission_body DEDENT ;
control              = if_expr | match_body | lambda | permission_block ;

builtin_authority    = permission_list | "resource" | "fault" ;
builtin_body         = "builtin" spaces "(" spaces builtin_label
                       [ spaces "," spaces builtin_authority ] spaces ")" NEWLINE ;
```

**Parsing & layout rules:**
- **Whole-value expression:** `ExpressionBase.PermissionExpression(ParsedPermissionBlock)` is valid as a statement, binding/`tuple_binding`/`?=` RHS, function tail (`ParsedValueBody`), or `if`/`match` arm; rejected inside larger inline expressions and after postfix applications. Bindings inside the block stay block-local (unlike `concurrent:`).
- **Closed capability namespace:** permission names resolve only in `allow`/`disallow` headers and `builtin(...)`, never colliding with types (`terminal.Terminal`). `consume_permission_list` handles `LeftBracket` (unbracketed hint), `KeywordToken(ForeignKeyword)` (suggest `Foreign`), `Plus` (suggest `,`), wrong case (suggest `CapitalizedCamelCase`), trailing comma (rejected in both `allow` and `builtin`), mixing `resource`/`fault` with permissions, empty list, and duplicates.
- **C4 (`?=` context) without ICEs (`parse.brp:243-249`):** add `NestedValue` to `StatementContext`. `consume_constant` enters `NestedValue` (not `FunctionBody`). Line-leading `allow`/`disallow` (`consume_loop_control_or_value_line`) and whole `binding`/`tuple_binding`/`?=` RHS (`consume_inline_initializer`/`consume_indented_initializer`) preserve `FunctionBody` (allowing `?=` inside top-level `allow`/`disallow`) while mapping `LoopBody -> ValueInLoop` for value positions. `consume_operand` (sub-expressions, `(allow ...)`, `if`/`while`/`for`/`match` headers) maps `FunctionBody -> NestedValue` and `LoopBody -> ValueInLoop`. Generalize `ValueInLoop`'s message (`parse.brp:4828-4829`) to mention `allow` and `disallow`.
- **Syntactic vs semantic split (Rule 8):** parser accepts nested `allow`/`disallow` uniformly; `check` enforces scope nesting, `pure` restrictions, and library/dependency bans.
- **Formatter (`src/format/`):** unbracketed headers cannot break across lines in Blorp's lexer (`lex.brp:1810-1814, 2137-2158`). Format `allow ...:` / `disallow ...:` as single-line unbreakable `HeaderConstruct` (`refusing_comments(HeaderConstruct, span.start, header_end)` with `header_end` before `:`, preserving trailing comments after `:` and written permission order). Update `flat.brp` (`holds_block` → `True`, `base_text` → `Err(HoldsBlock)`), `layout.brp` (`ends_line` → `Some(True)`, `emit_base`), `format.brp` (print `ParsedBuiltin.authority` and use full `ParsedBuiltin.span.end` in `body_end`), and `test/test_format/syntax_nodes.brp`.

### 4. Static checking (Model A) and `--test-suite`

Checking runs in `check/capabilities.brp` right after `validate_supertrait_implementations` (`check.brp:394`), in **two explicit passes**: Pass 1 iterates function, lambda, and constant summaries to a fixed point; Pass 2 validates all scopes and the entrypoint against converged summaries. `PermissionScope` is erased at the end of `check` (or flattened in `specialize.brp`), so `own`, `verify`, `evaluate`, and `emit` see no scope nodes and emit zero runtime overhead.

**Data model:**

```blorp
fixed record PermissionSet {
    console: Bool, terminal: Bool, file_read: Bool, file_write: Bool,
    network: Bool, process: Bool, environment: Bool, clock: Bool,
    random: Bool, foreign: Bool
}

fixed record CapPair {
    direct: PermissionSet,
    internal_allows: PermissionSet
}

fixed union ScopeBound:
    Unscoped
    ScopedTo(PermissionSet)

fixed record ValueCaps {
    -- Executed when this callable value is invoked (EMPTY for pure callables).
    invoked: CapPair,
    -- Transitively closed capabilities of callables returned/nested by calling this value.
    nested: CapPair,
    -- Intersection of active scopes under which this callable (or a returned callable) invokes args.
    arg_scope: ScopeBound,
    nested_arg_scope: ScopeBound
}

record GenericTraitCall {
    receiver: TypeRef,
    method: TraitMethodId,
    scope: ScopeBound,
    span: Span
}

record FunctionCapabilities {
    direct: PermissionSet,
    internal_allows: PermissionSet,
    returned: ValueCaps,
    -- Per-parameter and per-capture (for lambdas) flow, for every param/capture
    -- whose type can carry a callable (including pure callables and generic T):
    param_invoked_ambient: List[Bool],
    param_invoked_in_scope: List[ScopeBound],
    param_returned: List[Bool],
    param_result_returned: List[Bool],
    param_disallowed_note: List[PermissionSet],
    direct_trait_calls: List[GenericTraitCall],
    returned_trait_calls: List[GenericTraitCall]
}
```

**Soundness rules:**
1. **Concrete impure `var` ban (`bodies.brp`):** reject `var` whose resolved type contains `CallableType(Impure, _, _)` (walking nominal `CheckedRecord.fields` / `CheckedUnion.variants` with a visited `AggregateId` set). Keep `pure` callables and generic `ParameterType` valid in `var`, and track `ReassignBinding` in `capabilities.brp` by unioning `value_caps(rhs)` into `binding_caps[id]` to a local fixed point (supporting `list.brp`/`dict.brp` generic `var`s soundly).
2. **Scope tracking (`ScopeBound`):** `Unscoped` = outside `allow`; `ScopedTo(E)` = inside active `allow A` minus `disallow D` (distinguishing `Unscoped` from `ScopedTo(EMPTY)` for `allow X: disallow X:`).
   - **Non-entrypoint function/lambda at `Unscoped`:** accumulate `effective_direct` into `f.direct` and `effective_internal_allows` into `f.internal_allows`.
   - **Entrypoint (`main`, `--test-suite` callbacks) at `Unscoped`:** enforce `effective_direct == EMPTY`; `effective_internal_allows` is permitted.
   - **Inside `ScopedTo(E)` in any body:** enforce `(effective_direct ∪ effective_internal_allows) ⊆ E`, and propagate `A` into the enclosing body's `internal_allows`.
   - **Body-local nesting:** reject `allow` anywhere inside active `allow` in the same body (even inside `if`/`match`/loops); reject `disallow` outside `allow` or on an inactive permission; reject `allow`/`disallow` when `context.caller.purity == Pure` (immediate body—so `TESTS` constant lambdas in `UserModule`s may use `allow`, while `pure func`, pure lambdas, constant initializers, and pure `concurrent:` tasks cannot) or in any library/dependency module. Lambdas always start at `Unscoped`.
3. **Complete value dataflow:** track `ValueCaps` through **all** callables (pure and impure), `ReadCapture` (per-capture flow bound at `LambdaCallable`), `ReadConstant` (constants in the same fixed point), `RunFor(ListIteration)`, `Match`/`CheckedMatchBody` `arm.inputs`, `ReadRecordField`, `ReadTupleElement`, `UpdateRecord`, `RunTask`/`JoinTasks` (`concurrent:`), and container `RuntimeFunction` builtins (`ListRepeat`, `ListGet`, `ListAppend`, `ListSet`, `ListConcat`, `ConcurrencyParallelMap`, `ConcurrencyParallelFilter`).
   - At direct calls: `param_returned[i]` unions `arg` into `result` preserving `invoked`/`nested`; `param_result_returned[i]` (when the result of calling param `i` flows to the return value, as in `list.map`/`option.map`/`apply`) shifts `arg.nested` into both `result.invoked` and `result.nested` (and `arg.nested_arg_scope` into `result.arg_scope` / `result.nested_arg_scope`).
   - At indirect `ValueCall(callee)(args...)`: check `callee.invoked`, conservatively check `arg.invoked` (when `callee` is impure) and `callee.arg_scope` against each `arg`, and flatten `callee.nested` plus each `arg`'s `invoked ∪ nested` into both `result.invoked` and `result.nested` (propagating `callee.nested_arg_scope` and `arg.arg_scope ∩ arg.nested_arg_scope`).
4. **Parameter calls inside `allow`/`disallow`:** invoking parameter `i` at `Unscoped` sets `param_invoked_ambient[i] = True`; invoking it inside `ScopedTo(S)` intersects `S` into `param_invoked_in_scope[i]` (height-11 finite lattice). At call sites, `param_invoked_ambient[i]` checks `arg.invoked` against caller's scope; `ScopedTo(S)` enforces `(arg.invoked.direct ∪ arg.invoked.internal_allows) ⊆ S`.
5. **Traits & generics:** record both `direct_trait_calls` and `returned_trait_calls` (covering `MethodCallable` values, returned lambdas, compound receivers like `List[T]`, scoped calls `allow Console: s.send("hi")`, and `TraitDefault`). At instantiation, substitute type arguments and resolve via `FinalTraits.method_body` with a `(FunctionId, List[TypeRef])` visited set (finite by `recursion.brp`).
6. **C4 `?=` desugaring & existing passes (`bodies.brp`, `resource_scopes.brp`, `recursion.brp`):**
   - When desugaring `?=` inside top-level `allow`/`disallow`, wrap each **in-scope segment** independently (the `?=` RHS expression, the remaining statements/value of the `allow`/`disallow` block inside `Ok`, and any outer `allow` statements after an inner `disallow`), leaving statements after the block **unwrapped** inside `Ok`.
   - Propagate `reassigned` bindings outward from `resolve_permission_block` for `carried` lists; walk `PermissionScope` in `resource_scopes.brp` (preserving `scoped` on inner value) and `normalize_void_body` (`discard_arm_values`); treat `CheckedExit.RecurWith` (`@tail_recursive`) as a self-call in `capabilities.brp`.
   - Skip `BodyNotReached` when `whole_library = False`; emit `checker_invariant` if an elaborated body queries a `BodyNotReached` callee.
7. **`--test-suite` (`standard_library/test.brp`, `assemble.brp:400-445`):** add `func run_suite_with(suite: TestSuite, write_line: (String) -> Void) -> TestCounts` (`direct = EMPTY`) to `test.brp`. `assemble.brp`'s synthesized entry calls `run_suite_with(TESTS, func(line: String) -> Void: allow Console: print(line))` **outside** any `allow`. Every test callback therefore runs with zero ambient permissions (default-deny even for `Console`) and freely writes its own `allow ...:` blocks without Option 2 conflict; a missing `allow` reports at the offending test callback.

### 5. Future manifest integration and `foreign func`

Not built here, but accommodated directly:
- **App:** optional `restrict-to` ceiling (`Option[PermissionSet]`); every app `allow` stays within it, and `verify` checks emitted `SystemOperation`/`ForeignCall` ops against it.
- **Dependencies:** deny-by-default (`EMPTY`), subset of app `restrict-to` when set, cannot write `allow`, and **cannot declare `foreign func`** (C5). Checked per call path (diamond deps never leak; app callbacks stay valid delegation).
- **App `foreign func`:** app modules only, requires `allow Foreign:`. First-party device APIs ship as core Blorp builtin libraries (amending LD8 and narrowing `FFI_PLAN.md`).

### 6. Deferred warnings

When Blorp adds warnings, two exact lints layer onto `FunctionCapabilities`: unused permission in `allow`, and a nested/callee `allow` that does not narrow an equal active set. No call-depth heuristic; `blorp lsp` hover shows inferred permissions directly.

## Code

**AST additions (`syntax.brp`):**

```blorp
fixed union PermissionScopeKind:
    AllowScope
    DisallowScope

fixed record WrittenPermission {
    permission: Permission,
    span: Span
}

record ParsedPermissionBlock {
    kind: PermissionScopeKind,
    permissions: List[WrittenPermission],
    body: ParsedBlock,
    header_end: Int,
    span: Span
}

union ParsedBuiltinAuthority:
    DeclaredPermissions(List[WrittenPermission], Span)
    DeclaredLentResource(Span)
    DeclaredRuntimeFault(Span)

record ParsedBuiltin {
    operation: ParsedRuntimeOperation,
    label: Span,
    authority: Option[ParsedBuiltinAuthority],
    span: Span
}
```

**Forcing mechanism (`builtins.brp:330` and `syntax.brp:569`):**

```blorp
union OperationAuthority:
    Requires(PermissionSet)
    LentResource
    RuntimeFault

union RuntimeEffect:
    PureEffect
    ImpureEffect(OperationAuthority)

record RuntimeContract[Variant, Element] {
    effect: RuntimeEffect,
    parameters: List[RuntimeType[Variant, Element]],
    return_type: RuntimeResult[Variant, Element]
}

pure func system_authority(operation: SystemOperation) -> OperationAuthority:
    match operation:
        ConsoleWrite | ConsoleWriteError | ConsoleFlush | ConsoleReadLine | ConsoleReadExact:
            Requires(single_permission(Console))
        TerminalEnterRawMode | TerminalEnterAlternateScreen | TerminalEnterScreenModes | TerminalSize:
            Requires(single_permission(Terminal))
        FsReadText | FsReadBytes | FsEntryKind | FsListDirectory | FsOpenRead:
            Requires(single_permission(FileRead))
        FsWriteText | FsWriteBytes | FsWriterBegin | FsCreateDirectory | FsCreateDirectories | FsRemoveFile | FsRemoveDirectory | FsRename | FsRemoveDirectoryTree | FsCreateTemporaryDirectory:
            Requires(single_permission(FileWrite))
        ProcessCapture | ProcessRun | ProcessFindProgram | ProcessExitInterrupted:
            Requires(single_permission(Process))
        CurrentDirectory:
            Requires(single_permission(Environment))
        ClockElapsed | ClockSleep:
            Requires(single_permission(Clock))
        RandomSeed:
            Requires(single_permission(Random))
        FsReadChunk | FsNextLines | FsClose | FsWriterWriteAll | FsWriterFinish | FsWriterDiscard | TerminalReadInput | TerminalLeave:
            LentResource
        ProcessFault:
            RuntimeFault
```

**Standard library contract (`standard_library/files/read.brp:67-68, 136-137`, after C3):**

```blorp
private func native_read_text(path: String) -> Result[String, Int]:
    builtin("fs.read_text", FileRead)

private func native_read_chunk(descriptor: Int) -> Result[List[UInt8], Int]:
    builtin("fs.read_chunk", resource)
```

**Target diagnostics (matching `report.brp:110-120` located `note:` format):**

```text
-- Default-deny (beginner Hello World, and multi-permission):
main.brp:2:5: error: `print` requires permission `Console`, which is not allowed here
help: wrap this call in `allow Console:`

main.brp:4:5: error: `serve` requires permissions `Console`, `FileRead`, `Environment`, which is not allowed here
help: wrap this call in `allow Console, FileRead, Environment:`

-- Helper call with located call-chain notes (inside allow / inside disallow):
main.brp:8:9: error: `save_report` requires permission `FileWrite`, which is not allowed here
help: add `FileWrite` to the enclosing `allow`, or move this call outside it
main.brp:7:5: note: enclosing `allow Console` starts here
report.brp:14:5: note: `save_report` calls `write_text`
<standard library>/files/write.brp:91:5: note: `write_text` calls builtin "fs.write_text" (requires `FileWrite`)

main.brp:10:13: error: `save_report` requires permission `FileWrite`, which is disallowed here
help: remove `FileWrite` from `disallow`, or move this call outside it
main.brp:9:9: note: `FileWrite` is disallowed here

-- Option 2 non-escalation (direct helper and callback argument):
main.brp:6:9: error: `compile_request` uses `allow FileWrite`, which is not allowed inside `allow Console`
help: move this call outside `allow Console`, or add `FileWrite` to the enclosing `allow`
compile_command.brp:42:5: note: `compile_request` uses `allow FileWrite` here
main.brp:5:5: note: enclosing `allow Console` starts here

-- Nesting, disallow, pure, library, impure var, and builtin mismatch:
main.brp:4:9: error: `allow` cannot be nested inside `allow`
help: add the permission to the enclosing `allow`, move this block outside it, or use `disallow` to narrow permissions
main.brp:2:5: note: enclosing `allow Console` starts here

main.brp:4:5: error: `disallow` can only be used inside an `allow` block
help: remove `disallow`; permissions are denied by default outside `allow`

main.brp:4:18: error: `Network` is not allowed in the enclosing block, so it cannot be disallowed
help: remove `Network` from `disallow`

main.brp:2:5: error: `var` cannot hold a value containing an impure function
help: remove `var` to make this binding immutable, or use a `pure` function type

main.brp:2:5: error: `allow` cannot be used in a pure function
help: remove `pure`, or remove `allow`

lib.brp:5:5: error: library modules cannot use `allow`
help: remove `allow`; callers choose which permissions to allow

read.brp:68:5: error: builtin "fs.read_text" requires `FileRead`, but this declaration specifies `FileWrite`
help: write `builtin("fs.read_text", FileRead)`

-- Teaching parse errors:
main.brp:2:11: error: permission lists do not use brackets
help: write `allow Console, FileRead:` without `[` and `]`

main.brp:2:19: error: separate permissions with `,`, not `+`
help: write `allow Console, FileRead:`

main.brp:2:11: error: unknown permission `file_read`; permissions are written in CapitalizedCamelCase
help: write `FileRead`
```

*(Other specialized messages—pure lambda/constant/task, callback-argument escalation, coarse mixed-callback record union note, concrete generic trait receiver note, `allow(Console):`, single-line `allow Console: ...`, `allow:` empty, `builtin` mixing `resource`/`fault` with permissions, and general LD9 user `builtin` rejection—follow the same conventions.)*

## Scope and non-goals

**In scope:** `Permission`, `PermissionSet`, `OperationAuthority`, `RuntimeEffect`; `allow`/`disallow`, C4 `?=`, and `builtin` authority parsing, formatting, `grammar.ebnf`; concrete impure `var` ban; `check/capabilities.brp`, `PermissionReferent`; `test.brp:run_suite_with`, `assemble.brp` wrapper; `_`-module import guard in `load.brp`; migrating `standard_library/`, `blorp/src/`, `scripts/`, tests, `blorp/README.md`, and `standard_library/README.md`; `blorp lsp` tokens, `PermissionSite` completions, and hover.

**Non-goals (separate plans):** manifests/packages (`restrict-to`, dependency ceilings); `debug` blocks; user-facing `bitmask`; warnings pipeline; parameterized scoped capabilities (`Directory`, host-scoped `Network`); core device builtin libraries (`Window`, `Audio`).

## Risks and unknowns

- **Seed rotation:** C1 must include C4 before C2 rotates the seed so C3 `blorp/src/` can use `?=` inside `allow`.
- **Migrations:** C1 updates 4 impure-`var` tests (`string_suite.brp:217`, `test_resource_scopes.brp:406, 1296, 1321`); C3 updates ~700 e2e fixtures and component suites without weakening assertions or ceilings.
- **Mixed-callback records:** one record mixing differently-privileged impure callbacks gets their union—sound, rare, and explained by a note.
- **Self-compile cost:** `PermissionSet` is a `fixed record` (zero heap allocations); measure each landing with `blorp/scripts/self-compile-cost`.

## Dependencies

- **LD9 (`LIBRARY_DOMAINS_PLAN.md:314-328`):** migrating the 9 compiler `builtin(...)` bodies (`evaluate.brp:578-606`, `emit.brp:439`) and banning user `builtin(...)` must land before or with C3.
- **Seed rotation (C2):** between C1 and C3.

## Testing

- **Front end (`test/test_common/test_syntax/test_lex/test_keywords.brp`, `test_parse/`, `test/test_format/`, `test/test_grammar/`):** `allow`/`disallow` lexing and forms, unbracketed lists, teaching parse errors, C4 `?=` allowed at top level and rejected in constants/headers/sub-expressions/nested blocks (no `NestedPropagation` ICE), `builtin` authority forms, formatter idempotence and `HeaderConstruct` comments.
- **Signatures & loader (`test/test_common/test_analysis/test_check/`, `test_load/`):** `builtin` authority mismatches, LD9 user-module `builtin` rejection, `_native_errors` user import rejection.
- **Soundness (`test/test_common/test_analysis/test_check/test_capabilities.brp`):**
  - Default-deny for all 8 active permissions; `allow` in statement, binding, `tuple_binding`, `?=` RHS, tail, and arm positions; C4 `?=` non-leaking continuation.
  - `disallow` narrowing, no-op `disallow`, `disallow` outside `allow`, syntactic nested `allow` (direct and inside `if`/loops), `allow X: disallow X:` (`ScopedTo(EMPTY)` vs `Unscoped`).
  - Option 2 indirect calls (outside `allow`, superset, disjoint, `disallow`, callbacks).
  - Dataflow: pure-returning-impure callable, `list.map` returning callables, curried factories, stored HOF (`ValueCall`), generic `id[T]` and `var x: T`, `ReadCapture`, `ReadConstant`, `RunFor`/`Match`, `concurrent:`, `with_reader`, param invoked inside `allow A:`, `TestSuite` with non-Console tests, `@tail_recursive` `RecurWith`, `reassigned` `carried`, `scoped` inside `allow`.
  - Concrete impure `var` rejected (direct and nested in nominal records/unions) vs pure `var` accepted.
  - Traits & generics (`ConsoleSink` vs `NetSink`, `MethodCallable`, returned lambdas, `List[T]` receivers, scoped trait calls, `TraitDefault`), mutual recursion.
  - Lent resources (`read_chunk`, `write_all`, `read_input` without ambient permission and inside `disallow`; `with_*` requires ambient; `pure func` rejected); `RuntimeFault` (`elapsed`/`random_seed` never require `Process`).
  - `allow` rejected in library modules, `pure func`, pure lambdas, and constant initializers (allowed in `TESTS` lambdas in user modules).
- **Whole-library audit (`test/test_standard_library/`):** exact permission sets for all 47 stdlib modules via `Analysis`.
- **Commands:** `make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<suite>`, then `make -C blorp test`, plus `gh workflow run blorp.yml --ref <branch>` (`scripts/blorp-fixpoint --prove` on C2).

## Landings and ceilings

| Landing | Work | Est. prod lines | Fixed-input ceiling |
|---|---|---|---|
| **C0** | `Permission`, `PermissionSet`, `OperationAuthority`, `RuntimeEffect` on `RuntimeContract`, exhaustive `system_authority` (`StringPrint`/`StringPrintError` stay bare `Void`) | +240 | alloc +0%; instr +0.05% |
| **C1** | Reserve `allow`/`disallow`, contextual `fault`; parse `permission_block` (`NestedValue` + C4 `?=`) and optional `builtin` authority (verified when written); AST, formatter, `grammar.ebnf`; ban concrete impure `var` (4 test updates); erase `PermissionScope` in `check`/`specialize`; `test.brp:run_suite_with`; LSP `NoCompletion` after `allow`/`disallow` | +850 | alloc +0.05%; instr +0.15% |
| **C2** | Seed rotation pinning C1 (`bootstrap.env`) | — | per rotation gates |
| **C3** | Require authority on all impure stdlib `builtin(...)`; annotate `standard_library/`; block `_`-prefixed internal stdlib imports in `load.brp`; enable `check/capabilities.brp` + `Analysis` accessor; switch `assemble.brp` to `run_suite_with`; migrate `blorp/src/`, `scripts/`, tests; whole-library audit test; update `README.md` and `standard_library/README.md` | +1,150 | alloc +0.15%; instr +0.35% |
| **C4** | `blorp lsp` `PermissionReferent` tokens, `PermissionSite` completions, scope-aware filtering (keeping impure helpers offered outside `allow`), and hover | +240 | alloc +0%; instr +0.05% |

*(Line ceilings are uncompiled estimates—growth-audit triggers per root `AGENTS.md`. Back-out: revert the landing commit.)*

## Acceptance criteria

- [ ] Adding a `SystemOperation` without a `system_authority` arm fails compiler self-compilation.
- [ ] Every impure `builtin(...)` in `standard_library/` declares authority matching `RuntimeContract.effect`; user modules cannot declare `builtin(...)` or import `_native_errors`.
- [ ] All soundness, parser, formatter, and diagnostic tests pass with exact message, help, span, and located notes.
- [ ] Whole-library audit test passes for all 47 stdlib modules.
- [ ] `make -C blorp test`, format check, self-compile ceilings, and CI fixpoint proof pass per landing.

## Process

- **Parser review (2 blockers, 5 should-fixes, 4 nits; 2nd look: confirmed 0 blockers):** single-line `HeaderConstruct`; `permission_body` + `StatementContext.NestedValue`; explicit `ParsedPermissionBlock` / `ParsedBuiltin` AST and formatter hooks; contextual `fault` and `ForeignKeyword`; `ValueInLoop` wording; `PermissionReferent` + `OFFERED_KEYWORDS`.
- **Soundness review (8 blockers, 6 should-fixes, 2 nits; 2nd look caught `nested → invoked` shifting on `param_result_returned`/`ValueCall` and `fixed union ScopeBound`, both taken—0 remaining blockers):** entrypoint vs non-entrypoint Rule 2 + `ScopeBound`; `test.brp:run_suite_with`; `ValueCaps` + `param_result_returned`; full dataflow (`ValueCall`, container builtins, `ReassignBinding`, `ReadCapture`, `ReadConstant`, `RunFor`/`Match`, `concurrent:`); `param_invoked_ambient`/`param_invoked_in_scope`; `GenericTraitCall` (`TypeRef` + `scope`, direct/returned); per-segment C4 `?=` desugaring and `check`/`specialize` erasure; `RuntimeEffect`; 2-pass post-supertrait order, `RecurWith`, `resource_scopes`, `reassigned`, `_`-module guard, C4 in C1.
- **Ergonomics review (2 blockers, 5 should-fixes, 3 nits; 2nd look: confirmed 0 blockers):** `--test-suite` and Rule 2 fixes; located `NoteLine` diagnostics, multi-permission/context-sensitive helps, teaching parse/check messages; `?=` RHS in C4; LSP impure helpers outside `allow`; `README.md` + `standard_library/README.md` scope.

## Decisions recorded (Keith, 2026-12-03)

- **Scope & placement:** explicit app `allow` in any app module (Option 2, monotonic non-escalation; no root `allow:` in manifest); `disallow` only inside `allow`; libraries and dependencies cannot write `allow`.
- **Checking & representation:** Model A (compiler-computed summaries, no `func` capability clauses); concrete impure `var` banned (`pure` and generic `var` allowed); `fixed record PermissionSet` of `Bool`s (no user-facing `bitmask` for now); warnings deferred; `debug` handled separately (pure body).
- **Taxonomy & resources:** Policy 1 lent resources (ambient at acquisition, `LentResource` on handle-only ops); single `Console`; explicit unbracketed authority on stdlib `builtin(...)`; future manifest has optional app `restrict-to` and deny-by-default (`[]`) dependency ceilings that must be a subset of `restrict-to`.
- **C1 (`terminal_size`):** `Terminal`.
- **C2 (`process.find_program`):** `Process`.
- **C3 (`allow` / `disallow`):** reserved keywords in `lex.brp` and `grammar.ebnf`.
- **C4 (`?=` inside `allow`/`disallow`):** legal at function top level (statement, binding/`tuple_binding`/`?=` RHS, tail, or directly nested `disallow`), with per-segment desugaring so permissions never leak past the block.
- **C5 (`foreign func` & core device libraries):** `foreign func` is application-only (forbidden in dependencies); first-party device libraries (windows, audio, etc.) will be core Blorp builtin libraries with narrow permissions and zero FFI copy overhead (amending LD8/LD9 in `LIBRARY_DOMAINS_PLAN.md` and narrowing `FFI_PLAN.md`).
