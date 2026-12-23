# Permissions

Status: revision 5, 2026-12-03, written against origin/main `4a52c15d9`.
- **Revision 1–4:** design, 47-module survey, C1–C5, parser/soundness/ergonomics reviews, rename to Permissions.
- **Revision 5:** compiler-probe refinements (`ScopedStatements`, `check`-side erasure, `fixed union` authority/effect, `NominalCallableFacts`, `ParamPermissionFlow`, `render_permissions.brp`, `embed_library.brp` smoke check, `_`-module tests).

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
3. The parser rejects permission scopes:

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

1. **Self-consistent `RuntimeEffect` on `RuntimeContract` (`builtins.brp:330`):** keep `StringPrint`/`StringPrintError` bare-`Void` (avoiding `Result` ABI and `BUILTIN_LABEL_HELP` churn in C0), replace `purity` with `effect: RuntimeEffect` (both `OperationAuthority` and `RuntimeEffect` are `fixed union`s), and expose zero-alloc `runtime_effect(op)` so `permissions.brp` never allocates parameter lists. `SystemCall(op, _)` uses `ImpureEffect(op.system_authority())` (exhaustive over `SystemOperation`); `StringPrint`/`StringPrintError` use `ImpureEffect(Requires(single_permission(Console)))`.
2. **Explicit stdlib `builtin(...)` contract:** every impure builtin declares its authority unbracketed (`builtin("fs.read_text", FileRead)`, `builtin("fs.read_chunk", resource)`, `builtin("process.fault", fault)`); pure builtins keep `builtin("int.add")`. `signatures.brp` verifies exact equality with `runtime_effect(op)` (using `parsed_runtime_operation_label` in `syntax.brp` for diagnostics).
3. **Sealing stdlib internals (LD9 + `_`-module guard):** `builtin(...)` is legal only in the standard library (and future core Blorp libraries), and `load.brp:580-640` sets `is_internal_library` on `_`-prefixed `LibraryModule` paths (other than `_base`), blocking `UserModule` imports of `_native_errors`, `_launch`, and `_sha_blocks`.
4. **Whole-library permission audit test:** beside `test_whole_library.brp`, reads `Analysis`'s read-only permission accessor to assert exact computed permission sets for all 47 stdlib modules.
5. **Defense-in-depth in `verify` (when manifest `restrict-to` lands):** independently asserts reached `SystemOperation`/`ForeignCall` ops lie within the manifest ceiling.

### 3. Surface syntax, grammar, and formatting

**Keywords & contextual words:** reserve `allow` and `disallow` in `lex.brp`, `syntax.brp`, and both reserved-word lists of `grammar.ebnf:18-22, 362-365`. Keep `resource` reserved (`lex.brp:839`). Seed `fault` as a contextual word in `names.brp:16-30, 185` (never reserve it: `_native_errors.brp:95` declares `func fault`).

```ebnf
permission_name      = type_name ;   (* closed permission namespace *)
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
- **Closed permission namespace:** permission names resolve only in `allow`/`disallow` headers and `builtin(...)`, never colliding with types (`terminal.Terminal`). `consume_permission_list` matches seeded `NameId`s or slices `source_text` (never calling copying `names.brp:name_spelling` on the happy path) and teaches on `[...]` brackets, `ForeignKeyword` (`Foreign`), `+` (`,`), wrong case, trailing comma, mixing `resource`/`fault`, empty lists, and duplicates.
- **C4 (`?=` context) without ICEs (`parse.brp:243-249`):** add `NestedValue` to `StatementContext`; `consume_constant` enters `NestedValue`. Line-leading `allow`/`disallow` and whole `binding`/`tuple_binding`/`?=` RHS preserve `FunctionBody` (allowing `?=` inside top-level `allow`/`disallow`) while mapping `LoopBody -> ValueInLoop`; `consume_operand` maps `FunctionBody -> NestedValue` and `LoopBody -> ValueInLoop`. Generalize `ValueInLoop`'s message (`parse.brp:4828`) to mention `allow`/`disallow`.
- **Syntactic vs semantic split (Rule 8):** parser accepts nested `allow`/`disallow`; `check` enforces nesting, `pure`, and library bans.
- **Formatter (`src/format/`):** unbracketed headers cannot break across lines (`lex.brp:1810, 2137`). Format `allow`/`disallow` as single-line unbreakable `HeaderConstruct` (`refusing_comments(HeaderConstruct, span.start, header_end)` with `header_end = colon.span.start`, keeping trailing comments and written order). Update `flat.brp` (`holds_block` → `True`, `base_text` → `Err(HoldsBlock)`), `layout.brp` (`ends_line` reusing `holds_block`, `emit_base`), `format.brp` (print `authority`, use full `ParsedBuiltin.span` with `refusing_comments`), and `test/test_format/syntax_nodes.brp`.

### 4. Static checking (Model A) and `--test-suite`

Checking runs in `check/permissions.brp` right after `validate_supertrait_implementations` (`check.brp:394`), in **two passes**: Pass 1 iterates function, lambda, and constant summaries to a fixed point (skipping ~70–80% pure non-callable functions via shared `EMPTY_FUNCTION_PERMISSIONS`, walking AST nodes directly—never `model.child_expressions`); Pass 2 validates scopes and the entrypoint. Right after `permissions.brp`, `check` erases `ScopedStatements`/`PermissionScope` **only** in bodies listed in `CheckedBodies.permission_scoped_*` (~2% of bodies; zero work on ~98%), leaving `specialize` (4 unreachable arms: 2 empty in type-collection, 2 invariant errors in translation), `lower`, `own`, `verify`, `evaluate`, and `emit` untouched with zero runtime overhead. Reject `PermissionExpression` in `resolve_condition`, `resolve_iteration`, and `CheckedConstant` so every legal `PermissionScope` sits beside an enclosing `List[CheckedStatement]`. Put C3's permission error formatting in sibling `check/render_permissions.brp`.

**Data model:**

```blorp
fixed record PermissionSet {
    console: Bool, terminal: Bool, file_read: Bool, file_write: Bool,
    network: Bool, process: Bool, environment: Bool, clock: Bool,
    random: Bool, foreign_code: Bool
}

fixed record PermissionPair {
    direct: PermissionSet,
    internal_allows: PermissionSet
}

fixed union ScopeBound:
    Unscoped
    ScopedTo(PermissionSet)

fixed record ValuePermissions {
    invoked: PermissionPair,          -- when invoked (EMPTY for pure callables)
    nested: PermissionPair,           -- transitively returned/nested callables
    arg_scope: ScopeBound,            -- scope intersection when invoking args
    nested_arg_scope: ScopeBound
}

fixed record ParamPermissionFlow {
    invoked_ambient: Bool,
    invoked_in_scope: ScopeBound,
    returned: Bool,
    result_returned: Bool,
    disallowed_note: PermissionSet
}

record GenericTraitCall {
    receiver: TypeRef,
    method: TraitMethodId,
    scope: ScopeBound,
    span: Span
}

record FunctionPermissions {
    direct: PermissionSet,
    internal_allows: PermissionSet,
    returned: ValuePermissions,
    param_flows: List[ParamPermissionFlow],   -- empty [] when no callable-carrying params/captures
    direct_trait_calls: List[GenericTraitCall],
    returned_trait_calls: List[GenericTraitCall]
}
```

**Soundness rules:**
1. **Concrete impure `var` ban (`bodies.brp` + `check/callable_types.brp`):** precompute dense `NominalCallableFacts { has_impure_callable, has_any_callable }` once over `CheckedDeclarations` (reused in C3). Reject `var` containing `CallableType(Impure, _, _)`. Keep `pure` and generic `ParameterType` `var`s valid, tracking `ReassignBinding` by unioning `value_permissions(rhs)` into `binding_permissions[id]` to a local fixed point.
2. **Scope tracking (`ScopeBound`):** `Unscoped` = outside `allow`; `ScopedTo(E)` = `allow A` minus `disallow D` (distinguishing `Unscoped` from `ScopedTo(EMPTY)`).
   - **Non-entrypoint at `Unscoped`:** accumulate `effective_direct` into `f.direct` and `effective_internal_allows` into `f.internal_allows`.
   - **Entrypoint (`main`, `--test-suite` callbacks) at `Unscoped`:** enforce `effective_direct == EMPTY`; `effective_internal_allows` allowed.
   - **Inside `ScopedTo(E)`:** enforce `(effective_direct ∪ effective_internal_allows) ⊆ E`, propagating `A` into enclosing `internal_allows`.
   - **Body-local nesting:** reject nested `allow` in the same body (even inside `if`/`match`/loops); reject `disallow` outside `allow` or on inactive permissions; reject `allow`/`disallow` when immediate `context.caller.purity == Pure` (allowing `TESTS` constant lambdas in `UserModule`s while forbidding `pure func`, pure lambdas, constant initializers, and pure `concurrent:` tasks) or in libraries/dependencies. Lambdas start `Unscoped`.
3. **Value dataflow:** track `ValuePermissions` through all callables (pure and impure), `ReadCapture`, `ReadConstant` (in the same fixed point), `RunFor(ListIteration)`, `Match`/`CheckedMatchBody` `arm.inputs`, `ReadRecordField`, `ReadTupleElement`, `UpdateRecord`, `RunTask`/`JoinTasks`, and container `RuntimeFunction`s (`ListRepeat`, `ListGet`, `ListAppend`, `ListSet`, `ListConcat`, `ConcurrencyParallelMap`, `ConcurrencyParallelFilter`).
   - Direct calls: `param_flows[i].returned` unions `arg` preserving `invoked`/`nested`; `param_flows[i].result_returned` (as in `list.map`/`option.map`/`apply`) shifts `arg.nested` into both `result.invoked` and `result.nested` (and `arg.nested_arg_scope` into `result.arg_scope` / `result.nested_arg_scope`).
   - Indirect `ValueCall(callee)(args...)`: check `callee.invoked`, conservatively check `arg.invoked` (for impure `callee`) and `callee.arg_scope` against each `arg`, and flatten `callee.nested` plus each `arg`'s `invoked ∪ nested` into both `result.invoked` and `result.nested` (propagating `callee.nested_arg_scope` and `arg.arg_scope ∩ arg.nested_arg_scope`).
4. **Scoped parameter calls:** invoking param `i` at `Unscoped` sets `param_flows[i].invoked_ambient = True`; inside `ScopedTo(S)` intersects `S` into `param_flows[i].invoked_in_scope` (height-11 lattice). Call sites check `invoked_ambient` against caller scope and `ScopedTo(S)` against `(arg.invoked.direct ∪ arg.invoked.internal_allows) ⊆ S`.
5. **Traits & generics:** record `direct_trait_calls` and `returned_trait_calls` (`MethodCallable`, returned lambdas, compound receivers like `List[T]`, scoped calls, `TraitDefault`). At instantiation, substitute type args and resolve via `FinalTraits.method_body` with a `(FunctionId, List[TypeRef])` visited set (finite by `recursion.brp`).
6. **C4 `?=` & checked IR (`bodies.brp`, `resource_scopes.brp`, `recursion.brp`):**
   - Represent statement-position scopes as `CheckedStatement.ScopedStatements(PermissionScopeInfo, List[CheckedStatement])` beside `CheckedForm.PermissionScope`. This prevents `resource_scopes.brp:295-298` (`DiscardExpression` drops `Facts`) from losing `scoped` facts between Segment 1 and `?=`, keeps `reassigned` and loop `break`/`continue` (`lower.brp:1555`) intact, and avoids dummy `LiteralVoid` wrappers.
   - Use a continuation stack in `bodies.brp` for `?=` inside top-level `allow`/`disallow` so each in-scope segment (`?=` RHS, remaining block in `Ok`, outer `allow` after inner `disallow`) wraps independently while statements after the block stay unwrapped. Walk both forms in `resource_scopes.brp` and `normalize_void_body`; treat `RecurWith` as a self-call.
   - Skip `BodyNotReached` when `whole_library = False`; `checker_invariant` if queried from an elaborated body.
7. **`--test-suite` (`test.brp`, `assemble.brp:268-445`):** add `func run_suite_with(suite: TestSuite, write_line: (String) -> Void) -> TestCounts` (`direct = EMPTY`) and `func write_test_line(line: String) -> Void: print(line)` to `test.brp`. `assemble.brp` calls `run_suite_with` outside `allow` with an **inline** lambda calling `<test library>.write_test_line(line)` inside `allow Console:` (never a local binding, which allocates per call per `NEXT.md:518` and trips `control.brp:1818-1933`, and never a second top-level helper, since `synthesized_entry` suppresses `NameUse`s only for the single entry function). Test callbacks start default-deny and freely write `allow ...:`. Update `test_name_uses.brp:348` and `test_parse/test_grouped_suites.brp:138`.

### 5. Future manifest integration and `foreign func`

Not built here, but accommodated directly:
- **App:** optional `restrict-to` ceiling (`Option[PermissionSet]`); every app `allow` stays within it, and `verify` checks emitted `SystemOperation`/`ForeignCall` ops against it.
- **Dependencies:** deny-by-default (`EMPTY`), subset of app `restrict-to` when set, cannot write `allow`, and **cannot declare `foreign func`** (C5). Checked per call path (diamond deps never leak; app callbacks stay valid delegation).
- **App `foreign func`:** app modules only, requires `allow Foreign:`. First-party device APIs ship as core Blorp builtin libraries (amending LD8 and narrowing `FFI_PLAN.md`).

### 6. Deferred warnings

When Blorp adds warnings, two exact lints layer onto `FunctionPermissions`: unused permission in `allow`, and a nested/callee `allow` that does not narrow an equal active set. No call-depth heuristic; `blorp lsp` hover shows inferred permissions directly.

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
fixed union OperationAuthority:
    Requires(PermissionSet)
    LentResource
    RuntimeFault

fixed union RuntimeEffect:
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

**In scope:** `Permission`, `PermissionSet`, `OperationAuthority`, `RuntimeEffect`; `allow`/`disallow`, C4 `?=`, and `builtin` authority parsing, formatting, `grammar.ebnf`; concrete impure `var` ban; `check/permissions.brp`, `PermissionReferent`; `test.brp:run_suite_with`, `assemble.brp` wrapper; `_`-module import guard in `load.brp`; migrating `standard_library/`, `blorp/src/`, `scripts/`, tests, `blorp/README.md`, and `standard_library/README.md`; `blorp lsp` tokens, `PermissionSite` completions, and hover.

**Non-goals (separate plans):** manifests/packages (`restrict-to`, dependency ceilings); `debug` blocks; user-facing `bitmask`; warnings pipeline; scoped path/host resources (`Directory`, host-scoped `Network`); core device builtin libraries (`Window`, `Audio`).

## Risks and unknowns

- **Seed rotation:** C1 must include C4 before C2 rotates the seed so C3 `blorp/src/` can use `?=` inside `allow`.
- **Migrations & `_`-module tests:** C1 updates 4 impure-`var` tests (`string_suite.brp:217`, `test_resource_scopes.brp:406, 1296, 1321`). C3 updates 394/830 e2e fixtures, 72/277 component suites (0/37 e2e suites—covered by `driver.brp:main`), and 4 existing tests importing `_`-prefixed stdlib modules (`test_whole_library.brp:29-41`, `test_native_errors.brp:2`, `test_main/cli.brp:113`, `fixtures/constant/decoder.brp:5`) without weakening assertions or ceilings.
- **Seed-built script blind spot:** `Makefile:62-67` compiles `scripts/embed_library.brp` only with the old pinned seed, and `test_embed_library.brp` never compiles `main`. C3 must add a smoke test compiling `scripts/embed_library.brp` as root with `BLORP_TEST_COMPILER` so missing `allow`s fail before seed rotation.
- **Mixed-callback records:** one record mixing differently-privileged impure callbacks gets their union—sound, rare, and explained by a note.
- **Self-compile cost:** `PermissionSet`, `OperationAuthority`, `RuntimeEffect`, `ScopeBound`, `ValuePermissions`, and `ParamPermissionFlow` are `fixed` (zero heap allocations); measure each landing with `blorp/scripts/self-compile-cost`.

## Dependencies

- **LD9 (`LIBRARY_DOMAINS_PLAN.md:314-328`):** `builtin(...)` is restricted to the standard library (and future core Blorp libraries). Nine pure compiler `builtin(...)` bodies remain (`evaluate.brp:578-606`, `emit.brp:439`: 2 ready in `bytes.brp`, 1 waiting on W5 L3's `uint8.wrapped_to_uint8`, 6 waiting on `STRING_PLAN.md` L3 across 5 `string.*` ops) alongside ~120 test files. For minimal ceremony (Keith, 2026-12-03), C3 bans all **impure** user `builtin(...)` immediately (closing the permission hole without blocking on `STRING_PLAN.md` L3), and LD9 bans the remaining pure user `builtin(...)` bodies once `STRING_PLAN.md` L3 and W5 L3 land.
- **Seed rotation (C2):** between C1 and C3.

## Testing

- **Front end (`test/test_common/test_syntax/test_lex/test_keywords.brp`, `test_parse/`, `test/test_format/`, `test/test_grammar/`):** `allow`/`disallow` lexing and forms, unbracketed lists, teaching parse errors, C4 `?=` allowed at top level and rejected in constants/headers/sub-expressions/nested blocks (no `NestedPropagation` ICE), `builtin` authority forms, formatter idempotence and `HeaderConstruct` comments.
- **Signatures & loader (`test/test_common/test_analysis/test_check/`, `test_load/`):** `builtin` authority mismatches, LD9 user-module `builtin` rejection, `_native_errors` user import rejection.
- **Soundness (`test/test_common/test_analysis/test_check/test_permissions.brp`):**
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
| **C0** | `Permission`, `PermissionSet`, `fixed union OperationAuthority`/`RuntimeEffect`, zero-alloc `runtime_effect` + exhaustive `system_authority`, `parsed_runtime_operation_label` | +265 *(was +240; actual +262)* | alloc +0%; instr +0.05% *(pass)* |
| **C1** | Reserve `allow`/`disallow`, contextual `fault`; parse `permission_block` (`NestedValue` + C4 `?=`) and optional `builtin` authority; AST, formatter (`HeaderConstruct`), `grammar.ebnf`; `NominalCallableFacts` + concrete impure `var` ban (5 tests); `ScopedStatements`/`PermissionScope` erased in `check`; `test.brp:run_suite_with`; LSP `NoCompletion` | +2,275 *(was +850; actual +2,263, Keith 2026-12-04)* | alloc +0.05%; instr +0.15% *(pass)* |
| **C2** | Seed rotation pinning C1 (`bootstrap.env`) | — | per rotation gates *(pass)* |
| **C3** | Require authority on impure stdlib `builtin(...)` + ban impure user `builtin(...)` + annotate `standard_library/`; `_`-module import guard (`is_internal_library`); `check/permissions.brp` + `render_permissions.brp` + `Analysis` accessor; `assemble.brp` `run_suite_with`; migrate `src/`, `scripts/` (+ `embed_library.brp` compile smoke test), tests, `README.md`, `standard_library/README.md`; whole-library audit | +6,150 *(was +1,150 -> +5,400 Keith 2026-12-04 -> +5,875 soundness fixes -> +6,150 routine `-O0` iterative-walk correction; actual +6,132)* | alloc +0.15%; instr +0.35% *(pass)* |
| **C4** | `blorp lsp` `PermissionReferent` tokens (`declaration_span == None`), `PermissionSite` header completions, scope-aware `analyze_completion` filtering (keeping impure helpers offered), and hover | +525 *(was +240; actual +508, Keith 2026-12-05)* | alloc +0%; instr +0.05% *(pass)* |

*(Line ceilings are uncompiled estimates—growth-audit triggers per root `AGENTS.md`. Back-out: revert the landing commit.)*

## Acceptance criteria

- [x] Adding a `SystemOperation` without a `system_authority` arm fails compiler self-compilation.
- [x] Every impure `builtin(...)` in `standard_library/` declares authority matching `RuntimeContract.effect`; user modules cannot declare impure `builtin(...)` (pure ones wait on LD9/`STRING_PLAN.md` L3) or import `_native_errors`.
- [x] All soundness, parser, formatter, and diagnostic tests pass with exact message, help, span, and located notes.
- [x] Whole-library audit test passes for all 47 stdlib modules.
- [x] `make -C blorp test`, format check, self-compile ceilings, and CI fixpoint proof pass per landing.

## C0 results (2026-12-04)

- **Line audit & routine budget correction:** `+240 -> +265` net production lines (actual `+262` prod / `+418` test after cutting `is_empty_permissions` and `remove_permission`). Growth over the uncompiled rev-3 sketch is from rev-5's `runtime_effect` and `parsed_runtime_operation_label` plus 10-field `PermissionSet` formatting.
- **Self-compile cost** (`Darwin arm64`, Apple clang 21.0.0, seed `blorp-seed-5f88b74f6b3a`, `-O2`, `blorp/scripts/self-compile-cost f7c919d6c 5a3b0a056 --rounds 5`, raw samples `blorp/build/self-compile-cost/f7c919d6c-5a3b0a056/run-nvy8xnyp`):
  - **Fixed input:** allocations `13,845,701 -> 13,845,701` (`+0.0000%`), peak heap `207,165,857 -> 207,165,857` (`+0.0000%`), instructions median of 5 `13,884,895,932 -> 13,882,029,264` (`-0.0206%`; base `13873427202, 13880765982, 13884895932, 13900376133, 13885235351`, candidate `13881109664, 13882029264, 13883495268, 13871326346, 13898867582`), emitted C identical (`437e18d0ad8a8965`). *(First draft called `runtime_effect()` inside `runtime_contract`, costing `+0.1205%` instructions; setting `effect` directly per arm removed the extra 54-arm dispatch.)*
  - **Own source:** allocations `13,845,701 -> 13,887,647` (`+0.3030%`), peak heap `207,165,856 -> 207,475,173` (`+0.1493%`), instructions median of 5 `13,933,676,398 -> 13,953,053,260` (`+0.1391%`).

## C1 results (2026-12-04)

- **Line audit & budget update (approved by Keith, 2026-12-04):** `+850 -> +2,275` net production lines (actual `+2,263` prod across 20 files / `+11` `grammar.ebnf` / `+1,556` tests across 30 files, after cutting ~300 lines of duplication across `parse.brp`, `callable_types.brp`, and `bodies.brp`). Main components: `bodies.brp` `+1,283` (C4 `?=` continuation stack across all 6 top-level permission positions, check-side `erase_permission_scopes`, permission-block resolution, and impure `var` check), `parse.brp` `+489` (`permission_block`, `permission_list`, `builtin_authority`, `NestedValue`, and 15 teaching parse diagnostics), `callable_types.brp` `+206` (zero-alloc `NominalCallableFacts`), and 17 other production files `+285`.
- **Self-compile cost** (`Darwin arm64`, Apple clang 21.0.0, seed `blorp-seed-5f88b74f6b3a`, `-O2`, `blorp/scripts/self-compile-cost 82c1bb937 1d155682e --rounds 5`, raw samples `blorp/build/self-compile-cost/82c1bb937-1d155682e/run-0b3eqxgp`):
  - **Fixed input:** allocations `13,888,362 -> 13,889,036` (`+0.0049%`), peak heap `207,485,472 -> 207,717,759` (`+0.1120%`), instructions median of 5 `13,711,204,400 -> 13,730,269,665` (`+0.1390%`; base `13717975725, 13709084977, 13707735940, 13711204400, 13737435863`, candidate `13728435677, 13719353966, 13732278513, 13730269665, 13730796367`), emitted C identical (`f740e4c7e6c9ce75`). *(First draft regressed to `+0.0963%` allocs / `+1.1978%` instructions because `has_permission_scope` reads after `.append`/`.concat` broke COW `take_left` and inline `PermissionScopeInfo` widened `CheckedStatement` 4x; pre-reading `has_permission_scope` and boxing `CheckedPermissionScope` / `CheckedScopedStatements` brought both within ceiling.)*
  - **Own source:** allocations `13,888,362 -> 14,210,454` (`+2.3192%`), peak heap `207,485,471 -> 210,976,504` (`+1.6825%`), instructions median of 5 `13,722,845,261 -> 14,063,738,766` (`+2.4841%`; base `13722845261, 13711282070, 13720670860, 13767962850, 13774606006`, candidate `14059363228, 14051306886, 14063738766, 14078348530, 14090541306`).

## C3 results (2026-12-05)

- **Line audit, budget update & routine corrections:** `+1,150 -> +5,400` approved by Keith (2026-12-04), followed by routine coordinator budget corrections `+5,400 -> +5,875` (`+8.35%`) for soundness review blockers and `+5,875 -> +6,150` (`+4.68%`, actual `+6,132` prod across 33 files / `+4,013` tests across 539 files / `+44` benchmarks across 9 files / `+69` docs across 3 files) to convert the expression walkers in `permissions.brp` (`eval_call_chain`, `find_trace_in_stack`, `pinpoint_suite_callback_error`, `collect_expr_constants`) to iterative loops/stacks after `-O0` Seed qualification overflowed the host stack on `interpolation/two_thousand.brp`. Main components: `permissions.brp` `+5,361` (~1,000 lines from canonical `blorp format` wrapping), `render_permissions.brp` `+424`, and 31 other production files `+347` net (including `-57` in `callable_types.brp`).
- **Self-compile cost** (`Darwin arm64`, Apple clang 21.0.0, seed `blorp-seed-a0d6d292d6f7`, `-O2`, `blorp/scripts/self-compile-cost d4be7d40b 4a3c42b43 --fixed-input candidate --rounds 5`, raw samples `blorp/build/self-compile-cost/d4be7d40b-4a3c42b43/run-q_1e8aq0`):
  - **Fixed input (candidate's source):** allocations `15,293,167 -> 15,295,410` (`+0.0147%`, `+2,243`), peak heap `222,900,250 -> 222,900,250` (`+0.0000%`), instructions median of 5 `15,171,906,447 -> 15,188,129,798` (`+0.1069%`; base `15189134098, 15171342605, 15170243640, 15171906447, 15175247080`, candidate `15197473665, 15189105483, 15186130504, 15188129798, 15185320834`), emitted C identical (`84aa0bf6e383a4c6`). *(First draft cost ~`+0.31%` fixed-input allocations; demand-driven pure activation, impure-callable-only tracking, inline `EvalOutcome`/`RunOutcome`, COW-safe `env_opt`, and removing `text.slice(...)` in `load.brp:module_role` cut `permissions.*` allocations by ~95%, and walking call chains with `CheckedExpr` directly without a wrapper record kept `sorted_searches` at `85,468` under its `85,479` ceiling without raising any test ceiling.)*
  - **Own source:** allocations `14,423,031 -> 15,295,410` (`+6.0485%`), peak heap `213,758,810 -> 222,900,249` (`+4.2765%`), instructions median of 5 `14,255,480,137 -> 15,187,372,224` (`+6.5371%`; base `14308042617, 14252521955, 14251569424, 14258572564, 14255480137`, candidate `15197616592, 15187372224, 15185921085, 15186832304, 15190179390`).
- **Fixpoint proof:** `scripts/blorp-fixpoint --prove` passed locally (`a_equals_b_on_source=yes`, `b_equals_c_on_source=yes`, 811/811 maintained fixtures identical under `-O0` A and B).

## C4 results (2026-12-05)

- **Line audit & budget update (approved by Keith, 2026-12-05):** `+240 -> +525` net production lines (actual `+508` prod across 10 files / `+601` tests across 8 files / `+16` `blorp/README.md`, after cutting 305 lines across `completion.brp`, `check.brp`, and `server.brp` by removing lexer indentation/`concurrent:` tracking, `TraitMethodHover`, and prose permission descriptions). Main components: first `textDocument/hover` pipeline `~+179` (`server.brp` `+91`, `check.brp` `+88`), `NotCompletionProbe`-gated `CompletionPermissionScope` tracking and builtin filtering `~+197` (`bodies.brp` `+114`, `inference.brp` `+36`, `expressions.brp` `+31`, `completion_facts.brp` `+13`, `callables.brp` `+3`), `PermissionSite` header completions and scope-filtered `allow`/`disallow` keywords `+121` (`completion.brp`), and `PermissionReferent` tokens `+11` (`tokens.brp` `+7`, `name_uses.brp` `+4`).
- **Self-compile cost** (`Darwin arm64`, Apple clang 21.0.0, seed `blorp-seed-d4be7d40b85f`, `-O2`, `blorp/scripts/self-compile-cost db6b3d22e 8de070453 --rounds 5`, raw samples `blorp/build/self-compile-cost/db6b3d22e-8de070453/run-_xsr0rqt`):
  - **Fixed input:** allocations `15,404,074 -> 15,404,074` (`+0.0000%`), peak heap `223,925,430 -> 223,925,430` (`+0.0000%`), instructions median of 5 `15,408,334,373 -> 15,396,715,087` (`-0.0754%`; base `15416738435, 15409621828, 15408334373, 15400388518, 15407535914`, candidate `15402520690, 15396715087, 15383918282, 15397894005, 15390927019`), emitted C identical (`c7e960d2e15c6219`).
  - **Own source:** allocations `15,404,074 -> 15,472,745` (`+0.4458%`), peak heap `223,925,429 -> 224,710,820` (`+0.3507%`), instructions median of 5 `15,381,257,291 -> 15,451,141,322` (`+0.4543%`; base `15368365428, 15369640425, 15382336498, 15381257291, 15387121464`, candidate `15433764318, 15439029962, 15455428952, 15457835644, 15451141322`).

## Process

- **Reviews (rev 3, 2nd look: 0 blockers):** Parser (2 blockers, 5 should-fixes, 4 nits), Soundness (8 blockers, 6 should-fixes, 2 nits—plus 2nd-look `nested → invoked` shifting and `fixed union ScopeBound`), Ergonomics (2 blockers, 5 should-fixes, 3 nits).
- **Compiler probes (rev 5, 4 parallel probes):** caught `resource_scopes.brp:295` `Facts` drop (`ScopedStatements`), `check`-side erasure, `fixed union` authority/effect, `NominalCallableFacts`, `ParamPermissionFlow`, `render_permissions.brp`, `embed_library.brp` seed-only blind spot, 4 `_`-module tests, and `assemble.brp` lambda-binding allocation (`NEXT.md:518`).

## Decisions recorded (Keith, 2026-12-03)

- **Naming:** **Permissions** (purity, permissions, resources).
- **Scope & placement:** explicit app `allow` in any app module (Option 2, monotonic non-escalation; no manifest root `allow:`); `disallow` only inside `allow`; libraries/dependencies cannot write `allow`.
- **Checking:** Model A (inferred summaries, no `func` clauses); concrete impure `var` banned (`pure`/generic `var` allowed); `fixed record PermissionSet` (no user `bitmask`); warnings deferred; `debug` pure and separate.
- **Taxonomy & resources:** Policy 1 lent resources; single `Console`; explicit unbracketed stdlib `builtin(...)` authority; future manifest has optional app `restrict-to` and deny-by-default dependency ceilings (`⊆ restrict-to`).
- **C1–C5:** `terminal_size` → `Terminal`; `process.find_program` → `Process`; `allow`/`disallow` reserved; `?=` legal inside top-level `allow`/`disallow` with non-leaking per-segment desugaring; `foreign func` app-only and first-party device libraries as core Blorp builtin libraries (amending LD8/LD9 and narrowing `FFI_PLAN.md`).
