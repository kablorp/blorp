# A `for` loop's list element costs four atomic count operations

Plan revision 2, 2026-12-22, written against main `bd8f7619d`. Item A1 of
the generated-C review. The spike is the unlanded branch
`spike/for-loop-lent-elements` (`131c72ffd`, never lands). Evidence is in
the worktree's ignored `build/lent/`.

**Status:** landed; "Results" holds the measurements.
The soundness review found the design sound, with 0 blockers, 3
should-fixes and 5 nits. Revision 2 folds in the fixes:
- an index test checks its index at the node;
- join arms stay strict;
- the cost column is measured;
- tests pin the header's acquisition and verify's merge rule.

## Problem

A `for` loop over a list of counted values pays four atomic reference-count
operations per element, even when the body only reads the element:

1. `blorp_list_get_0_X` retains the element into an `Option`.
2. The arm's binder acquires it again.
3. The binder releases it at its last use.
4. `blorp_union_drop_N` drops the `Option`.

A record element pays two more, for each counted field the body reads.

**Reproduction** (`build/lent/probes/example.brp`):

```blorp
record Point {
    name: String,
    x: Int
}


pure func total_length(paths: List[String]) -> Int:
    var total = 0

    for path in paths:
        total = total + path.length()

    total


pure func total_x(points: List[Point]) -> Int:
    var total = 0

    for point in points:
        total = total + point.x + point.name.length()

    total
```

`blorp/build/blorp compile example.brp --library-root blorp/standard_library -o example.c`
on main gives this for `total_length`'s iteration. The `(void)` lines are
dropped and the statements are split one per line:

```c
blorp_loop_3_header:{const int64_t blorp_vl_5=blorp_h_5;const int64_t blorp_vl_6=blorp_h_6;
struct blorp_string* blorp_runtime_8={0};
const uint8_t blorp_runtime_8_some=blorp_list_get_0_s(blorp_vl_0,blorp_vl_5,&blorp_runtime_8); /* retain 1 */
const struct blorp_u_0 blorp_vl_8=blorp_runtime_8_some?((struct blorp_u_0){.tag=blorp_v_0_0,.payload.blorp_up_0={.blorp_uf_0=blorp_runtime_8}}):((struct blorp_u_0){.tag=blorp_v_0_1});
struct blorp_string* blorp_vl_10;
goto blorp_selection_3_node_2;
blorp_selection_3_node_0:{struct blorp_string* const blorp_vl_9=blorp_vl_8.payload.blorp_up_0.blorp_uf_0;
  blorp_string_retain(blorp_vl_9);                                   /* retain 2 */
  blorp_vl_10=blorp_vl_9;goto blorp_selection_3_arm_0;}
blorp_selection_3_node_1:{goto blorp_selection_3_arm_1;}
blorp_selection_3_node_2:{if((blorp_vl_8).tag==blorp_v_0_0)goto blorp_selection_3_node_0;goto blorp_selection_3_node_1;}
blorp_selection_3_arm_0:{const int64_t blorp_vl_12=blorp_int_add(blorp_vl_5,blorp_vl_11);
  const int64_t blorp_vl_13=blorp_string_codepoint_length(blorp_vl_10);
  blorp_string_release(blorp_vl_10);                                 /* release 1 */
  const int64_t blorp_vl_14=blorp_int_add(blorp_vl_6,blorp_vl_13);
  blorp_union_drop_0(blorp_vl_8);                                    /* release 2 */
  blorp_h_5=blorp_vl_12;blorp_h_6=blorp_vl_14;goto blorp_loop_3_header;}
blorp_selection_3_arm_1:{blorp_union_drop_0(blorp_vl_8);…goto blorp_loop_3_break;}}
```

`total_x`'s arm pays six: the same four, plus `blorp_string_retain` of
`point.name` with its release, because the binder's record is dropped
before the field's last use.

**Expected:** no count operation for an element the body only reads, and
exactly one acquisition at a use that keeps it.

**How much it costs the compiler.** One self-compile at `098049cec`,
counted with the four count macros instrumented in the stage-2 compiler's
C. The C was byte-identical to the uninstrumented build's:

| Read | Static sites (managed) | Atomic RC operations | Share of 433,345,474 |
| --- | ---: | ---: | ---: |
| `for` loop element | 1,866 (1,375) | 88,944,762 | 20.5% |
| explicit `.get` match | 1,084 (502) | 55.57 M | 12.8% |

The for-loop operations split almost evenly across the four steps: get
22.47 M, binder acquire 22.40 M, binder release 21.61 M, Option drop
22.47 M.

## Background

`lower` turns a list loop into a counted loop whose condition is a call of
the List runtime's `get`. `for_condition`
(`blorp/src/common/codegen/lower/lower.brp:2886`):

```blorp
    match iteration:
        ListInput(iterable, element, option, _):
            builder.define_value(
                CallValue(specialized.RuntimeFunction(ListGet(element, option)), [iterable, index]),
                specialized.UnionType(option.some.variant_owner()),
                span
            )
```

`list_selection` (`lower.brp:2910`) matches that `Option` the way a
written `match` would. Its `Some` arm receives the payload as an arm input
through `BorrowPlace(UnionField(root, field))`:

```blorp
    selection: ConcreteSelection = {
        nodes = [
            specialized.EnterArm(match_arm_id(0), arguments),
            specialized.EnterArm(match_arm_id(1), []),
            specialized.TestVariant(root, option.some, decision_node_id(0), decision_node_id(1))
        ],
        entry = decision_node_id(2)
    }
```

`own` gives every managed arm input its own owner (`build_inputs`,
`blorp/src/common/codegen/own/own.brp:1238`). The edge's borrowed payload
leaves through `leave_with` (`own.brp:2509`), called for each edge
argument from `insert_selection_edge` (`own.brp:2641`). That is where the
binder's acquisition is scheduled:

```blorp
        BorrowedResult(borrow):
            owner = owner_id(next_owner)

            {
                entries = entries.append(
                    Inserted(AcquireOwner(owner, { value = value, source = borrow }, span))
                ),
                transfer = OwnedReturn(value, owner),
                next_owner = next_owner + 1
            }
```

The binder is released at its last use in the arm. The condition block
owns the `Option`, which each arm drops.

Lent arm inputs are the subject of the unlanded
`BORROWED_ARM_INPUTS_PLAN` (`c738f6b72` on `claude/cool-chaum-ccd753`).
Its decisions 1 to 3 await Keith. This plan neither implements it nor
depends on it.

## Proposed solution

A list loop needs neither an `Option` nor an arm input. The loop already
holds the list and an index, and the element is a projection of the list
at that index, just as a record field is a projection of its record.

- **`lower`** tests `TestListIndex(index)` against the list itself, which
  becomes the selection's scrutinee. Arm 0's body starts with
  `IndexedElementValue(list, index)`, and the loop variable binds to it.
  There is no `get` call, no `Option` and no arm input.
- **`own`** treats `IndexedElementDefinition` exactly as
  `ReadRecordFieldDefinition`: its result borrows the list
  (`PayloadBorrow`), and its acquisition plan is `Projection`. It borrows
  while the list outlives every use (`projection_lasts`). Otherwise it
  acquires once, at the use that keeps it (a store, a yield, a loop
  transfer), as a field does. Own gains no ownership rule.
- **`verify`** learns index facts. A `TestListIndex` must read a visible
  `Int`, or it fails with `list index test must read an Int`. Its yes branch
  records the index in the root list's `LengthBounds`. Each loop arm starts
  with the {list, index} pairs that every edge into it proved.
  `IndexedElementDefinition` requires such a pair, or it fails with
  `indexed element lacks its index bound guard`. Its liveness and borrow
  checks are a record field's.
- **`evaluate`** tests `0 <= index < length`, and reads the element as an
  `ElementOf` projection.
- **`emit`** renders `if((uint64_t)index<(uint64_t)(list)->length)` and
  `list->values[index]`. These are two new cases, with no formatting
  change.
- **`check` and `specialize`** drop the `DesignatedOption` from
  `ListIteration`, and `lower` drops it from `ListInput`: only
  `for_condition` read it. Specialization stops instantiating
  `Option[element]` for each loop.

**Why the borrow is sound.**

- `prepare_list_input` (`lower.brp:1553`) lowers the iterable before the
  loop, and the loop reads it, so its owner is outside the loop. A loop
  never discharges an outer owner inside itself (`LoopScope.pre_blocks`).
- If the body reassigns the `var` that names the list, the loop header
  takes its own reference at entry (`AcquireAtEntry`). The iterable's list
  then stays alive and unchanged, and an append through the `var` copies,
  because the count is at least two.
- Values are single-assignment and a List value never changes, so an index
  test that held at an arm's entry holds throughout the arm.
- `break` and `continue` leave the arm through loop transfers. An element
  that a transfer carries outlives the arm, so it acquires there. Blorp has
  no `return`, and `?=` is not allowed in loops.

**Alternatives rejected.**

- **(X)** Project the element on the selection edge and pass it as a lent
  arm input. This keeps edges projecting and arms receiving, but the lent
  input is `BORROWED_ARM_INPUTS_PLAN`'s `LentJoinParameter`, which overlaps
  Keith's open decisions 1 and 2. Y does not preclude X later.
- **(B)** Keep the `Option` and make `ListGet` lend. It saves two of the
  four operations, the get's retain and the `Option`'s drop, unless arm
  inputs can be lent. It also needs a new concept: a call result that
  borrows.
- **(C)** General borrowed bindings, scopes (b) and (c) of the unlanded
  plan. They would also cover explicit `.get` matches (12.8%), but they are
  broader, scope (b) broke in abrupt arms, and they need Keith.

**Owning phases:** `lower` for the shape, `verify` for the index facts,
and `evaluate` and `emit` for rendering. Own's projection rule is reused
unchanged (rule 8).

## Code

**Lower: values and decision nodes** (`lower.brp`, `ValueOperation` and
`LoweredDecisionNode`):

```blorp
    ListElementValue(Int, ValueId)
    -- A list loop's element: the list's element at the loop's index, which
    -- the iteration's TestListIndex proved in bounds. It borrows the list.
    IndexedElementValue(ValueId, ValueId)
```

```blorp
    TestLiteral(ConcretePatternPlace, LiteralPattern, DecisionNodeId, DecisionNodeId)
    -- Whether the index lies in the scrutinee list's bounds, 0 included.
    TestListIndex(ValueId, DecisionNodeId, DecisionNodeId)
    EnterArm(SelectionEdge)
```

A selection now reads the index as well as its scrutinee, so
`loop_tail_reads` uses a `selection_reads` helper that adds each
`TestListIndex` index.

**Lower: the loop's condition** (`for_condition` and `list_selection`
after the change). The condition is the list itself, and the selection is
built as lowered nodes: it no longer passes through `ConcreteSelection`,
because a pattern place cannot name a run-time index.

```blorp
        ListInput(iterable, _, _):
            { builder = builder, value = iterable }
```

```blorp
private pure func list_selection(list: ValueId, index: ValueId, next_value: Int) -> BuiltSelection:
    {
        next_value = next_value,
        selection = {
            scrutinee = list,
            nodes = [
                EnterArm({ arm = match_arm_id(0), definitions = [], arguments = [] }),
                EnterArm({ arm = match_arm_id(1), definitions = [], arguments = [] }),
                TestListIndex(index, decision_node_id(0), decision_node_id(1))
            ],
            entry = decision_node_id(2)
        }
    }
```

Neither loop kind has an arm input any more, so `bind_item` replaces
`for_inputs`. A range loop binds its variable to the index. A list loop
defines the element first in arm 0's body and binds the variable to it.
`for _ in` binds nothing:

```blorp
-- A loop binds its variable without an arm input: a range loop to the index,
-- and a list loop to the element at the index, which its body borrows from
-- the list before anything else.
private pure func bind_item(
    pending: PendingFor,
    bindings: List[Option[ValueId]],
    index: ValueId,
    next_value: Int
) -> ForItem:
    empty: ExpressionBuilder = { next_value = next_value, entries = [] }

    match (pending.iteration, pending.item):
        (_, None):
            { builder = empty, bindings = bindings }
        (ListInput(list, element, _), Some(id)):
            read = empty.define_value(IndexedElementValue(list, index), element, pending.span)

            {
                builder = read.builder,
                bindings = bindings.set(id.binding_number(), Some(read.value))
            }
        (RangeInput(_, _, _), Some(id)):
            { builder = empty, bindings = bindings.set(id.binding_number(), Some(index)) }
```

`for_selection` can no longer fail, so it returns a `BuiltSelection`.

**Own** (`build_definition`). The element is a projection, and it shares
the record field's result and acquisition plan:

```blorp
        IndexedElementValue(list, index):
            list
                .borrow_argument(sources, enclosing, first_value, definition.span)
                .map(pure func(parent): IndexedElementDefinition(parent, index))
```

```blorp
                ReadRecordFieldDefinition(_, argument) | IndexedElementDefinition(argument, _):
                    Ok(BorrowedResult(PayloadBorrow(argument.argument_value())))
```

```blorp
    acquisition_plan: AcquisitionPlan = match operation:
        ReadRecordFieldDefinition(_, _) | IndexedElementDefinition(_, _):
```

`borrowed_extents` (`own.brp:1817`) extends a parent's extent through
`IndexedElementValue(parent, _)` as it does through
`ReadRecordFieldValue`. The callable-fact table at `own.brp:4933` reads
the parent's row. `TestListIndex` passes through `insert_selection` and
`append_selection_blocks`.

**Verify.** `LengthBounds` gains `indices: List[ValueId]`.
`merge_bounds` intersects it, and `refine_lengths` keeps it. A new
branch rule reads:

```blorp
-- An index test proves the index in the root list's bounds on its yes branch.
private pure func index_branches(
    index: ValueId,
    root_type: TypeRef,
    facts: List[PlaceFact],
    span: Span
) -> Result[DecisionBranches, Diagnostic]:
    root: ConcretePatternPlace = { value_type = root_type, route = MatchRoot }
    element ?= root_type.list_element_type(span)
    bounds = root.length_bounds(facts)

    yes = root.put_constraint(
        ListLengths({ bounds | indices = bounds.indices.append(index) }),
        facts
    )

    Ok({ yes = Some(yes), no = Some(facts) })
```

`verify_selection` checks each `TestListIndex`'s index where the
selection stands, since emit reads it there:

```blorp
            TestListIndex(index, _, _):
                match state.facts.known_value(index, scrutinee.span):
                    Err(error):
                        failure = Some(error)
                    Ok(known):
                        if known.value_type != IntegerType(Int64Format):
                            failure = Some(
                                verification_error(scrutinee.span, "list index test must read an Int")
                            )
```

It returns, beside its end, the {list, index} pairs that every edge into
each arm proved (`VerifiedSelection.bounded`). A selection without an
index test keeps no rows, so ordinary matches allocate nothing more.
`verify_loop_match` adds each arm's pairs to its entry facts. Join arms
get none, because `lower` never puts an index test in a join. The element
itself is checked like this:

```blorp
    -- The index test that proved the pair also checked the index is an Int.
    if state.bounded.contains({ list = list, index = index }):
        definition.definition_value(element, parent, None)
    else:
        Err(verification_error(span, "indexed element lacks its index bound guard"))
```

Result checking sends `IndexedElementDefinition` to
`verify_projection_borrow`, as it does a record field, and the callable
policy walk treats it as a record field.

**Evaluate.** `test_holds` takes the slots and window, so it can read the
index:

```blorp
        own.TestListIndex(index, _, _):
            match (scrutinee, slots.source_value(window, SlotSource(index), span)):
                (ListConstant(elements), Ok(Int64Constant(position))):
                    Ok((position >= 0).and(position < elements.length()))
```

**Emit.** Two cases:

```blorp
        -- One unsigned comparison tests both bounds: a negative index wraps
        -- above every length.
        own.TestListIndex(index, yes, no):
```

The first renders the comparison through `c_selection_branch`. The
second, `IndexedElementDefinition(parent, index)`, renders
`parent->values[index]`, as `ListElementDefinition` already does for a
constant position.

**Check and specialize.** `CheckedIteration.ListIteration` and
`ConcreteIteration.ListIteration` become `(expression, element)`, and
`ListInput` becomes `(list, element, initial)`. The removal of the Option
deletes `specialize.brp:7234`'s translation of `Option[element]` and the
type it adds to `statement_types` (`specialize.brp:3689`). The other
pattern sites lose one `_`.

**The C after the change**, for the same two loops:

```c
blorp_loop_3_header:{const int64_t blorp_vl_5=blorp_h_5;const int64_t blorp_vl_6=blorp_h_6;
goto blorp_selection_3_node_2;
blorp_selection_3_node_0:{goto blorp_selection_3_arm_0;}
blorp_selection_3_node_1:{goto blorp_selection_3_arm_1;}
blorp_selection_3_node_2:{if((uint64_t)blorp_vl_5<(uint64_t)(blorp_vl_0)->length)goto blorp_selection_3_node_0;goto blorp_selection_3_node_1;}
blorp_selection_3_arm_0:{struct blorp_string* const blorp_vl_8=blorp_vl_0->values[blorp_vl_5];
  const int64_t blorp_vl_10=blorp_int_add(blorp_vl_5,blorp_vl_9);
  const int64_t blorp_vl_11=blorp_string_codepoint_length(blorp_vl_8);
  const int64_t blorp_vl_12=blorp_int_add(blorp_vl_6,blorp_vl_11);
  blorp_h_5=blorp_vl_10;blorp_h_6=blorp_vl_12;goto blorp_loop_3_header;}
blorp_selection_3_arm_1:{…goto blorp_loop_3_break;}}
```

```c
blorp_selection_3_arm_0:{const blorp_r_0 blorp_vl_8=blorp_vl_0->values[blorp_vl_5];
  const int64_t blorp_vl_11=blorp_vl_8.blorp_rf_0_1;
  const int64_t blorp_vl_12=blorp_int_add(blorp_vl_6,blorp_vl_11);
  struct blorp_string* const blorp_vl_13=blorp_vl_8.blorp_rf_0_0;
  const int64_t blorp_vl_14=blorp_string_codepoint_length(blorp_vl_13);
  …goto blorp_loop_3_header;}
```

Neither loop has a count operation left.

## Scope and non-goals

The change touches `lower`, `own`, `verify`, `evaluate`, `emit` (two
render cases), the iteration's types in `check` and `specialize`, and their
tests. This goes beyond the brief's "lower, own, the List runtime": the
verifier must prove the new projection, and every phase that walks owned
IR must render it. The List runtime itself does not change.

Not in this change:

- Explicit `.get` matches (12.8%). They are scope (c) of the unlanded
  plan.
- An owned iterable whose body ends in a terminal `if` or `match`. Its
  loop arms run in a `MatchLoop` prefix without extents, so
  `projection_lasts` sees no extent, and the element and its fields still
  acquire once per iteration. This is correct but not free. A refinement,
  "an owner backed outside the nearest loop outlives every block of that
  loop", would fix it. The compiler's own source has no such loop.
- `BORROWED_ARM_INPUTS_PLAN`, and emit's scaffolding and naming, which
  another session is changing. Rebase over it.

The dup-drop session changes own's `leave_join` and verify's
`consume_yield`. No function is shared with this change.

## Risks and unknowns

The spike answered whether the approach is sound and worth doing.

- **Spike result:** `make -C blorp test` passes. The fixpoint holds: the
  spike's stage-2 compiler compiling its own source writes byte-identical
  C. Atomic RC operations in a self-compile fell 22.7% (433.3 M to
  334.9 M). That is more than the 20.5% measured directly, because element
  fields now borrow too. Two probes ran correct and leak-free under ASan,
  UBSan and `BLORP_LEAK_CHECK=strict`. They cover strings, records, kept
  and appended elements, `break`, `continue`, nested lists, the list's
  `var` reassigned in the body, a growing carried list, an owned temporary
  iterable, terminal-match bodies, `for _`, constants, captures and
  yields.
- **The verifier stays strict.** The only new acceptance is a projection
  guarded by an index fact. Facts are added only to loop arms' entry
  states, so none reaches a loop header or the code after an inner loop.
  The review confirmed this by reading the code.
- **Verify's cost.** The spike built per-arm rows for every selection.
  The change builds them only for a selection with an index test.

## Testing

Each test fails before the change, except where noted.

- **`test_own/for_loop_elements.test.brp`** (new; add it to
  `COMPONENT_SOURCES` in `blorp/test/driver/driver.brp`). Each case counts
  the element projections that own borrowed or acquired:
  - a lent `List[String]` element acquires nothing;
  - a record element's field read borrows, and nothing acquires;
  - an element appended to a carried list acquires exactly once;
  - an element carried out by `break` acquires once;
  - `continue` acquires nothing;
  - an inner loop over a lent row borrows both levels;
  - reassigning the list's `var` in the body still lends the element;
  - `for _ in` defines no element.
  - a loop whose body appends to the iterated list's `var` enters with one
    acquisition (the header's), and its element still borrows.
- **`test_verify/for_loop_elements.test.brp`** (new; add it to
  `COMPONENT_SOURCES`). Each case mutates an owned loop that verifies
  unchanged, and checks the exact message:
  - a test whose yes and no are swapped fails with `indexed element lacks
    its index bound guard`;
  - an element read at another `Int`, the carried `sum`, fails the same
    way;
  - an arm that a second, unproved edge also enters fails the same way;
  - a test of the list in place of its index fails with `list index test
    must read an Int`;
  - a test of an `Int` scrutinee fails with `list pattern operation
    requires a List place`.
- **`test_evaluate`**: a constant built by a `for` over a list, including
  a `break`, evaluates. It passes before the change too, as a regression
  guard.
- **`test_emit`**: an emitted list loop contains the unsigned bound test
  and no `blorp_list_get`.
- **e2e** (`test/test_compile/fixtures/source_loops/elements.brp`, a case
  in `control.test.brp`). Loops over strings, records and nested lists
  break, continue, append, and carry their element out (a yield, a store,
  a capture). They run under strict leak checks with an exact allocation
  count.

**How a broken change is caught:** temporarily drop the yes-branch index
in `index_branches`, and only the verify cases and every loop that reads
its element fail. Temporarily make `projection_lasts` always true, and the
append and `break` own cases fail, as do the e2e leak checks.

**Commands:**

```bash
make -C blorp
```

```bash
make -C blorp test-component-codegen
```

```bash
make -C blorp test
```

The bootstrap fixpoint and the cost come from
`blorp/scripts/self-compile-cost bd8f7619d CANDIDATE --rounds 3 --stage2`.

## Cost ceilings

Set before implementation from the spike (`131c72ffd`). Its cost came from
`blorp/scripts/self-compile-cost 098049cec 131c72ffd --rounds 3 --stage2`.
Raw samples are in `build/lent/cost/`. The host is Apple M4, loaded by
other sessions throughout (load average 25 to 30).

- **Stage 1** is the candidate compiler, built by the pinned seed,
  compiling the base's source. It measures what lowering, ownership and
  verification cost.
- **Stage 2** is the base's source compiled by each side's compiler, then
  measured on the same input. It measures the emitted code.

Production lines are added minus deleted under `blorp/src`, after
formatting.

| Measure | Spike | Ceiling |
| --- | ---: | ---: |
| production lines | +189 | +200 |
| test lines | +2 | +600 |
| stage 1 allocations | 20,912,396 → 20,885,630 (−0.13%) | ≤ base |
| stage 1 peak heap | 332.6 MB → 282.5 MB (−15.1%) | ≤ base |
| stage 1 instructions | 23.535 G → 23.459 G (−0.32%) | ≤ base + 0.3% |
| stage 2 allocations | 20,912,396 → 20,912,396 (0%) | ≤ base |
| stage 2 instructions | 24.009 G → 22.862 G (−4.78%) | ≤ base − 1% |
| stage 2 atomic RC operations | 433.3 M → 334.9 M (−22.7%) | ≤ base − 15% |

The spike's stage-2 compilers wrote identical C (`0eed66111fea24b3`).

## Acceptance criteria

- [ ] The own cases pass. The lent element cases report 0 acquisitions,
      and the stored element cases report exactly 1.
- [ ] Each verify mutation fails with its exact message.
- [ ] `make -C blorp test` passes.
- [ ] The candidate's stage-2 compiler compiles its own source to C
      byte-identical to its stage-1 output.
- [ ] The e2e fixtures report 0 leaked under `BLORP_LEAK_CHECK=strict`.
- [ ] `example.brp`'s emitted loops contain no `blorp_list_get`, retain,
      release or `union_drop`.
- [ ] Every ceiling above holds.

## Release strategy

One squashed commit, landed with `scripts/land`. No seed rotation is
needed: the new source uses nothing the pinned seed lacks. To back it out,
revert the commit.


## Results

The implementation was rebased onto main `41b001880` and measured against
it there, as the WIP commit `732513b50` that landed squashed. The cost
came from `blorp/scripts/self-compile-cost 41b001880 732513b50 --rounds 7
--stage2`; its raw samples are in `build/lent/cost-rebased/`.

| Measure | Result | Ceiling |
| --- | ---: | ---: |
| production lines | +183 (+371, −188) | +200 |
| test lines | +865 (+868, −3) | +865, corrected from +600 |
| stage 1 allocations | 20,866,401 → 20,733,157 (−0.64%) | ≤ base |
| stage 1 peak heap | 331.2 MB → 281.1 MB (−15.1%) | ≤ base |
| stage 1 instructions | 23.178 G → 22.984 G (−0.84%) | ≤ base + 0.3% |
| stage 2 allocations | 20,866,401 → 20,866,401 (0%) | ≤ base |
| stage 2 instructions | 22.841 G → 21.643 G (−5.25%) | ≤ base − 1% |
| stage 2 atomic RC operations | 433,345,474 → 332,978,794 (−23.2%) | ≤ base − 15% |

The stage-2 compilers wrote identical C (`b21e8b32d7059bd1`). On its own
source, stage 1 runs 0.40% fewer instructions.

- **Instruction noise.** Retired instructions on this host vary by about
  1% between identical runs while other sessions load it: the same binary,
  on the same input, spread 0.8% over three runs with `BLORP_THREADS=1`,
  so the noise is not the thread pool's. An earlier 3-round run against `bd8f7619d`, at load
  average 35, read stage 1 at +1.04% on the fixed input and +0.04% on its
  own source. The 7-round run above, at load average 11 to 18, settles it:
  on the fixed input, 5 of the 7 candidate samples are below the base's
  lowest.
- **Test lines.** Test-line ceiling corrected by the coordinator from +600
  to +865 (standing budget delegation, AGENTS.md): the soundness review
  added verify-merge, non-list scrutinee and header-acquisition cases. Most
  of the growth is in the verify suite's IR mutations and the 273-line e2e
  fixture, built from the spike's two probes. The own suite counts over
  `own.ownership_blocks`, the walk that emit uses, rather than its own copy
  of the traversal.
- **RC operations.** Counted as in "Problem", before the rebase: the
  implementation's stage-2 compiler, with its count macros instrumented,
  compiling `098049cec`'s source. No for-loop `get` call remains; explicit
  `.get` calls are unchanged.
- **Fixpoint.** On the rebased commit, the stage-1 compiler and the
  stage-2 compiler built from its output both compile `blorp/src/main.brp`
  to byte-identical C (sha256 `5839e247…`, 45,534,814 bytes).
- **Gates.** `make -C blorp test` passes on `732513b50`: 5,586 cases, 0
  failures.
- **e2e fixture.** It prints the same output with the base compiler and
  with the candidate, with 104 allocations balanced under
  `BLORP_LEAK_CHECK=strict`. Its `get` call sites go from 18 to 0.
- **Vectorization.** clang now vectorizes a `for` over `List[Int]` (2
  lanes, interleaved 4), which it did not before (`NEXT.md`, SIMD).
- **Reviews.**
  - Soundness review (Opus) of revision 1 and the spike: sound, with 0
    blockers, 3 should-fixes and 5 nits, all folded in.
  - Code review of the implementation: land after fixes, with 0 blockers,
    2 should-fixes and 4 nits. The fixes were a dead `DesignatedOption`
    import and the `NEXT.md` entry. Two comment nits were taken; the
    `indices` dedupe nit was not, since only the loop emits the test.

