# Owner types published by ownership insertion

Status: P0 implementation authorized on 2026-11-30, and gated at
`488e29b31`, and landed on main on 2026-11-30.
- **The full gate is not green.** It passed 4,034 checks less two, and its
  two e2e instruction-ceiling failures remain open and are not waived. One
  fails on the frozen base too; the other is borderline on both compilers
  ("Triage", below).
- **Keith decided to land P0 without the ceiling reset,** on 2026-11-30:
  "Skip the runs. Let's commit, land, and move onto the next step."
  The reset of every e2e instruction ceiling is not done. Its readings were
  started and stopped, and its patch and script are in the main checkout's
  `build/ceilings-2026-11-30/`. Until it lands, `INSTRUCTION_CHECK=on` gates
  can fail at random. Seed CI wasn't dispatched before landing; main's CI
  runs on the push.
- **Separately, Keith accepted P0's self-compile instruction overrun,** as
  an explicit exception ("Results").

 Branch `codex/record-reuse-p0`, frozen base
`12fa4b87031537dd73a8f58cd9f1fc7e656d61f6`. The parent plan is approved and
on main as `4a60de9e1`.
The parent design is revision 3 on `plans/record-reuse` at `ac06b2210`.
This increment implements P0 only; record-cell reuse and stage-2 tooling
remain separate work.

## Contract

Ownership insertion publishes each finished function's `owner_types`, dense
by `OwnerId`, after label solving. There is one producer. Verification checks
every introduced owner against its independently known value type, including
definitions, acquisitions, join/loop parameters and their nested control flow.
Table length equals the final independently verified `BlockEnd.next_owner`;
the private insertion count is not published as a second authority.
Emission consumes the table and removes its owner-type reconstruction.
The existing emission inventory traversal remains where it is used.

The emitted C must remain byte-identical for fixed input. No reuse operation,
ownership-label inference change, new runtime helper, public language API or
grammar change is part of P0. Existing malformed-IR rejection coverage stays.

## Acceptance set before implementation

- Production growth ceiling: originally provisional **+40 net lines** in
  `blorp/src`, from the original uncompiled plan. The compiled growth audit
  below corrects it to **+80 net lines**. Do not compress formatting or delete
  coverage to meet it.
- Fixed-input self-compile allocations and retired instructions: each at
  most **+0.1%**, measured against the frozen base with the repository tool
  at `-O2`, three alternating rounds; five when within 0.05% of the ceiling.
- Report production and test line counts separately, plus fixed-input and
  own-source peak heap. The original P0 plan sets no peak ceiling. Explicitly
  audit any increase: publishing all tables extends their lifetime compared
  with the old per-function emission temporary. Do not claim peak neutrality
  without measurement.
- Focused producer and verifier tests cover ordering, each owner-introduction
  category, wrong row types, truncated and surplus tables, and nested control
  flow. Exact diagnostics are asserted. Prove negative-test oracles by
  disabling the relevant checks, then restore the implementation.
- Run `make -C blorp test` once on the stable code candidate, with strict leak
  checks unchanged. Read generated C and retain byte-identity evidence.
- Independent source and gate-evidence review precedes completion. A reviewed
  local candidate commit may be needed for `self-compile-cost`'s revision
  interface. No main publication is requested by this implementation task;
  dispatched Seed CI remains required before future landing.

## Fast feedback and provenance

Use ordinary targeted TestSuites via `make -C blorp test-target-components
TARGET_COMPONENT_SOURCES=...` while iterating. Add no alternate fixture main,
assertion framework, hidden fallback, or automatic repair of malformed tables.
Serialize compiled tests and measurements on this host. Retain baseline and
candidate artifacts, source/seed/host/toolchain/flags, exact commands, raw
samples and output hashes under the main checkout's ignored
`build/record-reuse-p0-2026-11-30/`.

## Results

Implementation, focused review, the full gate and final revision-based costs
are complete. The sections at the end give the gate, its triage and the
final cost. The original +0.1% instruction ceiling and
its failed results are retained below, along with Keith's explicit acceptance
of the measured small overrun. The allocation ceiling remains unchanged.

### Coordinator production growth audit

The minimal implementation compiled with the pinned seed (`spike-build.log`).
After required formatting its production diff is +75 net lines: emission
-164, ownership insertion +194, verification +45. The preliminary unformatted
+46 count is not the acceptance count. The old emission block traversal and
projection were relocated, not duplicated. The same traversal serves final
publication and emission inventory.

The original estimate omitted a necessary phase boundary: label solving uses
unpublished function bodies, so a private `FunctionBody` preserves those
five fields until one final `OwnedFunction` publishes its table. Otherwise
the implementation would publish placeholder facts or recompute tables for
every transient label candidate. Independent row and extent checks plus
ordinary formatter expansion account for the remaining growth. The audit
found no new optimization, generic visitor, duplicate count, framework,
compressed formatting or removed coverage.

On 2026-11-30 the coordinator exercises the standing delegation for routine
budget corrections: the production ceiling changes from estimated +40 to
compiled +80, based on the +75 spike with five lines of headroom. This is a
bounded correction for the authorized publication/checking contract, not an
allocation or instruction waiver. Both **+0.1%** cost ceilings remain binding.

Removing the obsolete emission `MissingValueType` diagnostic left the first
reviewed production growth **+72**. Test growth is **+710**, separately reported:
612 lines in the two new focused suites and 98 in migration/registration.

### Focused validation and oracles

Independent source/oracle review found zero blockers, should-fixes or nits.
Passing focused evidence totals 140 callbacks: producer 3 in
`focused-producer.log`, verifier 100 across seven suites in
`focused-verify-migrated.log`, and emitter 37 in the emitter section of
`focused-final.log`. The latter and `focused-restored.log` also retain earlier
fixture compilation failures; neither is a wholly passing invocation. All
successful strict summaries report zero leaks. The final full gate will
exercise the complete stable tree together.

Suppressing publication made both nonempty producer checks fail; disabling
row and extent checks made all 11 malformed-table tests fail while the valid
nested test passed. Production ownership/verifier files were restored
byte-for-byte, with matching hashes. Exact messages, help, kind and span are
asserted. Existing fixtures retain their original assertions and explicitly
author the new rows rather than deriving them through the production producer.

The shared evidence directory retains focused commands/logs, mutation patch,
restoration and source manifests, normal/diagnostic compilers and compiler C,
and generated-C observations showing direct table consumption in emission.

### Early matched allocation and lifetime check

`probe-allocations.py` runs the retained baseline and candidate diagnostic
compilers over one frozen git-archive snapshot of the base source/library,
with the same cwd, argv (including argv[0]), output path and strict accounting.
The generated library comes from the unchanged base library/generator; its
hash and the input revision are recorded in `fixed-input-provenance.json`.
Both compilers use the pinned seed `blorp-seed-1fe75bbd0706` and default `-O0`
links on this arm64 macOS host, Apple clang 21.0.0. Full host/seed/binary
hashes are in `baseline-provenance.json` and candidate artifact manifests.

| Measure | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Allocations | 13,560,229 | 13,567,348 | +0.052499% |
| Peak heap, bytes | 200,439,955 | 201,444,955 | +0.501397% |
| Leaked objects/bytes | 0/0 | 0/0 | — |

Fixed-input emitted C is byte-identical, SHA-256
`eb2bfd73e948e44f7eb9b8a078774c7b8f1df52cba4344c81a73123cdfebf085`.
Raw C, stderr, argv, binary/source hashes and report are in `allocation-probe/`.
This early loop does not replace the official `-O2` instruction/cost gate.

The measured peak increase is 1,005,000 bytes. A source lifetime audit
identifies two new retention points: every published function keeps its table
through verification/emission, and final publication temporarily overlaps
private inserted bodies with new published function records. Previously each
owner table died after its function's emission. This is retained live data,
not a leak (strict releases balance), and P0 makes no peak-neutrality claim.
These are source-level attribution points, not a measured per-object split
of the peak increase. The official fixed-input and own-source peaks remain
to be reported independently.

### First official measurement: instruction ceiling failed

The reviewed local candidate is `cf5d42623d62d70bf18cbf1b39b4dde50e9bdc92`,
measured against frozen base `12fa4b87031537dd73a8f58cd9f1fc7e656d61f6`:

```sh
blorp/scripts/self-compile-cost \
  12fa4b87031537dd73a8f58cd9f1fc7e656d61f6 \
  cf5d42623d62d70bf18cbf1b39b4dde50e9bdc92 \
  --rounds 3 --optimize=-O2 \
  --output /Users/keithphilpott/CLionProjects/blorp/build/record-reuse-p0-2026-11-30/self-compile
```

| Workload and measure | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 13,560,229 | 13,567,349 | +0.0525% |
| Fixed-input retired instructions, median of 3 | 14,517,667,072 | 14,545,585,201 | +0.1923% |
| Fixed-input peak heap, bytes | 200,446,785 | 201,451,785 | +0.5014% |
| Own-source allocations | 13,560,229 | 13,575,957 | +0.1160% |
| Own-source retired instructions, median of 3 | 14,519,849,317 | 14,556,194,496 | +0.2503% |
| Own-source peak heap, bytes | 200,446,784 | 201,527,737 | +0.5393% |

The fixed-input instruction result **fails** the original +0.1% ceiling.
Allocations pass, all four strict runs report zero leaks, and fixed-input C
is byte-identical with the same SHA-256 recorded above. Own-source rows are
reported separately and do not bind the fixed-input ceilings. The raw
samples and C remain in `self-compile/`; all six optimized compiler/C
artifacts were retained before cleanup, with `optimized-provenance.json`.

The full gate is held. The first bounded correction replaces the new
acquisition check's captured `and_then` callback with direct matches,
preserving all existing checks and diagnostic order. The extra value lookup
is a separate attribution point, left unchanged for this experiment. No
ceiling is relaxed, and this failed sample remains part of the record.

### Bounded corrections and accepted instruction exception

Replacing the acquisition callback with direct matches removed ten lines
and passed 68 focused verifier callbacks, with zero leaks. Its optimized
fixed-base trial reported +0.133222% instructions over three rounds, then
+0.186924% over the required five-round near-ceiling check. Neither result
qualifies under the original +0.1% ceiling. Both raw trial records remain in
`trial-direct-match-cost/` and `trial-direct-match-cost-5/`.

The final correction splits the old borrow validation body into a private
`verify_known_borrow`. The ordinary wrapper still resolves the borrow's own
value; ancestor recursion retains that wrapper. Argument checking and owner
acquisition reuse their already resolved matching value fact. Validation and
diagnostic order are unchanged, with no cache, weaker check or new authority.
The validation body is byte-identical; the focused 68 callbacks pass with
zero leaks, including projection ancestry negatives. Independent correction
review found zero blockers, should-fixes or nits. Final production growth is
**+74**, within the corrected +80 ceiling; tests remain **+710**.

Five alternating optimized samples against the retained base compiler and
frozen base input gave:

| Measure | Base | Final trial | Change |
| --- | ---: | ---: | ---: |
| Allocations | 13,560,229 | 13,567,348 | +0.052499% |
| Retired instructions, median of 5 | 14,522,352,630 | 14,544,572,274 | +0.153003% |
| Peak heap, bytes | 200,439,966 | 201,444,966 | +0.501397% |

Strict accounting is balanced and fixed-input C retains the identical hash
above. The scratch trial uses the repository cost tool's existing strict
accounting and retired-instruction helpers, at `-O2`, with raw samples,
emitted C and hashes in `trial-known-borrow-cost-5/`. Its source/build and
byte-identical validation-body audit are in `trial-known-borrow/`.

Keith then instructed, "Close enough. Let's finalize P0." The coordinator
disclosed the latest five-round +0.153% instruction result, +0.0525%
allocations and +0.50% peak, and applies that instruction as acceptance of
this P0's modest instruction overrun. This is an explicit exception, **not
a passing result under the original +0.1% instruction ceiling**. No general
future ceiling is raised. Further optimization stops; final committed-source
measurement and the full correctness/instruction suite still run normally,
without changing their limits.

### Full gate on the candidate

`make -C blorp test INSTRUCTION_CHECK=on` ran once, on `488e29b31` (tree
`409f00ed8`), and exited 2 after 899 seconds:
- 4,034 checks: 2,607 component callbacks across 255 suites plus 26 group
  checks, all passing, and 1,401 native e2e and runtime checks across 33
  suites, of which 1,399 passed;
- all 29 strict leak reports balance;
- no skips;
- all 1,564 compiler, library and test input hashes match before and
  after.

The two failures are both compile-instruction ceilings:

| Case | Reading | Ceiling |
| --- | ---: | ---: |
| native Result reaches real main in two CWDs (`current_directory/basic.brp`) | 689,703,174 | 685,578,666 |
| direct module chain stays within its cost ceiling (`imports_direct_chain`) | 1,239,010,703 | 1,197,088,571 |

`full-test.log`, `full-test-summary.json`, the failure JSON files and
`full-test-failure-artifacts/` hold the detail.

### Triage: P0 causes neither failure

The two compilers were matched:
- the frozen base's diagnostic compiler (`baseline-diagnostic`, SHA-256
  `f740d1dc0af8834c...`);
- the gate's own compiler (`final-test-compiler`, `d10a45e0814bf2d5...`).

Both are `blorp/build/blorp-test`, linked by `blorp/Makefile`'s
`link-test-compiler` with `-O0` (`TEST_COMPILER_FLAGS`, `:20`) and
`-DBLORP_MEMORY_DIAGNOSTICS=1` (`:162`). `triage/triage.sh` is the exact
command.

Each was copied in turn to the same path, so `argv[0]` matched. Both
compiled the same inputs from the same cwd, with the same flags, the same
output path and `BLORP_LEAK_CHECK=strict`: the tracked fixture, and the
gate's retained generated chain modules. They ran three alternating
rounds, and `/usr/bin/time -l` gave the retired instructions:

| Workload | Base | P0 |
| --- | --- | --- |
| `current_directory/basic` | 678,732,675; 685,166,547; **686,167,733** | **685,954,471**; 674,202,145; 685,214,729 |
| `imports_direct_chain` | **1,224,054,303; 1,211,228,411; 1,211,064,411** | **1,210,909,492; 1,212,482,781; 1,211,162,269** |

Readings over the ceiling are in bold:
- **The direct chain fails on the frozen base:** every base reading is over
  its ceiling, by about 1.2%.
- **The current-directory case straddles its ceiling on both compilers,**
  with one reading over on each side and both medians just under. The
  gate's 689,703,174 is higher than every triage reading. That's not
  explained, but it is probably the gate's different temporary output path
  or the machine's load at the time. This case is borderline and noisy,
  not a clear failure of the base.
- **The medians agree:** 685.2M against 685.2M, and 1,211.2M against
  1,211.2M.
- **P0 adds only a few allocations:** 72,750 against 72,779, and 97,956
  against 98,021. Both are far inside their ceilings, of 182,703 and
  212,848.
- **The emitted C is byte-identical between the two compilers,** for each
  workload.
- **No run leaked.**

So P0 doesn't cause either failure: their matched medians agree to within
0.03%. They're drift on main since the ceilings were last set (2026-11-29,
`655b5158a`). G1's gate (`5cb9f14a5`) passed them, so the drift arrived
between G1 and the frozen base. P0 doesn't waive them. A separate commit on
main should re-derive both ceilings from measured base readings. Until
then, a rerun of the two cases would still fail the chain and might fail
the current-directory case. The raw reports and C hashes are in `triage/`.

### Final revision-based cost

```sh
blorp/scripts/self-compile-cost 12fa4b87031537dd73a8f58cd9f1fc7e656d61f6 488e29b31e0511b95d3fc0aaf26878814638a63d --rounds 5 --optimize=-O2 --output /Users/keithphilpott/CLionProjects/blorp/build/record-reuse-p0-2026-11-30/self-compile-final
```

| Workload and measure | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 13,560,229 | 13,567,349 | +0.0525% |
| Fixed-input retired instructions, median of 5 | 14,513,031,743 | 14,534,386,588 | +0.1471% |
| Fixed-input peak heap, bytes | 200,446,791 | 201,451,791 | +0.5014% |
| Own-source allocations | 13,560,229 | 13,576,116 | +0.1172% |
| Own-source retired instructions, median of 5 | 14,519,645,688 | 14,542,849,614 | +0.1598% |
| Own-source peak heap, bytes | 200,446,790 | 201,532,025 | +0.5414% |

- **The fixed-input C is identical,** at `eb2bfd73e948e44f`, and all four
  strict runs balance with zero leaks.
- **Allocations pass their +0.1% ceiling.**
- **Instructions remain over the original +0.1% ceiling,** at +0.1471%.
  That is the overrun Keith accepted ("Close enough. Let's finalize P0."):
  a recorded exception, not a pass. The five samples on each side spread
  by about 0.19% (base) and 0.15% (candidate), so the overrun is within
  sample noise. They are in `self-compile-final/fixed-input-instructions.txt`.
- **The peak heap rises by about 1 MB,** as the lifetime audit above
  explains.

Raw samples are in `self-compile-final/`, and the log is
`self-compile-final.log`.
