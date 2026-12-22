# A yield moves the entering obligations it reads

Plan revision 1, 2026-12-22, written against main `098049cec`. It answers
item A2 of the review of the compiler's own generated C: 2,494 adjacent
`dup(v); drop(v);` pairs on the same local. Evidence, commands and raw files
are in the worktree's ignored `build/dup-drop-experiment/`.

**Status:** landed 2026-12-22. The soundness review found it sound, with a
missing verifier test and two plan corrections; the code review found four
nits. All are applied. Results are below the ceilings.

## Problem

`list.filter` keeps a `var` unchanged in the arm where the predicate fails:

```blorp
pure func filter(values: List[t], predicate: pure (t) -> Bool) -> List[t]:
    var kept: List[t] = []

    for value in values:
        if predicate(value):
            kept = kept.append(value)

    kept
```

The arm that skips the element compiles to a dup and a drop of `kept`
(`blorp_vl_6`), which cannot free anything:

```c
blorp_selection_14_arm_1:{
    const uint8_t blorp_vl_18=((uint8_t)0);
    blorp_list_dup_0_r399(blorp_vl_6);     /* +1 */
    blorp_list_drop_0_r399(blorp_vl_6);    /* -1 */
    blorp_vl_14=blorp_vl_18;
    blorp_vl_15=blorp_vl_6;
    goto blorp_selection_14_done;
}
```

The C compiler never removes atomic operations, so each skipped element
costs two atomic read-modify-writes. An arm that leaves several variables
unchanged acquires each, then drops each, so the pairs are not always
adjacent. This arm of `expressions.elaborate_value` leaves five Lists
unchanged:

```c
const uint8_t blorp_vl_873=((uint8_t)0);
blorp_list_dup_0_u820(blorp_vl_59);
blorp_list_dup_0_r255(blorp_vl_440);
blorp_list_dup_0_u1464(blorp_vl_62);
blorp_list_dup_0_r1233(blorp_vl_441);
blorp_list_dup_0_u1477(blorp_vl_69);
blorp_list_drop_0_u820(blorp_vl_59);
blorp_list_drop_0_u1477(blorp_vl_69);
blorp_list_drop_0_u1464(blorp_vl_62);
blorp_list_drop_0_r255(blorp_vl_440);
blorp_list_drop_0_r1233(blorp_vl_441);
blorp_vl_561=blorp_vl_873;
blorp_vl_562=blorp_vl_59;
/* ... seven more outputs ... */
goto blorp_selection_561_done;
```

## Is it worth it?

Both rewrites below were applied to a copy of the stage-2 self C and built
with the Makefile's flags (`clang -O2 -DBLORP_MEMORY_DIAGNOSTICS=0`). Every
variant compiled `HEAD`'s source to C byte-identical to the unmodified
compiler's. Machine: Apple M4, Apple clang 21.0.0.

- **Adjacent:** `dup(v);drop(v);` with nothing between, the same kind,
  helper and variable. 2,494 sites: 1,116 List, 920 union, 396 record and
  62 String.
- **Same run:** within a run of count statements with nothing else between,
  a `dup(v)` matched by a later `drop(v)` of the same helper. 4,708 sites.
  This is exactly what the fix removes (see "Spike").

| One self-compile | adjacent | same run |
| --- | ---: | ---: |
| pairs executed | 38,408,124 | 65,954,734 |
| atomic count operations removed | 14,360,520 | 44,506,764 |
| share of all 433,345,474 | 3.31% | 10.27% |
| retired instructions, median of 5 alternating | −0.64% | −2.22% |
| cycles, median of 5 | −6.3% | −4.8% |
| strict leak check of a diagnostic build | 0 leaked | 0 leaked |

81% of the executed adjacent pairs touch no count: the shared empty List, a
union variant without counted fields, or an uncounted String. Wall time is
not quoted: other sessions held the load average between 10 and 30, and
real time moved by ±30% between samples.

The brief's bar was 0.5% of retired instructions or 2% of count
operations, so the fix goes ahead. The count totals came from
`instrument_rc.py --kinds`, taken from the unlanded attribution repair
`c0b49ce0b`, because main's copy fails on today's runtime.

## Cause

A yielding arm discharges each obligation that enters its join
(`entering_discharges`, `own.brp:2917`). When the arm's last read of one is
its yield, the discharge is `LastReadInArm` with `last` equal to the arm's
step count. `leave_join` asks `transfer` only about the arm's own owners
(`own.brp:2816`):

```blorp
    ending ?= inserted.sources.terminal_owners(uses, step_count, span)
    result_source ?= outputs.value.value_source(inserted.sources, enclosing, first_value, span)
    result_transfer = result_source.transfer(ending, [], [], step_count, [])
```

`terminal_owners` lists only the arm's own sources, so an entering owner is
not "transferable here" and the output acquires: `leave_with` emits
`AcquireOwner` for the borrowed source (`own.brp:2509`). After the outputs,
the arm drops the obligation (`own.brp:2879`):

```blorp
    for discharge in discharges:
        match discharge:
            LastReadInArm(row):
                if row.last == step_count:
                    completed = completed.append(Inserted(DropOwner(row.owner, span)))
            DropOnEntry(_, _):
                void
```

These are the dup and the drop. No other source contributes: the spike
removes every adjacent and same-run pair, and changes nothing else in the
self C.

## Fix

**`own.brp`:** the yield's retiring rows are the arm's own ending owners
plus the entering obligations it reads last. `transfer` already decides
each output against those rows: an output whose source is the owner itself
moves it, and any other acquires. One retirement loop then drops whatever
did not move, in the same order as before.

```blorp
-- The entering obligations whose last read in a yielding arm is its yield at
-- `position`. Such an obligation has no slot in the arm, so the yield retires
-- it, at the yield's span, unless an output moves it.
private pure func read_by_yield(
    discharges: List[EnteringDischarge],
    position: Int,
    span: Span
) -> List[ScheduledDrop]:
    var rows: List[ScheduledDrop] = []

    for discharge in discharges:
        match discharge:
            LastReadInArm(row):
                if row.last == position:
                    rows = rows.append({ row | span = span })
            DropOnEntry(_, _):
                void

    rows
```

```blorp
    own_ending ?= inserted.sources.terminal_owners(uses, step_count, span)
    ending = own_ending.concat(discharges.read_by_yield(step_count, span))
    result_source ?= outputs.value.value_source(inserted.sources, enclosing, first_value, span)
    result_transfer = result_source.transfer(ending, [], [], step_count, [])
```

The separate discharge loop goes. This is the rule `leave_loop` already
follows: a loop edge retires every live loop-scope owner and lets its
outputs move any of them.

**`verify.brp`:** today a yield may move only an owner made in its arm
(`consume_yield`, `verify.brp:3839`), and only a loop exit may move an
enclosing owner. The `loop_floor: Option[Int]` parameter becomes a union
that says which enclosing owners an edge may move:

```blorp
private union EnclosingMoves:
    OwnBlockOnly
    LoopLocal(Int) -- the loop's first owner ordinal
    EnteringJoin(List[OwnerId])
```

Selection edges and loop entries pass `OwnBlockOnly`, loop exits
`LoopLocal(first_owner)`, and a join's yield `EnteringJoin(join.entering)`.
`verify_join_transfers` then checks the entering discharges against the
state *after* the yield's transfers (`verify.brp:4025` passes the state
before), so a move counts as the arm's one discharge. `verify_yield`, which
only the empty-carrier case called, folds into it.

Emission needs nothing: an `OwnedReturn` names its value, and owners never
reach the C. Constant evaluation needs nothing either: it already moves a
yield's owner by its function-wide slot, as it does a loop exit's.

## Soundness

- **Counts.** Before, the arm did `+1` (acquire) then `−1` (discharge) and
  moved the new owner. After, it moves the entering owner. The count
  operations differ only by that pair. Only other count operations run
  between them, and the entering owner's reference keeps the value alive
  throughout.
- **The verifier stays strict.** A yield may move an enclosing owner only if
  that owner enters its join, is still active in the arm and owns the
  yielded value. Moving it twice, or after the arm dropped or stored it,
  finds it discharged. An enclosing owner that does not enter the join is
  still rejected. The entering-discharge check still requires each
  yielding arm to discharge exactly the entering owners.
- **Abrupt arms.** Only `break` and `continue` arms are abrupt. They receive
  no entering obligations (their loop edge retires the loop's owners), so
  they are unchanged. `?=`'s error arm is a yielding arm that does not read
  the entering values, so it drops them on entry, as before.
- **Cell reuse and parameter reach.** Cell reuse (`cell_pairings`) pairs a
  construction with the nearest earlier unpaired drop in its list. The
  discharge drop this removes sat at the yield, the end of its arm's list,
  so no construction followed it and it never paired. The parameter reach
  walk (`reached_parameters`) carries a parameter's obligation into a join
  input from the owner its `OwnedReturn` names. That is now the entering
  owner itself rather than an acquisition pending on it, which the walk
  credited with the same origin once the entering owner dropped. Both were
  checked, and neither result changes.
- **Loop-carried variables.** A loop's header owner enters a join in its
  body through the loop rows (`join_entering`). The yield moves it into the
  join's result, whose owner the back edge then moves into the header, as
  in `list.filter`.
- **Nested joins.** An entering obligation that an inner join reads last
  goes into that step's drop bucket and enters the inner join. The outer arm
  counts it consumed there, and the inner yield moves it.
- **A value yielded twice** (result and carrier) moves once and acquires
  once, as for an arm's own owner. The acquisition precedes the edge, so it
  happens while the owner is live.
- **A projection of an entering value** is a borrow, so it acquires, and the
  owner retires after it, as before.

## Spike

The fix as above, in the worktree. Its compiler, compiling `HEAD`'s source,
writes C byte-identical to the same-run rewrite of the self C. So it
removes exactly those 4,708 pairs, and the measured −2.22% instructions,
−10.27% count operations and clean leak check are its stage-2 effect. Its
own self C (the modified source) has 0 adjacent and 0 same-run pairs, and
the verifier accepts every function of the compiler.

Size: `own.brp` +28 −11, `verify.brp` +74 −77, formatted: **+14**
production lines. After both reviews, `own.brp` is +31 −13 and `verify.brp`
+69 −77: **+10** production lines. Tests are +422.

## Ceilings

Bound to `self-compile-cost`'s fixed-input row, `--rounds 3`, on the final
commit, unless marked reported.

| Measure | Ceiling |
| --- | --- |
| production lines (`own.brp` + `verify.brp`) | +30 |
| fixed-input allocations | +0.05% |
| fixed-input instructions | +0.1% |
| stage-2 instructions (reported) | expected about −2% |
| stage-2 allocations (reported) | expected ±0.01% |
| adjacent and same-run pairs in the self C | 0 |

Test lines are reported separately. A ceiling exceeded stops the change
for the coordinator.

## Results

`blorp/scripts/self-compile-cost bd8f7619d d7902176e --stage2 --rounds 3
--output build/join-yield-cost`, on the development Mac (arm64, macOS 26)
under load averages of 25 to 46 from other sessions. Base `bd8f7619d` is
main; candidate `d7902176e` is this change before the code review's nits,
which renamed two bindings and reworded one comment. The raw samples are in
the worktree's ignored `build/join-yield-cost/`.

| Measure | Base | Candidate | Change | Ceiling |
| --- | ---: | ---: | ---: | --- |
| fixed-input allocations | 20,905,445 | 20,866,439 | −0.19% | +0.05% |
| fixed-input instructions | 24,054,244,233 | 24,039,535,025 | −0.06% | +0.1% |
| own-source instructions | 23,825,278,270 | 23,667,938,238 | −0.66% | |
| stage-2 allocations | 20,905,445 | 20,905,445 | 0 | ±0.01% |
| stage-2 instructions | 23,662,233,739 | 23,160,512,961 | −2.12% | about −2% |
| production lines | | | +10 | +30 |

The fixed-input C differs, as it must: the candidate emits none of the pairs.
The stage-2 compilers write identical C. The candidate compiler does a little
less work at stage 1 because it inserts fewer operations and emits less C.
The final self C, written by the candidate compiling its own source, has 0
adjacent and 0 same-run pairs.

`make -C blorp test` passed on the change with 5,568 tests and none failing.
The fixture compiles in 75,424 allocations and runs in 29.

## Tests

Each new or changed test below, except the `owner_types` one, fails on
main's `own.brp` and `verify.brp` and passes with the fix; every other test
in both suites passes on both.

- `test_own/ownership_transfer.test.brp`, through a new helper
  `moves_through_yield` (the arm's yield moves the owner, and the arm
  neither acquires from it nor drops it):
  - three existing tests asserted the old acquire-and-drop and now assert
    the move: "a statement if takes the dying accumulator", "a loop in a
    join arm takes the entering owner" and "a yield moves arm owners into
    carriers" (two unchanged Lists in one arm);
  - "an unchanged arm around a break moves the header": the `else` arm
    moves a loop header's owner around a nested `break`, which moves it into
    the loop's result instead;
  - "an arm that reads an unchanged value moves its owner": a read before
    the yield does not stop the move;
  - "an unchanged value yielded twice moves once and acquires once": the
    result moves the entering owner and the carrier acquires from it.
- `test_verify/ownership_transfer.test.brp`, raw IR: a yield may move an
  entering owner it leaves unchanged; it may not move an enclosing owner that
  does not enter its join, an entering owner that does not own the yielded
  value, an entering owner its arm dropped, or one entering owner twice. The
  oracles were proved on mutants: a verifier that lets a yield move any
  enclosing owner fails only the non-entering test, and one that checks the
  discharges before the yield rejects the accepted form.
- `test_own/owner_types.test.brp`, "dense rows follow parent, edges, arms
  and loop headers": its nested arm yielded the outer arm's input, which
  enters the nested join, so the fix moves it and the arm's acquisition row
  vanished. The arm now yields the borrowed parameter, which it must still
  acquire, so the test still witnesses an owner introduced in a nested arm.
  The outer arm's unread input now drops first, and the witness checks that.
  This test passes on main and with the fix.
- `test_compile/strings.test.brp`, "arms that leave List, String and record
  variables unchanged move them to their joins": the new fixture
  `fixtures/join/unchanged.brp` has an `if` without `else` in a loop,
  `match` arms that skip, a record kept around a `break`, one List yielded
  twice and joins nested three deep, plus a constant through the nested
  joins, so that constant evaluation runs the moves too. Main's compiler
  emits same-run pairs in each of its five functions and the fix in none. It
  runs under the strict leak check, with its compile allocations under a
  ceiling of 85,000.

## Not fixed here

Waste the same experiment saw, from the review's static counts:

- a field dup'd from a record that is dropped soon after: 2,232 sites;
- a value built, lent to a call and dropped right after: 1,236 sites;
- a payload dup'd, then its whole union dropped: BORROWED_ARM_INPUTS_PLAN.

None of them sits in a run of count operations, so none is in the numbers
above.
