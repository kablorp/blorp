# Debug (`debug.log`, `debug.to_string`, `--release`)

Status: approved (D1a), 2026-12-03, written against origin/main `e4d3b98d9`.
Decisions taken by Keith on 2026-12-03:
- No `debug:` blocks and no `@debug_only` annotation.
- `debug` is included in the prelude (so every user module can write `debug.log(...)` and `debug.to_string(...)` with no import).
- Two-function Elm-inspired API:
  - `pure func log[T](value: T) -> T` (logs `value` to `stderr` and returns it unchanged; a top-level `String` is written as-is, any other value uses `debug.to_string`).
  - `pure func to_string[T](value: T) -> String` (compiler-synthesized debug representation of any value; pure, works in both dev and `--release`).
- D1a: direct `debug.log(...)` calls are accepted in statement position (`debug.log("started")`, `if flag: debug.log(...)`, statement `match` arms), discarding `T` (and erasing the call and its pure argument in `--release`).
- Impure calls are disallowed inside `debug.log(...)` arguments even when called from an impure `func`.
- Dev mode is the default on `blorp run` and `blorp compile` (no `blorp devrun`, no `--debug` flag); `--release` elides debug logging (and links `blorp run --release` at `-O2`, matching R3 of `RUN_AND_TEST_PLAN.md`).
- Whether `blorp test` is always dev mode or configurable is deferred.

## Problem

Blorp has no `debug` module or `--release` build mode today:

```blorp
func main():
    debug.log("started")
```

fails in the lexer/parser because `debug` is currently a reserved keyword (`blorp/src/common/syntax/lex.brp:834`, `blorp/grammar.ebnf:20`), `standard_library/debug.brp` does not exist, and `blorp compile` / `blorp run` have no `--release` mode.

As Blorp moves toward whitelisted capabilities (where `print` requires `Console`), developers need a zero-capability, pure diagnostic escape hatch (`debug.log`) that works inline on any value during development and is elided in `--release` builds, plus a universal `debug.to_string` formatter for inspecting arbitrary values without implementing `Stringable`.

## Background

- **Prior implementation** (removed with the legacy compiler in `e1cae3971`, last seen at `e1cae3971~1`): had `debug:` blocks, `@debug_only`, `log`/`info`/`warn`/`error`, `debug_string`, `type_name`, and `is_heap`. The new design intentionally drops `debug:` blocks, `@debug_only`, timestamped log levels, and reflection in favor of two pure functions (`debug.log` and `debug.to_string`) plus `--release` elision.
- **Keyword status**: `debug` is currently `DebugKeyword` in `src/common/syntax/lex.brp:834` and `src/common/syntax/syntax.brp:138`. No file in `blorp/src/` or `blorp/test/` uses `debug` as an identifier or tests it as a reserved keyword.
- **Prelude aliases**: `src/common/analysis/namespace/namespace.brp:908-928` (`provided`) currently skips `Alias(_)` entries from `prelude.brp`. Forwarding `Imported` `Alias(_)` entries as `Implicit` gives every user module `debug` in scope while keeping library modules unaffected.
- **Seed constraint** (`blorp/AGENTS.md`, "Scope"): the pinned seed (`bb7bd08f1`) compiles `blorp/src/main.brp` against `blorp/standard_library/`, which loads `prelude.brp`. The pinned seed still treats `debug` as a reserved keyword and does not recognize `builtin("debug.log")` or `builtin("debug.to_string")`. Therefore the standard library and prelude changes must land **after** a seed rotation from the compiler landing (same two-landing + rotation sequence used by `TERMINAL_INPUT_PLAN.md` B0/B1 and `UINT8_BYTES_PLAN.md` L1/L2/L3).
- **Statement discard rule**: `src/common/syntax/parse.brp:4286-4294` rejects `_ = expr` (`"discard binding requires '?='"`), and `src/common/analysis/check/bodies.brp:628-650` (`statement_value`) rejects any non-`Void` expression statement (`"expression statement must return Void"`).

## Open decision: D1 — standalone `debug.log(...)` in statement position

Because `debug.log[T](value: T) -> T` returns `T` (e.g., `String` for `debug.log("started")`), and Blorp currently rejects both non-`Void` expression statements and `_ = expr`, writing:

```blorp
func main():
    debug.log("started")
    print("ok")
```

would fail unless we pick one of:

- **(a) Recommended — allow a direct `debug.log(...)` call in statement position** (`ExpressionStatementValue`, `StatementMatchArmValue`, `IfThenWithoutElse`, discarding its returned value):
  - `debug.log("started")` works directly as a statement AND `y = debug.log(x + 1)` works inline in expressions.
  - In `--release`, any discarded `debug.log(expr)` (both statement-position and `Void`-function tail) is **erased completely** along with its pure argument `expr` (zero allocations, zero code emitted), while a value-position `y = debug.log(expr)` reduces to `y = expr`.
  - No grammar change for `_ =` and no impact on non-debug statements (ordinary non-`Void` expression statements still fail with `"expression statement must return Void"`).
  - Recognized strictly by resolved builtin identity (`DebugLog`), never by spelling.
- **(b) Add general `_ = expr` discard syntax to Blorp**, and require `_ = debug.log("started")` for standalone logs (leaving `debug.log("started")` a compile error). Broader language change; adds ceremony to every standalone log line.
- **(c) Neither** — standalone logs would require inventing unique unused binding names (`unused1 = debug.log("started")`), since Blorp forbids shadowing.

## Proposed solution

### 1. Unreserve `debug` & prelude module alias (lex, syntax, namespace, check/render)

- **Lex & Syntax** (`src/common/syntax/lex.brp`, `src/common/syntax/syntax.brp`, `grammar.ebnf`):
  - Remove `DebugKeyword` so `debug` is an ordinary lowercase identifier.
- **Namespace** (`src/common/analysis/namespace/namespace.brp`):
  - In `provided(prelude)` (line 910), forward `Imported` `Alias(_)` entries with `origin = Implicit`, just like other prelude selections.
  - Update the `claimed` comment (line 486) to reflect that an alias can be `Imported` or `Implicit`.
  - In `same_entity`, confirm `Alias(a)` and `Alias(b)` compare equal by `target: ModuleId`, so an explicit `import: debug as debug` in a user module is idempotent (just like importing a prelude type).
- **Conflict rendering** (`src/common/analysis/check/render.brp:675`):
  - When an import selection conflicts with an `Implicit` `Alias` (e.g., `import: other: debug`), report `"omit debug from this selection, or reach it through a module alias"` rather than `"choose another alias for that module"`.

### 2. Builtins & pure-argument checking (syntax, builtins, signatures, check)

- **Builtin labels** (`src/common/syntax/syntax.brp`, `src/common/analysis/namespace/builtins.brp`, `src/common/analysis/check/signatures.brp`):
  - Add two user-declarable `ParsedRuntimeOperation` labels in `PRIMITIVE_BUILTINS`:
    - `"debug.log"` -> `DebugLogBuiltin` -> `RuntimeOperation.DebugLog(Element)` (`pure [T](value: T) -> T`, single unbounded type parameter).
    - `"debug.to_string"` -> `DebugToStringBuiltin` -> `RuntimeOperation.DebugToString(Element)` (`pure [T](value: T) -> String`, single unbounded type parameter).
  - Add two compiler-internal `RuntimeOperation` variants (no `ParsedRuntimeOperation` label; created only by `specialize` when lowering `DebugLog` / `DebugToString`):
    - `DebugLogLine` (`pure (String) -> Void`): writes borrowed `String` + `'\n'` to `stderr` via `blorp_string_print_error` (reusing `STRING_PRINT_ERROR_RUNTIME` in `runtime/string.brp` with `flockfile(stderr)`).
    - `DebugQuoteString` (`pure (String) -> String`): wraps a borrowed `String` in `"..."` with Blorp escapes (`\"`, `\\`, `\n`, `\r`, `\t`, `\0`, and `\u{xx}` for other ASCII controls `< 0x20` and `0x7F`; valid UTF-8 passed through verbatim).
- **Pure-argument checking in `check`** (`callables.brp`, `expressions.brp`, `errors.brp`, `render.brp`):
  - Replace `concurrent_task: Bool` on `Caller` (`callables.brp:80`) with a three-case `fixed union PurityReason: OrdinaryPurity | ConcurrentTaskPurity | DebugLogArgument` so `Caller` cannot represent conflicting flags (`AGENTS.md`).
  - When `expressions.brp` checks the argument (or receiver, for UFCS `x.log()`) of a resolved call whose target is a `DebugLog` builtin (`accepted.body == BuiltinBody(DebugLog(_), _)`), check that argument with `caller = { body = context.caller.body, purity = Pure, reason = DebugLogArgument }`.
  - Because `if`, `match`, assignments, `break`, `continue`, and `?=` cannot occur inside a Blorp call argument (`syntax.brp:407-412`), checking the argument with `purity = Pure` and the enclosing `body` guarantees:
    - Reading local `var`s in the same function is allowed (`debug.log(count)` works).
    - Calling any impure function, impure trait method, or impure callable value inside `debug.log(...)` (including inside string interpolation `"${x.call_something()}"`) is rejected at `check`, in **both** dev and `--release` modes, with:
      - `error: debug.log cannot call impure function '<name>'`
      - `help: compute the value before calling debug.log`
  - **Statement position (under D1a)** (`bodies.brp`):
    - In `statement_value` / statement-block / statement-match-arm / absent-else resolution, accept a direct `DebugLog` call (identified by resolved target identity) in `ExpressionStatementValue`, `StatementMatchArmValue`, and `IfThenWithoutElse`, wrapping it as `DiscardExpression(call)` (+ `LiteralVoid` where a branch needs a `Void` result).
    - `ConcurrentTaskValue` stays unchanged (or can also accept `DebugLog` — consistent with `ExpressionStatementValue` since tasks are statement blocks!).

### 3. Synthesis & `--release` elision (`specialize`, `evaluate`, `emit`, `runtime`)

- **Build mode threading** (`generate_c.brp`, `specialize.brp`):
  - Keep `specialize(checked)` as dev mode (`release = False`) so existing tests stay untouched; add `specialize_program(checked, release: Bool)` (and `generate_c_with_release(program, release: Bool)` or update `generate_c`'s few callers directly — only 2 production callers and 8 test callers).
- **Synthesizing `debug.to_string[T]` in `specialize`** (`src/common/codegen/specialize/debug_format.brp` + `specialize.brp`):
  - `debug.to_string` is a declared generic function `DeclaredBody(id)` with one type argument `arguments = [T]`, so its `InstanceKey` is already memoized by pre-erasure `model.TypeRef` `T`! Recursive records and unions naturally call their own memoized `debug.to_string[T]` instance with no infinite compiler loop.
  - Because `specialize` has `T` **before** single-variant union erasure and has `checked` + `parsed.names`, each concrete `T` synthesizes a normal `ConcreteFunction` body (passed through `lower`, `own`, `verify`, `evaluate`, and `emit` with full ARC verification):
    - `Void` -> `"void"`
    - `Int` (`Int64`), `Int32`, `UInt8` -> `IntegerToString(format)`
    - `Float` (`Float64`) -> `FloatToString(Float64Format)`
    - `String` -> `DebugQuoteString(value)` (quoted and escaped)
    - `CallableType` -> `"<function>"`
    - `List[E]` -> `[]` or `[e0, e1, ...]` via a loop over `0..ListLength`, calling `debug.to_string[E]` and concatenating into a uniquely owned `var` accumulator (O(N) COW growth).
    - Structural tuple `(A, B, ...)` -> `(a, b, ...)` via `ReadRecordField` + `debug.to_string`.
    - Declared record `Point { x: Int, y: Int }` -> `Point { x = 1, y = 2 }` (or `Empty {}` for 0 fields), reading fields in declaration order with their source names from `parsed.names`.
    - Declared union (including `Bool`, `Option`, `Result`):
      - Erased single-variant union `Wrap(T)` -> `"Wrap(" + debug.to_string[T](value) + ")"` (no tag match needed since the runtime value is already the payload).
      - Non-erased union -> `Match` over variants: 0 payloads -> `"VariantName"` (`"True"`, `"False"`, `"None"`); 1+ payloads -> `"VariantName(p0, p1, ...)"`.
- **Lowering `debug.log[T]` in `specialize`**:
  - **Dev mode (`release = False`)**:
    - `debug.log[T]`'s concrete body:
      - If pre-erasure `T` is `BuiltinString`: calls `RuntimeFunction(DebugLogLine)` on `value` (as-is, unquoted!), then returns `value`.
      - Otherwise: calls `UserFunction(debug.to_string[T])` on `value`, calls `RuntimeFunction(DebugLogLine)` on the resulting `String`, then returns `value`.
  - **Release mode (`release = True`)**:
    - `DiscardExpression(call)` where `call` is a direct `DebugLog` call: **erased completely** (no statement emitted, argument not evaluated, `debug.log` and `debug.to_string` not requested).
    - Any other direct `DebugLog(arg)` expression: translated directly to `arg` (no call, `debug.log` and `debug.to_string` not requested).
    - First-class function value `debug.log` (e.g. `xs.map(debug.log)`): its `ConcreteFunction` body is simply `ReadBinding(param0)` (identity function, zero formatting or `stderr` runtime emitted).
- **CTFE (`evaluate.brp`)**:
  - `DebugLogLine`: returns `AppliedValue(VoidConstant)` (pure no-op, so calling `debug.log` inside a pure function used by a module constant works identically in dev and `--release`).
  - `DebugQuoteString`: applies the exact same Blorp escape rules in pure Blorp on `StringConstant`, so `S: String = debug.to_string(...)` works in module constants too!
- **Emit & Runtime (`emit.brp`, `runtime/debug.brp`)**:
  - `DebugLogLine`: emits a call to `blorp_string_print_error` and selects `STRING_PRINT_ERROR_RUNTIME` (reusing the existing thread-safe `flockfile(stderr)` helper, zero duplicate C code!).
  - `DebugQuoteString`: emits a call to `blorp_debug_quote_string` and selects `DEBUG_QUOTE_STRING_RUNTIME` (~30 lines of C11, borrowing the input `struct blorp_string *`, counting exact byte and code-point lengths, allocating once via `blorp_string_from_counted_bytes`).

### 4. CLI (`compile_command.brp`, `run_command.brp`)

- **`blorp compile`**:
  - Add `--release` option (`release: Bool` on `CompileRequest`, default `False`; rejects `--release` given twice).
  - Passes `request.release` to `generate_c`.
- **`blorp run`**:
  - Add `--release` option (`release: Bool` on `RunRequest`, default `False`; rejects `--release` given twice).
  - Passes `request.release` to `generate_c` and links with `-O2` when `request.release` is `True` (`-O0` when `False`, completing R3 of `RUN_AND_TEST_PLAN.md`).
- Update `COMPILE_HELP`, `RUN_HELP`, `blorp/README.md`, `blorp/RUN_AND_TEST_PLAN.md`, and `blorp/grammar.ebnf`.

### 5. Standard library (`standard_library/debug.brp`, `standard_library/prelude.brp`) — Landing D2 (after seed rotation)

```blorp
-- Debug logging and universal value formatting.
-- Always in scope for user modules as `debug`.
import:
    _base: String


-- Logs `value` to standard error and returns it unchanged.
-- A String is written as-is; any other value uses `debug.to_string`.
-- In `--release` builds, logging is elided. The argument expression must be pure.
pure func log[T](value: T) -> T:
    builtin("debug.log")


-- Compiler-synthesized debug representation of any value.
pure func to_string[T](value: T) -> String:
    builtin("debug.to_string")
```

And in `standard_library/prelude.brp`:
```blorp
    debug as debug
```

## Scope and non-goals

- **In scope**: unreserving `debug`; prelude alias export in `namespace`; `debug.log` and `debug.to_string` builtins, pure-argument checking, statement-position acceptance (if D1a approved), `specialize` synthesis, `--release` elision, CTFE handling, `blorp_debug_quote_string` C helper, `--release` on `blorp compile` and `blorp run`, docs/grammar/LSP verification, and `standard_library/debug.brp` + `prelude.brp` in Landing D2.
- **Non-goals**: `debug:` blocks, `@debug_only`, `info`/`warn`/`error`, `type_name`, `is_heap`, capabilities (`allow`/`blorp.toml`), `blorp test`, pretty-printing `Dict` internals specially, or adding general `_ = expr` syntax (unless D1b is chosen).

## Cost ceilings (before implementation)

- **Landing D1 (compiler support)**:
  - Production lines in `blorp/src/`: initial uncompiled estimate was +650 lines; audited budget after implementation and review trims (removing the AST-cloning `elide_debug_*` rewriter, reusing `model.child_expressions`, deduplicating `debug_format.brp` templates, and validating lambdas in `freeze_lambdas`) is **+1,652 net production lines** (+1,023 net across 21 modified files in `blorp/src/` + 629 lines in `blorp/src/common/codegen/specialize/debug_format.brp`):
    - `specialize/debug_format.brp` (629): ordinary-IR synthesis for all 9 `TypeRef` forms + dev/release `debug.log` templates.
    - `specialize/specialize.brp` (+272 net) + `check/model.brp` (+141 net): `DebugFormatBody` synthesis, `DebugLog`/`DebugToString` lowering, and zero-clone in-place `--release` elision.
    - `check/` (`expressions.brp` +221, `bodies.brp` +59, `signatures.brp` +23, `render.brp` +20, `check`/`errors`/`recursion`/`name_uses` +10): implicit prelude alias rewriting, pure-argument checking (including `Void` inline lambdas), D1a statement positions, and builtin contracts.
    - `evaluate.brp` (+113), `runtime/string.brp` (+52), `builtins.brp` (+41), `run_command.brp` (+26), `emit.brp` (+14), `compile_command.brp` (+11), `namespace.brp` (+8), `generate_c.brp` (+7), `syntax/` (+7).
    - Test lines (reported separately): +1,164 net (+121 net across 12 modified test files + 1,043 lines in new test files, excluding the copied reduced test library modules in `test_compile/debug_inputs/library/`).
  - Fixed-input self-compile (`blorp/scripts/self-compile-cost`, `--rounds 3 --stage2`):
    - Allocations: at most +0.3% (zero change expected for programs not using `debug`, identical C emitted for the fixed input).
    - Retired instructions: at most +0.5%.
    - Fixed-input emitted C: **byte-identical**.
- **Landing D1 measured results (2026-12-03)**:
  - Host: Darwin 25.6.0 arm64 (macOS 26.7.1), Apple clang 21.0.0 (`clang-2100.3.34.2`).
  - Revisions: base `72e69277c` vs candidate `a0755b0dd` (`debug-landing-1`), pinned seed `blorp-seed-e4d3b98d9e2f`.
  - Command: `blorp/scripts/self-compile-cost HEAD~1 HEAD --rounds 3 --stage2` (default `-O2` link).
  - Raw samples: `blorp/build/self-compile-cost/72e69277c-a0755b0dd/run-nwa48ca4`.
  - Fixed input: allocations `13,624,539 -> 13,654,050` (**+0.2166%**, ceiling +0.3%), peak heap `203,935,578 -> 203,935,586` (+0.0000%), instructions median of 3 `13,546,205,695 -> 13,510,267,216` (**-0.2653%**, ceiling +0.5%).
  - Stage 2: allocations `13,624,539 -> 13,624,539` (**+0.0000%**), peak heap `203,935,581 -> 203,935,581` (+0.0000%), instructions median of 3 `13,541,628,489 -> 13,539,015,800` (**-0.0193%**).
  - Own source: allocations `13,624,539 -> 13,862,762` (+1.7485%), peak heap `203,935,577 -> 206,211,113` (+1.1158%), instructions median of 3 `13,529,310,357 -> 13,712,940,554` (+1.3573%).
  - Output identity: fixed-input C identical (`b90b2d4289bf2724`), stage-2 fixed-input C identical (`b90b2d4289bf2724`).
- **Landing D2 (`standard_library/debug.brp` + `prelude.brp` after seed rotation)**:
  - Fixed-input self-compile allocations: at most +0.5%; retired instructions: at most +0.8%; fixed-input emitted C: **byte-identical** (the compiler itself does not call `debug`).
  - Trivial program (`hello.brp`) e2e allocation/instruction ceilings: measured and verified within existing ceilings.
- **Landing D2 measured results (2026-12-03)**:
  - Host: Darwin 25.6.0 arm64 (macOS 26.7.1), Apple clang 21.0.0 (`clang-2100.3.34.2`).
  - Revisions: base `21030a980` vs candidate `185183773` (`debug-landing-2`), pinned seed `blorp-seed-5f88b74f6b3a`.
  - Command: `blorp/scripts/self-compile-cost HEAD~1 HEAD --rounds 3` (default `-O2` link).
  - Raw samples: `blorp/build/self-compile-cost/21030a980-185183773/run-9b625w6t`.
  - Fixed input: allocations `13,862,762 -> 13,862,762` (**+0.0000%**, ceiling +0.5%), peak heap `206,214,570 -> 206,214,570` (+0.0000%), instructions median of 3 `13,681,736,775 -> 13,673,785,661` (**-0.0581%**, ceiling +0.8%).
  - Own source: allocations `13,862,762 -> 13,863,479` (+0.0052%), peak heap `206,214,569 -> 206,223,829` (+0.0045%), instructions median of 3 `13,724,121,272 -> 13,714,710,665` (-0.0686%).
  - Output identity: fixed-input C identical (`072da7d700074287`).
  - Note: moved `implements Stringable for Bool` from `bool.brp` to `string.brp` so `_methods.brp` (`bool: Bool methods`) does not inject `Stringable.to_string` into every library module (which would otherwise reject `debug.to_string` via `FamilyFunctionConflict`). After rebasing onto `965a06d90`, `sorted_searches` compile allocations rose `85,203 -> 85,479` (`+276` from loading `debug.brp` via `prelude.brp`); every other e2e allocation ceiling (including `hello.brp`) passed unchanged.

## Testing

- **Syntax / Lex / Namespace component suites**:
  - `debug` accepted as an ordinary identifier (local, function, import alias).
  - Prelude module alias (`debug as debug` in a test library root) available in user modules, idempotent with explicit `import: debug as debug`, conflicts with user declaration/import with exact prelude diagnostic, and not implicitly injected into library modules.
- **Check component suites**:
  - `debug.log` rejects impure function call, impure trait method call, impure callable value call, and impure call inside string interpolation `"${impure()}"`, with exact message, help, and span — both in `func` and `pure func`.
  - `debug.log` allows reading local `var` in the same function, pure expressions, and nested `debug.log(debug.log(x))`.
  - Statement-position `debug.log("started")`, `if flag: debug.log("x")`, statement `match` arm, and inline `y = debug.log(x + 1)` all check cleanly (under D1a).
  - `builtin("debug.log")` and `builtin("debug.to_string")` signature contract mismatches rejected with exact help.
- **Specialize / Own / Verify / Evaluate / Emit component suites**:
  - `debug.to_string` on every type: `Void`, `Int`, `Int32`, `UInt8`, `Float`, `String` (escapes + UTF-8 + NUL), `Bool`, `List` (empty + nested), tuples (2..4), records (0 fields, multi-field, generic), unions (bare, payload, generic, erased single-variant, recursive), and callables.
  - `debug.log` dev vs `--release`: dev emits `blorp_string_print_error`; `--release` emits **neither** `blorp_string_print_error` nor `blorp_debug_quote_string` nor `debug.to_string` helpers; discarded `debug.log(expr)` erases `expr` completely.
  - CTFE (`evaluate`): module constant using `debug.to_string(...)` and calling a pure helper containing `debug.log(...)` succeeds with exact constant value and zero stderr output.
  - Direct-C runtime test for `blorp_debug_quote_string` (quotes, escapes, control bytes, UTF-8, embedded NUL, allocation balance).
- **CLI & Native E2E suites**:
  - `blorp compile --release` and `blorp run --release` option parsing (including duplicate `--release` rejection).
  - Native e2e fixtures (with `BLORP_LEAK_CHECK=strict` and sanitizers):
    - Dev mode writes expected lines to `stderr`, preserves `stdout`, returns `T` unchanged, zero leaks.
    - `--release` mode writes nothing to `stderr`, returns `T` unchanged, zero leaks, and discarded `debug.log(...)` allocates nothing.
    - `blorp run` prints `debug.log` output; `blorp run --release` elides it.
- **Gates** (`blorp/AGENTS.md`):
  - `make -C blorp test`, `blorp format`, `blorp/scripts/self-compile-cost`, `git diff --check`, and `gh workflow run blorp.yml --ref <branch>` for Landing D1 and D2 (plus local `scripts/blorp-fixpoint --prove` and `test_bootstrap.sh` for the seed rotation commit).

## Release strategy

1. **Landing D1**: compiler support (unreserve `debug`, prelude alias forwarding, `debug.log`/`debug.to_string` builtins + pure-arg check + synthesis + `--release` elision + runtime + CLI `--release` + docs/grammar). Tested with test library roots; full gates + branch CI Seed job.
2. **Seed rotation**: once `main`'s Seed workflow publishes the release from D1, pin the new seed in `blorp/bootstrap.env` (full fixpoint + bootstrap gates).
3. **Landing D2**: add `blorp/standard_library/debug.brp` and `debug as debug` in `blorp/standard_library/prelude.brp`, plus zero-import e2e tests and `standard_library/README.md` / `NEXT.md` updates.
