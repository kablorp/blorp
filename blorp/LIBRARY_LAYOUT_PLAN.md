# Organize the standard library by topic, not by effect

Status: landed on 2026-11-29, in one landing, after Keith approved it the
same day. It was proposed on 2026-11-28 with a spike (`spike/library-layout`
at `ba1a4db34`, never to land). Keith made two decisions, D1 and D2 below.
The landing's evidence is under Measurements, "Landing".

## Problem

The standard library puts impure modules under `io/` and pure ones at the
root. A topic with both a pure and an impure part is therefore split across
two modules. To draw one random number, a program needs two imports:

```blorp
import:
    io/random: random_generator
    random: next_below
```

Timing a frame loop also needs two:

```blorp
import:
    io/clock: elapsed, sleep_until
    time: milliseconds
```

The reader has to know which half of a topic is pure before finding its
module. The prelude's `print` has the deepest path, `io/console/output`.

The folder does not hold to its own rule, either:

- `test.brp` sits at the root and has two impure functions.
- `io/process.brp` has 5 pure functions to 3 impure ones, and
  `io/terminal.brp` has 3 pure to 2 impure.
- The concurrency plan puts the impure `elapsed` and `sleep` in the root
  `concurrency` module.

Purity is a property of each function: `pure func` against `func`. The
checker rejects an impure call from pure code. LSP completion leaves impure
functions out of a pure body, and go-to-definition opens the signature. The
folder records the same fact a second time, and the two copies already disagree. That breaks
the data-model rule in `AGENTS.md` ("does not encode the same fact twice in
ways that can disagree").

## Background

`10c8053d2` (2026-11-10) created `io/`, when it split the old `io.brp` into
`io/console` and `io/error`. It also moved `fs`, `process`, `system` and
`_io_errors` to `io/fs`, `io/process`, `io/environment` and `io/_codes`.
That commit saved 4,614 allocations per small compile. The saving came from
the prelude loading only the console module rather than the whole of
`io.brp`. It did not come from the folder, and a flat layout keeps it.

No compiler rule depends on the `io/` prefix:

- The loader and namespace never test the prefix. Apart from import lines and
  comments, `blorp/src` names an `io/` path in only one place, a help message
  at `src/common/analysis/check/render.brp:1194`.
- Natives are allowed in any library module. The root `concurrency.brp`
  already declares some.
- The C emitter names functions by number. Its comments carry only a
  module's last path segment, such as `/* read.read_text */`.

Keith decided, on 2026-11-28:

- **D1.** `elapsed`, `sleep` and `sleep_until` live in `time`, and they stay
  there. When fibers arrive in concurrency landing 5, that landing changes
  how `sleep` blocks, not which module holds it. This replaces the
  concurrency plan's choice of `concurrency`, which this plan's commit
  amends.
- **D2.** The merged `random` keeps the names `random_seed`,
  `random_generator`, `random_below` and `random_float`. An import selects
  bare names, so a call reads `random_below(6)`, and the repeated word shows
  only on the import line.

## Proposed solution

Group modules by topic. A module may mix pure and impure functions, as
`process` and `terminal` already do. Signatures, not folders, say which is
which.

| Today | After |
| --- | --- |
| `random.brp` and `io/random.brp` | `random.brp` |
| `time.brp` and `io/clock.brp` | `time.brp` |
| `io/console/` (`output`, `read_exact`, `read_line`) | `console/` |
| `io/files/` (10 modules, one per operation) | `files/` |
| `io/environment.brp`, `io/process.brp`, `io/terminal.brp` | `environment.brp`, `process.brp`, `terminal.brp` |
| `io/_errors.brp` | `_native_errors.brp`, which now also holds `fault` |
| `io/_launch.brp` | `_launch.brp`, without `fault` |
| `test_standard_library/test_io/…` | `test_standard_library/…`, with `test_errors.brp` renamed `test_native_errors.brp` |

`console/` and `files/` stay folders. Each keeps one module per error type
or operation (`FILESYSTEM_DECISIONS.md`).

`_errors` becomes `_native_errors` because, at the root, `_errors` would read
as every error in the library. Its contents are the `NativeErrorKind`
protocol shared by the natives. Like `_launch`, it is internal by convention
and not API, unlike `_base`, which any module may import.

`fault` moves from `_launch` to `_native_errors`. It stops the program when a
native replies with something it never sends. That makes it part of the
native protocol, not of launching. Its callers are:

- `process` and `terminal`, which launch programs;
- `random` and `time`, which do not.

`fault` keeps calling the `process.fault` native. Renaming the native would
change the compiler's native table, which is outside this plan.

If `fault` stayed in `_launch`, `random` and `time` would import `_launch`,
which pulls in `dict`, `list`, `path` and `string`. With the move, a program
that seeds or reads the clock loads none of them. It compiles with about
16,000 fewer allocations than today, when `io/clock` and `io/random` import
`_launch` (Load cost has the numbers).

### Load cost

A program loads every module it imports, and checking elaborates every
library body today. The merge therefore changes compile cost in both
directions. The spike's counts come from `BLORP_LEAK_CHECK=strict
blorp/build/blorp-test compile <program> --library-root
blorp/standard_library`. Base is `origin/main`'s test compiler and library;
the spike is `ba1a4db34`'s.

| Program | Base | Spike | Change |
| --- | ---: | ---: | ---: |
| `print("hi")` | 59,406 | 59,396 | −10 |
| pure `time` (Duration arithmetic only) | 72,047 | 75,512 | +3,465 (+4.8%) |
| pure `random` (`seeded`, `next_below`) | 75,375 | 78,560 | +3,185 (+4.2%) |
| `concurrency: parallel_map` | 61,512 | 61,506 | −6 |
| `fixtures/clock/frames.brp` | 100,633 | 84,452 | −16,181 (−16.1%) |
| `fixtures/random/draws.brp` | 105,844 | 89,655 | −16,189 (−15.3%) |
| `fixtures/files/read.brp` | 136,116 | 136,471 | +355 (+0.26%) |
| `fixtures/process/run_terminal.brp` | 145,441 | 145,451 | +10 |

The two pure rows pay for what the merged module now holds. A probe on the
pure `time` program split its cost in half:

- About 1,720 allocations are the clock functions themselves, which D1 puts
  in `time`. Measured by giving `fault` and `other_os_number` a module of
  their own.
- About 1,756 are the rest of `_native_errors`, chiefly its 15-variant union.

`files/read` pays +355 because every `files/` module loads
`_native_errors`, which now holds `fault`.

The plan accepts these costs rather than splitting a module to avoid them.
`AGENTS.md` says not to bend a design around a cost the compiler imposes
today. `LIBRARY_COST_PLAN.md` option (b), which Keith approved and whose
landing is in review, elaborates a library body only when the program
reaches it. That removes most of the pure rows' increase. The ceilings in
the Acceptance criteria hold the landing to these numbers. The landing also
lowers the `clock_frames` and `random_draws` e2e ceilings
(`test/test_compile/operators.brp:231` and `:243`) to the new counts, so that
they keep guarding.

### Documentation

The folder was the library's only map, so the landing replaces it with
text. `blorp/standard_library/README.md` opens with an index of the root.
Each module or folder gets one line: its topic, and whether it is pure,
mixed (naming the impure part) or impure. The index also says:

- `_base` is importable, while `_launch` and `_native_errors` are internal and
  not API;
- `console/` is the standard streams, piped or not, and `terminal` is the
  terminal the program runs in;
- `process` captures a program's output, while `terminal.run` hands it the
  terminal.

Several passages become false or need rewording, not just a new path:

| Where | Today | After |
| --- | --- | --- |
| `random.brp:1` | "Pseudo-random numbers, all pure." | The generator is pure; `random_seed` and the three functions built on it read the OS. |
| `README.md:377` | "The `random` module makes pseudo-random numbers purely." | The same split as `random.brp:1`. |
| `README.md:1458` | "All of it is pure." (`time`) | Duration is pure; the clock functions below are not. |
| `README.md:1487-1490`, `standard_library/README.md:143-146` | the concurrency landing replaces `io/clock` (and, in `README.md`, deletes it) | the clock stays in `time`, and landing 5 changes how `sleep` blocks (D1). |
| `README.md:1301-1305` | the module-beside-folder rule's example, `io.brp` beside `io/` | `files.brp` beside `files/`. |
| `README.md:1359-1361` | what needs an explicit import | add random seeds and the clock. |
| `README.md:1492` | heading "Paths and the fs library" | "Paths and files". |
| `_native_errors.brp:1` | "Shared native I/O error protocol" | names `fault` too. |
| `_launch.brp:1` | lists "the fault for a reply the natives never send" | drops it. |
| `render.brp:1194` | "use the io/files library operations instead of declaring this builtin" | "use the operations of the files/ modules instead of declaring this builtin". `test_fs_native_access.brp:64` and `test_compile/files.brp:576` and `:586` assert it. |

The library's owning phase is load, for module paths. The test tree mirrors
the library, as `blorp/AGENTS.md` requires, so its folders move with it.

### Alternatives rejected

- **Keep `io/` and move the pure halves into it** (`io/random` holding the
  generator). Pure code would sit in a folder that means effects, and `time`'s
  `Duration`, which `concurrency` also uses, would become I/O.
- **One `system/` or `os/` folder** for `environment`, `process` and
  `terminal`. That renames the problem: it groups by "talks to the OS", which
  is the same effect axis. Go's `os` and Rust's `std::env`, `std::fs` and
  `std::process` are topics, not effect bins.
- **A shim that still accepts `io/…` imports.** Rule 14 says no shims before
  0.1. A stale import fails at load with the existing unknown-module
  diagnostic, which names the path (see Acceptance criteria).

## Code

### `random` takes in the seeds

`random.brp:17`, today:

```blorp
import:
    _base: Int, Float, Bool(True, False)
    bits: bit_and, bit_or, bit_xor, shift_right
    int: INT_MAX
    math: to_float
```

`io/random.brp:4`, today:

```blorp
import:
    _base: Int, Float, Result(Ok, Err)
    random: Random, seeded, next_below, next_float
    ./_errors: other_os_number
    ./_launch: fault
```

After the change, `random.brp`'s import block and the start of its new
section look like this:

```blorp
import:
    _base: Int, Float, Bool(True, False), Result(Ok, Err)
    _native_errors: fault, other_os_number
    bits: bit_and, bit_or, bit_xor, shift_right
    int: INT_MAX
    math: to_float

-- (the generator, unchanged)

-- Seeds from the operating system: the only impure part of randomness. Once a
-- program has a seed, every draw is pure, so a run replays from the seed it
-- printed or saved.


-- The operating system's error code on failure, as an OtherOs code.
private func native_random_seed() -> Result[Int, Int]:
    builtin("system.random_seed")
```

The bodies of `random_seed`, `random_generator`, `random_below` and
`random_float` move unchanged. Their `random:` self-import goes, because they
now sit beside `seeded`, `next_below` and `next_float`. The header comment's
pointer, "io/random makes a seed from the operating system", now names
`random_seed`.

### `time` takes in the clock

`time.brp:1`, today:

```blorp
-- Duration, a length of time, and its pure arithmetic. io/clock reads the clock
-- and sleeps. This is the shape blorp/CONCURRENCY_PLAN.md gives the `time`
-- module: Equatable and Orderable, constructors and arithmetic that saturate,
-- and no negative durations.
import:
    _base: Int, Float, Bool, Equatable, Orderable, Addable, Subtractable
    int: INT_MAX
    math: to_float
```

After the change:

```blorp
-- Duration, a length of time, and its pure arithmetic, then the clock that
-- reads and sleeps. Duration has the shape blorp/CONCURRENCY_PLAN.md gives it:
-- Equatable and Orderable, constructors and arithmetic that saturate, and no
-- negative durations.
import:
    _base: Int, Float, Void, Bool, Result(Ok, Err), Equatable, Orderable, Addable, Subtractable
    _native_errors: fault, other_os_number
    int: INT_MAX
    math: to_float
```

`io/clock.brp`'s natives, `elapsed`, `sleep` and `sleep_until` follow
`Duration`'s section unchanged. Its header drops the sentence saying the
concurrency landing deletes the module (D1).

### `fault` moves to `_native_errors`

`io/_launch.brp:100`, today:

```blorp
-- Aborts with the message: a reply the natives never send is a runtime defect,
-- not an error value (PROCESS_DECISIONS.md, P5).
private func native_fault(message: String) -> Result[Void, Int]:
    builtin("process.fault")


-- Never returns. A workaround, not a pattern: Blorp has no type for a call that
-- cannot return, so the call to fault_again, which never runs, gives fault every
-- type; calling itself would fail C's -Winfinite-recursion.
func fault[T](message: String) -> T:
    ignored = native_fault(message)
    fault_again(message)
```

These three functions move unchanged to the end of `_native_errors.brp`.
Its `_base` import gains `String`, `Void` and `Result`. `_launch.brp`'s header
drops "and the fault for a reply the natives never send". In `process.brp` and
`terminal.brp`, `fault` leaves the `_launch:` selection and joins a
`_native_errors:` one.

### Importers

Every other change rewrites import paths:

```blorp
-- before
import:
    io/files/read: ReadError, read_text
    io/environment: get_current_directory
-- after
import:
    files/read: ReadError, read_text
    environment: get_current_directory
```

Four files imported both halves of a merged topic. Each merges its two lines
into one selection:

- `test/test_compile/fixtures/clock/frames.brp`;
- `test/test_compile/fixtures/random/draws.brp`;
- `test_standard_library/test_clock.brp`;
- `test_standard_library/test_random_seeds.brp`.

The spike shows the shape:

```blorp
-- before (fixtures/clock/frames.brp)
import:
    io/clock: elapsed, sleep, sleep_until
    io/console/output: print
    time: milliseconds
-- after
import:
    console/output: print
    time: elapsed, milliseconds, sleep, sleep_until
```

## Scope and non-goals

The change may touch:

- `blorp/standard_library/` and `blorp/test/`;
- the import lines and path comments in `blorp/src/`, `blorp/scripts/`,
  `benchmarks/blorp/` and `editor/vscode/`;
- the help text at `render.brp:1194`;
- every document that names a moved path, which the stale-path check in the
  Acceptance criteria finds:
  - `blorp/README.md`, `blorp/standard_library/README.md`, and the
    test-layout paragraph in `blorp/AGENTS.md`;
  - the `grammar.ebnf` comment;
  - the plans: `CONCURRENCY`, `CTFE` (`:1081` cites
    `io/_errors.native_error_kind` while L3 is in flight), `GAMES`, `LSP`,
    `NEXT`, `STRING`, `TERMINAL_INPUT`, `UINT8_BYTES`, `IMPURE_TRAIT_METHODS`,
    `UNION_DESTRUCTURING_REMOVAL` and `LIBRARY_METHODS_PROPOSAL`;
  - the decision records, `FILESYSTEM_DECISIONS` and `PROCESS_DECISIONS`.

The change must leave these alone:

- **The loader's synthetic `io/` libraries** under
  `test_load/library_inputs/` and `test_scripts/library_inputs/`, and the
  `io.brp`, `io/status` and `io/a b` paths in `test_embedded_library.brp`,
  `test_nested_modules.brp`, `test_embed_library.brp`, `test_text.brp`,
  `test_lsp/test_protocol.brp` and `test_lsp/test_server.brp:300`. They test the loader's folder rules on a fake
  library, not the real one.
- **Dated history** in decision records, such as "2026-11-10 moved under
  `io/`". Present-tense descriptions of the layout in those records are
  updated.
- **The API.** No module other than `random`, `time`, `_native_errors` and
  `_launch` changes its contents, and no function is renamed (D2).

Not in scope, and reported separately if wanted:

- Help that depends on the module's role at an import site. Today
  `load.brp:497` tells a user to "provide a readable .brp file under its
  source root" even for a library path, where they cannot add one. The branch
  without an import site already depends on the role (`load.brp:499-503`).
- A "did you mean `files/read`?" hint for an unknown library module. It would
  help every mistyped import, not only stale ones, so it is its own change.
- The impure-call diagnostic in a function body (`render.brp:1350-1355`)
  names no callee, and it advises "mark the callee pure", which a user cannot
  do for a library function. Since CTFE L3 (`b004d5e92`) the constant
  initializer's form names it, through `callee_label`.
  Without the folder, this message is how a user learns that `random_below`
  or `elapsed` is impure.
- Merging `console/` into one module.
- Moving `path.brp` under `files/`.
- Any change to `concurrency`'s contents.

## Risks and unknowns

- **Branches in flight touch importers.** Import lines will conflict with
  the other branches, but trivially:
  - `claude/ctfe-l3` and `codex/union-enum-retirement` each touch no `io/`
    path but edit files that import one;
  - the terminal input plan adds `io/terminal` functions and
    `test_io/test_terminal_input.brp`.

  The landing is a script plus hand edits: the two merges, the `fault` move
  and four merged import lines. Whichever lands second re-runs the script or
  rebases. The landing updates `TERMINAL_INPUT_PLAN.md`'s paths with the other
  live plans, so a terminal input landing that follows it uses the new ones.
- **The rule against a module beside a folder of the same name.** No
  `files.brp` or `console.brp` exists, and the loader rejects one if it is
  ever added.
- **`editor/vscode/test/suite.js:14`** names `/io/console/output.brp` as a
  string constant. No gate runs the editor tests, so the landing updates the
  constant and reports it unverified.
- **The seed.** It hardcodes no `io/` path, and every build passes
  `--library-root blorp/standard_library`, so the seed compiles the new
  layout without a rotation. The spike's `make -C blorp test` passed on the
  pinned seed, `blorp-seed-94b463fdaa55`.
- **The formatter sorts imports.** The rewrite changes the paths' order, so
  36 files need `blorp format` afterwards. The spike's first gate failed only
  at format-check.

## Dependencies

None. The plan's commit amends `CONCURRENCY_PLAN.md` for D1. The table,
the paragraph after it, the `simulate` example's import and landing 5's
`io/clock` item put `elapsed`, `sleep` and `sleep_until` in `time`.

## Testing

No new behaviour, so no new test. The existing tests move with their
modules and keep checking the same things:

- `test_clock` and `test_random_seeds` now import `time` and `random`;
- `test_whole_library` imports every embedded module, so it checks the new
  layout as a whole;
- `test_embedded_library` checks that the generated library matches the
  folder.

A broken move shows up in either of two ways:

- **A path missed by the rewrite** fails `make -C blorp test-compiler` with
  an unknown module.
- **A module left behind under `io/`** leaves a file that the acceptance
  check below finds.

Commands, run in the landing's worktree:

```sh
make -C blorp                      # builds; fails on any import the rewrite missed
make -C blorp test                 # the default gate
blorp/scripts/self-compile-cost origin/main HEAD
gh workflow run blorp.yml --ref <branch>   # src and the library change
```

## Acceptance criteria

- [x] `git ls-files blorp/standard_library blorp/test/test_standard_library | grep -E '(^|/)(io|test_io)/'`
      prints nothing.
- [x] `git grep -nE '^ +io/' -- '*.brp' ':!**/library_inputs/**'` prints
      nothing.
- [x] The stale-path check finds nothing outside the leave-alone files and
      dated history:

      ```sh
      git grep -nE '(^|[^a-z_./])io/(console|files|random|clock|environment|process|terminal|_errors|_launch)|test_io' \
          -- . ':!**/library_inputs/**' ':!blorp/LIBRARY_LAYOUT_PLAN.md'
      ```

      The landing lists every remaining line, with the reason it stays.
- [x] `make -C blorp test` passes. The spike's did.
- [x] `self-compile-cost origin/main HEAD` reports:
      - identical fixed-input C;
      - unchanged fixed-input allocations;
      - no repeatable rise in instructions above 0.2%.

      The spike's results are under Measurements.
- [x] Compile allocations, measured as in Load cost on the final commit, stay
      within these ceilings:
      - `print("hi")`, `concurrency: parallel_map` and
        `process/run_terminal`: at most base + 20;
      - pure `time`: at most base + 3,500;
      - pure `random`: at most base + 3,250;
      - `files/read`: at most base + 400;
      - `clock/frames` and `random/draws`: at most base − 16,000.
- [x] Production lines (`blorp/src` and `blorp/standard_library`) do not grow.
      The spike's changed `blorp/src` by +24 −24 and
      `blorp/standard_library` by −7 net.
- [x] A program importing `io/files/read`, compiled against the embedded
      library (no `--library-root`), fails at load with the loader's existing
      message, at the import's span:

      ```text
      error: could not read module <standard library>/io/files/read.brp: no such file
      help: check the import path and provide a readable .brp file under its source root
      ```

      With `--library-root`, the path is the root's.
- [x] CI's `blorp.yml` passes on the landing branch (run 46281470220, on
      `5b60bae87`).

## Release strategy

The change is one landing, squashed onto `origin/main`. A module path cannot
change in halves: every importer moves in the same commit (rule 14). No seed
rotation is needed. To back it out, revert the commit.

## Measurements

The spike ran on the following setup:

- **Host:** an Apple M4 with 10 cores, running macOS 26.7.1.
- **Revisions:**
  - base `3c8bacd14` (origin/main);
  - candidate `ba1a4db34` (`spike/library-layout`), whose first commit,
    `191bbfb57`, is the move and whose second is `blorp format`.
- **Commands:**
  - `make -C blorp test`, which passed;
  - `blorp/scripts/self-compile-cost origin/main HEAD --output <dir>`.
- **Samples:** the raw samples, logs and load-cost programs are in the main
  checkout's ignored `blorp/build/library-layout-spike/`, and the numbers are
  below.

| | base | candidate | change |
| --- | ---: | ---: | ---: |
| fixed input allocations | 13,866,336 | 13,866,336 | +0.0000% |
| fixed input peak heap, bytes | 192,322,464 | 192,322,464 | +0.0000% |
| fixed input instructions, median of 11 | 14,080,373,149 | 14,071,824,311 | −0.0607% |
| own source allocations | 13,866,336 | 13,865,693 | −0.0046% |
| own source instructions, median of 11 | 14,064,015,213 | 14,062,856,656 | −0.0082% |

The fixed-input C is identical, with hash `97883500b823715e` on both sides. A
first run, before formatting, gave −0.12% instructions with the same C, so
the instruction changes are noise. The own source allocates 643 fewer times
(−0.0046%), which comes from the compiler's own changed import lines. A
decrease, so it was not traced further.

Line changes against base, from `git diff --numstat`:

| Area | Added | Removed | Net |
| --- | ---: | ---: | ---: |
| `blorp/src` | 24 | 24 | 0 |
| `blorp/standard_library` | 174 | 181 | −7 |
| `blorp/test` | 157 | 165 | −8 |

The library loses 7 lines: the two import blocks and headers that the merges
remove. The spike did not touch the documents. The landing adds those
changes.

### Landing

- **Host:** an Apple M4 with 10 cores, running macOS 26.7.1.
- **Revisions:** base `43c318e6a` (origin/main, this plan's commit);
  candidate `4f66cca56`, the landing commit before this subsection was added
  (it differs from the final commit only in this file). The code move is the
  spike's two commits, cherry-picked onto main (no conflicts), then the help
  text, the e2e ceilings and the documents.
- **Commands:**
  - `make -C blorp test`, which passed (exit 0, no `[FAIL]`);
  - `blorp/scripts/self-compile-cost origin/main HEAD --rounds 3 --output
    blorp/build/library-layout-landing/self-compile`;
  - for each Load cost row, `BLORP_LEAK_CHECK=strict blorp/build/blorp-test
    compile <program> --library-root blorp/standard_library -o <scratch>.c`,
    run on each side's own `blorp-test`.
- **Samples:** in the worktree's ignored
  `blorp/build/library-layout-landing/`: `make-test.log`, `self-compile.log`
  and `self-compile/`, `load-base.txt`, `load-cand.txt`, `load.sh` and
  `load-programs/` (the four programs that import no `io/` path).

Load cost, base against the landing, with the ceiling each row holds to:

| Program | Base | Landing | Change | Ceiling |
| --- | ---: | ---: | ---: | --- |
| `print("hi")` | 59,594 | 59,583 | −11 | base + 20 |
| pure `time` | 72,482 | 75,957 | +3,475 (+4.8%) | base + 3,500 |
| pure `random` | 75,962 | 79,157 | +3,195 (+4.2%) | base + 3,250 |
| `concurrency: parallel_map` | 61,705 | 61,699 | −6 | base + 20 |
| `fixtures/clock/frames.brp` | 101,166 | 84,825 | −16,341 (−16.2%) | base − 16,000 |
| `fixtures/random/draws.brp` | 106,961 | 90,612 | −16,349 (−15.3%) | base − 16,000 |
| `fixtures/files/read.brp` | 137,033 | 137,388 | +355 (+0.26%) | base + 400 |
| `fixtures/process/run_terminal.brp` | 147,126 | 147,136 | +10 | base + 20 |

The base moved from the spike's (CTFE L3 landed), so the absolute counts differ
from the table under Load cost. The changes agree with the spike's to within 60
allocations. The `random_draws` and `clock_frames` e2e ceilings in
`test/test_compile/operators.brp` are now 90,618 and 84,831: the measured count
plus 6, as the old ceilings sat 6 above the base counts. Their instruction
ceilings are unchanged and the suite passes.

Self-compile cost, `--rounds 3`:

| | base | candidate | change |
| --- | ---: | ---: | ---: |
| fixed input allocations | 14,453,709 | 14,453,709 | +0.0000% |
| fixed input peak heap, bytes | 198,744,041 | 198,744,041 | +0.0000% |
| fixed input instructions, median of 3 | 14,637,471,828 | 14,638,913,739 | +0.0099% |
| own source allocations | 14,453,709 | 14,453,054 | −0.0045% |
| own source instructions, median of 3 | 14,656,808,637 | 14,647,125,103 | −0.0661% |

The fixed-input C is identical, with hash `7329eaf006927c82` on both sides.

Line changes against base, from `git diff --numstat origin/main HEAD`, with
renames followed:

| Area | Added | Removed | Net |
| --- | ---: | ---: | ---: |
| `blorp/src` | 24 | 24 | 0 |
| `blorp/standard_library`, `.brp` | 183 | 188 | −5 |
| `blorp/standard_library/README.md` | 74 | 31 | +43 |
| `blorp/test` | 159 | 167 | −8 |

Production code does not grow. The README rows are the new index and the
reworded passages.

The stale-path check leaves only these lines, each dated history or an
option's text as written then:

- `CONCURRENCY_PLAN.md:3689` and `:3998` (landing records naming `test_io`)
  and `:4592` (names the move itself);
- `FILESYSTEM_DECISIONS.md:3`, `:5`, `:17`, `:34`, `:765`, `:1113` and
  `:1407` (what the `io/` names were, and commits that used them);
- `GAMES_PLAN.md:304`, `:306`, `:311`, `:460`, `:471` and `:2024` (option (a)
  as proposed, the W0 landing record, and decision G2 as it was before D1);
- `LSP_PLAN.md:2063` to `:2068` (the landing that created `console/`);
- `NEXT.md:149`, `:150` and `:220` (landing records) and `:241`, `:242` (this
  plan's own entry);
- `PROCESS_DECISIONS.md:518` to `:775` (decision P7 and the landing records,
  which keep the paths they were written with; the file's opening says so);
- `STRING_PLAN.md:86` and `:668` (`io/fs.brp`, a module that was already gone);
- `test_nested_modules.brp:61`, a comment on the loader's synthetic library.

`editor/vscode/test/suite.js`'s `PRINT_LIBRARY_PATH` is now
`/console/output.brp`. No gate runs the editor tests, so it is unverified.
A program importing `io/files/read` fails with `error: could not read module
<standard library>/io/files/read.brp: no such file` and the loader's help line,
at the import's span, against the embedded library, and with the root's path
under `--library-root`.
