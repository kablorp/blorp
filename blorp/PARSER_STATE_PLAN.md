# Parser cursor without per-shift allocation

Status: implemented and qualified for landing.
Keith authorized implementation and publication on 2026-11-29. Original base:
`a754c3048` on `syntax/parser-state-by-value`.

## Problem and design

`ParserState` owns a counted `LexedProgram` and an alias List. Under the
current storage rule it is a counted record. `shifted` changes only its
position, but generated C constructs a fresh 48-byte cell for every shift.
An externally reported hello allocation-site sample attributed 28.1% of
59,196 allocations to it; this change establishes its own retained baseline.

Separate the lexed module and its alias snapshot into one shared parser
environment. Keep the cursor's position, statement context, enclosure and
concurrent-block flag outside it. The environment owns two counts and is a
counted cell; the cursor owns only that environment and can be passed by
value. Alias declarations publish a fresh environment snapshot. Ordinary
shifts and control-context changes reuse it. This preserves value semantics
and makes the shared environment versus cursor lifetime explicit.

Do not change the compiler's general record layout policy, add a cache, or
introduce shared mutation. Parser result records contain the cursor, so its
larger inline representation must be qualified along with the saved cells.

## Acceptance and ceilings set before implementation

- Generated `shifted` C must allocate no heap object; allocation-site
  attribution on the retained hello compile must report no shifted site.
- The retained hello compile must use at least 20% fewer allocations than
  the baseline, with zero leaks and identical emitted C.
- Matched fixed-input self-compile allocations, retired instructions and
  peak heap must each be no greater than baseline (0% increase ceilings).
  Run the repository tool at `-O2`, `--rounds 3`, using the exact base and
  final candidate commit. Use five rounds if instructions fall within
  0.05% of their ceiling. Own-source results are reported separately.
- Production growth is provisionally limited to 30 lines, estimated from
  the small grouping sketch. Exceeding it stops implementation for a
  coordinator growth audit; no compressed formatting or removed coverage.
  Establish the final line count from compiled code and report production
  and test lines separately. Tests have no artificial growth ceiling.
- Alias qualification, exact parser diagnostics, statement/enclosure
  restoration, completion and concurrent-block detection must be preserved.
  Use existing parser suites and add only uncovered behavior regressions.
- Run `make -C blorp test` on the final candidate tree and obtain independent
  code/gate-evidence review. No full gate or measurement may overlap another
  compiled measurement on this macOS host. A local reviewed commit may be
  needed because `self-compile-cost` accepts git revisions.

## Fast feedback and evidence

First retain a baseline compiler and a small hello input, record strict
allocations and the shifted allocation-site report (the failing performance
oracle), and read its generated C. Then compile the small cursor refactor,
inspect its generated C and rerun the same workload before broad gates.

The owning narrow loop is the parser's ordinary TestSuites via
`make -C blorp test-target-components TARGET_COMPONENT_SOURCES=...`.
Choose suites covering module aliases, postfix qualification, propagation,
loops, completion and concurrent blocks after inspecting existing coverage.
The cost command is `blorp/scripts/self-compile-cost BASE CANDIDATE
--rounds 3 --optimize=-O2 --output DIR`. Record source, host, seed, flags,
commands, samples and output identity here; raw samples remain under ignored
`build/`. Keep the original ceilings visible if a correction is proposed.

## Results

The compiled implementation is +11 production lines; the alias regression
is +67 test lines. These remain below the provisional production growth
trigger, so no ceiling correction was needed. Source review found no
blockers, should-fixes or nits. The eight owning parser/completion suites
pass 130 callbacks and three directory checks, with zero leaks.

The alias regression's oracle was checked by temporarily replacing alias
accumulation with the latest alias alone. Exactly its new callback failed
(1 of 15), then byte-for-byte restoration passed all 15. Retained compiler
binary/C hashes were unchanged by that source-only unit-test mutation.

Generated C has counted `ParserInput` (24 bytes) and by-value `ParserState`
(32 bytes); `shifted` now returns a struct literal and acquires only the
shared input. It calls no allocation constructor. This also removes the
same cursor-cell allocations from context/enclosure updates.

On the retained hello fixture, using the same input, library, output path,
working directory, argv[0], `-O0 -g -fno-omit-frame-pointer` diagnostic links
and strict accounting with allocation-site capture:

| Measure | Base | Candidate |
| --- | ---: | ---: |
| Allocations | 59,193 | 41,716 |
| Peak heap, bytes | 1,308,909 | 1,308,909 |
| Leaks | 0 | 0 |
| Allocations attributed to `parse.shifted` | 16,642 | 0 |

Hello allocations fall 29.5255%, exceeding the 20% requirement. Its emitted C
is byte-identical, SHA-256
`417e98c401163c5fb51c23945f8347fee984b29f09261f9c9da413ed7eebb81c`.
The initial direct executable-name samples differed in argv[0] length;
qualification uses the corrected common-argv packet, and both packets are
retained. These are allocation results, not a latency claim.

Evidence is under the main checkout's ignored
`build/parser-state-resolve-2026-11-29/`: baseline/candidate compiler C and
binaries, build logs, focused/mutation/restoration logs, generated layout
extracts, full allocation-site reports and `matched-hello.json` (exact argv,
cwd, counts and output hashes). Host: arm64 macOS 26.7.1, Apple clang 21.0.0;
pinned seed `blorp-seed-1ecf1a4690c8` for both compiler builds.

### Matched whole self-compile

The reviewed code/test commit is
`2a606a251bb4b23d27591012da10742710d5314f`, measured against its parent
`a754c3048fa48f71779746e9c2910c9b9f47f0d0`. The same pinned seed above
generated both normal and memory-diagnostic compilers, linked with `-O2`.
The repository tool ran the sides serially, alternating first side across
three normal instruction samples per workload. Strict diagnostic runs
supplied allocations, peak heap and leak accounting. Fixed input is the
base's `blorp/src/main.brp` and standard library; own source compiles each
revision's corresponding tree. No counter, fixture or limit was changed.

From the `parse-state` worktree's repository root:

```sh
blorp/scripts/self-compile-cost \
  a754c3048fa48f71779746e9c2910c9b9f47f0d0 \
  2a606a251bb4b23d27591012da10742710d5314f \
  --rounds 3 --optimize=-O2 \
  --output /Users/keithphilpott/CLionProjects/blorp/build/parser-state-resolve-2026-11-29/self-compile
```

| Workload and measure | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 14,526,911 | 13,441,273 | -7.4733% |
| Fixed-input retired instructions, median of 3 | 14,830,330,891 | 14,370,129,569 | -3.1031% |
| Fixed-input peak heap, bytes | 199,167,057 | 199,167,057 | 0.0000% |
| Own-source allocations | 14,526,911 | 13,442,297 | -7.4662% |
| Own-source retired instructions, median of 3 | 14,833,410,962 | 14,360,010,616 | -3.1914% |
| Own-source peak heap, bytes | 199,167,056 | 199,181,379 | +0.0072% |

All original fixed-input 0% growth ceilings pass. Instructions are well
outside the 0.05% band requiring five rounds. Own-source peak grows by
14,323 bytes; that row includes the changed source and is reported separately,
as required by the repository cost policy. All four strict runs have zero
leaks. Fixed-input emitted C is byte-identical, SHA-256
`f0c1cdfaf3f5cb6edfeb30f8893dcd9108ef0a4ca18d5d4524ea765092ef5729`.

The shared evidence directory retains `self-compile.log`,
`self-compile/report.txt`, every instruction sample and strict stderr, and
all emitted C. `optimized-provenance.json` records SHA-256 and size for
the retained normal/diagnostic binaries and generated compiler C, copied
before the tool removed its temporary worktrees. These matched results
establish reduced allocations and retired instructions, not elapsed latency.

### Full local gate

`make -C blorp test` passed once at normal defaults in 796.557 seconds:
2,534 component callbacks across 247 suites, 26 component group checks, and
1,393 native e2e/runtime callbacks across 32 suites. Total: 3,953 passed,
zero failed. All 29 strict leak summaries report zero leaked objects and
bytes. The gate regenerated its diagnostic compiler from the pinned seed
at default `-O0`; no limits, environment overrides or reruns were used.

The gate ran at the measured code/test commit and tree
`7856476fcfe5123057d77b6e7b43b1365742acf2`. All 1,544 compiler/test input
hashes matched before and after; the source-relevant diff was empty. Only
this results document changed. The evidence directory retains
`full-test.log`, `full-test-summary.json`, and the before/after input
manifests. A documentation-only followup records these final results
without changing measured or tested inputs. The required dispatched Seed
workflow is recorded below for the authorized publication.

## Landing on current main

The landing branch is `codex/parser-cursor-land`, based on current main
`1fe75bbd0706b460691fdf04a6f1e9086d9a3a2b`. Its reviewed squash candidate is
`f65101d341cae0e08e5f3e034e78683295222867` (tree
`5f06c83b0ebe4a7750bb079f01deda2e32a1177b`). The one intervening upstream
change admits the parallel-map native in library modules and adds its
checker regression; parser code and its test are byte-identical to the
original reviewed candidate. Integration review found no issues. Because
upstream touched compiler source, costs and the full gate are refreshed.

The same `-O2`, three-round command above, with base `1fe75bbd` and
candidate `f65101d`, produced the following matched results. Its output
directory is the shared evidence path's `landing-1fe75bbd/self-compile/`.

| Workload and measure | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 14,527,117 | 13,441,473 | -7.4732% |
| Fixed-input retired instructions, median of 3 | 14,825,116,447 | 14,376,236,364 | -3.0278% |
| Fixed-input peak heap, bytes | 199,168,239 | 199,168,239 | 0.0000% |
| Own-source allocations | 14,527,117 | 13,442,497 | -7.4662% |
| Own-source retired instructions, median of 3 | 14,821,947,271 | 14,360,324,446 | -3.1145% |
| Own-source peak heap, bytes | 199,168,238 | 199,182,561 | +0.0072% |

All original fixed-input ceilings pass, without a five-round trigger. The
own-source peak increase remains 14,323 bytes. All four strict runs have
zero leaks. Fixed-input C is byte-identical, SHA-256
`ada7b91827bc5f9ac8a6c214f8ada38904bc5cbb7686cb6f5ddf833bf92481b9`.
Raw samples, strict stderr and emitted C are retained. This refreshed run
used the same seed, host and build procedure; the official tool removed
its temporary compiler binaries on exit. Retained binary hashes earlier
in this document belong to the original qualification, not this refresh.

The refreshed `make -C blorp test` passed once at defaults in 775.916
seconds: 2,535 component callbacks across 247 suites, 26 component group
checks, and 1,393 native e2e/runtime callbacks across 32 suites. Total:
3,954 passed, zero failed. All 29 strict leak reports are balanced with zero
leaks. All 1,544 compiler/test input hashes, the candidate HEAD/tree and the
source-relevant diff remained unchanged. Its full log, counts and input
manifests are retained under `landing-1fe75bbd/`. No limits, overrides,
skips or reruns were used.

Dispatched workflow
[46329342935](https://github.com/kablorp/blorp/actions/runs/46329342935)
passed on exact candidate `f65101d`: all four test jobs and all three Seed
targets succeeded. The Seed targets proved identical B/C compiler C and
A/B fixture parity and ran their self-hosted gates. Publication was skipped,
as required for a dispatched branch run. `ci-status.json` and `ci-logs.zip`
retain that result under `landing-1fe75bbd/`.

Final result-document updates do not change any measured, locally tested or
CI-tested compiler, library, test, bootstrap or workflow input. The final
squash is checked against this qualified tree, including the results update,
before pushing to main; the remote ref is verified after the push.
