# Make `make test` faster

Status: approved on 2026-12-01. Keith asked whether the many e2e tests are the
main bottleneck in the gates, then asked for this plan. It reports the spike
S1, run while planning. A soundness review and its re-check found it ready.

Keith took every decision as recommended:

- **2026-11-30:** he declined D4, the Developer Tools exemption, and kept T2
  ("No, keep T2").
- **2026-12-01:** he chose D1(a), declined T3, and chose route (b) for T4.

The landings:

- **T1:** the test compiler at `-O2`. It needed no new mechanism, and it has
  landed: see [T1 results](#t1-results).
- **T2:** the binary cache, a mechanism Keith approved under
  [`AGENTS.md`](../blorp/AGENTS.md)'s rule. It has landed: see
  [T2 results](#t2-results).
- **T4:** parallel cases, approved the same way. Route (a), shards, came
  first (Keith, 2026-12-09; see [T4a](#t4a-shards-now-keith-2026-12-09)),
  and it has landed: see [T4a results](#t4a-results). Route (b) replaces
  it once concurrency landing 5 brings `concurrently`.
- **T7:** the CI test compiler cache, a mechanism Keith approved on
  2026-12-10. It has landed: see [T7 design](#t7-design) and its results.

Keith skipped T1b, the Seed workflow's diagnostic compiler at `-O2`, on
T1's CI numbers (2026-12-01). T4b, `concurrently`, is next.
S2 is done: see [S2 results](#s2-results).

On 2026-12-10 Keith asked for more ways to speed the tests to be added as
measured candidates (see [Candidates after T4a](#candidates-after-t4a)), and
decided them the same day: T5 and T6 start with their spikes, T7 is
approved, and T8 is declined, with the move of CI to GitLab deferred. Both
spikes ran that day, and he approved what they led to, D10 and D11, the
same day: D10, D11's two runtime changes, more splits in `parallel` and
per-thread allocation counts, and T5a, the formatter's corpus tests in
parallel, have landed. [T5b's design](#t5b-design) is written, with its
spike and its reviews, and Keith approved D12 to D16 as recommended that
day. D14 has landed, and [T5c's design](#t5c-design), from the T5c spike
and a compiled prototype, waits for D17 to D19.
On 2026-12-15 he chose `pure test` declarations
([`TEST_RUNNER_PLAN.md`](TEST_RUNNER_PLAN.md), K6) in place of D13's `PureTest`
and `ImpureTest`.

## Problem

`make -C blorp test` took 954 s (about 16 minutes) on the M4, at 334d30d43,
with other sessions holding the load average at 4 to 5. CI runs the same
suites twice. The test jobs come first; the slowest takes 18.8 minutes.
The Seed jobs follow, and the slowest takes 25.3. So a landing's CI run takes
about 45 minutes. Every landing waits for the suites locally and then in CI,
so the suites set how fast work lands.

The e2e phase is the largest part, but neither the number of cases nor the
time spent compiling them is the main cost. Most of the time goes to running
binaries that were just linked. On macOS, the first run of each new binary
costs about 0.2 s. And the driver does everything one case at a time, on one
of the machine's 10 cores.

To reproduce:

```sh
make -C blorp test-compiler
make -C blorp format-check build-test-driver
time make -C blorp test-target-components
time make -C blorp test-e2e
```

## Measurements

All of them were taken on 2026-11-30 in a scratch worktree, on an M4 with 10
cores and a load average of 4 to 5 from other sessions. Each table gives its
method so it can be repeated. The spike scripts were throwaway; the wrapper,
which the acceptance criteria reuse, was:

```zsh
#!/bin/zsh
# Stands in for clang (or, with the compiler's path, for blorp-test): logs each
# call's wall time to calls.log, then passes the call's streams and status through.
zmodload zsh/datetime
start=$EPOCHREALTIME
/usr/bin/clang "$@"
status_code=$?
print "cc $start $EPOCHREALTIME" >> calls.log
exit $status_code
```

The driver is run directly, with the wrappers in place of the tools Make
passes it:

```sh
BLORP_LEAK_CHECK=strict blorp/build/self-hosted-tests/driver/driver e2e \
    wrap/blorp-test wrap/clang "$(cd "${TMPDIR:-/tmp}" && pwd -P)"
```

**The gate's phases.** Local times come from timing each `make` target in
turn. CI times come from the timestamps in the job logs of run 46570129697
(daba2d42b). The driver's output is buffered, so the CI phase boundaries are
approximate.

| Phase | Local | CI Linux x64 Clang | CI macOS ARM64 Clang |
| --- | ---: | ---: | ---: |
| Test compiler, format check and driver | 39 s | ~1.0 min | ~1.6 min |
| Components (26 grouped programs) | 252 s | ~4.0 min | ~5.0 min |
| e2e (1,406 cases) | 663 s | ~5.8 min | ~8.5 min |
| Whole step | 954 s | 10.7 min | 15.0 min |

The Seed jobs run the same two phases with their own compiler B, which they
build at `-O0` as part of qualifying the seed. Running the phases is their
"Self-hosted components and first native e2e under B" step: 12.2 to 17.8 of
their 18 to 25 minutes. The Linux Seed jobs use `ubuntu-24.04` runners, and
the test jobs `ubuntu-latest`. That difference is the likely reason the same
phases take longer there (17.7 against 10.7 minutes on x64), but it was not
checked.

**Inside the e2e phase.** The driver run with the wrappers took 602 s.

| Part | Calls | Time | Share |
| --- | ---: | ---: | ---: |
| Compiling Blorp, `-O0` test compiler | 943 (895 `compile`) | 48.8 s | 8% |
| Linking C, `-O0`, ASan and UBSan | 1,443 | 114.3 s | 19% |
| Between calls: running the binaries | | 438.2 s | 73% |

Of the 438 s between calls, 692 gaps of 0.1 to 1 s add up to 330 s. Seven
gaps of over 3 s add up to 67 s; those cases are investigation S2.

**The first run of a new binary.** A spike linked 16 binaries from one
fixture's C, then ran each once at widths 1, 2 and 4, two trials each:

| Width | Wall per binary | Each first run | Second run |
| ---: | ---: | ---: | ---: |
| 1 | 0.194–0.208 s | 0.19–0.36 s | 0.011 s |
| 2 | 0.183–0.194 s | 0.21–0.57 s | 0.011 s |
| 4 | 0.181–0.190 s | 0.19–0.84 s | 0.012 s |

Without sanitizers the first run costs the same (0.27–0.44 s), and the second
costs 0.002 s. Two conclusions follow:

- On this Mac the check is serial. Running four binaries at once takes as
  long in all as running them one by one. Parallel cases cannot remove it.
- The check is remembered per file. Two hours later, the same binary ran in
  0.021 s. It stayed fast after a rename (0.013 s) and through a hard link
  (0.012 s), but a byte-identical copy at a new path paid again (0.182 s).

The pattern matches macOS assessing each new executable before its first run.
That cause is not confirmed: confirming it needs the Developer Tools exemption
(decision D4), which only Keith can grant.

**The components phase.** The same wrappers, around the driver's
`components` mode. The 26 programs are 300 MB of C, because each embeds the
compiler phases it tests.

| Test compiler | Compile | Link | Runs | Phase |
| --- | ---: | ---: | ---: | ---: |
| `-O0` (today) | 85.5 s (3.3 s each) | 45.2 s | 61.7 s | 193 s |
| `-O2` | 15.2 s (0.6 s each) | 48.6 s | 64.0 s | 129 s |

Both runs passed. Building the test compiler from `blorp.c` takes 4.6 s at
`-O0` and 33.5 s at `-O2`. Two e2e fixtures compiled 4.5 to 5.8 times faster
at `-O2` (0.063 to 0.014 s, and 0.075 to 0.013 s), which puts the e2e phase's
48 s of compiling at about 10 s. That figure is an estimate, not a run.

**S1: how often a fixture's C is unchanged.** For each commit below and its
parent, the spike built that commit's test compiler and compared the SHA-256
of the C it emitted for every fixture under `test/test_compile/fixtures` that
compiles:

| Commit | Subject | C unchanged from the parent's |
| --- | --- | ---: |
| 60308b415 | Record record reuse L1's landing | 674 of 674 |
| 0bfa05852 | Reuse a uniquely owned record's cell in its update | 640 of 669 (96%) |
| f80826996 | Fold the concurrency kernel into concurrency.brp | 668 of 669 |
| 334d30d43 | Add the kernel's take, put and update | 668 of 669 |
| de5c52c2a | Make four check diagnostics teach the right fix | 669 of 669 |
| daba2d42b | Name the trait in the method-name clash error | 669 of 669 |
| c3866538b | Reset the e2e instruction ceilings | 669 of 669 |
| c59cefe96 | Record W5 L0's landing | 669 of 669 |
| 3743b4c29 | Make String literals static objects (runtime) | 197 of 647 (30%) |

Across the eight consecutive commits, 640 of 669 fixtures emit the same C. A
change to the runtime fragments, which every program embeds, changes most of
them.

The C does not depend on how the compiler itself was built: 84 fixtures (every
eighth) emit byte-identical C from the `-O0` and `-O2` test compilers.

## Background

- **The driver.** [`test/driver/driver.brp`](../blorp/test/driver/driver.brp)
  `run_native_suites` (line 372) runs 34 suites one after another. Each
  accepted program goes through
  [`test/driver/harness.brp`](../blorp/test/driver/harness.brp) `build_program`
  (line 379):
  - one compile;
  - two links in `link_fixture` (line 156), a normal binary with
    `-DBLORP_MEMORY_DIAGNOSTICS=0` and a strict one with `=1`, both at `-O0`
    with `-fsanitize=address,undefined`;
  - for every run, `run_fixture` (line 296) runs the normal binary, then the
    strict one.

  The runtime suites under `test/test_common/test_codegen/test_runtime/` link
  their own C programs with `c_compiler` too, and `console.brp` and
  `streaming_files.brp` name binary paths themselves.
- **The test compiler's flags.** `TEST_COMPILER_FLAGS := -O0`
  ([`Makefile`](../blorp/Makefile) line 20) has been the setting since 2026-10-08, and
  no record gives a reason. The same variable sets the flags of `make
  compiler`, which links `build/blorp`. `make test` relinks the test compiler
  on every run (`test-compiler`, line 156).
- **The instruction ceilings.** `INSTRUCTION_CHECK=on` holds each of 701 e2e
  compiles to a retired-instruction ceiling, measured with the `-O0` test
  compiler. The ceilings were last reset in c3866538b on 2026-11-30. No CI job
  turns the check on (every Seed target has `instructions: disabled`), so it
  runs only on request, on macOS.
- **Concurrency.** The process library only runs a program and waits for it
  (`capture` and `output`), and `concurrent:` blocks take pure tasks. Fanning
  out impure work comes with landing 5's `concurrently`
  ([`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md); Keith, 2026-11-30, in
  `NEXT.md`).
- **Keith's earlier decisions.**
  - 2026-10-02: he chose Docker for parallel gates and rejected the macOS
    Developer Tools exemption as the fix for `syspolicyd` hanging when 10 or
    more new binaries start at once.
  - 2026-11-16: he removed every cross-session concurrency control: "too
    complex for the meager payoff".

## Proposed solution

There are four landings and one investigation, each with its own gate and
its own decision. T1 needs no new mechanism. T2 and T4 each add one, and T3
trades coverage for time.

What each is expected to save, as estimates from the measurements above:

| Landing | Local run (954 s) | CI test job | CI Seed job |
| --- | --- | --- | --- |
| T1 | about −80 s | about −1 min | none, unless D1(c) |
| T2 | −390 to −445 s on most runs; little on a runtime change | none, the cache is cold | none |
| T3 (not recommended) | about −190 s on a cold run | about −1 min | about −1 min |
| T4 | about −180 s outside the checks | −5 to −10 min | −5 to −10 min |

The local lever is the first-run check, through T2 or D4. The CI lever is T4.
CI's critical path is the slowest test job followed by the slowest Seed job, so
T4 counts twice there. Today that path is Linux ARM64 Clang (18.8 minutes),
then a Linux Seed job (25.3). If the suites run 2 to 2.5 times faster at width
4, the path drops from about 45 minutes to about 25 to 35. T2 does nothing on
CI.

### T1: build the test compiler at `-O2`

Set `TEST_COMPILER_FLAGS := -O2`, and reset the 701 instruction ceilings at
`-O2` in the same landing. Follow the rule in
`LIBRARY_METHODS_PROPOSAL.md`'s "The e2e
instruction ceiling reset" (deleted; `git show
8b8b97631:blorp/LIBRARY_METHODS_PROPOSAL.md`), as c3866538b did: each
ceiling is the largest of three serial readings plus 15%, rounded up.

- **Saves:** about 70 s of component compiles and about 38 s of e2e compiles.
- **Costs:** 29 s more for each relink of the test compiler.
- **Net:** about −80 s per local run, and a similar share of each CI job.

The emitted C does not depend on the flags the compiler itself was built
with, so the gate checks the same outputs. Only the instruction ceilings
measure the compiler binary, which is why they move with it.

T1 does not change the Seed jobs. They build their own `-O0` compiler B and
record its hash, so moving it is a separate question, D1(c).

Rejected: keeping `-O0` and relinking only when `blorp.c` changes. That saves
the relink, not the compiles, and the compiles are the larger part. It can
still follow as its own small change.

#### T1 results

Measured on 2026-12-01, in a scratch worktree at 073485e66 plus the change,
at a load average of 4 to 6.

- **The ceilings.** Three serial `make -C blorp test-e2e INSTRUCTION_CHECK=on`
  runs with the `-O2` test compiler, under the temporary harness patch from
  the 2026-11-30 reset, all passed.
  - Each of the 718 ceilings (17 more than in c3866538b) became the largest
    of its three readings plus 15%, rounded up.
  - The readings differed by 0.41% at the median and 8.93% at most
    (`kernel_shared_tasks`).
  - Every ceiling fell: by 80.9% at the median, between 30.7% and 88.0%. The
    sum fell 79.9%.
  - Main moved three times before the landing, to 3eda5f031. It added or
    changed six fixtures: `filter_blocks`, `filter_block_strings`,
    `arithmetic/operators`, `constant/oracle/integers`, `float/functions` and
    `generic_tasks`.
    - Their ceilings were measured on 2b0ddfeff, and `generic_tasks`'s on
      3eda5f031, by the same rule: three serial timed compiles each, run as
      the harness runs them (`BLORP_LEAK_CHECK=strict /usr/bin/time -l`).
    - Three of them arrived with `-O0` ceilings: 629,888,722 became
      131,883,003, 578,678,936 became 122,356,145, and 532,282,504 became
      128,251,928.
    - The other 715 ceilings stand on the readings at 073485e66. On the final
      base an unchanged fixture compiles about 1.6% dearer, because the `^`
      operator's trait joined the prelude. That is within their margin.
    - That makes 721 ceilings.
- **The components.** Under the wrappers, the 26 programs' compiles took
  14.8 s, against 85.5 s at `-O0`. The acceptance bound was 25 s.
- **The gate.** `make -C blorp test`, with `INSTRUCTION_CHECK=on` for e2e,
  passed 2,718 component tests and 1,428 e2e cases:

  | Phase | Before | After |
  | --- | ---: | ---: |
  | Test compiler | 13 s | 46 s |
  | Format check and driver | 26 s | 15 s |
  | Components | 252 s | 158 s |
  | e2e | 663 s | 592 s, with the instruction timer |
  | Whole run | 954 s | 811 s |

- **The bootstrap test.** `test_bootstrap.sh` passed all 38 tests. The
  recipes' expected flags are now `-O2`.
- **Limit: a cold compile can exceed its ceiling.** After main moved, the
  gate ran again at a load average of 12 to 18. Two of the 720 ceilings
  failed: `ordering_operators` by 2.3% and `concurrency_summary` by 8.8%.
  Timed again at a load of 8, neither compile had grown. The first of five
  `ordering_operators` compiles retired 146.3M instructions with 335 page
  faults; the next four retired 118.2M to 118.6M with 23.
  - `/usr/bin/time -l` counts the kernel's work, and paging the compiler back
    in costs about 28M instructions. At `-O0` that was about 5% of a compile;
    at `-O2` it is about 24%, more than the 15% margin.
  - Keith chose to keep the rule and record the limit (2026-12-01). The check
    is opt-in and never runs in CI. The Makefile and the README now say to
    run it without memory pressure, and to rerun a failing case before
    suspecting a regression.
  - The same commit passed e2e without the check: 1,430 cases, none failed.
- **CI.** These figures come from the runs for cce795b37, the landing
  branch's and main's, against run 46570129697 before. The test jobs moved
  as follows:

  | Job | Before | After |
  | --- | ---: | ---: |
  | Linux x64 GCC | 17.9 min | 12–14 min |
  | Linux ARM64 Clang | 18.8 min | 16 min |
  | macOS ARM64 Clang | 15.2 min | 10–14 min |
  | Linux x64 Clang | 10.9 min | 16 min |

  - Linux x64 Clang now spends about 106 s linking the `-O2` test compiler,
    which took about 12 s at `-O0`.
  - The slowest test job went from 18.8 to 16 minutes.
  - The Seed jobs build their own `-O0` compiler, which T1 does not change.
    The Linux Seed jobs took about as long as before. The macOS Seed job
    varied with its runner: 18.2 minutes before, 25.1 on the landing branch,
    and cancelled for want of a runner on main.
- The readings, scripts and table are in `build/ceilings-2026-12-01/`.

### T2: link an e2e program only when its C changed (decision D2)

The driver keeps each program's binaries in a cache directory that Make
names, `blorp/build/e2e-binaries/`. Each binary sits beside the C it was
linked from. When a program's new C is byte-identical to the cached C, the
driver runs the cached binary in place. Otherwise it links a new binary into
the cache.

- **Saves:** on a hit, both the link (0.079 s on average) and the macOS check
  on the first run (about 0.2 s), because the cached file has run before.
  - Today's 602 s e2e run spends 114 s on links and 289 to 330 s on checks.
    The lower figure is 1,443 checks at 0.2 s. The higher is the short gaps
    between calls, which also hold the runs themselves.
  - At S1's 96 to 100% hit rate, T2 saves 390 to 445 s and leaves 160 to
    215 s, 27 to 36% of the run.
  - A runtime change, like 3743b4c29, still relinks about 70%.
- **Depends on D4.** If Keith grants the Developer Tools exemption and it
  removes the check, T2 saves only the links, about 110 s per local run. That
  does not justify a cache, so D4 is decided first.
- **Costs:** on a miss, it costs what it does today, plus writing one copy of
  the C.

The concrete need, which `AGENTS.md` asks for: a change to `check`'s
diagnostics leaves every program's C identical. Yet today `make test` relinks
all 1,443 binaries and macOS checks each one again.

How T2 stays sound:

- **Exact comparison.** A hit means the C is equal byte for byte, so there is
  no hash and nothing to collide.
- **A toolchain stamp.** The driver writes the C compiler's path, its
  `--version` output and both modes' complete link flags to `toolchain` in
  the cache. At start it compares them to the current toolchain, and if they
  differ it removes the cache tree.
  - The flags, an inline list in `link_fixture` today (harness.brp:167-182),
    become one named constant that both the link and the stamp use.
  - An SDK or system-library update that leaves `--version` unchanged is not
    detected. That limitation is accepted and documented: the binaries link
    the system libraries dynamically, and `make clean` empties the cache.
    Adding `xcrun --show-sdk-version` was rejected, because it is
    macOS-only.
- **Safe ordering.** A miss first removes the cached C, then links to
  `<binary>.next`, renames it over the binary, and writes the C last,
  through a temporary file and a rename, so no partial C is ever read. A
  binary without its C is always linked again. An interrupted update
  therefore never leaves one program's C beside another's binary, even when
  the next compile reverts to the old C. Without the first step, a revert
  after an interruption would run the newer binary as the older program's.
- **Bounded size.** The cache holds one entry per program name, about 160 KB
  per binary, at most about 230 MB in all. Entries for programs that no longer exist
  stay until `make clean`; pruning them is a non-goal.
- **CI.** The cache starts cold on every CI run, so CI pays only the extra
  write of each C file.

Rejected:

- **Hash-keyed entries.** They add a hash and eviction for nothing, because
  program names are already unique within a run.
- **Copying cached binaries into the work directory.** macOS checks every
  copy again (0.182 s).
- **Hard links into the work directory.** They are fast, but they cannot
  cross volumes, and CI's temporary directory and its workspace may be on
  different ones. Silently falling back to linking would be the implicit
  behaviour `AGENTS.md` forbids.

#### T2 results

Landed with two departures from the sketch under "Code":

- **(a)** The cache root is `BINARY_CACHE_ROOT`, a named path
  (`blorp/build/e2e-binaries`) that `test/driver/binary_cache.brp` owns and
  resolves against the current directory, not a Make argument.
  - This follows the driver's precedent for paths it owns, `BUILD_ROOT` and
    `LIBRARY_ROOT`, and spares 14 suites and 22 `verify_program` calls a
    fifth String parameter.
  - The path is resolved to an absolute one, because some runs start the
    program in another directory.
- **(b)** `build_program` is public and returns `ProgramBinaries`, and
  `console.brp` uses it. `verify_program` still returns `Result[Void, String]`,
  because 20 suites end in it. `streaming_files.brp` finds its binary with
  `program_binaries(name)`, the one place that names them.

Measured at cce795b37 plus T2, on the M4 at load average 9 to 10, with the
clang wrapper, from the driver directly:

| Run | Wall time | e2e links |
|---|---|---|
| cold (empty cache) | 1248 s | 1442 |
| warm (no change) | 216 s | 0 |

The warm run took 17% of the cold run. Logs: `build/t2/`.

- **Lines.** The driver grew by 195 lines against a ceiling of 130 that the
  coordinator had estimated from the sketch. The coordinator's growth audit
  accepted them:
  - the cache's safety (the write order and the toolchain stamp) and its doc
    comments, in `binary_cache.brp`, 91;
  - three file helpers it needs, in `file_access.brp`, 41;
  - the named link flags, the stamp and `ProgramBinaries`, in `harness.brp`,
    49;
  - `driver.brp` and the two suites, 14.

  No simpler design keeps every soundness property. All of it is test code;
  the compiler is unchanged. The new test is 148 lines, within its 160.

### T3: one binary per program (decision D3; not recommended)

Drop the normal (`=0`) build of e2e programs. Keep it only for a named set of
programs that cover the runtime's six `#if BLORP_MEMORY_DIAGNOSTICS` blocks:
the allocator's accounting in `memory.brp`, four in `string.brp` and one in
`list.brp`.

- **Saves:** the normal build of every e2e program, up to half of the 1,443
  links and as many first-run checks. That is roughly 190 s on a cold macOS
  run, and on Linux about 57 s plus the runs.
- **Costs:** the normal binary is what users run. The strict run checks the
  same stdout and stderr, but with diagnostics compiled in, so a fault that
  appears only without diagnostics would go unseen by every program outside
  the named set.

The language puts safety first, so the recommendation is to keep both builds,
and to reconsider only if cold runs are still too slow after T1, T2 and T4.

### T4: run cases in parallel (decision D5)

On CI's 4-core Linux runners, everything parallelizes. Locally, the compiles,
links and runs parallelize, but macOS's first-run checks do not.

- **Estimate:** at width 4, perfect scaling would take CI's e2e phase from
  about 5.8 to about 1.5 minutes. ASan binaries and a shared disk will not
  scale perfectly, so the plan expects 2 to 3 minutes, and 1.5 to 2 for the
  components phase, in the test jobs and the Seed jobs alike. Locally, the e2e
  time outside the checks drops from about 270 s to about 90 to 130 s.

There are two routes:

- **(a) Make-level shards.** The driver takes `--shard <index>/<count>` and
  runs only its share of suites and component groups. Make starts `<count>`
  drivers, each with its own work directory and log, and prints the logs in
  order when they finish. This is available now. It puts orchestration in
  Make.
- **(b) `concurrently` in the driver,** after concurrency landing 5. The
  driver fans out cases itself, so its output and failure attribution stay in
  one program. The driver also becomes the first real consumer of impure
  fan-out through the blocking pool.

With either route, the width is a named constant of at most 4 on macOS,
because `syspolicyd` has hung on bursts of 10 or more new binaries. The spike
ran width 4 with no hang.

Recommendation: (b), unless Keith wants CI faster before landing 5, in which
case (a), removed again when (b) lands.

#### T4a: shards now (Keith, 2026-12-09)

On 2026-12-09 Keith asked whether e2e could run significantly faster, and
chose "Measure, then shards": route (a) now. Route (b) replaces it when
`concurrently` lands, in concurrency landing 5's step 5g
([`FIBERS_PLAN.md`](FIBERS_PLAN.md)). CI is no longer GitHub's: since
[`CI_PLAN.md`](CI_PLAN.md), the Linux lanes are Docker containers on
mac-studio, before and after landing, and the macOS jobs run natively in
`scripts/land`.

**Measured on 2026-12-09, at `c52b7146c`.**

- **Method:** each phase of a Linux test lane was timed in the CI image on
  local Docker (6 CPUs, 10 GB). The arm64 Clang, arm64 GCC and amd64 GCC
  lanes ran at once, as an after-landing run starts them. Wrappers around
  the C compiler and the test compiler logged each call's wall time. Every
  separate `make` rebuilds the driver, so its build (37, 58 and 94 s) is
  taken out of the phases below.
- **Where the scripts are:** `build/t4/` in the main checkout.

| Phase | arm64 Clang | of it: link, run, compile | arm64 GCC | amd64 GCC, emulated |
| --- | ---: | --- | ---: | ---: |
| Test compiler: the seed, `blorp.c` at `-O2`, two links | 124 s | | 186 s | 270 s |
| Components, 27 programs, 3,631 cases | 396 s | 162, 188, 47 | 527 s | 976 s |
| Platform e2e, 783 cases | 147 s | 54, 89, 9 | 186 s | 490 s |
| Language e2e, 809 cases | 400 s | 313, 61, 31 | 420 s | about 1,425 s, failed |

- On Linux there is no first-run check, so the runs are cheap and the links
  dominate. An e2e program is linked twice, normal and strict, and each
  link compiles the program's whole C, runtime included.
- Before landing, the components are the largest phase, so the shards split
  them as well as e2e.
- The amd64 lane's language fixtures failed one case near their end, under
  the three lanes' load on 6 CPUs and emulation. The same commit's amd64 lane
  passed on mac-studio, and the container, with the case's name, was
  removed. Timing under load is the risk the shards raise, so T4a's
  acceptance includes an after-landing run with every job at once.

**The design.**

- **The driver runs its share.** The modes `components`, `e2e-platform` and
  `e2e-language` take SHARD, `INDEX/COUNT`, right after the mode. Make always
  passes it; `0/1` is the whole run.
- **A shard is a checked value.** `parse_shard` is the only way to build a
  `Shard`, and it refuses anything but `0 <= INDEX < COUNT`.
- **A group shares out by where its work happens.** Each suite in a group is
  one of two kinds, a `GroupSuite`:
  - **case by case:** the cases do all the work and building the suite does
    none. Every shard builds it, and its cases share out one by one. These
    are the compile suites, the CLI suite and the components.
  - **whole:** building it compiles and links its probes, and its case list
    can depend on how that went: a probe that does not build becomes one
    failing case. Only the shard that owns it builds it, and that shard runs
    all of it. These are the 25 runtime suites and the files suite, which
    prepares its tree when it is built.

  `shard_group` counts the group's shares in order: each case of a
  case-by-case suite, and each whole suite. Share k belongs to the shard
  k mod COUNT. Neighbouring cases tend to cost alike, so they go to
  different shards.
- **The compiler holds the kinds apart.** The driver builds its groups in
  pure functions. A pure function may create an impure callable but not call
  one, so a case-by-case suite's constructor must be pure, and a whole
  suite's constructor is wrapped in a callable. Every shard therefore counts
  the same shares. This needed 22 suite constructors marked `pure`, which
  they already were in fact.
  - The design review found that the runtime suites link their probes when
    they are built. Shared out case by case, they would have been built in
    every shard, and a probe failing in one shard only would have shifted
    which shard owns each later case.
  - A whole suite is no finer than one share. The language group is shared
    case by case, because one suite there holds 276 of its 809 cases.
- **The binary cache is prepared once.** Today each e2e run prepares the
  cache before its suites. Four shards doing that at once could empty it
  under each other when the toolchain stamp changes. A new mode,
  `binary-cache C_COMPILER STACK_PROBE`, prepares it, and Make runs it
  before it starts the shards.
- **Each program name is claimed once per run.** The shards share the cache,
  so two programs of one run with the same name would link over each
  other's entry: the second could run the first's binary. `build_program`
  claims its name by making a directory under the cache's `claims/`, which
  only one process can do, and a second claim fails the case with the name.
  Preparing the cache frees every name. The check holds at any width,
  `TEST_SHARDS=1` included.
- **The selection check runs once,** in shard 0 of a full components run.
  When it fails, shard 0 runs none of its cases, as one driver does today,
  while the other shards run theirs; the recipe fails either way.
- **Make starts the shards.**
  - `TEST_SHARDS := 4` is a named width: S1's width 4 ran clean, and
    `syspolicyd` has hung at 10 or more new binaries at once.
  - Shard 0 runs in the foreground, and its output streams.
  - Shards 1 and up run in the background. Each writes
    `blorp/build/test-shards/<mode>/<index>.log`, and their logs print in
    order after shard 0 ends, whether it passed or not.
  - The recipe fails if any shard fails.
  - The shell starts background jobs ignoring interrupts, so the recipe's
    exit trap stops them when it is interrupted.
  - `TEST_SHARDS=1` runs one driver in the foreground, as before.
- **Unchanged:**
  - the `runtime-tsan` mode (158 s, off the critical path);
  - every case, its expectations and its ceilings;
  - the compiler.
  The Seed jobs run their suites under B through the same targets, so the
  shards reach them too.

```blorp
-- Which shares of a group one driver runs (shard_group). parse_shard is the
-- only way to build one, so 0 <= index < count.
private_create record Shard {
    index: Int,
    count: Int
}

-- One of a group's suites, by where its work happens.
union GroupSuite:
    CaseByCase(TestSuite)
    WholeSuite(() -> TestSuite)

-- This shard's share of a group, in order.
pure func shard_group(group: List[GroupSuite], shard: Shard) -> List[GroupSuite]
```

In the driver, a group is built by a pure function:

```blorp
private pure func platform_suites(run: EndToEndRun, work_directory: String) -> List[GroupSuite]:
    [
        WholeSuite(func(): fs_tests.suite(c_compiler, work_directory)),
        ...
        CaseByCase(process_e2e_tests.suite(compiler, c_compiler, work_directory)),
        ...
    ]
```

**Ceilings.** These cover test infrastructure only; the compiler's sources
and C do not change, so no self-compile measurement applies.

| Area | Ceiling set from the sketch | Result | Ceiling now |
| --- | ---: | ---: | ---: |
| `blorp/test/driver/` | +110 | +231 | +240 |
| the driver's tests | +90 | +244 | +250 |
| `blorp/Makefile` | +30 | +37 | +40 |

The design review's findings, which the sketch did not have, account for
most of the growth: the two suite kinds and their share counting, about
45 lines, and the name claims, 41. The rest is the shard parsing and the
binary-cache mode, as sketched, with their comments. A whole-suite-only
design is shorter, but leaves the components in one shard and a third of
the language fixtures in another. The coordinator accepted the growth on
2026-12-10.

**Expected at width 4,** estimates with the CPUs free, measured in the T4a
results:

- on Linux arm64 Clang, the components from 396 to about 130 s, since one
  large program bounds them; the platform e2e from 147 to about 60 s,
  since the fs and process runtime suites stay whole; and the language e2e
  from 400 to about 110 s;
- the before-landing lanes on mac-studio, from 449 and 601 s to about 250
  and 330 s;
- here, natively, the components and platform e2e, 383 s in L4, to about
  220 s, because the first-run checks stay serial.

#### T4a results

Measured on 2026-12-10 at the landing's tree. The raw logs and scripts are in
`build/t4/` in the main checkout.

| Run | One driver | Four shards |
| --- | ---: | ---: |
| Native components, 3,638 cases | 236 s | 116 s |
| Native platform e2e, 808 cases | 130 s | 77 s |
| Native language e2e, 809 cases, binaries cached | 71 s | 38 s |
| mac-studio before landing, `linux-arm64-clang` | 449 s (L4) | 268 s |
| mac-studio before landing, `linux-arm64-gcc` | 601 s (L4) | 340 s |

- **The same cases ran.** At widths 1 and 4, each native group ran the same
  set of cases, with none failing. A child compiler's stderr line sometimes
  lands inside a pass line, at either width, so the comparison used the
  suites' own counts as well as the lines.
- **Before landing,** `tsan`, which is not sharded, took 221 s beside the
  sharded lanes and another run's Seed job (158 to 163 s alone). The
  before-landing run now ends with `linux-arm64-gcc`, at 340 s.
- **An interrupt** to `make`'s process group, with four drivers running, left
  none, and `make` exited 130.
- **After landing:** the change's after-landing run, every job at once on
  mac-studio, beside another landing's Seed job, against L5's run:
  - `linux-arm64-clang` 661 → 423 s, `linux-arm64-gcc` 799 → 480 s and
    `linux-amd64-gcc` 2,145 → 920 s;
  - `seed-arm64` 1,053 → 713 s and `seed-amd64` 3,862 → 1,994 s, so the run
    ends in about 33 minutes instead of 64;
  - `tsan`, not sharded, 158 → 302 s, beside the shards;
  - `bootstrap` failed. Its tests expected one driver call per mode, in
    order. They now use one shard where they check exact call order, and a
    new test runs three shards: the cache is prepared first, each shard is
    one driver, and a failing background shard fails the target with its
    log printed. They pass here and in the job's container.
  - The landing's own after-landing run failed one case on
    `linux-amd64-gcc`: `current after reassignment`, a program that only
    returns 42, timed out after 10 s in its strict run, after it printed
    its final leak report. The next landing's full run started while this
    lane ran its last group, so two runs of four shards each shared
    mac-studio's 18 CPUs. The after-landing runs of the next two landings
    passed every job at four shards (`linux-amd64-gcc` 789 and 765 s).
    Keith's rule for a native timeout under load (2026-11-16) is to rerun
    once, and to raise `NATIVE_TIMEOUT_MS` if it recurs, rather than add
    controls on concurrency; those two runs count as the rerun. It recurred
    on 2026-12-22 in the native job (`tls` and `certificates` timed out at a
    load average of 50 to 150, the slowest check needing 2.4 s of CPU), so
    `NATIVE_TIMEOUT_MS` is now 120 s, as the other loaded-machine fixtures
    already have.
- **Review:**
  - the design review found one blocker (the runtime suites' work at build
    time) and four majors (repeated probe builds, unique program names,
    interrupts, load), all resolved as the design describes;
  - the code review found three minors and three nits; the minors and the
    documentation nit are fixed. A single loop for `shard_group` is not
    possible, because a `var` cannot hold impure callables.

### S2: the seven slow cases

Seven e2e cases take over 3 s each, 67 s in all, and three of them take over
10 s. The investigation:

- name them, using the wrappers from the measurements with each call's
  arguments logged;
- report what each waits on.

Any fix is a separate change.

#### S2 results

Measured on 2026-12-01 at d8a840e04, with T1 and T2 in and the binary cache
warm, at a load average of 10 to 14.

- **Method.** The driver ran under `script -q /dev/null`, so its stdout was a
  terminal and each `[PASS]` line came out as its case ended. Every line was
  stamped as it arrived, and a case's time is the gap to the line before it.
- **The whole phase.** The run took 243 s for 1,431 cases. The stamped log
  is in the main checkout's `build/s2-2026-12-01/`.
- **The cases.** With T1 and T2 in, the cases over 3 s are no longer the seven
  of the cold `-O0` run, whose gaps included compiles. They are these six, 58 s
  in all:

  | Case | Suite | Time | What it waits on |
  | --- | --- | ---: | --- |
  | a cancel racing a job's end never reaches the next job | Blocking pool | 29.5 s | 100,000 cancellable jobs, each raced by a canceller from its start, with jitter; run 4 times: 1 and 4 carriers, each on the ASan probe and the `-O2` probe |
  | a cancel racing a job's start withdraws it or lets it end the wait | Blocking pool | 14.1 s | the same 4 × 100,000 rounds, raced from the submit |
  | helping stays within the serial stack, diagnostics | Work-stealing pool | 3.7 s | a join of two 5 MiB-deep recursions, with timed waits |
  | helping stays within the serial stack, normal | Work-stealing pool | 3.7 s | the same, without diagnostics |
  | capture on another thread never forks between a pipe and its FD_CLOEXEC | Process runtime | 3.3 s | captures started from several threads, each counting the child's descriptors |
  | a session leader's second Ctrl-Z during a slowed post-stop take | terminal runtime | 3.2 s | a post-stop take slowed on purpose, under a pseudo-terminal |

- **Where the time goes.**
  - The two blocking-pool races take 44 s, 18% of the warm phase. Their round
    count, `RACE_ROUNDS = 100000` in
    `test/test_common/test_codegen/test_runtime/fixtures/blocking_test.c`,
    came with concurrency landing 4c (21422d6d2).
  - The ASan probe runs with idle spins off and with ASan's fake stacks. The
    split of time between the four runs was not measured.
  - Cutting the rounds, or running fewer of them under ASan, trades race
    coverage for time. That is the concurrency plan's decision, not this
    plan's.
  - The other four cases wait on deliberate depth, delays or children, and
    each costs under 4 s.

- **Race rounds, decided 2026-12-01.** The coordinator for concurrency took
  the trade-off. The fixture's `RACE_ROUNDS` is now a `-D` define that
  `blocking_suite.brp` passes per probe: 30,000 on the ASan probe and 10,000
  on the `-O2` probe, named `SANITIZED_RACE_ROUNDS` and
  `OPTIMIZED_RACE_ROUNDS`, so the two races run a third and a tenth of what
  they did.
  - **Method.** The two bites that built the races (CONCURRENCY_PLAN.md 4c),
    "a cancel outside the pool's lock" and "no drain", were rebuilt against
    the current fragment in evidence-only builds that print the round a run
    died at. Each ran 20 times at 3,000, 10,000, 30,000 and 100,000 rounds,
    for each mode, on 1 and 4 carriers, on each probe. The "wait ended before
    the job is retired" bite is not caught by either probe, only by TSan,
    which no suite runs, so it is not part of this decision.
  - **Result.** Every bite and mode is caught 20 of 20 at 10,000 rounds and
    above, on both probes. At 3,000 the only miss was 1 run of 20, a cancel
    outside the lock, withdraw race, 4 carriers, ASan probe. The latest
    detection in about 650 runs was at round 4,098 (no median was over 433);
    "no drain" is caught by round 16. "No drain" on the withdraw race is a
    cascade the plan recorded as only sometimes caught, and was caught in 13
    of 20 at 100,000 on 1 carrier, `-O2`, and never otherwise: it is the
    stale-cancel race's bite, not the withdraw race's.
  - **Counts.** The ASan probe needs 10,000, so 30,000. The `-O2` probe was
    caught 20 of 20 at 3,000, so 9,000, rounded up to 10,000.
  - **Times** (the median of 3 runs of a probe's passing run, alone on the
    machine, load average 5 to 8): ASan 7.8 s before and 2.4 s after for the
    four runs, `-O2` 7.2 s before and 1.1 s after. Under the e2e phase's load
    the two cases took 44 s.
  - **`fiber_test.c`'s own `RACE_ROUNDS`** stays: its two races took 2.3 s and
    2.1 s in S2's timed log (`build/s2-2026-12-01/timed-1.log`).
  - Evidence: the main checkout's `build/concurrency/race-rounds/`
    (`results/summary.txt`, `tools/`). A first attempt there, in
    `results/invalid-first-attempt/`, built the bites against the unbroken
    runtime by an include path mistake and caught nothing; it is not used.

## Candidates after T4a

On 2026-12-10 Keith asked about four tactics for the tests, and asked for the
worthwhile ones to be added here as measured candidates:

- running pure unit tests in parallel;
- running impure unit tests on a pool of threads;
- separating the e2e fixtures that should compile from those that should not;
- compiling the fixtures that should compile together, as one program.

The measurements below weigh them, along with three more levers the numbers
point to. Each candidate was a decision for Keith (D6 to D9); he took them
on 2026-12-10 (see "Decisions for Keith"). T7's cache is a mechanism, which
he approved under [`AGENTS.md`](../blorp/AGENTS.md)'s rule. The raw measurements are
in the main checkout's `build/candidates-2026-12-10/`.

### Where the time goes

T4a's measurement timed one driver's phases on mac-studio, with every Blorp
compile and C compiler call logged (`build/t4/`):

| Phase | arm64 Clang | arm64 GCC | Split, Clang |
| --- | ---: | ---: | --- |
| Build the test compiler | 124 s | 186 s | the seed writes its C, then one C compile at `-O2` |
| Build the driver | 37 s | 58 s | 32 s compiling its C |
| Components | 433 s | 584 s | Blorp compiles 52 s, C compiles 194 s, the rest 188 s |
| e2e platform | 184 s | 244 s | Blorp compiles 9 s, 216 C compiles 87 s |
| e2e language | 437 s | 478 s | Blorp compiles 31 s, 1,361 C compiles 345 s |

What each run waits on, with four shards:

- **Before landing,** `linux-arm64-gcc` finishes last, at 340 to 381 s.
  Building its test compiler and driver takes 244 s of that, and the shards
  do not split it.
- **After landing,** `seed-amd64` finishes last. It took 1,817 to 1,994 s in
  the three runs since T4a, against `seed-arm64`'s 563 to 713 s, because
  mac-studio runs amd64 emulated.
- **The language group** runs only after landing, and is on neither path.

Two closer looks, on this Mac:

- **The component programs,** built and run one at a time (27 programs,
  372 MB of C):
  - their C compiles take 70 s, and the largest, the checker's 41 MB, takes
    8 s;
  - their runs take 90 s. The formatter's program runs for 38 s, the
    checker's for 21 s, the LSP's for 9 s and ownership's for 9 s; no other
    program runs for more than 5 s;
  - the formatter's time is two tests over the repository's 1,741 sources:
    formatting each and comparing its meaning, 31 s, and parsing each and
    checking its spans, 5.5 s;
  - the checker's 21 s is spread over 927 cases, none longer than 1.1 s.
- **A seed job** for arm64 on local Docker (6 CPUs) took 689 s, and its own
  steps passed: it ends by qualifying the aarch64 seed. The log's step
  stamps read 0.0 and it ends with exit 1 because the timing harness called
  `bc`, which the image lacks, so only its timed C compiles are used. They
  took 502 s:
  - the fixtures, 266 s over 1,532 calls;
  - the component programs, 135 s;
  - the driver, built twice, 36 s;
  - the compiler's own C, built four times in turn at `-O0`, 50 s.

  The job is mostly a full test run under the qualified compiler B. Building
  B's three variants at once would save only about 18 s.

### T5: run pure tests in parallel (decision D6)

Two forms, one inside a test and one in the test runner:

- **T5a, the formatter's corpus tests.** Their loops over the repository's
  sources do pure work on each source once it is read, so each becomes one
  `parallel` map, with no change to the test API.
- **T5b, the runner.** A suite marks which cases are pure in their type, `pure
  () -> Bool`, so the type checker, not a convention, says which may run at
  once. `run_suite` runs the pure cases through `parallel`, runs the impure
  ones one by one, and prints every result in the suite's order. Today the
  component programs hold 2,725 pure test functions and 865 impure ones; the
  checker's program has 522 and 393.

**The spike** (T5a's meaning test, on this 10-core Mac, three runs each):

| Build | One by one | `parallel` |
| --- | ---: | ---: |
| With memory diagnostics, as the driver runs it | 32 to 36 s | 25 s |
| Without | 31 s | 14.5 s |

- **Beyond this repository,** the `test` module is every Blorp project's test
  runner, so T5b gives users parallel pure tests: the payoff that purity
  tracking promises (principle 4). The test API changes, so its design needs
  the ergonomics and data-engineer reviews that the repository's `AGENTS.md`
  asks for user-facing APIs.
- **With shards,** four drivers already fill four cores, so parallelism inside
  a program mainly shortens the longest program's tail.

**First step:** profile T5a's plain parallel run to name what keeps it at 2.1
times, then spike per-thread allocation counts and measure both builds again.

**Spike results** (2026-12-10; the main checkout's
`build/candidates-2026-12-10/t5-spike/`, whose `mk.py` makes the variants
from a program's C, and whose `out/log-*.txt` hold every timing). Edited
copies of the test's C ran three times each. Other sessions' builds moved
the load average between 2.3 and 15 during the runs, so the wall times are
ranges, and each cell's load is in its log. Every variant printed the
serial run's output and the same allocation, release and leak counts:

| Build | One thread: instructions retired | `parallel` | `parallel`, 8 times the splits |
| --- | ---: | ---: | ---: |
| diagnostics, as today | 352.4 G | 29 to 31 s | 24 s |
| (a) `malloc` and `free` outside the lock | 351.5 G | 30 to 31 s | 21 to 23 s |
| (b) atomic counters, no lock | 351.2 G | 33 to 35 s | not run |
| (c) counts per thread, summed at the end | 347.2 G | 23 to 27 s | 12 to 13 s |
| plain | not measured | 11.5 to 13 s | 8.4 to 9.2 s, at load 14 to 15 |

- **One thread:** every variant took about 109 G cycles. One-thread wall
  times (25 to 44 s for the same binary) moved with the load and with
  whether the run landed on a performance or an efficiency core, so the
  instruction counts stand in for them: no variant costs a program with
  one thread anything.
- **Diagnostics:** the lock is most likely not what serializes the
  threads; the four counters' shared cache line is. That is inferred from
  the variants, not measured directly: moving the C library calls out of
  the lock gained nothing, atomics without the lock were slower, since every
  allocation still writes the one line, and only counts kept per thread
  scale.
- **What per-thread counts cost:** the peak heap is no longer exact once
  several threads allocate. The spike summed each thread's own peak, which
  overstates it: 106 MB, and 190 MB with the finer splits, against about
  40 MB. A design that folds a thread's change into a shared figure
  whenever it moves by more than 1 MiB would bound the error at the thread
  count times 1 MiB, and keep a program with one thread's peak exact; that
  is not measured yet. The overflow and underflow checks would run on the
  totals at the end rather than at each allocation, since a thread may free
  what another allocated.
- **Plain:** the work is uneven, and `parallel`'s splitter cannot even it
  out. `blorp_join_range` (in `src/common/codegen/runtime/join.brp`) splits
  a range as Rayon does: one split per thread, halved at each level, and
  reset only when another thread steals a half. That makes about 16 pieces.
  The repository's sources sort so that the first sixteenth holds 39% of the
  work (9.9 of 25.6 s), and the one thread that ran it set the wall time,
  12.2 s, while the other nine were busy 3.3 to 4.4 s. Starting with eight
  splits per thread took the plain build from 11.5 to 13 s to 8.4 to 9.2 s
  at load 14 to 15; a quieter, unlogged run took 6.5 s. What remains is
  that the same calls take 1.8 times as much processor time on 10 threads
  as on one, from the efficiency cores or shared lines; that was not
  separated.
- **Recommendation (D11):** two runtime changes, each its own landing with
  `self-compile-cost` before and after: counts per thread in diagnostics
  builds, with the folded peak, and a splitter that keeps splitting a
  range whose work is uneven, for example eight splits per thread to
  start. Then T5a, whose two tests would take about 12 to 16 s instead of
  29 to 38 s in the diagnostics build, and T5b's design.

#### D11b results

A map's range now starts with `blorp_join_threads *
BLORP_JOIN_SPLITS_PER_THREAD` splits, 8 per thread, in
`src/common/codegen/runtime/join.brp`; a stolen half still resets to at least
one split per thread. Measured on this Mac (10 threads) on 2026-12-10, with
base and candidate alternating and the load beside each run; the programs,
their C, the binaries and the logs are in
`build/candidates-2026-12-10/d11b/` of the main checkout (`bench.sh`,
`bench1.log`, `bench2.log`, `formatter.log`). The rule as landed is
`bench1.log`'s `a` (`tiny-a.c`, with a literal 8) and `bench2.log`'s `new`
(`tiny-new.c`, with the named constant); the table's second column joins the
two.

| Workload | Today | Eight per thread | Load |
|---|---|---|---|
| Skewed: 4,000 elements, the first sixteenth 60 times dearer (`skew.brp`) | 1.32 to 1.67 s | 0.40 to 0.65 s | 6.3 to 8.2 |
| Even: 200,000 elements of equal work (`cpu.brp`) | 0.67 to 1.24 s | 0.67 to 1.10 s | 6.3 to 8.2 |
| Tiny: 2,000,000 trivial elements, 80 maps (`tiny.brp`) | 0.22 to 0.44 s | 0.23 to 0.47 s | 6.3 to 8.2 |
| Formatter corpus, plain parallel build, `-O0` | 13.4, 20.5, 20.3 s | 8.0, 10.2, 10.4 s | 5.6 to 10.5 |

- **Formatter:** paired rounds give 0.59, 0.50 and 0.51 of today's time.
  Both builds retire the same instructions, about 329 G, so the gain is the
  work spread over the threads, not less of it.
- **The stolen half's floor:** scaling it to eight per thread as well
  (`bench1.log`'s `new`; its C was later rebuilt as the final rule) made
  the tiny maps 0.33 to 0.37 s against 0.22 to 0.26 s after each binary's
  first, cold run, so only the starting budget changed.
- **Stack:** the larger budget nests about log2(8) = 3 more levels of
  `blorp_join_range_run`, `blorp_join` and `blorp_join_finish` per map. The
  e2e concurrency fixtures (recursion, nested maps) pass.
- **Test:** the pool suite's "a map's first piece is split by the starting
  budget". Left halves always run on the splitting thread, so the first
  piece is split by the starting budget alone, whatever other threads
  steal; on 2, 4 and 8 threads, it holds at most count / (threads × 8)
  elements. With the old budget it fails.
- **Cost:** the compiler does not call `parallel`, so `self-compile-cost`
  does not move.

#### T5a results

The formatter's two corpus tests, in `test/test_format/test_meaning.brp`
and `test_spans.brp`, now check each repository source in one `parallel`
map, into a union that names the outcome (`SourceCheck`, `SpanCheck`), and
then count and print the outcomes in the repository's order. Measured on
this Mac on 2026-12-10, each test built alone in the diagnostics build as
the driver builds it, base `e2c10d38a` (both D11 changes) against the
change, alternating, 3 rounds; logs and binaries in
`build/candidates-2026-12-10/t5a/` of the main checkout (`timing.txt`).

| Test | One by one | `parallel` | Load |
|---|---|---|---|
| Meaning, 1,757 sources | 26.7 to 26.8 s | 7.5 to 7.7 s | 2.9 to 5.8 |
| Spans | 4.8 to 4.9 s | 1.1 to 1.4 s | 3.0 to 5.2 |

- **Output:** both print the same counts line as before, and the same
  allocation counts within one; a failure injected for one file was
  counted and printed.
- **Peak heap:** the meaning test's was 37.9 MB one by one and 72.6 to
  94.5 MB in parallel, and the spans test's 23.5 MB and 45.5 to 53.1 MB.
  The parallel peaks vary from run to run with the schedule, since several
  sources' work is live at once.
- **Rough edge:** the map's result needs its type written,
  `checks: List[SourceCheck] = files.parallel(pure func(items):
  items.map(check_source))`; without it the checker reports that it cannot infer
  the lambda's return type.

#### T5b design

Written on 2026-12-10, revised after the ergonomics and data-model reviews,
which approve (a) and the names; Keith decides D12 to D16. The probes, the
spike's two scratch commits as patches, and every log are in
`build/candidates-2026-12-10/t5b/` of the main checkout; `probes/INDEX.txt`
lists them.

**Problem.** `run_suite_with` (`standard_library/test.brp:39`) runs each case
in turn. A case is `(String, () -> Bool)`, and a pure function fits that type
(probe `p01a`), so its purity is gone before the runner sees it.

**What the checker allows,** each row a probe compiled with
`blorp/build/blorp` at 6e186ea85:

| Form | Probe | Result |
| --- | --- | --- |
| A pure function where `() -> Bool` is expected | `p01a` | accepted |
| An impure function or lambda where `pure () -> Bool` is expected | `p01b`, `p01c` | rejected |
| One name, two bodies, one per callback purity | `p02a` | "duplicate function name" |
| An impure signature without a body, then the pure one | `p02b` | "expected an indented block" |
| The same name from two modules, one per purity | `p02c` | "test is already imported" |
| A trait implemented for a callable type | `p03`, `p03b` | parse errors |

So `test("adds", adds)`, with the callback's type choosing how it runs, is
not available, and each case restates its function's purity.

**Options.**

- **(a) A union per case,** recommended: one list in the author's order,
  each case checked where it is written.
- **(b) Two lists,** `pure_tests` and `tests` (`p07a`, `p07b`): a mixed suite
  loses its order, and every consumer, the shards included, handles two.
- **(c) Purity per suite** (`p08`): the 33 mixed `TESTS` suites of 333 would
  split, or run their pure cases one at a time.

**Code.** `test.brp:13` today:

```blorp
record TestSuite {
    description: String,
    tests: List[(String, () -> Bool)]
}
```

After, as the spike has it, with the docstring planned for the landing:

```blorp
---
One case of a `TestSuite`: its name, and a callback that returns `True` when
it passes. A suite's pure tests run at once on the thread pool, so a
`PureTest`'s callback must be pure; an `ImpureTest` runs alone, in its place
in the suite. A pure function may be an `ImpureTest`; it then just runs alone.
---
union TestCase:
    PureTest(String, pure () -> Bool)
    ImpureTest(String, () -> Bool)


record TestSuite {
    description: String,
    tests: List[TestCase]
}


-- A case once its suite's pure tests have run: a pure test's result, or an
-- impure test still to run.
private union Started:
    Finished(String, Bool)
    Waiting(String, () -> Bool)


private pure func start(entry: TestCase) -> Started:
    match entry:
        PureTest(name, run): Finished(name, run())
        ImpureTest(name, run): Waiting(name, run)
```

and `run_suite_with`'s loop (`test.brp:45`) becomes:

```blorp
    -- The pure tests run first, at once. The impure ones run here, in the
    -- suite's order, so what each prints comes just before its line.
    started: List[Started] = suite.tests.parallel(pure func(entries): entries.map(start))
    var passed: Int = 0
    var failed: Int = 0

    for entry in started:
        (name, result) = match entry:
            Finished(name, result): (name, result)
            Waiting(name, run): (name, run())

        match result:
            ...
```

- **`Started`, not a zip:** mapping the cases to `Option[Bool]` and zipping
  with `suite.tests` relies on the two lists keeping one length; `Started`
  carries each case through the map, so there is one list.
- **The name in each variant:** a case is exactly one variant, so its name
  is stored once.
- **Not `Pure` and `Impure`:** the 7 test files that import the compiler's
  `Purity(Pure, Impure)` could not import them too (`p04e`).
- **No lint** for an `ImpureTest` of a pure function (`p04a`): running a
  heavy case alone is a reason to write one.

A real suite, `test/test_common/test_syntax/test_parse/test_int_comparisons.brp`,
whose first test is impure only to print its failure:

```blorp
import:
    test: TestSuite
...
    tests = [
        (
            "int.less_than accepts an ordinary comparison declaration",
            test_less_than_label_is_accepted_with_its_span
        ),
        (
            "constructor arguments do not configure Bool tags",
            test_constructor_arguments_after_the_label_are_rejected
        )
    ]
```

After:

```blorp
import:
    test: TestCase(PureTest, ImpureTest), TestSuite
...
    tests = [
        ImpureTest(
            "int.less_than accepts an ordinary comparison declaration",
            test_less_than_label_is_accepted_with_its_span
        ),
        PureTest(
            "constructor arguments do not configure Bool tags",
            test_constructor_arguments_after_the_label_are_rejected
        )
    ]
```

**Mistakes.** Each is rejected at the callback; the first two, the usual
slips, need better words (D14):

```text
p04b, an impure function in PureTest. Today:
error: a pure callable type requires a pure function
help: pass a pure function, or make the expected callable type impure
Wanted:
error: PureTest needs a pure callback, but 'test_x' is impure
help: if it has side effects (printing, files, clock), wrap it in ImpureTest("name", test_x); otherwise mark it 'pure func'

p04c, a lambda without `pure`. Today:
error: pure callback requires a pure lambda
help: write 'pure func' if the body is pure (purity is never inferred), or use a for loop for impure work
Wanted:
error: PureTest needs a 'pure func' lambda
help: write 'pure func: ...' if the body is pure, or use ImpureTest("name", func: ...) if it is not

p04d, today's tuple:
error: list elements must have one type: element 1 is (String, pure () -> Bool), the expected List holds TestCase
help: give every element the type TestCase
```

The checker cannot word these today. Calls carry a `CallbackOwner`
(`check/callables.brp:91`), which already words a library callback as
"map needs a pure function: x is impure" (`check/render.brp:1726`), but a
constructor's arguments enter as plain expressions
(`check/expressions.brp:3142`), and a lambda is admitted without its owner
(`:2475`, `:6351`). The change is bounded: constructor fields get an owner
and enter as callables, as call arguments do (`:1336`), and lambda
admission receives the owner. Naming `ImpureTest` needs one more rule: the
union's variant whose fields differ only in the callback's purity. The
floor, if not: the docstring above, and a README table from each error to
its fix.

**Output and order.** A suite prints the same lines in the same order. Its
pure tests run between the header and the first case line, so a slow one
shows as a pause after the header; an impure test runs when the loop reaches
it, so its output comes just before its line (`p04a`). A pure test cannot
print: `print` and `allow Console:` are rejected in it (`p05a`, `p05b`).
`debug.log` is pure: its lines reach stderr before the suite's, in no fixed
order (`p05c`: first, second, third, fourth in one run; fourth first in the
next). When a pure case crashes, the suite's earlier lines are lost: on a
terminal, today's runner printed the passing cases before the stack
overflow, and the spike's only the header (`p05d`, `p05e`). Written to a
file, buffered as the driver's pipe is, both lost every line. The
landing's README says all three.

**Failure detail.** 247 of the component suites' 865 impure test
functions grant only `Console`, to print a failure. Their 244 timed cases
take 3.9 s (`tools/console_only_time.py`), so their cost is parallelism
forgone and a false sign that they touch the world, not time. The README
should show a pure test returning `Bool`, with `debug.log` for detail that
names its case, since it is unordered.

**Nesting and threads.** A pure test may run its own `parallel`: output and
allocation counts are the same at `BLORP_THREADS` 1, 4 and unset (`p06`).
Four copies of the formatter's program, the heaviest `parallel` user (T5a),
ran at once, alternating the default pool with `BLORP_THREADS=3` each
(`spike/oversubscribe/`, load 10 to 57):

| Pool per copy | Round 1 | Round 2 | Round 3 |
| --- | ---: | ---: | ---: |
| One thread per core, 10 | 34.3 s | 43.3 s | 39.9 s |
| 3 threads | 43.7 s | 52.5 s | 43.4 s |

The capped pools lost every round; idle pool threads sleep after 64 spins
(`blorp_join_idle`, `join.brp`). So the driver sets no `BLORP_THREADS`.

**API surface.** New: `TestCase`, `PureTest`, `ImpureTest`, and
`TestSuite.tests: List[TestCase]`. The rest stays, `run_suite_with`
included, so the compiler's test entry (`prepare_test_entry`), which calls
it by name, does not change. No serial mode: `BLORP_THREADS=1` runs every
map in order, and a test that times itself needs `Clock`, so it is impure.

**Migration,** on the spike's scratch branch:

- 386 test files, 333 of them `TESTS` suites. The script
  (`tools/test_cases.py`) counted 4,757 cases in `tests = [...]` lists:
  2,781 pure and 1,976 impure (869 named functions, 1,107 lambdas).
- It rewrote those and their imports from each callback's declaration,
  then 419 cases built in functions and 44 `(String, () -> Bool)` types,
  among them the shards' (`selection.brp:349`). By hand: 3 driver files and
  5 suites in two tests' Strings.
- Docs: `README.md`'s "Tests", and `standard_library/README.md`'s module
  table and "Test registration".

**Measurements,** on this Mac with other sessions' load. Each base program
alone, a case's time the gap before its line (`spike/stamped-base/`, load
10 to 11; the 3,642 component cases that ran):

| Cases | Count | Time |
| --- | ---: | ---: |
| Pure | 2,775 | 7.2 s |
| Impure | 867 | 64.9 s |
| The formatter's corpus count lines | | 15.7 s |

The impure time is in tests that load a program, which reads the library
from disk: the checker's 30.3 s, the LSP's 12.5 s, ownership's 10.0 s.

The spike's programs, diagnostics build, alternating, 3 rounds
(`spike/programs/timing.txt`), same lines and one more allocation per suite:

| Program | Base | Spike | Load |
| --- | --- | --- | --- |
| Checker, 927 cases | 26.9, 24.4, 21.8 s | 24.9, 25.8, 20.1 s | 5.2 to 11.5 |
| Formatter, 94 cases | 17.4, 15.2, 13.3 s | 16.1, 15.1, 13.0 s | 4.9 to 9.8 |

`make -C blorp test-target-components`, alternating, each run building every
program, each passing 3,668 lines (`spike/make/`):

| Shards | Base | Spike | Load |
| --- | --- | --- | --- |
| 4 | 92.5, 107.0, 95.8 s | 118.0, 102.9, 95.2, 167.7 s | 4.0 to 16.5 |
| 1 | 176.5, 226.1, 204.7, 187.6 s | 150.6, 150.6, 171.2, 174.8 s | 3.0 to 7.5 |

Measured alone, the parts do not differ: every program's run (`spike/all/`,
same output), 54.1 and 58.1 s against 57.1 and 54.6 s; every compile and
link (`spike/build/`), 79.1 against 79.0 s. The spike's lead at one shard is
unexplained: a stamped pair puts 10 of its 13 s in the driver's build and
the first group's, which T5b does not change, so I read it as load and the
first-run check of new binaries (D4). Peak heap: every program within
0.4 MB of the base's, except the formatter's, which follows its T5a schedule.

So T5b alone saves about 1 s of `make test`: the slowest shard holds the
checker's program, 31.4 s of cases of which 1.1 s are pure
(`spike/stamped-base/split.txt`). The time is in impure tests (D16).

**Cost ceilings.** `test.brp` at most 130 lines (95 today, the spike's
126); tests at most +1,600 lines net (the spike's +1,530); a program's run
at most one more allocation per suite, and its compile +0.1% (the
checker's: 19,307,358 to 19,318,447, +0.06%). `self-compile-cost` should not
move, since the compiler embeds `test.brp` only as text; the landing
measures it.

**Landing, if D12 approves.** One commit (rule 14, no shim): `test.brp`,
every suite, the driver and both READMEs, after D14's change or with its
floor. Tests: a `test_entry` fixture mixing both kinds, its impure case
printing, with its exact output in `test_compile/control.brp`; must-fail
fixtures for `p04b` and `p04c` with their messages. Gate: `make -C blorp
test`.

**Decisions for Keith.**

- **D12. T5b as designed:** (a), migrating every suite in one landing, once
  D14 is settled: now, for users' pure tests and readers who see which
  tests touch the world; with T5c (D16), when it saves time here; or not
  at all. Recommendation: with T5c; alone it saves about 1 s for 386
  changed files.
- **D13. The names** `TestCase`, `PureTest` and `ImpureTest`.
  Recommendation: keep them; they state the contract and echo `pure`. The
  ergonomics review weighed `Parallel` and `Serial`, which describe the
  effect instead.
- **D14. The helps for a callback in a constructor,** above, as a checker
  change before T5b. Recommendation: yes, with the rule that names
  `ImpureTest`. If declined, T5b lands with the floor.
- **D15. Overloading by purity,** so that one `test` chooses the variant.
  Recommendation: defer; it is a language feature, and only this API needs
  it.
- **D16. T5c, a candidate:** make the tests that load programs pure, so T5b
  runs their 64.9 s at once. `load_program_with_sources` reads the working
  directory and the disk; loading from given sources and the embedded
  library instead is a loader change. Recommendation: a spike on the
  checker's program.

**Keith, 2026-12-10: D12 to D16 approved as recommended.**

#### D14 results

Today's words and the new ones, for `Job.Quick("noisy", ...)` where `Quick`
takes `pure () -> Bool` and `Slow` takes the same payload with `() -> Bool`:

```text
named function. Before:
error: a pure callable type requires a pure function
help: pass a pure function, or make the expected callable type impure
After:
error: Quick needs a pure function: noisy is impure
help: if noisy has side effects (printing, files, clock), use Slow(...) instead; otherwise mark it 'pure func'

lambda. Before:
error: pure callback requires a pure lambda
help: write 'pure func' if the body is pure (purity is never inferred), or use a for loop for impure work
After:
error: Quick needs a pure lambda
help: write 'pure func' if the body is pure (purity is never inferred), or use Slow(...) if it is not
```

With no unique sibling the function help is today's `PURE_CALLABLE_HELP`,
whoever declares the union, and the lambda help is the first clause alone. The message follows the library-callback shape ("map needs a
pure function: x is impure") rather than the design's "Wanted" lines, so one
concept has one phrasing. Calls, and constructors used as values, keep their
words; only a constructor's own arguments changed.

The owner is `VariantFieldCallee(VariantCallback)`; the sibling is computed in
check from the declared field types (`impure_sibling`, `constructors.brp`),
because the renderer holds only parsed declarations, whose field types are
spellings. A fixed union cannot hold an `Option`, so `ImpureSibling` is a
two-case fixed union.

**Cost.** Production `blorp/src`: +220 -16 lines (+204 net); tests +254
(`test_call_diagnostics.brp` +199, `test_private_variants.brp` +55). The
ceilings were +90 and +150, so the change stopped for a growth audit. The
coordinator corrected them under the standing delegation (AGENTS.md):
production 90 to 210, tests 150 to 160, because the estimate missed the owner
threaded through the constructor-argument work and the sibling computed at
check time, since the renderer holds only spellings. The audit cut the
read-only-module branch of the help (untested; no library union can reach it;
a callable field renders `PURE_CALLABLE_HELP` whoever owns the declaration),
26 lines. The review then added sibling visibility and two more cases, a
routine correction: tests 160 to 260 (production stays inside 210). The
sibling counts only variants the caller's module can construct, by
`visible_variants` and `is_foreign_private_create`, the rules constructor
resolution uses; a `private_create` or hidden variant is never named. A
mutant without that filter fails both visibility tests.
`self-compile-cost` rows, `6d6dac887` to the final commit, `--rounds 5`, fixed
input: allocations 16,384,061 to 16,384,082 (+0.0001%); instructions
17,943,224,840 to 17,939,839,226 (-0.019%); C identical. Own source, reported
and not held: allocations +0.19%, instructions +0.14%.

**Rough edges.** Messages use bare variant names, matching how `PureTest(...)`
is written under an expected type; a generic field instantiated to a pure
callable is not covered.

**Mutants.** The sibling rule returning none failed the two sibling tests; the
owner falling back to `UndeclaredCallee` failed all six.

#### T5c spike results

On 2026-12-10 Keith approved T5b only together with T5c (D12), and a spike
for T5c (D16). The spike made the checker program's tests that load a
program pure, with a generated copy of the loader over `EmbeddedLibrary`,
and ran them under T5b's runner. Its evidence is in
`build/candidates-2026-12-10/t5c/` of the main checkout, called T5C below.

The checker program's impure cases before the spike (`T5C/inventory.txt`):

| Kind | Cases | Time |
| --- | ---: | ---: |
| Loads a program from source text | 156 | 24.7 s |
| Only prints (`Console`) | 200 | 1.6 s |
| Reads fixture files | 27 | 2.8 s |
| Other | 7 | 1.2 s |

After the spike, 246 impure cases were left, 24 of them loading programs
(3.8 s; `T5C/inventory-after.txt`). The checker program as a diagnostics
build, alternating, three rounds, each run passing the same 927 lines
(`T5C/programs/timing.txt`):

| Program | Rounds | Peak heap | Allocations |
| --- | --- | ---: | ---: |
| Base | 24.15, 23.01, 20.88 s | 11.3 MB | 20,025,680 |
| T5b alone | 23.37, 21.96, 21.04 s | 11.9 MB | 20,035,690 |
| Spike | 12.47, 12.07, 13.89 s | 15.9 to 20.0 MB | 20,044,183 |

Four copies at once, as the shards run them, took 50.0 and 32.9 s for base
and 25.6 and 22.5 s for the spike (`T5C/concurrent4.txt`). A load from the
embedded library took 58 ms against 53 ms from disk; the time is lexing and
parsing the library (`T5C/probe-load-cost.txt`).

**What it would save.** A model, not a measurement: a longest-first schedule
of `stamped-base/split.txt`'s 28 program spans on 4 shards, with the
checker's span scaled by 12.8/22.7, moves the component phase's longest
shard from 31.4 s to about 19 s. The LSP's and ownership's programs, with
12.5 s and 10.0 s of impure cases, follow the same pattern; the formatter's
program, 16.6 s, then bounds the phase at about 17 to 19 s.

The spike cannot land. Its loader, `load_embedded.brp` (`T5C/patches/`), is
a 1,559-line copy of `load.brp`. It skips the stem ambiguity check and
treats `<standard library>/` as an absolute path.

#### T5c design

Written on 2026-12-10 from a compiled prototype, and revised the same day
after its soundness review. The prototype is two scratch commits, exported
as `T5C/design/0001-*.patch` (the loader and its tests) and `0002-*.patch`
(one suite moved onto it); the first version's are in `T5C/design/first/`.
Their logs, probes and scripts are in `T5C/design/`. Three decisions are
for Keith: D17 to D19.

**Problem.** A test that loads a program cannot be pure, so T5b cannot run
it in parallel, and these tests hold the time (D16).
`load_program_with_sources` (`load.brp:1510`) asks the environment for the
working directory, and the traversal below it asks the disk in four places:

- `stem_is_ambiguous` (`:622`), `library_has_name` (`:651`) and
  `package_src_directory` (`:673`) call `entry_kind`;
- `read_override_or_disk` (`:962`) calls `read_text`.

All four sit under the recursive chain from `load_queue` (`:1287`) through
`load_module`, `link_module`, `resolve_imports`, `import_path` and
`join_parts`, so no pure function can call into it. A probe
(`T5C/design/probes/impure.brp`):

```blorp
pure func accepts(source: String) -> Bool:
    sources: List[SourceFile] = [{ path = ROOT, contents = source }]

    load_program_with_sources(ROOT, LibraryDirectory("blorp/standard_library"), NoPackages, sources, None)
        .is_ok()
```

```text
build/t5c-probe/impure.brp:14:5: error: pure functions cannot call impure functions
help: mark the callee pure, or remove pure from the caller (and from the trait method it implements, if the trait is yours)
```

**Proposed solution.** The traversal becomes one pure core. Where it needs
a fact about the disk, it stops and returns the question. A shell answers
it and resumes the core, in a loop, until the load finishes. Two shells
answer the same questions: one from the disk, behind today's entries, and
one from the caller's sources, behind a new pure entry.

- **Restarting, not suspending.** An import that reaches a path the load
  has not asked about stops with that question. Once answered, the same
  import is resolved again from its first part, with the answer known. This
  is Bazel Skyframe's restart, the restarting scheduler of "Build Systems à
  la Carte". The checkpoint is the `ImportCursor` at that import, which the
  loader already threads. The repository's precedent is the LSP server's
  pure `Step` and impure `perform` (`src/lsp/lsp_command.brp`), the shape of
  Elm's commands.
- **Rejected: suspending with continuations.** Each question would capture
  a closure, and the core would read inside out.
- **Rejected: gathering the facts first.** Which paths an import needs
  depends on earlier answers. Stem ambiguity asks about a folder only when
  the file beside it is a module, and a package import depends on whether
  `src/` exists. A gathering pass would repeat resolution's logic.
- **Rejected: passing the answering functions into the core.** A pure core
  cannot call an impure function, and one core cannot be pure for memory
  and impure for disk without overloading by purity, which D15 leaves out.
- **Facts cannot drift.** The core reads every disk fact through
  `entry_at`: when the table has no fact for a path, that missing fact is
  itself the question. Only `answer_entry` writes the table, at the path of
  the question it answers. An answer goes back inside its question record,
  so a caller cannot give the text of another module, or a fact for another
  path.
- **The facts table is a cache, and D17 asks to approve it.**
  `blorp/AGENTS.md` (design principle 6): "Add a table or cache only for a
  measured repeated query, with its complete key, lifetime and cost
  measured against the simpler alternative." Its key is the normalized
  `Path`, the identity the loader already gives modules. It lives for one
  load. The simpler alternative keeps each import's facts for that import
  alone, which is how today's loader sees the disk. Compiling the compiler,
  that asks 2,092 entry questions, each restarting its import; the table
  asks 280 (`T5C/design/review/question-counts.txt`).
- **The shells loop,** so the stack does not grow with the number of
  questions. Within one answer the core still recurses: through one
  module's imports, and through a run of embedded modules, which the
  embedded copies bound. Today's `load_queue` recurses once per module: at
  `-O2` it loads 30,120 modules and overflows at 60,220. The prototype's
  first shells recursed once per question and overflowed at 30,120. The
  loop loads 60,220 (Measured effect).
- **What a load from memory sees (D18): exactly the sources given.**
  - A file is there when a source has its path. A folder is there when a
    source lies below it, as with the embedded copies today. The entry
    builds its `MemoryDisk` once: the files by path, and the set of folders
    above them. Stem ambiguity is decided from the sources, not skipped.
  - A source that another source lies below, such as `a` beside `a/b.brp`,
    would be a file and a folder at once, which no disk can be. The memory
    entry refuses it when it builds its disk. The disk entry's overrides
    accept it, since there the disk answers what is a folder.
  - A module the caller did not give is not unreadable: the memory shell
    answers `NotSupplied`, and the core says which module is missing and,
    for a library module, to give the library's files or load with
    `EmbeddedLibrary`. The answer's type carries this, not a flag in the
    state.
  - A `LibraryDirectory(root)` or `PackagesDirectory(root)` holds the
    sources written below `root`. `EmbeddedLibrary` and `EmbeddedPackages`
    read their embedded copies, as in every load.
  - Relative paths are below the fixed working directory `/virtual`. It is
    absolute, as a process's is, so no user module falls under the embedded
    roots' relative names, and it names no real directory.
  - A test that wants the library at `blorp/standard_library` gets its
    files from `test/support/library_sources.brp`, with the files it
    replaces and the files it adds in separate lists. A replacement that
    names no library file, an addition that names one, and an unreadable
    embedded library are errors.
  - Rejected: (b), mounting the embedded library under a directory
    library's root inside the entry. Every load from memory would then mix
    the caller's sources with files it never gave, and a misspelled
    replacement would read the library's own copy and pass. That is an
    automatic fallback, which `blorp/AGENTS.md` reserves for approval. (a)
    keeps the loader reading only what it is given, and its helper refuses
    a misspelled path in either list.
- **Phase.** All of this is loading (`AGENTS.md`, rule 8). Nothing after
  `load` changes, and the loaded program is the same value.

**Code.** The facts and the questions, new in `load.brp`:

```blorp
-- Why an import has no file yet: the import is refused, or the load has not
-- asked the disk what is at a path the import passes through.
private union PathStop:
    Refused(Diagnostic)
    Unasked(Path)


-- What `entry_kind` reported at `path`, once the load has asked; until then,
-- the question. Every disk fact import resolution reads comes through here,
-- so it can neither read a fact the load never asked for nor skip asking.
private pure func entry_at(
    entries: Dict[Path, Option[EntryKind]],
    path: Path
) -> Result[Option[EntryKind], PathStop]:
    match entries.get(path):
        Some(kind): Ok(kind)
        None: Err(Unasked(path))


-- A load in progress: finished, or stopped on a question about the disk. Only
-- the load asks, and each answer goes back with the question it answers, so a
-- caller can supply no fact the load did not ask for, and of no other kind.
private union LoadStep:
    Finished(Result[LoadedProgram, LoadFailure])
    NeedsText(TextQuestion)
    NeedsEntry(EntryQuestion)


private record TextQuestion {
    state: LoadState,
    module: RequestedModule
}


private record EntryQuestion {
    cursor: ImportCursor,
    path: Path
}


-- Why a module the load asked for has no text: reading it failed, or a load
-- from memory was not given it.
private union MissingText:
    ReadFailed(ReadError)
    NotSupplied
```

`LoadState` (`:1019`) loses `overrides`, which only the disk shell reads,
and gains the table and what to do when the queue is empty, which was
`load_input`'s tail and `load_test_entry`'s:

```blorp
private record LoadState {
    layout: LibraryLayout,
    -- What `entry_kind` reported at each path an import has passed through.
    -- The load asks about a path once, the first time an import needs it.
    entries: Dict[Path, Option[EntryKind]],
    queue_end: QueueEnd,
    ...
}


private union QueueEnd:
    SealProgram
    QueueTestEntry(List[RequestedModule])
    JoinTestSuites(List[RequestedModule], ModuleId)
```

`ImportCursor` (`:1033`) held copies of the layout, the requests, and the
parsed module's names and imports. It now holds the state and the parsed
module, so the requests have one home while an import waits:

```blorp
private record ImportCursor {
    state: LoadState,
    importer: RequestedModule,
    parsed: ParsedModule,
    targets: List[ModuleId]
}
```

A leaf before, `stem_is_ambiguous` at `load.brp:633`:

```blorp
                    match module_file(stem):
                        Ok(file):
                            match file.entry_kind():
                                Ok(Some(File)):
                                    match stem.entry_kind():
                                        Ok(Some(Directory)): True
                                        _: False
                                _:
                                    False
                        Err(_):
                            False
```

After, now pure. It still asks about the folder only when the file is a
module:

```blorp
                    match entries.module_file_entry(stem):
                        Ok(Some(File)): entries.folder_at(stem)
                        Ok(_): Ok(False)
                        Err(stop): Err(stop)
```

The chain above it, `join_parts` through `import_path`, becomes pure and
returns `Result[_, PathStop]`, each diagnostic wrapped in `Refused`. The
traversal before (`:1287`):

```blorp
private func load_queue(state: LoadState) -> Result[LoadState, LoadFailure]:
    match state.requests.get(state.modules.length()):
        None:
            Ok(state)
        Some(current):
            match state.load_module(current):
                Ok(next): next.load_queue()
                Err(error): Err(error)
```

After. A module on disk stops the load, while the embedded copies are read
in place:

```blorp
private pure func load_queue(state: LoadState) -> LoadStep:
    match state.requests.get(state.modules.length()):
        Some(current):
            match module_store(state.layout, current.role, current.path):
                Ok(DiskFile):
                    NeedsText({ state = state, module = current })
                Ok(EmbeddedLibraryFile(relative)):
                    state.load_embedded(current, embedded_library_file(relative))
                ...
        None:
            match state.queue_end:
                SealProgram: Finished(state.sealed())
                ...
```

`link_module` now resolves a parsed module's imports, adds it to the
assembly and loads the next, the work of today's `resolve_imports` and the
end of its `link_module`. It turns a stop into the question:

```blorp
                Err(Unasked(path)):
                    NeedsEntry({ cursor = cursor, path = path })
                Err(Refused(error)):
                    state.failed(error)
```

An answer resumes it:

```blorp
-- What `entry_kind` reported at the path the load asked about. An entry that
-- could not be examined is neither a module nor a folder, as when nothing is
-- there.
private pure func answer_entry(
    question: EntryQuestion,
    reported: Result[Option[EntryKind], EntryError]
) -> LoadStep:
    kind: Option[EntryKind] = match reported:
        Ok(present): present
        Err(_): None

    link_module(question.cursor.with_entry(question.path, kind))
```

`with_entry` is a function of its own so that the question is released
before the cursor is updated. The update then happens in place, and the
table is not copied once per answer (Risks). A text question has two
answers, `answer_text(question, contents)` and `answer_missing(question,
reason)`, so the text itself is never wrapped again on its way in.

The disk shell; the memory shell is the same loop over `answered_from_memory`:

```blorp
private func load_from_disk(
    first: LoadStep,
    overrides: SourceOverrides
) -> Result[LoadedProgram, LoadFailure]:
    var step = first

    while step.waits():
        step = step.answered_from_disk(overrides)

    step.outcome()


private func answered_from_disk(step: LoadStep, overrides: SourceOverrides) -> LoadStep:
    match step:
        Finished(result):
            Finished(result)
        NeedsText(question):
            match question.module.path.text_on_disk(overrides):
                Ok(contents): question.answer_text(contents)
                Err(error): question.answer_missing(ReadFailed(error))
        NeedsEntry(question):
            question.answer_entry(question.path.entry_kind())
```

`outcome` reports a step that still waits as an internal error. The loop
cannot reach it, but a loop over a step needs an arm for one that is not
finished, and that arm fails loudly. The memory shell answers from its
disk:

```blorp
-- The disk of a load from memory: the caller's files by normalized absolute
-- path, and every folder above one of them. Only `memory_disk` builds one, and
-- it refuses a file that is also a folder, which no disk can hold.
private record MemoryDisk {
    files: Dict[Path, String],
    folders: Set[Path]
}


        NeedsText(question):
            match disk.files.get(question.module.path):
                Some(contents): question.answer_text(contents)
                None: question.answer_missing(NotSupplied)
        NeedsEntry(question):
            kind: Option[EntryKind] = if disk.files.contains(question.path):
                Some(File)
            else if disk.folders.contains(question.path):
                Some(Directory)
            else:
                None

            question.answer_entry(Ok(kind))
```

The entries keep their signatures. `load_program_with_sources` before
(`:1525`):

```blorp
    match root_path.load_input(
        root,
        library,
        packages,
        ApplicationInput,
        directory,
        overrides,
        completion_hole
    ):
        Ok(loaded): Ok(loaded)
        Err(error): Err(LoadingFailed(error))
```

After; `start_load` is `load_input`'s pure prefix:

```blorp
    state: LoadState ?= root_path
        .start_load(root, library, packages, ApplicationInput, directory, completion_hole)
        .map_err(LoadingFailed)

    state
        .load_queue()
        .load_from_disk(overrides)
        .map_err(LoadingFailed)
```

`load_program` and `load_test_program` change the same way. The pure entry
is new:

```blorp
private MEMORY_WORKING_DIRECTORY: String = "/virtual"


-- Loads `root_path` as `load_program_with_sources` does, but reads neither the
-- disk nor the environment: relative paths are below MEMORY_WORKING_DIRECTORY,
-- and the disk holds exactly `sources`. A library or packages directory holds
-- only the sources written below it; the embedded copies read as in any load.
pure func load_program_from_sources(
    root_path: String,
    library: LibrarySource,
    packages: PackagesSource,
    sources: List[SourceFile],
    completion_hole: Option[CompletionHole]
) -> Result[LoadedProgram, SourceLoadFailure]:
    root ?= written_path(root_path)
    directory ?= MEMORY_WORKING_DIRECTORY.to_path().map_err(...)
    disk ?= directory.memory_disk(sources)

    state: LoadState ?= root_path
        .start_load(root, library, packages, ApplicationInput, directory, completion_hole)
        .map_err(LoadingFailed)

    state
        .load_queue()
        .load_from_memory(disk)
        .map_err(LoadingFailed)
```

**A migrated test,** `test_check/test_concurrent_blocks.brp`, as the
second scratch commit has it. Before:

```blorp
private func diagnose(source: String, library: List[SourceFile]) -> Result[Void, Diagnostics]:
    sources: List[SourceFile] = [{ path = ROOT, contents = source }].concat(library)

    match load_program_with_sources(ROOT, LibraryDirectory(LIBRARY), NoPackages, sources, None):
        ...


func test_a_block_in_a_pure_function_is_accepted() -> Bool:
    allow FileRead, Environment:
        source: String =
            |pure func both(values: List[Int]) -> Int:
            ...
        accepts(source)
```

After. The test's own library module is added beside the library's files:

```blorp
private pure func diagnose(source: String, added: List[SourceFile]) -> Result[Void, Diagnostics]:
    library: List[SourceFile] ?= library_sources(LIBRARY, [], added).map_err(broken_test)
    sources: List[SourceFile] = [{ path = ROOT, contents = source }].concat(library)

    match load_program_from_sources(ROOT, LibraryDirectory(LIBRARY), NoPackages, sources, None):
        ...


pure func test_a_block_in_a_pure_function_is_accepted() -> Bool:
    source: String =
        |pure func both(values: List[Int]) -> Int:
        ...
    accepts(source)
```

with the support module's entry:

```blorp
---
The embedded library's files below `root`, as `make test` reads them from
`blorp/standard_library`, with each of `replacing` in place of the library file
at its path and each of `adding` beside them. ...
---
pure func library_sources(
    root: String,
    replacing: List[SourceFile],
    adding: List[SourceFile]
) -> Result[List[SourceFile], String]:
```

In landing 2 the suites share one `diagnose` and one `accepts` from
`test/support/`, in place of the copies each suite carries today.
`marked_rejection.brp`, `variant_inputs.brp` and `library_rejection.brp`
then return `Bool` and report detail with `debug.log`, as T5b's "Failure
detail" describes.

**Which tests stay impure.**

- Tests that read fixture files: 27 cases in the checker's program, 2.8 s.
- `test_load`'s disk suites, which test the disk shell.
- `test_debug_builtins`, whose library is a fixture directory.
- Test programs (`load_test_program`, `test_grouped_suites`, 3 cases). No
  pure entry is proposed for them.
- Every other loading test can move, those with a `PackagesDirectory`
  included. The spike stopped at 12 suites.

**Measured effect,** the reviewed prototype `731b5983a` against `main`
`6d6dac887` (`T5C/design/review/`; the first version's are in
`T5C/design/logs/`):

| Measure | Base | Prototype | Change |
| --- | ---: | ---: | ---: |
| Self-compile allocations, fixed input | 16,384,061 | 16,385,987 | +0.012% |
| Self-compile instructions, fixed input, median of 3 | 17,884,419,602 | 17,856,189,462 | −0.16% |
| Self-compile allocations, own source | 16,384,061 | 16,431,986 | +0.29% |
| One disk load's allocations (probe) | 31,522 | 31,685 | +0.52% |
| One memory load's, library as sources | 31,522 (disk) | 32,129 | +1.93% |
| Compile allocations, 21 modules through folders | 61,971 | 62,633 | +1.07% |
| Compile allocations, 57 modules through folders | 74,471 | 76,005 | +2.06% |
| Entry questions compiling the compiler | 2,092 calls | 280 | 7.5 times fewer |
| Largest program loaded, `-O2` | 30,120 modules | 60,220 | 60,220 tried |
| Largest program loaded, `-O0` | under 30,120 | 60,220 | 60,220 tried |
| `load.brp` lines | 1,688 | 2,023 | +335 |

The own-source row compiles each side's own source, so it includes the new
lines and `set.brp`, which `load.brp` now imports; it is reported, not
held. The fixed-input C is identical.

- **Production lines:** +184 for the core and +151 for the pure entry, its
  shell and its disk (`tools/line_split.py`). The review added 52 to the
  core: the loop, the two text answers and the typed missing text.
- **Test lines:** +288 in the prototype: `test_memory_load.brp` (268, new),
  `test_embedded_library.brp` (+19) and the driver's list (+1).
- **Unchanged behaviour:** every component suite passes, 3,673 cases
  against base's 3,668 and the five new. The base and prototype compilers
  give byte-identical C and diagnostics on 2,643 jobs, listed in the
  acceptance criteria (`T5C/design/review/c-identity/`).
- **The demonstration:** `test_concurrent_blocks.brp`, loading from memory,
  prints the same 33 lines as base. Its 13 accepting cases become pure; the
  20 rejections stay impure only because `rejects_marked` prints. The
  checker's program makes 391 loads, counted with a `debug.log` in
  `start_load` (`T5C/design/review/check-load-count.log`).

**Cost ceilings,** from the compiled prototype, which already holds the
review's changes:

- **Landing 1.** `load.brp` at most +350 production lines (the prototype's
  +335). Tests at most +480 lines: the prototype's +288,
  `library_sources.brp` (54), and about 120 for the cases and the e2e
  fixture listed under Testing. `self-compile-cost`, fixed input:
  allocations within +0.05%, instructions not above base. The probe's disk
  load within +0.6% allocations, its memory load within +2.0% of base's
  disk load. The e2e fixture's ceiling is its measured compile allocations
  plus 0.05%: on the 21-module program that is 62,665, which the first
  version's copies (62,874) exceed.
- **Landing 2.** The checker's program at most +1.5% allocations over base's
  20,025,680. If all 391 loads came from memory, each costing 607 more than
  base's disk load, that is +1.19%; the margin is for programs larger than
  the probe's. Its peak heap at most 24 MB: base's is 11.3 MB, the spike's
  runs reached 20.0 MB with T5b's runner holding several loads at once, and
  a load from memory also holds its sources. Under 15 s in the spike's
  alternation, whose base takes 22.7 s.

**Risks and unknowns.**

- **Restarts repeat work.** An answered import is resolved again from its
  first part. With the question records, that is most of the disk load's
  extra allocations, about 27 per module on the 57-module program
  (`T5C/design/review/guard/results.txt`). Resuming mid-import would need a
  second checkpoint inside `join_parts`, which is not worth it at this cost.
- **Ownership is easy to lose.** The prototype's first version copied the
  cursor, the state and the whole table at every answer, and appended each
  source row to a copied list. That cost +0.0167% of a self-compile, which
  no self-compile ceiling would catch, so landing 1 adds the e2e allocation
  ceiling above. The review's version found it again: splitting the
  finishing arm out of `link_module` into a function that only read its
  cursor made `own` borrow it, and the load state was copied once per
  module. This is a rough edge in the compiler (`AGENTS.md`, rule 17):
  nothing says a parameter was inferred borrowed; only the allocation count
  moves. A bounded fix, for `own`: report, in a diagnostics mode, each
  record update compiled as a copy because the record came from a borrowed
  parameter.
- **The shells are the trust boundary.** A shell can still answer a
  question wrongly; the types stop it answering one that was not asked, or
  for another path. The differential test (Testing) loads the same files
  from disk and from memory.
- **Memory loads read the library from the generated module.**
  `blorp/AGENTS.md`'s Validation says tests "test the library on disk".
  After landing 2 the moved suites read `embedded_library.brp`, which
  `make -C blorp test` regenerates first and the freshness test checks.
  Landing 2 rewords that paragraph.

**Testing.** Landing 1's new suite,
`test/test_common/test_analysis/test_load/test_memory_load.brp`, does not
compile against today's loader, which has no pure entry. The prototype's
copy has five cases:

- a load from memory of every file below `test_load/library_inputs`
  renders the same rows, import targets and failures as the load from disk
  of each of the eight roots `test_nested_modules` loads, refusals
  included;
- a module in a folder loads from the given files;
- `tools` beside `tools/helper.brp` is refused, with its message;
- an import the caller did not give says it is "not among the given
  sources";
- a library not given points at its files or `EmbeddedLibrary`, not at
  `--library-root`.

The last three fail on the prototype's first version, which answered `tools`
as a file and called a missing module unreadable. Landing 1 adds cases for
`PackagesDirectory` from sources, a replaced library file, `library_sources`
refusing a misspelled replacement or addition, and the root below
`/virtual`. It also adds an e2e fixture,
`test_compile/fixtures/import/folders/`: a root importing four modules that
each import four more from a folder of their own, held to the compile
allocation ceiling above. `test_embedded_library` asserts that the root's
own import of `int64` names `<standard library>/int64.brp`; the prelude
also imports `int64`, so finding its row anywhere would not show that.

A broken shell is caught by the differential case: making the memory shell
answer no folders fails it alone, the four other cases still passing
(`T5C/design/review/mutant-folder-answer.log`). A broken disk shell fails
every e2e fixture and the C identity below.

The loop while working: `make -C blorp test-target-components
TARGET_COMPONENT_SOURCES=blorp/test/test_common/test_analysis/test_load/test_memory_load.brp`.
Then the `test_load` directory, the LSP and checker suites, and last
`make -C blorp test`.

**Acceptance criteria.** For landing 1:

1. `test_memory_load.brp` passes; it cannot compile against the base
   loader.
2. The C identity script (`T5C/design/tools/c-identity.sh BASE CANDIDATE`)
   reports no differing job: the compiler's source and every e2e fixture
   with the library on disk, embedded, and with `--packages-root
   blorp/packages`; the `test_entry` fixtures as test suites; `test_load`'s
   `library_inputs`; and every component group compiled as the driver
   compiles it. The prototype's run: 2,643 jobs, none differing.
3. `blorp/scripts/self-compile-cost 6d6dac887 CANDIDATE --rounds 3`:
   fixed-input C identical, and the ceilings above.
4. The depth probe (`T5C/design/tools/depth_probe.sh`) loads the
   30,120-module program at `-O2`. The prototype loads it, and the
   60,220-module one, at `-O2` and `-O0`.
5. The e2e fixture's compile allocations stay within its ceiling.
6. `make -C blorp test` passes.

For landing 2: the checker's program within its allocation and peak heap
ceilings, every case passing, under 15 s in the spike's alternation.

**Release strategy.**

1. **Landing 1, the core and the pure entry, proven unchanged.** `load.brp`
   as prototyped, `test/support/library_sources.brp`, the new suite, the
   e2e fixture, and `README.md`'s Load phase.
2. **Landing 2, T5b with the checker's program, per D12.** T5b's
   `TestCase` across every suite (one commit, rule 14), the checker's
   loading suites pure through the shared helpers, the three support
   modules returning `Bool`, and `blorp/AGENTS.md`'s Validation paragraph.
3. **Landing 3, the LSP's and ownership's programs:** 12.5 s and 10.0 s of
   impure cases, with the same pattern.

Each landing backs out alone. Landing 1 changes no caller, and the later
two change tests only.

**A separate candidate, not part of T5c:** build the foundation's
`ParsedAssembly` once per program. About 9 s of base's 156 loading cases
is lexing and parsing the same library files again. A test could load from
an assembly built once, but that is a second entry into the core, and it
only pays where loads stay serial. Measure it after landing 2.

**Decisions for Keith.**

- **D17. The loader restructure:** one pure core that stops on a typed
  question, and two shells that loop answering it, from the disk and from
  memory. This includes approving the per-load facts table as a cache.
  Today's entries keep their signatures and their output. Recommendation:
  yes. It is the only way found to make loading tests pure without a
  second loader. It costs +335 production lines, over the design brief's
  stop line of about 150 for the core (+184 here, after the review's loop
  shells and typed missing text), so the cost is part of this decision.
  It buys about 12 s off the component phase's longest shard (the model
  in "T5c spike results"), loads past 60,000 modules where today's loader
  overflows its stack, and a compile of the compiler that stats 7.5 times
  fewer paths.
- **D18. What a load from memory sees:** (a) exactly the sources given,
  with tests adding the library through `library_sources`; or (b) the
  embedded library mounted under a directory library's root by the entry
  itself. Recommendation: (a). (b) is an automatic fallback inside the
  loader, and a misspelled replacement would pass against the library's own
  file.
- **D19. The `ParsedAssembly` candidate:** spike it after landing 2, or
  drop it. Recommendation: measure after landing 2, since parallel pure
  tests may leave too little of its 9 s to matter.

#### D11a results

Each thread counts its allocations and bytes in a record of its own, made
at its first count and never freed, and adds its bytes to a shared total
once they move by more than 1 MiB either way. A thread's peak is that total
plus its own unfolded bytes, sampled when it grows, and the report takes the
highest. With one thread the peak is exact; with n it is within (n − 1) MiB,
above or below, since each other thread may hold up to 1 MiB unfolded either
way. n counts every thread that has allocated, blocking helpers and threads
that have ended included, since a record keeps its unfolded bytes. The report sums the records once every thread's counts happen before
it, as a join or a blocking job's completion orders them.

Measured on this Mac on 2026-12-10, with base `0ee60efc9` and the change on
it; the full record, the samples and the scripts are in
`build/candidates-2026-12-10/d11a/` of the main checkout (`record.txt`).

| Measure | Today | Per thread |
|---|---|---|
| Stage-2 diagnostic self-compile at `-O2`, 9 alternating rounds, load 2.1 to 2.2: instructions | 21.88 G | 21.78 G (−0.45%) |
| The same: cycles | 5.529 G | 5.524 G (−0.10%) |
| The same at `-O0`, 5 rounds, load about 4.3: instructions | 98.30 G | 96.23 G (−2.1%) |
| Parallel formatter test, 8 splits per thread, diagnostics, `-O0` | 24.1, 25.5, 23.4 s | 14.3, 13.6, 11.0 s |

- **Stage 2:** each side's compiler compiles `0ee60efc9`'s source, linked
  with the test compiler's flags, and compiles the same source again. The
  two C files differ only in the memory runtime's text. Both report 16,330,206
  allocations and a peak of 231,556,125 bytes in every run.
- **Out of line:** inlined into its about 7,000 callers, each allocation
  read the thread-local through macOS's `tlv_get_addr` call, +2.39%
  instructions, so `blorp_memory_allocate`, `resize` and `release` stay out
  of line, as the lock kept them. Sampling the peak only on growth saved
  0.11%.
- **Formatter:** medians 24.1 and 13.6 s, 56% of today's time, at load 4.8
  to 14.9; same output and 36,512,523 allocations and releases in every
  run. Peaks were 70.7 to 86.8 MB before and 68.5 to 85.1 MB after, the
  spread of the schedule, against a bound of 9 MiB for 10 threads.
- **Oracles:** three breaks of the fold each fail a test: never folding
  puts the pool case's peak below its bound, folding only growth puts it
  above, and folding every change makes the eight-thread peak case report
  800 bytes, not 100.
- **Not done:** folding a blocking helper's bytes when it retires would
  keep n to the threads alive; a long fiber program's helpers come and go,
  so its n, and its records, grow with them. Padding each record to a cache
  line was not measured: records are 40-byte `calloc`s, so two threads'
  may share a line.

### T6: emit the compiler's C as several files (decision D7)

The compiler's C is one 42.6 MB file, so the C compiler builds it on one core
however many the machine has. On this Mac the seed writes the C in 8.8 s and
the `-O2` compile takes 45.5 s, 84% of the build. The lanes' 124 and 186 s
above are the same two steps on mac-studio. Every lane builds it, and so does
every `make compiler`.

- **Proposal:** emit the program as several C files and a shared header, so
  Make compiles them at once and links the objects.
- **Hypothesis, for the spike to test:** if the files are of even size, four
  cores bring the C compile to about a quarter, plus the link. If this
  Mac's 84% holds on mac-studio, that would take the 186 s GCC build to
  about 70 s, which is about 115 s off the before-landing critical path.
- **Costs:**
  - It changes the emitter, which this plan's scope excludes, so it needs a
    plan of its own, with self-compile cost measurements.
  - Functions that are `static` today need external linkage across files.
  - The compiler loses inlining across files unless link-time optimization
    is on.
  - The seed qualification compares and hashes the compiler's C, so it would
    compare a set of files.
- **First step:** a spike that splits one copy of the compiler's C by hand
  and measures the parallel build and the compiler's speed, before any
  emitter work.
- **Spike results** (2026-12-10; the main checkout's
  `build/candidates-2026-12-10/t6-spike/`, with the splitter `split.py`).
  A script split the compiler's C at 7f582177c into a shared header, one
  unit for the objects with identity and N bodies of even size. All the
  builds below ran `-O2 -DBLORP_MEMORY_DIAGNOSTICS=1`, with the load average
  at 2.5 to 9, so the figures are ranges. Every binary compiled `main.brp`
  and a fixture to C identical to the single file's:

  | Build | Build wall | Self-compile of `main.brp` |
  |---|---|---|
  | this Mac, Clang, one file | 39 s | 1.44 to 1.51 s |
  | this Mac, Clang, 4 files | 8.3 s | 2.22 to 2.27 s |
  | this Mac, Clang, 8 files | 5.5 s | 2.37 to 2.39 s |
  | this Mac, Clang, 4 files, ThinLTO | 22 s (17 s of it the link) | 1.40 to 1.43 s |
  | Docker arm64, GCC, one file | 76 to 80 s | 4.5 s |
  | Docker arm64, GCC, 4 files | 20 to 22 s | 6.0 s |
  | Docker arm64, GCC, 4 files, `-flto=4` | 26 to 35 s | 4.3 s |
  | Docker arm64, GCC, one file, `-flto=auto` | 28 s | 4.3 s |

  - Split without link-time optimization, the compiler loses inlining
    across files and runs slower, which every fixture compile in a lane
    would pay: about 33% slower with GCC, and 47 to 66% with Clang on 4
    and 8 files. Inlining in the header did not pay for itself, because
    the time is a long tail across thousands of small helpers. Making the
    hottest helpers `static inline` recovered about a quarter of the loss
    (2.04 to 2.07 s) and built in 13 to 15 s. Making every function under
    500 bytes `static inline` recovered about three quarters (1.62 to
    1.70 s) and built in 26 to 33 s.
  - With ThinLTO, Clang keeps the compiler's speed, but the build falls only
    from 39 to 22 s, short of the halving that D7 asked for.
  - With GCC, 4 files with `-flto=4` keep the compiler's speed and build in
    26 to 35 s, a halving. But GCC parallelizes link-time optimization of
    the single file by itself: `-flto=auto` builds it in 28 s instead of 76
    to 80 s, as fast and with no change to the emitter. ThinLTO on Clang's
    single file took 76 s, so Clang has no such option.
  - The split needed every object with identity (static strings and lists,
    records, closure tables, the empty lists, runtime state) declared in the
    header and defined once, and every tentative definition made `extern`,
    since GCC and Linux Clang default to `-fno-common`.
- **Recommendation (D10):** no emitter plan. On Clang the split that keeps
  the compiler's speed misses the halving, and on GCC the single file
  with `-flto=auto` builds as fast as the split, with no emitter work.
  Instead, the GCC lanes build the test compiler with `-flto=auto`. The
  Makefile's `TEST_COMPILER_LTO_FLAGS`, empty by default and read from the
  environment, joins the test compiler's link, and `scripts/ci`'s `ci-job`
  sets it for a GCC job. On a T7 miss, that should take about 50 s off
  `linux-arm64-gcc`, the slowest before-landing lane, by the container's
  quiet figures; a loaded run measured 119 s against 36 s.

### T7: reuse the test compiler when its C is unchanged (decision D8)

- **Measured:** 85 of the 261 commits on `main` from 2026-11-26 to 7f582177c
  (33%) changed nothing under `blorp/src` or `blorp/standard_library`, nor
  `bootstrap.env` or the Makefile, so their compiler C was unchanged.
- **Proposal:** a cache, like T2's, of the linked test compiler and driver,
  kept on the CI host outside the jobs' containers. Its key is the exact
  bytes of their C and the toolchain's identity. A hit copies the binaries
  instead of compiling them; the seed still writes the C.
- **Saves:** on a hit, most of what each lane spends building the test
  compiler and the driver: 124 + 37 = 161 s with Clang, 186 + 58 = 244 s
  with GCC.
- **Costs:** a mechanism, and a cache volume that the jobs share. A hit is the
  same build by construction, as with T2, because the key is the input bytes.

#### T7 design

The two whole-program builds that a test lane repeats on every run are single
C compiler calls in `blorp/Makefile`: `link-test-compiler`, which compiles the
compiler's C, and the C step of `build-test-driver`. Both go through a new
script, `scripts/cached-link`, which does nothing unless a cache is named:

```make
# BLORP_LINK_CACHE and BLORP_LINK_TOOLCHAIN come from the environment; empty,
# the default, builds every time.
CACHED_LINK = scripts/cached-link "$(BLORP_LINK_CACHE)" "$(BLORP_LINK_TOOLCHAIN)"

link-test-compiler:
	@echo 'Link $(BLORP_TEST_COMPILER)'
	@cd .. && mkdir -p "$$(dirname "$(BLORP_TEST_COMPILER)")" \
		&& $(CACHED_LINK) "$(BLORP_COMPILER_C)" "$(BLORP_TEST_COMPILER)" -- \
			"$(BLORP_CC)" $(TEST_COMPILER_FLAGS) -DBLORP_MEMORY_DIAGNOSTICS=1 \
			"$(BLORP_COMPILER_C)" -o "$(BLORP_TEST_COMPILER)" $(TEST_COMPILER_LIBRARIES)
```

`build-test-driver` wraps its C step the same way, with the driver's C as the
source. With no cache, `scripts/cached-link` runs the command and nothing
else. With one, it works like this:

- **The key.** An entry's name is the SHA-256 of the toolchain's identity,
  the command's words and the source's SHA-256. The toolchain's identity
  stands for everything else the build reads, the C compiler and its headers
  and libraries, so `scripts/ci` passes its job image's Docker ID. The words
  hold the compiler's name, the flags and both paths. The source's own hash
  keeps its bytes from reading as words. Both sources include only system
  headers. A version in the entries' prefix, `cached-link-v1-`, changes when
  what the key covers does.
- **A hit** is an entry that is not empty and is executable. It is touched,
  which renews its age, copied in beside the output and renamed over it.
- **A miss** runs the command. A failed build stops there and stores
  nothing. A passing one is copied into a `mktemp` file in the cache, since
  two containers can run the same process ID, and renamed into place, so a
  reader never sees half an entry. Then the entries unused for a day are
  pruned.
- **A failure** to read or store an entry falls back to the build. A failure
  to store prints a line and passes.

`scripts/ci` keeps one cache folder on the machine that runs Docker,
`~/blorp-link-cache` (or `BLORP_CI_LINK_CACHE`), beside the seed store, and
creates it, there over ssh with `--host`. It mounts the folder read-write at
`/link-cache` into the test lanes and `tsan`, with `BLORP_LINK_CACHE` and
`BLORP_LINK_TOOLCHAIN` in their environment. The seed jobs and `bootstrap`
get neither. Because the toolchain is in the key, one folder serves every
image, and pruning covers all of it.

- **Probed:** on this Mac's Docker Desktop, the image's user `ci` (uid 1001)
  creates, renames and touches files in a host folder mounted this way, and a
  second container touches and copies them; the host sees them as its own
  user's.
- **The writable mount** weakens what CI_PLAN made of a job: a job can now
  change state that later jobs read. Its jobs are our own commits, and in
  them only `scripts/cached-link` names the folder, and writes a whole entry
  only after its own build passed. A stray deletion costs a miss, and an
  empty entry is not reused. The review's other option, a read-only mount
  with the host storing a passing job's binaries, would have to carry them
  to the Docker host when `scripts/ci` runs elsewhere, as the before-landing
  run does, and did not seem worth that. Deleting the folder clears any
  doubt and costs one rebuild per lane.
- **Size:** the test compiler is about 10.6 MB and the driver 28.8 MB on
  this Mac. Three toolchains (Clang and GCC on arm64, GCC on amd64) store at
  most six entries a landing, about 120 MB, when both C files change. At 17
  landings a day and a day's life, that is about 2 GB at most on mac-studio.
- **Where it hits:**
  - an after-landing run tests the commit its before-landing run tested, so
    its arm64 lanes and `tsan` find both binaries;
  - a commit whose compiler C and driver C match an earlier run's hits in
    every lane, including amd64, whose test compiler build takes 270 s
    emulated;
  - the Clang lane and `tsan` share an image and run at once, so on a miss
    both build, as today.
- **Not changed:** the seed jobs build their compilers themselves, as the
  qualification requires, and the native jobs that `scripts/land` runs here
  use no cache.
- **Tests,** in `blorp/test/test_bootstrap/test_bootstrap.sh`, whose fake C
  compiler logs each call, run with the cache variables unset unless a test
  sets them:
  - with no cache, each target compiles exactly as before (the existing
    tests);
  - with a cache, a second `link-test-compiler` from the same C compiles
    nothing and puts the diagnostic test compiler back in place;
  - changed flags, another toolchain and changed C each compile again;
  - a repeated `build-test-driver` compiles nothing, and its driver runs;
  - a store prunes an entry unused for a day and leaves other files;
  - an empty or non-executable entry is a miss, and an unwritable cache
    builds, passes and says so;
  - a failed build fails and stores nothing;
  - a cache with no toolchain's identity is refused.

  Seven broken copies of the script each fail one of these: one that never
  reuses, one whose key leaves out the toolchain, one that leaves out the
  words, one that reuses an empty entry, one that reuses a non-executable
  one, one that passes a failed build, and one that prunes other files.
- **Ceilings:** `scripts/cached-link` 75 lines, `blorp/Makefile` +12,
  `scripts/ci` +25, the bootstrap tests +45, and the docs +20
  (`scripts/README.md`, `blorp/AGENTS.md`).
- **Acceptance:** on mac-studio, an after-landing run's arm64 lanes and
  `tsan` log no compile of the test compiler or the driver, and a
  before-landing run that misses takes as long as today's, within noise.
  The bootstrap tests pass here and in their job.
- **Results before landing** (2026-12-10, local Docker on this Mac with 6
  CPUs, the before-landing form of the jobs; the main checkout's
  `build/candidates-2026-12-10/t7-cache-runs.txt`):
  - linking the real test compiler with a cache took 39 s, then 0 s;
  - `linux-arm64-clang` alone, with a fresh cache: 247 s on the miss, 149 s
    on the hit;
  - `linux-arm64-clang` with `tsan` beside it: 211 and 190 s, and `tsan`
    146 and 95 s. The two jobs share their entries, so the miss run stored
    two, a test compiler of 11.1 MB and a driver of 39.8 MB;
  - every hit's log names both reused binaries, and no miss's does.

### T8: run the amd64 jobs natively (decision D9)

- **Measured:** in the after-landing runs since T4a, emulation makes
  `seed-amd64` about 3 times `seed-arm64`, and `linux-amd64-gcc` takes 765 to
  920 s against `linux-arm64-gcc`'s 351 to 480 s.
- **Proposal:** run the amd64 jobs on an x86-64 machine. GitLab's hosted
  runners would charge compute minutes on every landing. `main` took 261
  commits in the 15 days from 2026-11-26, about 17 a day. If the amd64 jobs
  ran natively as fast as the arm64 ones do on mac-studio, 15 to 20 minutes
  a landing, that is 7,700 to 10,200 minutes a month, about all of
  Premium's 10,000. A hosted runner's two cores are slower than that. A
  machine of our own costs nothing per run.
- **Declined** (Keith, 2026-12-10), with the move of CI to GitLab deferred.

### Set aside

- **Impure tests on a pool of threads.** Impure tests share process state:
  the current directory, the environment, signal dispositions, the descriptor
  limit and the lock that guards process launches. Many also start fibers,
  threads and pools of their own. Running them at once safely needs a process
  each, which the shards give now and T4b will give in one driver.
- **Separating the fixtures that should not compile.** They are already a
  kind of their own, run by `verify_rejection` and
  `verify_unpublished_rejection` in `test/driver/harness.brp`. Each runs the
  compiler once and checks its diagnostic, with no C compile, link or run,
  so batching has nothing to save there.
- **Compiling the fixtures that should compile together.** It aims at the
  language group's largest cost: 345 of its 437 s is 1,361 C compiles, about
  0.25 s each, mostly a fixed cost per call. Its best form builds one program
  per batch and still runs each fixture as a process of its own, chosen by an
  argument, so exit status, output, the leak check and the allocation counts
  stay per fixture. It is set aside for two reasons:
  - The compiler works on the whole program. Specialization, the runtime
    parts it emits and how the runtime starts all depend on everything a
    program holds; for example, d94309094 tests `simulate`'s depth at joins
    only in programs that call `simulate`. So a batch changes the C that each
    fixture is tested as, which can hide a fault or invent one. Only fixtures
    marked, explicitly, as safe to batch could join one.
  - The language group is on neither critical path.

  Revisit it if the language group moves before landing.

## Code

### T1

The current code, at [`Makefile`](../blorp/Makefile) line 20:

```make
TEST_COMPILER_FLAGS := -O0
```

After:

```make
# The test compiler compiles every e2e fixture and component program, so it is
# built optimized: at -O0 compiling took 4.5 to 5.8 times as long (see
# TEST_SPEED_PLAN.md). Debug with `make test TEST_COMPILER_FLAGS=-O0`; the
# instruction ceilings are measured at -O2.
TEST_COMPILER_FLAGS := -O2
```

The ceilings change in every e2e suite file that holds them, as c3866538b
changed them.

### T2

The current code: `build_program`, at
[`test/driver/harness.brp`](../blorp/test/driver/harness.brp) line 379, links both
binaries next to the program's C in the run's temporary work directory, and
`run_normal` (line 259) and `run_strict` (line 266) run them from there.

```blorp
private func build_program(
    compiler: String,
    c_compiler: String,
    work_directory: String,
    check_instructions: Bool,
    program: Program
) -> Result[String, String]:
    prefix = work_directory + "/" + program.name

    _ ?= compile_within(
        compiler,
        check_instructions,
        program.library_root,
        compiler_inputs(program.input),
        prefix,
        program.ceiling
    )

    _ ?= link_fixture(c_compiler, prefix, NormalNative)
    _ ?= link_fixture(c_compiler, prefix, StrictNative)
    Ok(prefix)
```

After: the program's binaries are found through one value, so that the
harness, `console.brp` (line 93) and `streaming_files.brp` (line 100) all name
them the same way.
Make passes `binaries`, the cache directory, as an argument, like the work
directory's parent, because the driver reads no environment.

```blorp
-- Where a program's two binaries are. They live in the binary cache, not the
-- run's work directory, so a binary macOS has already checked runs again
-- without a new check (TEST_SPEED_PLAN.md, T2).
record ProgramBinaries {
    normal: String,
    strict: String
}


-- Links `mode`'s binary from `source`, the C at `prefix.c`, unless the cache
-- holds a binary linked from the same bytes. A miss removes the cached C first
-- and writes it last, so a binary is never beside C it was not linked from,
-- whenever the run stops.
private func cached_binary(
    c_compiler: String,
    prefix: String,
    source: String,
    binary: String,
    mode: NativeMode
) -> Result[String, String]:
    kind ?= kind_of(binary + ".c")

    unchanged: Bool ?= match kind:
        None: Ok(False)
        Some(_): read_file(binary + ".c").map(pure func(cached: String) -> Bool: cached == source)

    if unchanged:
        Ok(binary)
    else:
        _ ?= remove_file_if_present(binary + ".c")
        _ ?= link_fixture_to(c_compiler, prefix + ".c", binary + ".next", mode)
        _ ?= rename_file(binary + ".next", binary)
        _ ?= write_file(binary + ".c.next", source)
        _ ?= rename_file(binary + ".c.next", binary + ".c")
        Ok(binary)
```

`link_fixture_to` is today's `link_fixture`, with its output path as a
parameter. `build_program` returns `ProgramBinaries` in place of the prefix,
and `run_normal` and `run_strict` take the binary they run. At start, the
driver checks the toolchain stamp, before any suite runs:

```blorp
-- The toolchain that linked the cached binaries. A different C compiler,
-- version or flag set empties the cache, so no binary outlives the toolchain
-- that made it.
private func prepare_binary_cache(c_compiler: String, binaries: String) -> Result[Void, String]:
    version: String ?= c_compiler_version(c_compiler)
    stamp = [c_compiler, version].concat(LINK_FLAGS).join("\n")
    stamp_path = binaries + "/toolchain"
    kind ?= kind_of(stamp_path)

    current: Bool ?= match kind:
        None: Ok(False)
        Some(_): read_file(stamp_path).map(pure func(text: String) -> Bool: text == stamp)

    if current:
        Ok(void)
    else:
        _ ?= remove_tree_if_present(binaries)
        _ ?= make_directories(binaries)
        write_file(stamp_path, stamp)
```

These are sketches. The implementer reads the current files and process APIs
(`files/rename.brp`, `files/remove_tree.brp`, `process.brp`) and follows the
names in `file_access.brp`.

### T4

T4a's code is sketched under [T4a](#t4a-shards-now-keith-2026-12-09). Under
(b), the shards' processes become a `concurrently` over the same cases.

## Decisions for Keith

D4 comes first, because it decides what T2 is worth. Keith declined it on
2026-11-30 and kept T2.

- **D1. T1, the test compiler at `-O2`.**
  - (a) `TEST_COMPILER_FLAGS := -O2` for both the test compiler and `make
    compiler`.
  - (b) A new `COMPILER_FLAGS` keeps `make compiler` at `-O0` and moves only
    the test compiler.

  Recommendation: (a). `-O2` is what you run the LSP with, and it costs 29 s
  per build. **Keith, 2026-12-01: (a).**

  (c) Whether to also build the Seed workflow's `compiler-b-diagnostic` at
  `-O2`. It compiles both phases in the Seed jobs, which are on CI's critical
  path, and would save about as much there as T1 saves in a test job. But it
  is a qualification artifact whose hash is recorded.
  Recommendation: a landing of its own after T1 (T1b), decided on T1's CI
  numbers. **Keith, 2026-12-01: "Skip T1b".** The plan's reasons, as
  recommended to him:
  - T1's CI gain was mixed (see "T1 results").
  - T1b's gain is estimated at 2 to 3 minutes per Seed job, after the same
    link cost.
  - T1b changes a recorded qualification artifact.
- **D2. Approve T2's binary cache,** a cache under `AGENTS.md`'s rule.
  - Scope: e2e programs linked through `build_program`, and the two suites
    that name binaries.
  - Not covered: the runtime suites' own C programs.
  - Recommendation: yes if D4 is declined. S1 found 96 to 100% of programs
    unchanged on every commit except one that changed the runtime. No if D4
    is granted and removes the check, since T2 would then save only about
    110 s.
  - **Keith, 2026-11-30: "No, keep T2"**, his answer to D4, which keeps T2
    and its cache.
- **D3. T3, one binary per program.** Recommendation: no, as above.
  **Keith, 2026-12-01: no; both builds stay.**
- **D4. The Developer Tools exemption on your Mac.** System Settings →
  Privacy & Security → Developer Tools, for the app that runs your gates.
  - It is outside the repository, and only you can grant it.
  - If the cause is the assessment it matches, it removes 289 to 330 s from
    every local run, with no code. That includes the agents' runs, if they run
    under the app that holds the exemption. It does nothing on CI.
  - It also exempts every binary that app starts from the check.
  - You rejected it on 2026-10-02 as the fix for hangs. This is a different
    reason with a measured payoff, so it is worth reconsidering.
  - To confirm the cause, grant it, rerun `first_exec.py`, and look for a
    first run near 0.01 s.
  - **Keith, 2026-11-30: declined** ("No, keep T2").
- **D5. T4's route.** Recommendation: (b), with (a) only if CI time matters
  before landing 5. **Keith, 2026-12-01: (b), `concurrently` after
  landing 5.** **Keith, 2026-12-09: (a) now, measured first ("Measure,
  then shards"), until (b).**
- **D6. T5, parallel pure tests.** Recommendation: T5's first step, the
  profile and the spike of per-thread allocation counts, before either form;
  then T5a, which is small, and T5b's design with its reviews. **Keith,
  2026-12-10: "Ok".**
- **D7. T6, the compiler's C as several files.** Recommendation: the spike
  first, and a plan of its own only if it at least halves the C compile on
  four cores. **Keith, 2026-12-10: yes.** The spike ran the same day; see
  T6's results and D10.
- **D8. T7, the test compiler cache.** Recommendation: yes, after the
  decision on GitLab, since that decides where the cache lives. **Keith,
  2026-12-10: yes.** With GitLab deferred, the cache lives on the host that
  runs `scripts/ci`: mac-studio, or this Mac for a local run.
- **D9. T8, the amd64 jobs natively.** Recommendation: decide with the move
  to GitLab. A machine of our own is the only form with no cost per landing.
  **Keith, 2026-12-10: no; the move to GitLab is deferred.**
- **D10. After T6's spike: the GCC lanes' test compiler with `-flto=auto`,
  and no emitter plan.** Recommendation: yes. It would be a flag in
  `ci-job` for GCC jobs. On Clang the split that keeps the compiler's speed
  misses D7's halving, and on GCC the single file with `-flto=auto` matches
  the split with no emitter work. **Keith, 2026-12-10: approved.**
- **D11. After T5's spike: counts per thread in diagnostics builds, and
  more splits in `parallel`.** Recommendation: yes to both, each measured
  with `self-compile-cost`. The first makes the peak heap of a program with
  several threads approximate, by design to within the thread count times
  1 MiB, which its landing must measure; the second changes how every Blorp
  program's `parallel` divides its work. **Keith, 2026-12-10: approved.**
  Since `self-compile-cost` cannot see runtime changes, both are measured
  with stage-2 compilers and `parallel` workloads.
- **D12 to D16. T5b's design:** whether and when to migrate every suite to
  `PureTest` and `ImpureTest`, their names, the checker's helps for a
  callback in a constructor, overloading by purity, and T5c. They are in
  [T5b design](#t5b-design).
  **Keith, 2026-12-10: approved as recommended** (D14 first, then a T5c
  spike, then T5b and T5c together).
- **D17 to D19. T5c's design:** the loader as one pure core with two shells,
  what a load from memory sees, and the `ParsedAssembly` candidate. They are
  in [T5c design](#t5c-design).

## Scope and non-goals

- **May touch:** `blorp/Makefile`, `blorp/test/driver/`, the e2e suites under
  `blorp/test/test_compile/` (their binary paths and instruction ceilings),
  and `blorp/README.md` and `blorp/AGENTS.md` where they describe the gate.
- **Must not touch:**
  - the compiler, the runtime or the emitted C;
  - test coverage, which no case gives up, except under D3;
  - the Seed workflow's qualification steps, beyond what T1's flag change
    means for them.
- **Non-goals:**
  - pruning the cache;
  - caching component programs, whose C changes with nearly every compiler
    change;
  - Docker gates.

## Risks and unknowns

- **T1 and the instruction ceilings.** A reset of 701 ceilings is
  mechanical, but large to review. Before committing, run the check three
  times serially, as c3866538b did.
- **T1 and stack use.** `-O2` changes the compiler's stack frames. No fixture
  is known to depend on `-O0` stack use, for example one that recurses deeply
  at compile time, but none was checked. The gate is the check.
- **T1 and `make compiler`.** Under D1(a), `build/blorp` also links at `-O2`.
  `scripts/self-compile-cost` sets its own flags (line 102), so its
  measurements do not change.
- **T2's hit rate.** S1 sampled single-file fixtures only. Suite programs
  and the trait and kernel inputs should behave the same way, but they were not
  measured.
- **T2 and in-place runs.** Running a binary from `build/e2e-binaries/`
  instead of the temporary directory changes its `argv[0]`. A search found no
  fixture that reads its program name, and no expectation that names a binary
  path outside the harness, `console.brp` and `streaming_files.brp`.
- **T4 and `syspolicyd`.** Width 4 ran clean in the spike, and widths of 10
  or more have hung it. The width is a named constant, not a guess.
- **T2 and T4 together.** Program names are unique within a run, so no two
  tasks write one cache entry. Two `make test` runs in one worktree at once
  were already unsupported, because a relink kills the running binary.
- **Load.** Every time here was taken at a load average of 4 to 5, so
  acceptance uses counts where it can.

## Testing

- **T1.**
  - `make -C blorp test` passes.
  - `make -C blorp test INSTRUCTION_CHECK=on` passes with the new ceilings.
  - S1's identity check, extended to every fixture: the C is byte-identical
    between the `-O0` and `-O2` compilers.
- **T2.** A driver test, under `test/test_driver/`, checks the cache's
  behaviour:
  - two runs of one program with the same C link once;
  - a changed C links again;
  - a changed toolchain stamp empties the cache;
  - a binary left without its C links again;
  - an update interrupted after the rename (simulated by removing the C), then
    a compile back to the old C, links again rather than running the newer
    binary.

  To catch a broken cache, make the comparison always say "unchanged" and
  confirm the test that changes the C fails.
- **T4.** The driver's own tests show:
  - for widths 1 to 4, the shards, or tasks, partition the selection: each
    suite and component group runs exactly once;
  - a failing case is still named in the output, with its reason, and fails
    the run;
  - two shards, or tasks, never share a work directory.

The loop: `make -C blorp test-target-components
TARGET_COMPONENT_SOURCES=blorp/test/test_driver/<suite>.brp`, then `make -C
blorp test-e2e`, then `make -C blorp test`.

## Acceptance criteria

- [ ] **T1:**
  - the components phase's compiles total at most 25 s in the wrapper
    measurement (85.5 s today);
  - `make test` and `INSTRUCTION_CHECK=on` both pass.
- [ ] **T2:**
  - a second `make -C blorp test-e2e` with no source change runs clang 0 times
    for e2e programs, counted by the clang wrapper;
  - that run's e2e phase takes at most 45% of the first run's wall time
    (S1 predicts 27 to 36%); the count above is the exact check, and the
    time is a check on load.
- [x] **T4a:**
  - with `TEST_SHARDS=4`, each Linux lane runs the same cases as with 1:
    3,631 component, 783 platform and 809 language `[PASS]` lines;
  - on this Mac, the same holds for the components and both e2e groups;
  - the driver's tests show that `parse_shard` accepts `0/1` and `3/4` and
    refuses `4/4`, `-1/4`, `1/0`, `1`, `1/2/3`, `a/4` and ` 1/4`, and that
    `shard_group` gives every case to exactly one shard, in order, for
    widths 1 to 4, keeping a whole suite whole and dropping a suite left
    with no cases;
  - the binary cache's tests show that a second claim of a name in one run
    fails with the name, and that the next run frees it;
  - a failing case in a background shard fails the recipe, and its log
    is printed;
  - an interrupt to `make` leaves no driver running;
  - a before-landing run on mac-studio is timed against L4's 449 and
    601 s, and an after-landing run passes there with every job at once.
- [x] **S2:** the slow cases are named, each with what it waits on (see
  "S2 results"): six over 3 s once T1 and T2 are in.

## Release strategy

Each landing is one squashed commit after its gate:

- **T1** comes first and stands alone.
- **T2** follows once D2 is approved.
- **T4a** is one squashed commit, landed with `scripts/land`.
- **T4b,** route (b), replaces T4a's shards once `concurrently` lands.

To back one out, revert its commit:

- T1's revert brings back the `-O0` ceilings;
- T2's revert leaves `build/e2e-binaries/`, which `make clean` removes.

## Handback

For each landing, return:

- the commit;
- the wrapper measurement before and after, with the counts;
- the gate results.

Stop and ask the coordinator if any of these happens:

- a fixture's C differs between the `-O0` and `-O2` compilers (that would be a
  compiler bug);
- a test depends on a binary's location;
- the cache needs more than an exact comparison and a stamp to stay sound.
