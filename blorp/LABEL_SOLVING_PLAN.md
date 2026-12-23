# Label solving: what `own.solve_labels` costs, and what it can save

**Status:** spiked and measured on 2026-12-23 at `535d04a5a`. Landing 1 is
this commit: it visits instances callee first, reads an instance's rows
only once it is queued, and appends to the callers lists in place, for 2%
to 2.5% fewer instructions and 3.16% fewer allocations in a self-compile,
with the same C. The brief asked for 3% fewer instructions; it was accepted
at that on 2026-12-23. It was measured on `535d04a5a` and then rebased over
three emit commits (`0b04068fb`, `5161ed29f`, `5cf942213`) that do not
touch `own`. A cheaper pre-check, the one candidate left with a real gain, needs a
liveness walk the scan does not have: it is a question for Keith, at the
end.

## Problem

A `sample` profile of an `-O2` self-compile on main `4c435761c` (5,873
samples, `blorp/scripts/attribution/run --stage build --stage profile
--stage report`) puts `own.insert_ownership` at 37.3% of samples inclusive
and `own.solve_labels` at 17.2%. NEXT.md ("Record reuse follow-ups") already
named label solving a candidate: U2 of
[`UNION_REUSE_PLAN.md`](UNION_REUSE_PLAN.md) added about 0.8% of
instructions, two thirds of it extra label-solving insertions.

`solve_labels` (`src/common/codegen/own/own.brp`) queues every unpinned
instance whose call facts nominate a parameter, and analyses each queued
instance whose tried labels own more than its current ones: `analyse` is a
whole ownership insertion with the tried rows, then the reach walk. It keeps
the insertion only when the walk confirms every tried parameter. A flip
re-queues the callers that pass a parameter into the flipped position and
drops every caller's kept insertion. `inserted_instances` then inserts every
instance with no kept insertion once more, with the final labels.

## Measurements

Counters came from a scratch copy of `blorp/src` with `debug.log` at the end
of `solve_labels`, built by the base compiler (`build/label-spike/` in the
spike's worktree; the patches are in the notes folder named in "Raw data").
Its C for the compiler's own source is byte-identical to the base's.

| Self-compile | Numbered order (base) | Callee first (candidate) |
|---|---:|---:|
| Instances; call edges | 8,406; 26,130 | 8,411; 26,151 |
| Queued at the start | 792 | 792 |
| Loop steps | 364,501 | 33,644 (4 passes) |
| Visits of a queued instance | 2,028 | 1,682 |
| Analyses (instances analysed) | 1,827 (1,471) | 1,599 (1,472) |
| Analysed twice; three times or more | 177; 65 (at most 8) | not counted |
| Kept when made | 1,063 | 999 |
| Not kept: some tried parameter unconfirmed | 764 | 600 |
| of them fruitless: nothing flipped | 574 | 390 (68 on a second analysis) |
| Flips (instances that flip) | 1,253 (1,161) | 1,209 |
| Re-queues (caller already queued) | 2,175 (939) | 2,086 |
| Kept insertions a callee's flip dropped | 344 | 170 |
| Kept to the end | 719 | 829 |
| Insertions by the final pass | 7,687 | 7,582 |
| Insertions in all, against one per instance | 9,514 / 8,406 | 9,181 / 8,411 |

The candidate's column counts its own source, which has five more instances;
the base order measured on the same base source gave 1,604 analyses, 396
fruitless, 160 dropped kept insertions and 837 kept to the end.

So 1,108 of 1,827 analyses (61%) build an insertion that is thrown away, and
1,161 instances flip, each re-queueing about 1.7 callers.

**Where `solve_labels`'s samples go** (`4c435761c`, 1,011 samples, counted
once per call path):

| Part | Samples | Share of `solve_labels` |
|---|---:|---:|
| `analyse` | 709 | 70% |
| its insertion (`insert_contracted_function`) | 603 | 60% |
| of which `complete_joins` | 490 | 48% |
| of which `insert_loop` | 227 | 22% |
| the reach walk (`reached_parameters`) | 83 | 8% |
| the cell pairing (`cell_pairings`) | 18 | 2% |
| outside `analyse` | 302 | 30% |
| releasing the loop's four-row scrutinee (`blorp_record_release_956`) | 101 | 10% |
| appending to the callers lists (`blorp_list_append*_r756`) | 108 | 11% |

The last two are not analysis at all. Each loop step built a heap tuple of
four `get`s (`queued`, `instances`, `labels`, `callers`) before it knew the
instance was queued: 364,501 allocations, 23.3 MB, 1.7% of the compile's
allocations (`tables/allocations.md`), plus a count pair on each row. The
callers lists copied on every append, because `callers.get` shares the row
it returns: 26,151 copies of 945,009 slots (`tables/copies.md`).

The final pass's insertions cost 883 samples for 7,687 functions, and the
analyses' 603 for 1,827: an analysed function's insertion costs about three
times an average one, since the functions that reuse are the large ones.

## Hypothesis

Label solving pays for insertions it throws away and for loop steps that
do nothing. Visiting callees first should cut the analyses a callee's later
flip invalidates (344) and the fruitless re-tries that callee labels not yet
settled cause; reading the rows only for a queued instance removes the
per-step tuple. The solver's comment already holds that the order changes
only the work, never the fixpoint; every candidate must leave the C
byte-identical, which tests that claim on real input.

## Candidates

| Candidate | Verdict | Evidence |
|---|---|---|
| A. Read an instance's rows only once it is queued | Accept | 364,501 tuples fewer |
| B. Empty a callers row before appending to it | Accept | the append is in place in the generated C; 26,151 copies fewer |
| C. Visit callees first: depth-first postorder, passes until none re-queues | Accept | analyses 1,827 → 1,599, dropped kept insertions 344 → 170 |
| D. Reuse more kept insertions in the final pass | Reject | none is reusable; see below |
| E. A cheaper pre-check before `analyse` | Design question | see "For Keith" |

**C** replaces the numbered cursor, which rose 728 times to reach a caller
numbered after its callee and walked down again, with a postorder computed
once (`callee_first_order`). A flip re-queues callers, which come later in the
same pass except across a cycle of calls; a pass that re-queues anything is
followed by another, and the fourth pass found nothing.

**D.** `kept` already holds every analysis insertion whose inputs are final.
An insertion is dropped for one of two reasons: the reach walk left a tried
parameter unconfirmed, so its own rows were not the final ones, or a callee
flipped afterwards, which changes how the caller passes that argument
(`pass_arguments` with `OwnedPositions`). In the candidate, 121 instances end
with a dropped insertion whose own rows equal their final labels; each lost
it to a callee's later flip, so none can be reused.

**Instructions, stage-2 proxy.** Compilers built at `-O2` by the base
compiler, all compiling one source per round set (`/usr/bin/time -l`, load
average 25 to 45). A, B and C together: base 21.526, 21.570 and 21.655 G,
candidate 21.048, 21.102 and 21.163 G, so −2.22%, −2.17% and −2.28%. C alone,
with the counters and without A: −1.86% in one run. The same binary drifts
by up to 0.5% between runs here, which hides A (−1.0% to +0.1%) and B
measured alone; allocations, which do not drift, are in "Cost".

**Output identity.** The compiler's own source and all 358 fixture programs
that declare `main` under `test/test_compile/fixtures/` compile to the same
C, exit status and diagnostics under both compilers (253 write C), for the
stage-2 pair above and for the seed-built pair.

## Cost

`blorp/scripts/self-compile-cost 535d04a5a CANDIDATE --rounds 3`, Apple M4.
Two runs: `93b45d37d` has Landing 1's final compiler source, and `5d201fedd`
the same code before the review's three small fixes (a missing `queued` row
is an internal error, the pass stops at the first failure, a comment). The
fixes touch no hot path: both candidates make exactly the same allocations.

| Measure | Base | Candidate | Change |
|---|---:|---:|---:|
| Fixed-input allocations, both runs | 20,996,707 | 20,332,721 | −3.16% |
| Fixed-input peak heap, bytes, both runs | 286,833,371 | 286,847,267 | +0.005% |
| Fixed-input instructions, median of 3, `93b45d37d` | 24,079,391,398 | 23,576,159,364 | −2.09% |
| Fixed-input instructions, median of 3, `5d201fedd` | 23,342,517,326 | 22,770,563,776 | −2.45% |
| Own-source allocations, `93b45d37d` | 20,996,707 | 20,342,521 | −3.12% |
| Own-source instructions, median of 3, `93b45d37d` | 23,916,774,657 | 23,644,286,326 | −1.14% |
| Own-source instructions, median of 3, `5d201fedd` | 23,559,786,635 | 22,935,980,704 | −2.65% |

Production lines: `own.brp` +141, −83, so +58. Test lines:
`owned_parameters.test.brp` +27. The fixed-input C is identical in both runs
(`189022d7da8f4252`). Stage-2 rows are not reported: the change emits
nothing new.

The instruction rows differ because of load, not code. In the first run (load
45 to 100) the fixed-input rounds were 23.355, 23.319 and 23.343 G against
22.830, 22.771 and 22.765 G, so each pair gained 2.2% to 2.5%. In the second
(load about 100) they were 24.079, 23.907 and 24.286 G against 23.197,
23.576 and 23.646 G: the base alone spread 1.6%, and the pairs gained 1.4%
to 3.7%. Allocations, which do not depend on load, agree to the allocation.
Landing 1 saves between 2% and 2.5% of instructions; a quiet machine would
narrow that.

**Ceilings, from the brief.** Instructions at least 3% lower: missed, at
−2.09% and −2.45%. Allocations not higher: met, −3.16%. Production lines at
most +60: met, +58.

**Tests.** The own and verify suites pass on `93b45d37d` (407 tests, no
leaks). `owned_parameters`' new "ownership reaches a caller visited before
its callee" fails, alone, when the repeat passes are removed: `forward`
keeps `[False, False]`. The existing mutual-recursion test settles in one
pass. The same mutant also changes the self-compile's C and one fixture's
C (`lookup_errors/append_modules.brp`), so the repeat passes do work on
real input. The fixture comparisons ran on `5d201fedd`'s compiler, whose
labels and output the review's fixes cannot change.

## For Keith: a pre-check before `analyse`

The candidate still makes 1,599 analyses and keeps 829, so 770 insertions,
of the largest functions, are thrown away. 390 of those analyses confirm
nothing: the scan nominated a parameter that reaches an in-place operand or
an owned callee position, and the reach walk found it unconsumed.
`call_facts` is a forward scan with no liveness, so it cannot tell whether
the nominated use is the value's last. 210 more confirm some tried
parameters and not others, and 170 lost their insertion to a callee that
flipped in a later pass, which takes a cycle of calls at or below the
callee.

From the samples, skipping all 390 fruitless analyses would save about 2% of
a self-compile, and a perfect oracle for all 770 about 4%; a pre-check costs
some of that back. It would add a per-parameter "the nominated use can be a
last use" fact to the scan, a backward walk over each nominated function, and
it changes which parameters are tried, so it must be shown never to change a
label: a parameter it filters out must be one the reach walk could not
confirm. Under `blorp/AGENTS.md` that is a new mechanism and needs approval.

**Q1.** Should a plan for the pre-check be written, with a spike that counts
the fruitless analyses it removes and measures its own cost?

## Raw data

The notes folder `label-solving-cost/` of the coordinating session holds a
copy of this record, the counter patches and the logs. In the spike's
worktree: `build/label-spike/` (scratch compilers, counter output, the
fixture comparison) and `build/label-spike/cost-93b45d37d/` and
`build/label-spike/cost-5d201fedd/` (the `self-compile-cost` samples). The
profile is the attribution run's
`build/attribution-4c435761c/profile/sample.txt`.
