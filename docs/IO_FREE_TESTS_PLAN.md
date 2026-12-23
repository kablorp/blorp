# IO-Free Unit Tests

Status: in progress. Written against `origin/main` `ec87ba87e`.

Keith settled the route on 2026-12-22: unit tests load programs through the
mock file system in `blorp/test/support/mock_fs.brp`, which stays test
support and never joins the standard library. Its builders are named `add_`.
There is no new pure loader and no rule that makes a mocked call pure ("no
need to try to force purity"); "the priority should be matching existing
callers". The shape of the `blorp.toml` test targets is still open.

## Problem

On 2026-12-21 Keith decided that unit tests do no IO, and that a `blorp.toml`
test target enforces it with `restrict_to = []`, which refuses every `allow`.
Forty test files load programs from disk, so none of them can join that
target. Reproduction, with a scratch `blorp.toml` at the repository root:

```toml
[tests.unit]
paths = ["blorp/test/test_common/test_analysis/test_check/constructor_functions.test.brp"]
restrict_to = []
```

```
$ blorp/build/blorp-test test --target unit --no-cache
constructor_functions.test.brp:86:5: error: `allow` requests permissions `FileRead`, `Environment`, which exceeds `restrict_to` for `unit` in blorp.toml
```

The loader is impure even when no file is read, because it asks for the
working directory and asks the disk whether each imported module is a file
beside a folder of the same name.

## Proposed solution

Load through `load_program_in_fs`, `load_program_with_sources_in_fs` or
`load_test_program_in_fs`. Each runs the real loader inside a `mock` that
answers `get_current_directory`, `entry_kind` and `read_text` from a
`VirtualFs` value. `mock` removes those calls' permissions at compile time, so
the test needs no `allow`, and a call the mock does not cover still needs one,
which `restrict_to = []` refuses.

Before, in `constructor_functions.test.brp`:

```blorp
private func check_with_stdlib(source: String) -> Result[Void, String]:
    allow FileRead, Environment:
        match load_program_with_sources(
            ROOT_PATH,
            LibraryDirectory(LIBRARY_ROOT),
            NoPackages,
            [{ path = ROOT_PATH, contents = source }],
            None
        ):
            ...
```

After. Only the disk changes; the entry point, library source, root and
sources are the ones the test used before:

```blorp
private test func check_with_stdlib(source: String) -> Result[Void, String]:
    match load_program_with_sources_in_fs(
        empty_fs().add_standard_library_at(LIBRARY_ROOT),
        ROOT_PATH,
        LibraryDirectory(LIBRARY_ROOT),
        NoPackages,
        [{ path = ROOT_PATH, contents = source }],
        None
    ):
        ...
```

`add_standard_library_at` serves the library copy compiled into the test
binary (`build/generated/embedded_library`) at that folder; nothing is read
from `blorp/standard_library` when the test runs.

### Rules

1. **Match the existing call.** Keep each call's entry point, library source,
   packages source, root and sources. A test that loaded
   `LibraryDirectory(LIBRARY_ROOT)` gets
   `empty_fs().add_standard_library_at(LIBRARY_ROOT)` and keeps
   `LibraryDirectory(LIBRARY_ROOT)`. Sources the test passed, including
   library modules under `LIBRARY_ROOT`, stay sources. No expected string
   changes.
2. **Helpers that load become `test func`.** A function that holds or calls a
   `mock` must be one. Tests stay `test`; a mocked call is not pure.
3. **No `allow` is left.** An `allow Console:` with `print_error` becomes
   `testing.fail(...)`, or a value the `assert` shows.
4. **The virtual disk models only what existing callers ask.** A test that
   needs another answer, such as a read error, writes its own closure in its
   own `mock`. `mock_fs.brp` gains no feature without the coordinator's
   agreement. A test whose subject is the disk stays IO.
5. **Fixtures used by one test become text constants**, given to the virtual
   disk with `add_files`. Fixtures the e2e suites also compile stay on disk:
   a fixture is shared when `git grep -l <its path> blorp/test/test_compile
   blorp/test/driver` finds it. The landing's commit lists the fixtures it
   moved.

## Files

Forty-four test files switch completely: forty load from disk, and four
already load through the mock but still print with `allow Console`. Helpers
move with the group that owns them.

| Landing | Test files | Helpers |
| --- | --- | --- |
| 2: `test_check` | `arithmetic_traits`, `binding_diagnostics`, `call_diagnostics`, `completion_probe`, `concurrent_blocks`, `concurrent_list`, `constructor_functions`, `first_blocks`, `lambda_return_types`, `library_bodies`, `library_methods`, `name_uses`, `option_propagation`, `parallel_list_surface`, `permissions`, `prelude_inference`, `prelude_methods`, `prelude_print`, `resource_scopes`, `stringable`; already mocked, printing only: `asserts`, `private_access`, `test_functions` | `test_check/library_rejection.brp`, `support/marked_rejection.brp`, `support/variant_inputs.brp`, `support/loader_rows.brp` |
| 3: `test_codegen` | `test_evaluate/float32_constants`, `int32_constants`, `constant_evaluation`; `test_specialize/builtin_methods`, `direct_builtin_calls`, `static_environments`; `test_verify/mock`, `restrict_to`, `parallel_maps`, `parallel_filters`, `races`, `task_joins`, `fiber_lists`; `test_own/owned_parameters`; `test_lower/result_contracts` | `test_verify/native_call_inputs.brp`, `support/race_inputs.brp` |
| 4: the rest | `test_standard_library/float32`, `power`, `whole_library`, `permissions_audit`; `test_doc/doc_command`; already mocked, printing only: `test_load/packages` | `support/whole_library.brp` |

Every other unit test file that holds an `allow` stays IO, because its
subject is the disk, it reads the repository, or it shares fixtures with the
e2e suites:

- **Shared e2e fixtures:** `test_check/grouped_suites`,
  `test_own/dict_updates`, `library_loops`, `test_emit/managed_union`,
  `test_lower/match_arms`, and `test_standard_library/int_comparisons`,
  `path_join`, `path_normalize`, `path_parent`, `string_starts_with`.
- **Repository checks:** `test_own/owned_label_use`,
  `test_layout/dependencies`, `test_syntax/documentation`,
  `test_lex/runtime_text`.
- **Disk loaders and the driver's disk:** `test_load/manifest`,
  `test_check/audio_builtins`, `dependency_permissions`,
  `test_driver/binary_cache`, `file_access`.
- **Formatter fixtures:** `test_format/layout`, `locality`, `meaning` and
  `spans` read 159 input and expected files (636 KB). Moving them into
  constants is outside this plan.
- **Partly IO, split in landing 5:** `test_load/embedded_library`,
  `test_packages/audio_package`, `test_check/first_resources`,
  `debug_builtins`, `mock`, `gateway_permissions`.

## Landings

1. **This plan, and `add_` names.** `with_file`, `with_files`,
   `with_directory`, `with_symlink` and `with_stdlib_at` become `add_file`,
   `add_files`, `add_directory`, `add_symlink` and `add_standard_library_at`
   in `mock_fs.brp` and its users; the abbreviated `stdlib` names inside it
   become `standard_library`.
2. **`test_check`**, 3. **`test_codegen`**, 4. **the rest**: the files above,
   by the rules. The three touch disjoint files and can run at once.
5. **Targets.** Once Keith settles the `blorp.toml` shape: the unit target
   with `restrict_to = []`, a target for the tests that stay IO, and the
   splits of the partly IO files.

A chain of checks that the old helpers joined with `.and` became separate
`assert` lines, or `?=` steps in a `test func`. Each failing check still shows
what it printed before, but a run stops at the first failing check of a test.

## Acceptance criteria

For landings 2 to 4:

1. No converted file, and no helper it reaches, holds an `allow`.
2. A scratch `blorp.toml` (not committed) whose `[tests.unit]` lists the
   landing's converted files with `restrict_to = []` passes with
   `blorp/build/blorp-test test --target unit --no-cache`.
3. Every suite that owns a touched file passes, with the same test count as
   on its base and no expected string changed.
4. `make -C blorp format-check` passes. Production lines change by 0.

## Records

- **Landing 1** (`092cfbb3c`): the plan and the `add_` names, 15 files. The
  19 test files that use the mock passed 391 before and after.
- **Landings 2 to 4** landed together. Each group passed the same totals
  before and after, and a scratch `restrict_to = []` target over its files:
  - 2, `test_check`: 23 test files and 3 helpers; 620 passed over the
    34 files they reach, 449 under the target. The 32 fixture files of
    `arithmetic_traits` (8), `prelude_methods` (6), `prelude_print` (5),
    `resource_scopes` (5) and `stringable` (8) became text constants,
    byte-identical to the files.
  - 3, `test_codegen`: 15 test files and 2 helpers; 113 passed.
    `mock_fs.brp` gained `load_test_program_with_sources_in_fs`, the mocked
    form of the loader's `load_test_program_with_sources`, which
    `test_verify` and `name_uses` call.
  - 4, the rest: 6 test files and 1 helper; 49 passed. `doc_command` reads
    the compiler's embedded library and package texts instead of walking
    `blorp/standard_library` and `blorp/packages`; it checks the same 98
    modules.
- **Test time**, measured on a loaded 10-core Mac (load 7 to 12), so only
  roughly. Landing 4's two folders, run alone without the link cache, took
  1.57 s and 10.36 s of CPU before and 2.35 s and 11.42 s after. The rise is
  linking the embedded library texts that `doc_command` now reads. With
  linked programs reused from `.blorp-cache`, the same six files took 16.3 s
  before and 13.9 s after, since they no longer read the disk. Landing 3's
  15 files took 1m04s of wall time before and 1m12s after.
- **`blorp test --target` was about five times slower** than a plain run of
  the same files: two files took 5.1 s to 6.2 s plainly and 24 s to 30 s
  through a target, with `restrict_to = []`, with every permission, or with
  none, and 21.7 s against 1.7 s with linked programs cached. A native sample
  of the warm run put all of it in the verifier's `restrict_to` walk, which
  runs whenever a manifest target is built: `type_may_hold_callable` asked
  afresh at each definition whether its type may hold a callable, retracing
  every path through the records and unions inside it. The walk now answers
  that once per record and union, as a fixed point over the program's types.
  After the fix the same two files take 5.8 s to 7.3 s through a target
  uncached and 1.7 s to 2.1 s warm, as plain runs do. The cache always
  worked; the walk runs before the cache is asked.
  The whole `test_verify` folder through a target took 32.9 s before and
  13.3 s after, against 14.6 s plainly. Self-compile cost, `91356b31d`
  against the fix, median of 11 on this Mac: allocations -0.0045%,
  instructions +0.0012% on its own source, and the fixed input's C is
  identical. Production code grew 9 lines and the tests 101.

