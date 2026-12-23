# Migrating E2E, CLI, and Runtime Suites to First-Class Tests

Status: complete. Revision 2 (all soundness & ergonomics review findings resolved; decisions D1–D4 settled by Keith, 2026-12-20).
Landings 1–7 are done; their records follow the follow-on table.
Written against `origin/main` `e83aabbea`.

## Problem

All 367 component suites under `blorp/test/` have migrated to `*.test.brp` files
with `test`, `pure test`, `test func`, and `assert` (`TEST_RUNNER_PLAN.md`,
landings 13a–13d). However, 59 suites and 3 internal-library fixtures still rely
on the legacy `TestSuite` runner in `blorp/test/driver/suites.brp`:

- **28 native e2e suites** in `blorp/test/test_compile/*.brp` (13 in
  `e2e-platform`, 15 in `e2e-language`, plus `streaming_files.brp` imported by
  `files.brp`).
- **1 CLI e2e suite** in `blorp/test/test_main/cli.brp` (4,641 lines, ~120 cases,
  `CaseByCase` in `e2e-platform`).
- **30 C-runtime probe suites** in
  `blorp/test/test_common/test_codegen/test_runtime/*_suite.brp` (all
  `WholeSuite` in `e2e-platform`; 8 also export `thread_sanitized_suite` for
  `make -C blorp test-runtime-tsan`).
- **3 internal-library fixtures** (`certificates.brp` and `ciphers.brp`) that
  copy `blorp/test/driver/suites.brp` into a temporary standard-library copy to
  run `digest_cases`, `claim_cases`, `signature_cases`, and `cipher_cases`.

Because `test` declarations are only valid inside `*.test.brp` files compiled
with `blorp compile --test-suite` (or `blorp test`), `driver.brp` cannot import
migrated suites into its own `main()`. Four concrete gaps block migrating these
59 suites cleanly:

1. **Per-process runtime configuration:** `test` blocks take zero arguments,
   Blorp has no global mutable state, and `standard_library/environment.brp`
   currently exposes only `get_current_directory()` (no environment variable
   lookup yet). Because `TEST_SHARDS=4` runs four concurrent shard processes in
   the repository root, each shard must receive its own `work_directory`,
   `compiler`, `c_compiler.path`, and `c_compiler.stack_probe` per process.
2. **Shared per-suite setup without rebuilding C probes per test:** All 30
   runtime suites build 1–7 C probe executables once up front and run 5–60 probe
   modes against them; `files.brp` runs `prepare.sh` once. Every shared artifact
   is a file or directory on disk — none shares an in-memory heap value or live
   resource.
3. **Platform- and privilege-conditional tests (5 suites):** `files.brp` and
   `fs_suite.brp` omit `PermissionDenied` cases when running as `root`;
   `https.brp` and `tls_suite.brp` run macOS `Security.framework` cases on macOS
   and Blorp CA-bundle cases on Linux; `tcp_accept_suite.brp` adds 1 Linux-only
   case. (`exit_suite.brp` queries `exit_probe cases`, which is a fixed C table
   that can become static `test` declarations plus a drift-check test.)
4. **Compilation and sharding without CI regressions:** `driver.brp` currently
   imports all 59 suites into one binary and shards `CaseByCase` for
   `test_compile` and `cli.brp` (preserving 4-way parallelism inside the
   4,641-line `cli.brp`) while sharding `WholeSuite` for `test_runtime` (so C
   probes compile once, not 4x). Compiling 59 separate programs per shard would
   repeatedly recompile `harness.brp` and runtime fragments and lose 4-way
   sharding inside `cli.test.brp`.

## Background

- Owning plans and references:
  - [`TEST_RUNNER_PLAN.md`](TEST_RUNNER_PLAN.md) — first-class `test`, `pure test`,
    `test func`, `assert`, `testing.brp`, `_test_runner.brp`, `blorp test`, and
    the settled rules K1–K8.
  - [`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md) (step 3) and
    [`PERMISSIONS_PLAN.md`](PERMISSIONS_PLAN.md) (`Environment` permission) —
    planned `environment` variable lookup.
  - [`TEST_SPEED_PLAN.md`](TEST_SPEED_PLAN.md) — T2 (`binary_cache.brp`), T4a
    (`TEST_SHARDS=4`), T7 (`scripts/cached-link`).
  - [`blorp/Makefile`](../blorp/Makefile) — `build-test-driver` links without ASan
    (UBSan + `BLORP_MEMORY_DIAGNOSTICS=1` + `BLORP_LEAK_CHECK=strict`) due to
    the macOS ASan+fork SIGKILL bug when spawning many subprocesses.
  - [`blorp/test/test_bootstrap/test_bootstrap.sh`](../blorp/test/test_bootstrap/test_bootstrap.sh)
    — pins the `Makefile` -> `driver` invocation sequence.

## Decisions

Settled by Keith, 2026-12-20:

| # | Decision |
| --- | --- |
| D1 | Add `environment/variables.get_variable` (under `Environment` permission) by splitting `environment.brp` into `environment/current_directory.brp` and `environment/variables.brp` (matching `files/` and `console/`, avoiding seed rotation and `InvalidUtf8` collision); the driver passes `BLORP_E2E_*` env vars explicitly and the test helper fails loudly if any required variable is missing or invalid (no silent defaults). |
| D2 | Use a disk-memoized probe helper (`probe_cache.brp`) inside each shard's `work_directory` — zero language changes, works cleanly with `--filter`. |
| D3 | Add explicit `testing.skip(reason)` reported as `[SKIP]` and counted separately from `passed` and `failed`. |
| D4 | Pre-shard compile+link once per group (cached via `binary_cache` with toolchain stamping) plus internal shard selection (`--shard` and `--shard-files`) in `_test_runner.brp`'s `--blorp-test` protocol. |

## Proposed Solution

Deliver the foundation and prove every mechanism in **3 core landings** (Landings
1–3), followed by **4 incremental migration landings** (Landings 4–7) that move
all remaining suites and retire `blorp/test/driver/suites.brp`.

---

### Landing 1: `environment.get_variable`

**Owning phases:** syntax (`SystemOperation`), namespace/builtins (`Environment`
authority and signature), codegen/runtime (`system.brp`), standard library
(`environment.brp`), grammar and docs. No seed rotation is needed because the
compiler itself does not call `environment.get_variable`.

**Builtin contract:**
- `SystemOperation.EnvironmentVariable` in `blorp/src/common/syntax/syntax.brp`,
  label `"system.environment_variable"`, appended to `SYSTEM_OPERATIONS`.
- `system_authority` in `blorp/src/common/analysis/namespace/builtins.brp`:
  `Requires(single_permission(Environment))` (beside `CurrentDirectory`).
- `system_signature` in `blorp/src/common/analysis/namespace/builtins.brp`:
  `{ parameters = [StringParameter], success = StringPayload, error = IntPayload }`.
- `system_symbol` in `blorp/src/common/codegen/runtime/system.brp`:
  `"blorp_system_environment_variable"`.
- `system_job` in `blorp/src/common/codegen/runtime/system.brp`: `InPlace`.
  Blorp never mutates `environ` in-process (child environments are applied only
  after fork/spawn in `process.brp`), so `getenv` is a fast, non-blocking read of
  immutable process memory, like `RandomSeed`, `ClockUnixSeconds`, and
  `TerminalSize`.
- `call_returns`: `True`.
- `system_runtime`: `SYSTEM_ENVIRONMENT_VARIABLE_RUNTIME`, `shared = [FsHelpers]`.

**C runtime (`SYSTEM_ENVIRONMENT_VARIABLE_RUNTIME`):**
- Uses dedicated positive wire codes (`BLORP_ENV_NOT_FOUND = 1`,
  `BLORP_ENV_INVALID_NAME = 2`, `BLORP_ENV_INVALID_UTF8 = 3`,
  `BLORP_ENV_TOO_LARGE = 4`) without polluting the filesystem `_native_errors`
  table.
- Reuses `blorp_fs_has_nul(name)` from `FS_HELPERS_RUNTIME` (external linkage,
  uses byte `name->length`). Because every `blorp_string` is NUL-terminated,
  `getenv(name->bytes)` performs zero heap allocation for the lookup itself.
- Rejects empty names, names containing NUL, and names containing `'='` with
  `BLORP_ENV_INVALID_NAME`.
- Returns `BLORP_ENV_NOT_FOUND` when `getenv` returns `NULL`.
- Accepts empty values (`FOO=""` returns `Ok(Some(""))` via
  `blorp_string_from_bytes(found, 0)`).
- Rejects values exceeding `maximum_capacity` (`blorp_string_maximum_capacity()`)
  with `BLORP_ENV_TOO_LARGE` and non-UTF-8 byte sequences with
  `BLORP_ENV_INVALID_UTF8`.
- Exposes `static uint8_t blorp_system_environment_variable_within(..., size_t maximum_capacity)`
  so C runtime tests can exercise `TooLarge` deterministically (matching
  `blorp_system_current_directory_within`).

**Standard library API (`blorp/standard_library/environment/variables.brp`):**
- Split `blorp/standard_library/environment.brp` into
  `blorp/standard_library/environment/current_directory.brp` (imported by the
  compiler) and `blorp/standard_library/environment/variables.brp` (imported
  only by programs/tests using env vars). This matches `files/` and `console/`,
  keeps `CurrentDirectoryError.InvalidUtf8` and
  `EnvironmentVariableError.InvalidUtf8` in separate modules with no collision,
  and lets the pinned seed build `src/main.brp` cleanly with no seed rotation.
```blorp
---
Why an environment variable could not be read. An unset variable is `Ok(None)`,
not an error.
---
fixed union EnvironmentVariableError:
    InvalidName
    InvalidUtf8
    TooLarge


implements Stringable for EnvironmentVariableError:
    pure func to_string(value: Self) -> String:
        match value:
            InvalidName:
                "invalid environment variable name; a name is nonempty and has no = or NUL"
            EnvironmentVariableError.InvalidUtf8:
                "the environment variable value is not valid UTF-8"
            TooLarge:
                "the environment variable value is too large"


-- Public so that its test binds it to literal native codes; it is not API for
-- programs. None for any code the native never sends.
pure func decode_environment_variable_outcome(
    code: Int
) -> Option[Result[Option[String], EnvironmentVariableError]]:
    if code == ENV_NOT_FOUND_CODE:
        Some(Ok(None))
    else if code == ENV_INVALID_NAME_CODE:
        Some(Err(InvalidName))
    else if code == ENV_INVALID_UTF8_CODE:
        Some(Err(EnvironmentVariableError.InvalidUtf8))
    else if code == ENV_TOO_LARGE_CODE:
        Some(Err(TooLarge))
    else:
        None


---
Returns the value of the environment variable `name`, or `None` when it is not
set. Fails with `InvalidName` when `name` is empty or contains `=` or NUL,
`InvalidUtf8` when its value is not valid UTF-8, and `TooLarge` when its value
exceeds the maximum `String` length.
---
func get_variable(name: String) -> Result[Option[String], EnvironmentVariableError]:
    match native_environment_variable(name):
        Ok(value):
            Ok(Some(value))
        Err(code):
            match decode_environment_variable_outcome(code):
                Some(outcome): outcome
                None: fault("environment.get_variable: unexpected native code ${code}")
```
- Matches `files/entry.brp` (`entry_kind -> Result[Option[EntryKind], EntryError]`)
  and `process.brp` (pure decoder returning `Option[...]` + impure wrapper
  calling `_native_errors.fault` on `None`, per P5).

**Existing tests and docs updated in Landing 1:**
- `blorp/grammar.ebnf` (add `"system.environment_variable"` to `builtin_label`).
- `blorp/README.md` (mention `environment.get_variable` alongside `Environment`
  permission / environment module).
- `blorp/standard_library/README.md` (update `environment` table row and section).
- `blorp/test/test_common/test_analysis/test_namespace/runtime_effects.test.brp`
  (add `EnvironmentVariable` match arm and update `SYSTEM_OPERATIONS.length()`
  count `60 -> 61`).
- `blorp/test/test_standard_library/permissions_audit.test.brp`
  (split `environment/current_directory.brp` and add `("environment/variables.brp", "get_variable")`; count `59 -> 60`).
- The tests asserting the full `builtin_label` help string (`builtin_functions.test.brp`,
  `conformance.test.brp`, etc., verified by running the component suite).

---

### Landing 2: `testing.skip(reason)`

**Owning phases:** standard library (`testing.brp`, `_test_runner.brp`),
assembly (`assemble.brp`), type checker (`check.brp`, `callables.brp`,
`expressions.brp`, `bodies.brp`, `render.brp`), `blorp test` reporting
(`directory_end.brp`, `test_command.brp`), grammar comment and docs. Zero new
keywords or grammar productions.

**Data model (types that cannot disagree with themselves):**
`TestFailure` stays a pure failure record `{ message, detail, location }` — never
a failure with a `skipped: Bool` flag. Because neither `TestFailure` nor
`String` is a `fixed` type, `TestStop` is an ordinary `union` in
`blorp/standard_library/testing.brp`:
```blorp
---
Why a test ended without passing: either a failure or a skip reason.
---
union TestStop:
    Failed(TestFailure)
    Skipped(String)


---
Ends the current test as skipped with `reason`, counted separately from passed
and failed tests.
---
pure func skip(reason: String) -> Result[Void, TestStop]:
    Err(Skipped(reason))
```
- The private compiler helpers `passed`, `none_recorded`, and `recorded_result`
  in `testing.brp` become polymorphic over `[e]` (`Result[Void, e]`, `Option[e]`)
  so one set serves both `TestFailure` and `TestStop`.
- `DesignatedTesting` (`callables.brp`) records both `failure: TypeRef`
  (`TestFailure`) and `stop: TypeRef` (`TestStop`), plus `skip_function: FunctionId`
  (`testing.skip`), `failed_variant: VariantId` (`TestStop.Failed`), and
  `skipped_variant: VariantId` (`TestStop.Skipped`) — or helper functions in
  `testing.brp` for wrapping `Failed` without duplicating AST matching.
- `CheckedTest` (`callables.brp`) tracks the enclosing function's error kind:
  `fixed union TestErrorKind: FailureError | StopError`.

**How `test`, `test func`, `assert`, and `?=` interact:**
- **Assembled `test` functions (`assemble.brp`):** each `test` block compiles to
  `() -> Result[Void, testing.TestStop]` (`StopError`). Its synthetic
  signature/tail stays exempt from recorded name uses via
  `ProgramTests.functions`. `?=` remains refused in plain `test` blocks (K7).
- **Existing `test func`s (`-> Result[t, TestFailure]`):** 100% unchanged! All
  ~995 existing lines keep working without modification (`FailureError`), and
  their signature statically documents that they may fail but never skip.
- **Skipping `test func`s (`-> Result[t, TestStop]`):** helpers that may skip
  (such as `require_macos()` or `prepare_fs_tree()`) declare
  `-> Result[t, TestStop]` (`StopError`).
- **Bare `testing.skip("...")` without `assert` (`expressions.brp:5759`):**
  `unused_in_test` recognizes BOTH `Result[Void, TestFailure]` and
  `Result[Void, TestStop]` as `UnusedCheck` (`help: write \`assert\` before it`),
  so a user who forgets `assert` never gets the misleading `assert ...is_ok()`
  suggestion.
- **`assert` in a `test` or `Result[t, TestStop]` `test func` (`StopError`):**
  - `assert bool_expr` -> on `False`, evaluates `locals` and `, message` and
    returns `Err(Failed(condition_failure(...)))`.
  - `assert a == b` -> on `False`, evaluates `locals` and `, message` and returns
    `Err(Failed(comparison_failure(...)))`.
  - `assert expr` of type `Result[Void, TestFailure]` -> on `Err(f)`, evaluates
    `locals` and `, message` and returns `Err(Failed(located_failure(...)))`.
  - `assert expr` of type `Result[Void, TestStop]` -> matches the value:
    - `Ok(_)`: continues;
    - `Err(Skipped(reason))`: propagates `Err(Skipped(reason))` verbatim **without
      evaluating `locals` or `, message`** (no side effects on skip, no location,
      no `in ...`, no `where:`!);
    - `Err(Failed(f))`: evaluates `locals` and `, message`, wraps via
      `located_failure`, and returns `Err(Failed(...))`.
  - **Direct `assert testing.skip(...), "msg"` rejection:** if `written.message`
    is present and the asserted call directly targets `testing.skip` (checked by
    designated `FunctionId`), reject at compile time with an error telling the
    user to put the full skip reason in `testing.skip("...")`.
  - Works identically in top-level and nested (`if`, `match`, `for`, `while`,
    `allow`, `mock`) positions; the hidden `<failure>` local holds
    `Option[TestStop]` for `StopError` and `Option[TestFailure]` for
    `FailureError`, restoring `mock` and breaking loops cleanly on both
    `Failed` and `Skipped`.
- **`?=` in a `test func`:**
  - In a `Result[t, TestStop]` `test func`: `?=` unwraps `Option[u]` (on `None`
    -> `Err(Failed(none_failure(...)))`), `Result[u, e]` (on `Err(e)` ->
    `Err(Failed(error_failure(...)))`), `Result[u, TestFailure]` (on `Err(f)` ->
    `Err(Failed(placed_failure(...)))`), and `Result[u, TestStop]` (matches
    `Failed(f)` -> evaluates `locals` and returns `Err(Failed(placed_failure(...)))`,
    and `Skipped(r)` -> returns `Err(Skipped(r))` verbatim without evaluating
    `locals`).
  - **Compile-time soundness guard (`FailureError`):** In a
    `Result[T, TestFailure]` `test func`, both `assert expr` and `x ?= expr`
    where `expr` has error type `TestStop` are rejected at compile time (never
    silently converting `Err(Skipped(...))` into a `TestFailure`!), rendering the
    function's actual success type `T`:
    ```
    error: a `test func` returning `Result[T, TestFailure]` cannot skip a test
    help: return `Result[T, TestStop]`, with `TestStop` from `testing`
    ```
- **Alternatives rejected:**
  - *Adding `skipped: Bool` to `TestFailure`:* lets a skip carry `detail`/`location`
    and violates `AGENTS.md`'s rule against self-contradicting types.
  - *Replacing `TestFailure` everywhere with `TestStop`:* churns 995 lines across
    ~150 files and forces helpers that never skip to match `Skipped`.
  - *Adding a `skip` keyword/statement:* steals a common identifier and breaks
    symmetry with `assert testing.fail(...)`.

**Runner, report format, `blorp test`, and docs (`_test_runner.brp`, `directory_end.brp`, `test_command.brp`):**
- `_test_runner.brp`:
  - `TestEvent` gains `Skipped(String, String)` (`name`, `reason`) and
    `Finished(Int, Int, Int)` (`passed`, `skipped`, `failed`).
  - On `Err(Skipped(reason))`: records `"skip\n"` to the report file (disarming
    the per-test alarm timer, just like `"pass"`/`"fail"`). Because the reason
    is not written to the report file, multiline reasons cannot corrupt the
    report protocol.
  - Display in verbose mode (and standalone runs without `--blorp-test`):
    strip trailing `\n` from `reason`;
    - if blank: `[SKIP] ${name}`
    - if single line: `[SKIP] ${name} (${line})`
    - if multiple lines: `[SKIP] ${name}` followed by each line indented by two
      spaces (matching `[FAIL]`).
    In quiet mode (`blorp test` without `--verbose`), stays quiet per test like
    `[PASS]` while showing the skipped count in the directory and total summaries.
  - Standalone summary: `"${passed} passed, ${failed} failed"` when
    `skipped == 0` (unchanged); `"${passed} passed, ${skipped} skipped, ${failed} failed"`
    when `skipped > 0`.
  - Exit status: `0` when `failed == 0` (including when all selected tests are
    skipped), `1` when `failed > 0`.
- `directory_end.brp`:
  - `TestReport` and `TestCounts` gain `skipped: Int`.
  - `read_report` parses `"skip"` -> increments `skipped`, clears `running`.
  - `ended = report.passed + report.skipped + report.failed`.
  - `summary` inserts `(counts.skipped, "skipped")` right after `passed` when
    `counts.skipped > 0` (so summaries with `skipped == 0` are byte-identical).
  - `all_ran = report.planned == ended`; exit 0 when `status == 0 && all_ran && report.failed == 0`.
- **Docs and help updated in Landing 2:**
  - `blorp/src/test/test_command.brp` (`TEST_HELP`: `--verbose` mentions passed
    and skipped tests; exit `0` mentions passed or skipped).
  - `blorp/standard_library/testing.brp` module docblock.
  - `blorp/grammar.ebnf` lines 812–818 comment (`Result[Void, TestFailure]` /
    `Result[Void, TestStop]`).
  - `blorp/README.md` (`testing.skip`, `TestStop`, `[SKIP]`) and
    `blorp/standard_library/README.md` (index row + `### testing`).

---

### Landing 3: E2E/Runtime `--test-suite` Runner, Sharding, Helpers, and 5 Pilot Migrations

**1. Internal shard selection in `_test_runner.brp`:**
Extend `read_request` in `blorp/standard_library/_test_runner.brp` (internal
protocol only; `blorp test` CLI is unchanged):
- `[_, "--blorp-test", report, limit, shown]` -> `AllTests`
- `[_, "--blorp-test", report, limit, shown, "--shard", shard]` ->
  `CaseShard(index, count)`: flattens `roots` in order and keeps global flat
  position `i` where `i % count == index`.
- `[_, "--blorp-test", report, limit, shown, "--shard-files", shard]` ->
  `FileShard(index, count)`: keeps root `r` where `r % count == index`, in order,
  preserving all tests of one `.test.brp` file in a single shard so its C probes
  compile once.
- `[_, "--blorp-test", report, limit, shown, ...numbers]` ->
  `NumberedTests(numbers)` (unchanged for `blorp test --filter`).
- **Permission-safe error reporting for malformed requests:** `run_tests` keeps
  `EMPTY_PERMISSIONS` (matching `assemble.brp:684-712` and
  `permissions_audit.test.brp`). Add `TestEvent.BadRequest(String)` handled in
  `report_event` (which already receives `allow Console, FileWrite:` from
  `event_reporter`), printing the error to stderr (`print_error`). Malformed
  `--shard` / `--shard-files` arguments (bad format, `count <= 0`, `index < 0`,
  `index >= count`, extra trailing args) emit `BadRequest(message)` and exit
  `FAILED_STATUS` (1) without silently falling back to `AllTests`.
- A shard that selects 0 tests records `Planned(0)` and exits `0`.

**2. Pre-shard build + sharded execution in `driver` and `blorp/Makefile`:**
- Replace `Makefile`'s pre-shard `driver binary-cache` call in `RUN_E2E_GROUP`
  with:
  ```makefile
  BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" prepare-e2e $(1) "$$compiler_path" \
      "$$cc_path" "$(STACK_PROBE_FLAG)" $(TEST_COMPILER_LIBRARIES) -- $(2)
  ```
  Update `Makefile`'s `test-runtime-tsan` to also pass `"$$compiler_path"` and
  `$(TEST_COMPILER_LIBRARIES)` (and add `Environment` to `driver.brp:827`):
  ```makefile
  BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" runtime-tsan "$$compiler_path" "$$cc_path" \
      "$(STACK_PROBE_FLAG)" "$$temporary_parent" $(TEST_COMPILER_LIBRARIES)
  ```
- `prepare-e2e` runs once before `RUN_SHARDS`:
  1. Calls `prepare_binaries(c_compiler)` for `blorp/build/e2e-binaries/`
     (fixture cache validation and claim cleanup, identical to `binary-cache`).
  2. Calls `prepare_binary_cache` on `blorp/build/self-hosted-tests/e2e` with a
     toolchain stamp covering `c_compiler.path`, `cc --version`,
     `c_compiler.stack_probe`, the UBSan link flags, and `libraries`, so any
     compiler/flag/library change invalidates cached e2e group binaries.
  3. Resolves the migrated `.test.brp` program(s) for `<group>`:
     - `e2e-platform`: `e2e_platform_cases` (`CaseByCase` migrated `test_compile`
       platform files + `cli.test.brp`) and `e2e_platform_runtime` (`WholeFile`
       migrated `test_runtime` files + `files.test.brp`).
     - `e2e-language`: `e2e_language_cases` (`CaseByCase` migrated `test_compile`
       language files).
     - `e2e-selected`: `e2e_selected_cases` (`CaseByCase` selected migrated
       files) and `e2e_selected_whole` (`WholeFile` selected migrated files).
  4. For each non-empty `.test.brp` program:
     - Compiles to a **separate staging file**
       `blorp/build/self-hosted-tests/e2e/<name>.compiled.c` (NEVER `<binary>.c`,
       so `cached_binary`'s `<binary>.c` sentinel is never clobbered or
       false-hit!), under `BLORP_LEAK_CHECK=strict`.
     - Reads `<name>.compiled.c` as `source` and calls
       `cached_binary(binary, source, link_from_staged)` with the driver's exact
       flags (`-std=c11 -Wall -Wextra -Werror -pedantic -O0`, `stack_probe` when
       non-empty, `-fsanitize=undefined -fno-sanitize-recover=all
       -DBLORP_MEMORY_DIAGNOSTICS=1`, `required_libraries`, and `libraries`; no
       ASan due to the macOS ASan+fork SIGKILL bug documented in
       `blorp/Makefile:175`).
- During `RUN_SHARDS`, each shard `k/N` of `driver e2e-platform` /
  `e2e-language` / `e2e-selected`:
  1. Creates its own fresh `work_directory` via `with_temporary_directory`.
  2. Runs each non-empty pre-built `.test.brp` program for that group with an
     explicit outer timeout (`E2E_PROGRAM_TIMEOUT_MS = 1800000`, 30 min — well
     above any single 300 s probe or full runtime group while bounding hangs):
     - Args: `["--blorp-test", "${work_directory}/${name}.report", "0", "verbose", "--shard" | "--shard-files", "${k}/${N}"]`
     - Env: `strict_leak_check()` + `BLORP_E2E_COMPILER`, `BLORP_E2E_CC`,
       `BLORP_E2E_STACK_PROBE`, `BLORP_E2E_WORK_DIR`.
     - Prints captured output, checks `Exited(0)`, and uses `named_ending`
       against `${work_directory}/${name}.report` on non-zero exit or timeout so
       CI names the exact crashing/hanging test and each test that failed.
  3. Runs any remaining unmigrated `TestSuite` entries for that shard (exact
     same behavior as today), skipping empty partitions during coexistence.
- `driver runtime-tsan` prepares `blorp/build/self-hosted-tests/runtime-tsan`
  with `prepare_binary_cache` (stamped by `cc`, version, `stack_probe`, flags,
  `libraries`), compiles `runtime_tsan.compiled.c` -> links `runtime_tsan` via
  `cached_binary`, runs it with `BLORP_E2E_CC`, `BLORP_E2E_STACK_PROBE`,
  `BLORP_E2E_WORK_DIR` (and `E2E_PROGRAM_TIMEOUT_MS`), and runs any remaining
  legacy `thread_sanitized_suite` entries.
- **`TARGET_E2E_SUITES` & coexistence (`selection.brp`):**
  - Validate `requested` against the union of migrated + legacy selectable names
    (and reject any overlap in unit tests).
  - Match each selectable suite by bare name (`wav`) or its actual repository
    path (`blorp/test/test_compile/wav.test.brp` for migrated suites, `.brp` for
    unmigrated ones), and update `selection_help` accordingly.
- **Unselected `.test.brp` guard (`driver.brp`, `selection.brp`):**
  - `driver.brp` combines `COMPONENT_SOURCES`, `E2E_PLATFORM_SOURCES`,
    `E2E_LANGUAGE_SOURCES`, `RUNTIME_SOURCES`, and `RUNTIME_TSAN_SOURCES` when
    checking `unselected_sources`.
  - Update `unselected_message` to tell contributors to list the file in the
    appropriate source list in `blorp/test/driver/driver.brp`, or delete it.
- **Docs and bootstrap tests updated in Landing 3:**
  - `blorp/test/test_bootstrap/test_bootstrap.sh` (all `binary-cache` ->
    `prepare-e2e` and `runtime-tsan` assertions).
  - `blorp/test/driver/selection.brp` (`USAGE`), `blorp/Makefile:62-63` comment,
    `blorp/AGENTS.md` validation/test notes.

**3. Shared e2e and runtime test helpers:**
- `blorp/test/driver/e2e.brp` (only helpers used by Landing 3's pilots; add
  `check_rejection`, `check_on_rebuilt_tree`, etc. in Landings 4–5 when their
  callers migrate):
  - `record E2eContext { compiler: String, c_compiler: CCompiler, work_directory: String }`
  - `record RuntimeContext { c_compiler: CCompiler, work_directory: String }`
  - `test func e2e_context() -> Result[E2eContext, TestFailure]` and
    `test func runtime_context() -> Result[RuntimeContext, TestFailure]`:
    - Read `BLORP_E2E_COMPILER` (e2e only), `BLORP_E2E_CC`,
      `BLORP_E2E_STACK_PROBE`, `BLORP_E2E_WORK_DIR` via
      `allow Environment: get_variable(...)`.
    - `compiler`, `cc`, and `work_directory` must be set and absolute paths;
      `BLORP_E2E_STACK_PROBE` must be set (may be empty `""` if a user
      overrides `STACK_PROBE_FLAG=""`, in which case it is omitted from C flags).
    - Missing variable fails loudly with an actionable `TestFailure`:
      `"missing environment variable BLORP_E2E_COMPILER\nrun through Make, e.g. make -C blorp test-target-e2e TARGET_E2E_SUITES=<name> (or test-e2e-platform / test-runtime-tsan)"`
      and non-absolute path fails with:
      `"BLORP_E2E_COMPILER must be an absolute path, got: ${value}"`.
  - `pure func from_harness_error(result: Result[t, String]) -> Result[t, TestFailure]`
  - `test func check_program(program: Program) -> Result[Void, TestFailure]`
- `blorp/test/test_common/test_codegen/test_runtime/probe_cache.brp`:
  - `test func cached_probe_paths(name: String, build: (CCompiler, String) -> Result[List[String], String]) -> Result[List[String], TestFailure]`
  - Typed convenience wrappers avoiding `List[String]` packing at call sites:
    - `test func cached_probe(name: String, build: (CCompiler, String) -> Result[String, String]) -> Result[String, TestFailure]`
    - `test func cached_probe_pair(name: String, build: (CCompiler, String) -> Result[(String, String), String]) -> Result[(String, String), TestFailure]`
  - Validates `name` (non-empty, no `/`, no `..`, no NUL) and returned paths (no
    `\n`). Stores artifacts under `${work_directory}/probes/${name}/`:
    - First call in a shard creates `probe_dir` and invokes `build(c_compiler, probe_dir)`.
      On `Ok(paths)`, atomically writes `${probe_dir}/.ready` (via `.ready.next`
      + rename; empty list writes `""`, read back as `[]`, never `[""]`). On
      `Err(msg)`, atomically writes `${probe_dir}/.error` and returns
      `testing.fail(msg)`.
    - Subsequent calls in the same shard read `.ready` -> `Ok(paths)` in
      microseconds, or `.error` -> `testing.fail(msg)` without rebuilding.

**4. Five pilot suite migrations in Landing 3 (proving every path end-to-end):**
1. `test_compile/wav.brp` -> `test_compile/wav.test.brp` (`e2e-language`, `CaseByCase`, `TARGET_E2E_SUITES=wav`).
2. `test_compile/toml.brp` -> `test_compile/toml.test.brp` (`e2e-language`, `CaseByCase`, multi-file group).
3. `test_common/test_codegen/test_runtime/value_record_suite.brp` -> `value_record_suite.test.brp` (`e2e-platform`, `WholeFile`, `cached_probe`, `strict_probes` test func).
4. `test_common/test_codegen/test_runtime/tcp_accept_suite.brp` -> `tcp_accept_suite.test.brp` (`e2e-platform`, `WholeFile`, `cached_probe_pair`, AND **`testing.skip("Linux only")`** on `ceiling_linux_files` — verified as `[SKIP]` on macOS and `[PASS]` on Linux CI!).
5. `test_common/test_codegen/test_runtime/mock_suite.brp` -> `mock_probe.brp` + `mock_suite.test.brp` + `mock_tsan.test.brp` (`e2e-platform` + `runtime-tsan`, proving TSan on `.test.brp`).

---

### Follow-on Migration Landings (Landings 4–7, after Landings 1–3 land)

| Landing | Scope |
| --- | --- |
| 4 | Migrate remaining 13 `e2e-language` suites in `blorp/test/test_compile/`. |
| 5 | Migrate all 13 `e2e-platform` suites in `blorp/test/test_compile/` (using `testing.skip` for root in `files.test.brp` and OS in `https.test.brp`, and moving the 3 `SUITES_SOURCE` fixtures in `certificates` and `ciphers` onto `--test-suite` `.test.brp`). |
| 6 | Migrate `blorp/test/test_main/cli.brp` -> `blorp/test/test_main/cli.test.brp`. |
| 7 | Migrate remaining 27 `test_runtime/*_suite.brp` + 7 `*_tsan.test.brp`; delete `blorp/test/driver/suites.brp` and legacy `TestSuite` code in `driver.brp` and `selection.brp`. |

On 2026-12-21 Keith asked for every remaining `TestSuite` suite to become a test
file, and gave a standing go to land each part once it is reviewed and green. Six
workers moved the suites in parallel, from main `661d8f3d8`, and each part lands
on its own:

- 4a: `surface`, `calls`, `data`, `int32`, `dict`, `lists`, `operators` and `float32`;
- 4b: `mock_e2e`, `control`, `strings`, `permissions_e2e` and `debug_e2e`;
- 5: the thirteen `e2e-platform` compile suites;
- 6: `test_main/cli.brp`;
- 7a: the twenty runtime probe suites without a TSan twin;
- 7b: the eight threaded runtime suites and their `*_tsan.test.brp` twins;
- 7c: deleting `suites.brp`, the legacy runner code and `SUITES_SOURCE`, and
  merging the test-compile helper modules the parts added into one.

Every part keeps each case's description, expected output and ceiling, and
lists a case that applies only on some hosts as a test that skips elsewhere.

#### Landing 4b record

Landed 2026-12-21. The five suites became `<name>.test.brp`, one `test` for
each case, and a selectable `MigratedSuite` each, so `TARGET_E2E_SUITES` still
names them. They have 79 cases before and after: `mock_e2e` 6, `control` 45,
`strings` 20, `permissions_e2e` 2 and `debug_e2e` 6. Embedded `--test-suite`
programs, their compile ceilings and `debug_inputs/` are unchanged. A new plain
module, `test_compile/context_checks.brp`, adapts the multi-step `verify_*`
programs to `e2e_context()`. `make -C blorp test-e2e-language` passed with 313
tests.

#### Landing 4a record

Landed 2026-12-21. The eight suites became `<name>.test.brp`, selectable by
name: 232 cases before and after (`surface` 120, `calls` 23, `data` 50, `int32`
10, `dict` 9, `lists` 6, `operators` 6, `float32` 8). Every expected output and
ceiling is unchanged. A new plain module, `test_compile/e2e_checks.brp`, holds
the rejection and context checks the suites share. With 4a and 4b in, no
e2e-language suite runs through the legacy runner.

#### Landing 5 record

Landed 2026-12-21. The thirteen e2e-platform compile suites became test files:
117 cases before, 120 tests after, because `https` now lists all six of its
cases and skips the other host's three (one of two same-named cases gained
" (judged by Blorp)"). `streaming_files.brp` merged into `files.test.brp`, whose
tree cases skip as root. The certificate and cipher fixtures stopped using
`suites.brp`: their test programs are `--test-suite` files compiled against the
copied library without `SUITES_SOURCE`, and the certificates program split into
`signatures.test.brp` and a plain `data_files.brp`, still built with the strict
flags and leak check before its data-file checks.

Ceiling corrections (coordinator, under the standing delegation), each the
measured compile plus 15%, because a test-file program compiles its runner and
`assert`s where `run_suite` compiled less:

| Fixture compile | Old ceiling | New ceiling | Measured |
| --- | ---: | ---: | ---: |
| digests | 192,150 | 303,478 | 263,894 |
| cipher vectors | 850,016 | 993,593 | 863,994 |
| signatures (new) | — | 956,464 | 831,708 |
| certificate data files | 1,676,646 (whole program) | 1,500,565 | 1,304,839 |

#### Landing 6 record

Landed 2026-12-21. `test_main/cli.brp` became `cli.test.brp`: 114 cases, 114
tests with the same descriptions, group-only and dealt case by case over the four
shards. The helpers keep their bodies and parameters; two private bridges,
`check_cli` and `check_cli_with_c_compiler`, read `e2e_context()` and turn a
harness error into the test's failure. Every CLI test passed in `make -C blorp
test-e2e-platform`.

#### Landing 7a record

Landed 2026-12-21. Twenty runtime probe suites without a TSan twin became
`NAME_suite.test.brp`, run file by file: 571 cases before and after. The six
`fs` cases that need a permission to be refused are always listed now, and skip
as root. Each probe is built once per shard through `probe_cache.brp`;
`static_probes.brp` gained `check_static_probe`, and the system-job probe's
runtime moved to a plain `system_job_probes.brp` that the `exit` probe shares. A
case that checks several probes or modes now stops at the first that fails.

#### Landing 7b record

Landed 2026-12-21. The eight threaded runtime suites (scheduler, fiber, pool,
blocking, dns, tls, exit and poller) became `NAME_suite.test.brp`, and their
`thread_sanitized_suite`s became sibling `NAME_tsan.test.brp` files in
`MIGRATED_TSAN_SOURCES`; each pair shares a plain `NAME_probe.brp`. Plain tests
went from 231 to 233 and TSan tests from 137 to 139: `tls` now lists each host's
cases and skips the other host's, which adds "a system that judges no server
says so" on macOS as a skip, and `exit` gained a test that its static case list
matches the probe's own listing. `make -C blorp test-e2e-platform` and
`test-runtime-tsan` passed, TSan with 170 tests.

#### Landing 7c record

Landed 2026-12-21. Nothing ran through the `TestSuite` runner any more, so it is
gone: `suites.brp` and its test, `runtime_suites`, `platform_suites`,
`language_suites`, `run_thread_sanitized_suites`, `thread_sanitized`,
`SUITES_SOURCE` and the `GroupSuite`, `EndToEndSuite`, `WholeSuite`,
`CaseByCase`, `Selectable` and `GroupOnly` paths. The driver's lists lost their
prefix (`PLATFORM_SUITES`, `LANGUAGE_SUITES`, `TSAN_SOURCES`) and `MigratedSuite`
became `E2eSuite`. The component group reports through `run_components`, which
prints the lines the `TestSuite` printed, and its groups are sharded by
`shard_groups`. The three helper modules of `test_compile/` and the bridges of
`cli.test.brp` and `audio_suite.test.brp` became one primitive,
`check_in_context(check: (E2eContext) -> Result[Void, String])` in
`test/driver/e2e.brp`, with `check_program`, `check_program_in`,
`check_rejection` and `check_unpublished*` built on it; the verifiers took
`E2eContext` instead of the compiler, C compiler and work directory they were
given one by one. The four copies of `check_passes` became `check_probe_pair` in
`probe_cache.brp`.

| Group | Before (PASS + SKIP) | After |
| --- | ---: | ---: |
| `test-target-components` | 4170 | 4169 |
| `test-e2e-platform` | 1063 + 5 | 1063 + 5 |
| `test-e2e-language` | 313 | 313 |
| `test-runtime-tsan` | 170 + 3 | 170 + 3 |

The components lost the one test of `suites.test.brp`. In `selection.test.brp`,
five tests that named the legacy types now name groups and suites, and the
partition test lost its overlap half, as no second list is left to overlap.
`run_components` has no test of its own: it is the component group's own report,
so every component run exercises its passing path, and its failing path differs
only in the summary line and the exit status. `mock_suite` and `dns_suite` share
`check_probe_pair` with the four suites that had copies of `check_passes`. A TSan case, `cancelled_read_held`, failed once on a machine at a load
of 28 and passed when rerun alone.

## Scope and Non-Goals

- **In scope for this branch (Landings 1–3):** `environment.get_variable`,
  `testing.skip`, sharded `--test-suite` e2e/runtime execution in `driver` and
  `_test_runner.brp`, `e2e.brp`, `probe_cache.brp`, 5 pilot migrations, docs,
  and full CI + self-compile-cost evidence.
- **Not in scope for Landings 1–3:**
  - Migrating the remaining 54 suites (Landings 4–7).
  - Adding `environment.set_variable`, `environment.all_variables`, or wall clock.
  - Replacing `driver` with `blorp test` for CI runs (same decision as
    `TEST_RUNNER_PLAN.md`: `blorp test` stays single-threaded).
  - Adding a `blorp.toml` to the repository root (orthogonal to test migration).
  - Language-level `before_all` / file-level setup syntax (rejected by D2).

## Cost and Line Ceilings

Estimated from code inspection; exceeding a production line ceiling triggers a
growth audit (`AGENTS.md`):

| Landing | Production `src/` + `standard_library/` net lines ceiling | `self-compile-cost` fixed-input ceiling |
| ---: | ---: | --- |
| 1 (`environment.get_variable`) | <= 250 lines | <= +0.05% allocs & peak, <= +0.40% instructions, identical C |
| 2 (`testing.skip`) | <= 500 lines | <= +0.05% allocs & peak, <= +0.40% instructions, identical C |
| 3 (sharding + driver + helpers + 5 pilots) | <= 140 lines in `standard_library/_test_runner.brp` (`src/` untouched) | <= +0.05% allocs & peak, <= +0.40% instructions, identical C |

Own-source self-compile cost is measured and reported for each landing (roughly
`<= +0.3%` allocations per 100 lines of compiler source added).

## Risks and Unknowns

1. **Test count preservation during coexistence:** While migrated `.test.brp`
   suites coexist with legacy `TestSuite` entries, a suite could be accidentally
   dropped or run twice if listed in both places. Mitigation: `selection.brp`
   tests assert no overlap between migrated and legacy selectable names, and
   each pilot verifies exact before/after test counts.
2. **macOS Gatekeeper / first-run latency & cache staleness:** Linking a fresh
   e2e group binary every run adds ~0.2 s per group on macOS, while skipping
   invalidation on flag/cc changes risks stale binaries. Mitigation:
   `prepare-e2e` stamps `self-hosted-tests/e2e` with `prepare_binary_cache`,
   compiles to `<name>.compiled.c`, and links through `cached_binary`.
3. **Report file collision across shards:** Running 4 shards of one binary
   against one report path would interleave lines and corrupt crash attribution.
   Mitigation: each shard places its report inside its own unique
   `work_directory`.
4. **`testing.skip` inside loops / `mock` / `allow`:** A skip inside a `mock`
   block must restore the mocked function before returning `Err(Skipped(...))`,
   just like a failing `assert` does, and must not evaluate `, message` or
   `locals`. Mitigation: match `TestStop` in `assert`/`?=` lowering so `Skipped`
   propagates directly through the existing recording/propagation path, and
   Landing 2 explicitly tests `assert testing.skip(...)` inside `mock`, `allow`,
   `if`, `match`, `for`, and `while`.
5. **Strict leak check on `test` programs:** Every e2e/runtime `--test-suite`
   program runs under `BLORP_LEAK_CHECK=strict`. Any leaked `String` or `List`
   in `environment.get_variable`, `testing.skip`, `_test_runner`, `e2e.brp`, or
   `probe_cache.brp` immediately fails with exit 99.

## Testing

Each landing follows TDD (failing test first) and includes explicit oracles:

- **Landing 1 (`environment.get_variable`):**
  - Component tests: `test_syntax/test_parse/system_labels.test.brp`,
    `test_analysis/test_check/environment_variable.test.brp` (type signature,
    library-only restriction, `Environment` permission default-deny + `allow Environment:`),
    `test_codegen/test_emit/environment_variable.test.brp` (only emits
    `blorp_system_environment_variable` + `FsHelpers`, `InPlace` on fibers),
    `test_standard_library/environment_variable.test.brp` (wire-code decoder
    for `1..4` and unknown codes + `Stringable`).
  - Runtime C probe (`test_runtime/fs_suite.brp` or dedicated
    `environment_suite.brp`): direct C11 probe testing present, empty value `""`,
    absent, empty name, `=` in name, NUL in name, invalid UTF-8 bytes, `TooLarge`
    via `_within`, strict leak check.
  - E2E native test (`test_compile/current_directory.brp` or
    `environment_variable.brp`): program calling ONLY `environment.get_variable`
    compiles cleanly under `-Werror`, reads set/empty/unset/invalid variables
    with exact strict allocation counts, and works inside a `concurrent:` fiber.
  - Oracle: break the `'='` check in `SYSTEM_ENVIRONMENT_VARIABLE_RUNTIME` and
    verify the invalid-name test fails; break `Environment` authority in
    `builtins.brp` and verify the permission test fails.
- **Landing 2 (`testing.skip`):**
  - Component tests: `test_standard_library/testing.test.brp` (`skip` value),
    `test_analysis/test_check/asserts.test.brp` and `test_functions.test.brp`
    (`assert testing.skip(...)`, bare `testing.skip(...)` -> `UnusedCheck`,
    `assert testing.skip(...), "msg"` rejected, `assert maybe_skip(), side_effect()`
    does not evaluate `side_effect` on skip, `test func -> Result[t, TestStop]`,
    nested `skip` inside `if`/`match`/`for`/`while`/`allow`/`mock`, compile-time
    rejection of skipping inside `Result[T, TestFailure]` `test func` via both
    `assert` and `?=` naming `T`), `test_test/directory_end.test.brp` (`skip`
    report lines, summary formatting, crash after skip, all-skipped exit 0).
  - CLI e2e tests (`test_main/cli.brp`): `blorp test` and `blorp test --verbose`
    with skipped tests (exact stdout/exit status 0, all-skipped exit 0, mixed
    pass+skip+fail exit 1, skip inside `mock` restores real function, empty and
    multiline skip reasons do not corrupt report or formatting).
  - Oracle: remove the `TestStop` guard on `?=` in `bodies.brp` and verify the
    compile-rejection test fails; make `_test_runner` count `Skipped` as `Passed`
    and verify CLI/report tests fail.
- **Landing 3 (sharding + driver + helpers + 5 pilots):**
  - Unit tests: `_test_runner` sharding (via fixture `--test-suite` program
    verifying `CaseShard` and `FileShard` partition every test exactly once at
    widths 1–4, 0-test shard exits 0, malformed `--shard` fails loudly via
    `BadRequest` without permission errors), `test_driver/selection.test.brp`
    (`prepare-e2e` and `runtime-tsan` invocation parsing, migrated/legacy
    selection with `.brp` and `.test.brp`, unselected-file check across all
    lists).
  - `probe_cache` test: builds probe once across multiple calls, handles empty
    path list `[]`, rejects bad names/newlines, caches `.error` on build failure
    without rebuilding.
  - Bootstrap test: `bash blorp/test/test_bootstrap/test_bootstrap.sh`.
  - Pilot oracles: temporarily break one case in a migrated pilot (`wav.test.brp`
    and `value_record_suite.test.brp`) and confirm `make -C blorp test-target-e2e`
    and `make -C blorp test-e2e-platform` fail naming the exact `.test.brp` line;
    verify `tcp_accept_suite.test.brp` prints `[SKIP]` for `ceiling_linux_files`
    on macOS and `[PASS]` on Linux CI (`scripts/ci --job linux-arm64-clang`,
    `linux-arm64-gcc`, `tsan`).

## Acceptance Criteria

- [x] Plan reviewed independently for soundness and ergonomics before coding; all blockers and should-fixes resolved.
- [x] Landing 1 (`d1a455167` / amended): `environment/variables.get_variable` + `environment/` split.
  - Production lines: `+52` net in `blorp/src/`, `+76` net in `blorp/standard_library/` (total `+128`, ceiling `<= 250`).
  - `self-compile-cost e83aabbea d1a455167 --rounds 3` (macOS arm64, Apple clang, raw samples in `blorp/build/self-compile-cost/e83aabbea-d1a455167/run-c9xtg2mg`):
    - fixed input: identical C (`436de069d1fe20e8`), `+0.0000%` allocations (`20,518,465`), `+0.0000%` peak heap (`280,012,395`), `+0.1627%` instructions (`20,785,045,090` -> `20,818,858,194`).
    - own source: `+0.0195%` allocations (`20,518,465` -> `20,522,474`), `+0.0105%` peak heap (`280,012,394` -> `280,041,820`), `-0.1541%` instructions (`20,822,279,836` -> `20,790,188,102`).
  - Pre-commit reviews: code/soundness (`0 blockers, 2 should-fix, 4 nits`) + ergonomics/docs (`0 blockers, 4 should-fix, 3 nits`), all findings fixed and re-verified.
- [x] Landing 2 (`6bd933a70` / amended): `testing.skip(reason)` and `TestStop`.
  - Production lines: `+356` net in `blorp/src/`, `+121` net in `blorp/standard_library/*.brp` (total `+477`, ceiling `<= 500`).
  - `self-compile-cost d5a201ddb 6bd933a70 --rounds 3` (macOS arm64, Apple clang, raw samples in `blorp/build/self-compile-cost/d5a201ddb-6bd933a70/run-62z6sb6p`):
    - fixed input: identical C (`02e59ab1a4a8f90f`), `+0.0000%` allocations (`20,522,474`), `+0.0000%` peak heap (`280,041,036`), `-0.0398%` instructions (`20,805,538,317` -> `20,797,262,898`).
    - own source: `+0.2479%` allocations (`20,522,474` -> `20,573,343`), `+0.1787%` peak heap (`280,041,035` -> `280,541,491`), `+0.2657%` instructions (`20,777,991,254` -> `20,833,200,634`).
  - Pre-commit reviews: code/soundness (`0 blockers, 3 should-fix, 2 nits`) + ergonomics/docs (`0 blockers, 7 should-fix, 4 nits`), all findings fixed and re-verified.
  - Note: Linux CI will run across Landings 1–3 together after Landing 3 commits.
- [x] Landing 3 (`c44d094e4` / amended): sharded `--test-suite` e2e/runtime runner, `prepare-e2e`, `e2e.brp`, `probe_cache.brp`, and 5 pilot migrations (`wav`, `toml`, `value_record_suite`, `tcp_accept_suite` with `testing.skip("Linux only")`, `mock_suite` + `mock_tsan`).
  - Production lines: `+0` in `blorp/src/`, `+137` net in `blorp/standard_library/_test_runner.brp` (ceiling `<= 140`).
  - `self-compile-cost a0b13cece c44d094e4 --rounds 3` (macOS arm64, Apple clang, raw samples in `blorp/build/self-compile-cost/a0b13cece-c44d094e4/run-1ebi26fn`):
    - fixed input: identical C (`14cabd236689f129`), `+0.0000%` allocations (`20,573,343`), `+0.0000%` peak heap (`280,540,707`), `-0.0929%` instructions (`20,818,843,739` -> `20,799,504,522`).
    - own source: `+0.0009%` allocations (`20,573,343` -> `20,573,518`), `+0.0059%` peak heap (`280,540,706` -> `280,557,278`), `-0.1020%` instructions (`20,820,788,847` -> `20,799,555,701`).
  - Pre-commit reviews: code/soundness (`0 blockers, 4 should-fix, 2 nits`) + ergonomics/docs (`0 blockers, 5 should-fix, 5 nits`), all findings fixed and re-verified across `format-check`, `test-target-components`, `test-e2e-platform`, `test-e2e-language`, `test-runtime-tsan`, `test-target-e2e`, `test_bootstrap.sh`, and pilot break-test oracles.
- [x] Every landing received two independent pre-commit reviews (code/soundness + ergonomics/docs) and passed `make -C blorp format-check`.
