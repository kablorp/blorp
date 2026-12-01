# Make the constant evaluator faster

Status: approved on 2026-11-29. It follows Keith's decision 10 in
[`CTFE_PLAN.md`](CTFE_PLAN.md#keith-2026-11-29): L4 landed whole, and making
the evaluator faster comes next. Two soundness review rounds shaped it, and
the spike they asked for is under [Measurements](#measurements). Keith
accepted D1 to D3 as recommended ("Accept all"). There are two landings, E1
and E2, and one candidate after them, E1b. E1 landed on 2026-12-01 as
c7758c1f8, and E2 lands with its record below.

## Problem

`evaluate` (`src/common/codegen/evaluate/evaluate.brp`) computes every
constant while compiling, by running its verified ownership IR. It takes about
3,000 instructions per step at `-O2`, and the compiler that `make` built then
ran at `-O0`, 6 to 8 times slower. (`make` builds at `-O2` since T1 of
[`TEST_SPEED_PLAN.md`](TEST_SPEED_PLAN.md); the Seed workflow's compiler B is
still `-O0`.) L4 made the compiler's own names a constant
(`PROGRAM_NAMES`, `src/common/syntax/names.brp:125`), so every program that
imports the compiler's syntax modules computes about 50 Dict insertions while
it compiles:

| Cost, measured 2026-11-29 | Before L4 | After L4 |
| --- | --- | --- |
| Component suites, CPU, back to back | 192.5 s | 209.1 s (+8.6%) |
| `lookup_errors/append_modules` compile, `-O0` | 8.76 G instructions | 10.02 G (+14.5%) |
| Self-compile, own source, `-O2` | 14.61 G | 14.80 G (+1.26%) |

One Dict insertion costs about 4.0 M instructions at `-O2`. User constants pay
the same rate: a 100,000-element table takes 0.6 s at `-O2` and about 3.4 s at
`-O0`.

## Background

A Dict insertion is 1,285 steps, and each step costs about 3,150
instructions. So there are two levers: fewer steps, and cheaper steps.

**Fewer steps: calls into builtin wrappers.** A function whose body is
`builtin("label")` is a function instance of its own. A call to it costs its
call step, the wrapper's steps (it defines each parameter, then applies the
operation) and its return: about 3.8 steps beyond the operation itself.
`check` already turns direct calls of five builtins into runtime calls: the
ones that reuse their first operand, so that the operand can move in
(`declared_call_target`, `src/common/analysis/check/callables.brp:155-164`,
from 90f684248). Every other builtin is still reached through its wrapper, and
trait methods always are, because `specialize` selects their body
(`specialize.brp:4105-4114`, `:4727-4738`). Int `+` is
`Addable.add`, whose body is `builtin("int.add")`
(`standard_library/int.brp:40-42`).

The spike counted the calls into wrappers by label:

| Wrapper calls | Dict, 3,000 insertions | `table(100k)` | `sieve(100k)` |
| --- | --- | --- | --- |
| Primitive trait methods: Int `+ - * == < %`, String `==` | 220,378 | 200,000 | 396,826 |
| Plain functions: `string.byte_at`, `byte_value`, `length`; `list.get`, `length`, `repeat` | 179,141 | 0 | 316 |
| Steps a call into them costs | 1,512,735 (38.7%) | 800,000 (30.8%) | 1,588,568 (26.9%) |

Native code has the same wrappers: `total = total + index * index` calls
`/* int.add */ blorp_f_3`, which calls `blorp_int_add`.

**Cheaper steps: the machine copies its own state.** Each step reads the top
block, copies its operation list and ending, builds a new `RunBlock` with the
next position, and drops the old one (`evaluate.brp:1419-1432`, `:1592-1596`).
Most of the copying is that machine state, not the values a constant computes:

| `-O2` samples, self time | Dict, 10,000 keys | `table(400k)` |
| --- | --- | --- |
| Dup and drop helpers | 45.2% | 40.7% |
| The run loop's own body (`run_initializer`) | 21.5% | 23.8% |
| `next_step` | 5.6% | 7.0% |
| List helpers | 5.8% | 7.0% |
| `malloc` and `free` | 6.0% | 4.5% |

The hottest unions are `Control` (`blorp_u_390`), its `BlockEnding` (389),
`ConstantValue` (220), `Slot` (386) and `Step` (397). Rebuilding `Control`,
its `BlockEnding` and the `Step` that carries it, with `next_step` itself,
takes about 26% of the samples.

## Proposed solution

### E1: a primitive trait method is its operation

E1 makes a trait-method call whose selected body is a builtin into a call of
the operation. That covers every wrapper call in `table` and `sieve`, and 55%
of them in the Dict workload.

- **The fact.** `check` already records which bodies are builtins:
  `AcceptedBody.BuiltinBody(operation, span)`
  (`src/common/analysis/check/signatures.brp:191`). E1 carries it into the
  checked model as an explicit variant of a function's elaboration, so that
  `specialize` reads it rather than recognising a body by its shape.
- **The predicate.** `specialize` asks one question of a selected trait-method
  body: is it a builtin, and with which operation? Both sides of a call ask
  it.
  - Preparation: `prepare_call` (`specialize.brp:4105-4114`) then requests no
    instance for it. It does request the layout of the call's result type,
    which until now the wrapper's written signature requested. That matters
    for `Bool`: `translate_boolean` needs a sealed instance of the result
    union (`specialize.brp:4541-4548`). Requesting a layout that is already
    present is harmless.
  - Translation: `translate_call` (`:4727-4738`) gives it the target
    `RuntimeFunction(operation)`, made concrete by the match `translate_call`
    already has for a written builtin call (`:4743`). That match moves into a
    function that both use.
  - Every trait-method builtin today is a primitive: integer, UInt8 and Float
    arithmetic, equality, ordering, and String `+` and `==`. Their operations
    take no type arguments, so the call's substitution is the one they use.
    The designated `Bool` of `equals` and `less_than` is resolved as for a
    written call. `ConcurrencyParallelMap` is not a trait method, and the
    predicate answers no for it by variant.
- **Callable values.** A trait method used as a value keeps its wrapper.
  Callable operands request the body through `operand_requests`, which E1
  leaves alone.
- **Ownership.** `own` passes a runtime call's operands by the operation's
  rule (`reuses_first_operand`, `own.brp:1479`). For these primitives no
  operand moves in, except String `+`'s left operand, which now can.
- **What changes for constants.** E1 removes steps, and the step count is the
  operations limit. So a constant can do more before the 7,500,000-step limit
  stops it: the README's "roughly a quarter of a million elements" grows, and
  E1 updates that figure (rule 13).
- **Failures.** The calls running when a constant fails no longer include the
  wrapper. The renderer points at the nearest place in the user's own source
  (`evaluate.brp:136-138`), and a test pins that it still does. Depth counts
  nested calls, and a wrapper's body calls nothing but its operation, so
  removing it lowers the deepest point by at most one. None of the
  primitives is an operation L3 left unhosted, so the not-yet-available
  diagnostic and its span are unaffected.
- **Effect, from the spike.** Calls into primitive trait-method wrappers cost
  about 834,000 of the Dict workload's steps (−21%), 800,000 of `table`'s (−31%)
  and 1,587,000 of `sieve`'s (−27%). The evaluator gains at once. A program's
  C calls the operation directly, so the compiler's own C, and with it the
  `-O0` test compiler, gains only after a seed rotation carries E1.

**E1, measured 2026-11-30,** rebased onto 35288b5a2 for landing, at +27
production and +252 test lines. `check` publishes
`ElaboratedBuiltin(operation, body)`, built at the one elaboration site from
the accepted `BuiltinBody`. It keeps the body, which a use as a value and the
natives still need, so the operation is stored twice; both copies come from
that one site, and recovering the operation from the body's shape would be the
worse heuristic. `specialize` asks one predicate, `builtin_method`, on both
sides of a trait-method call, and the written-call match is now
`concrete_operation`, shared by both.

Two premises moved. A user may write a trait-method builtin that takes type
arguments, such as `implements Sized for List[T]` with
`builtin("list.length")`, so the operation is made concrete under the selected
body's own substitution, as its wrapper instance was, not the caller's; a test
covers it. And no result layout needs requesting: preparation already requests
every expression type of the caller, and a test of an unannotated `if left ==
right` with no written `Bool` passes.

Steps, by the counter on 86af62257 and its candidate: `table.brp` 2,600,025 to
1,800,025 (-30.8%), `sieve.brp` 5,908,295 to 4,320,991 (-26.9%), `dict.brp`
3,913,077 to 3,031,565 (-22.5%). No primitive trait-method wrapper is called.
Fixed-input self-compile against 35288b5a2, its parent at landing, 5 rounds:
allocations -0.10%, peak heap -0.02%, instructions -0.33% (-0.49% against
8a26f5b70, before main's later changes); the C differs, as every program's
does. Own source: instructions -0.27%. A table built in a loop and summed in
another now fits the limits up to 416,665 elements, from about 288,000, and
the README says roughly 400,000.

The value-use path, a builtin trait method passed as a callable, is covered by
the e2e case `list/supplement/bounds`, whose `.map(to_string)` passes Int's
builtin `to_string` and needs its wrapper. The new suite's value-use and
comparison tests were cut as overlapping that case, the `Orderable` e2e case
and the oracles.

### E2: the running block lives in the run loop's variables

The innermost block's operations, its next position and its ending move into
`run_initializer`'s variables, beside `slots` and `window`. The block stack
holds only the blocks below it. A step reads one operation and adds one to an
Int, with no `Step`, no new `RunBlock` and no `controls.set`.

- **Sites.** Every place that pushes, pops or reads the top of `controls`
  swaps the running block with the stack instead:
  - entering a call (`call_entry`) and returning to the suspended caller,
    which saves its running block in `Suspended`;
  - entering and leaving a join arm (`EnterArm`, `LeaveJoinArm`);
  - starting a loop, finishing a loop block and running the next;
  - the readers of the stack: `too_long`, `innermost_loop` and the offsets
    `top + 1`, `top + 2` and `position + 2`. For these readers the running
    block is the top.
- **Effect.** At most −26% of the instructions per step, the sampled share of
  the per-step rebuild, less the new swaps on 171,000 joins and the calls. The
  floor that justifies the landing is −15%. The step count is unchanged.
- **Unchanged.** The semantics, the limits and every failure text, including
  which loop a too-long failure names.

**E2, measured 2026-12-01,** at +13 production and +97 test lines, net of
removals. Steps and instructions per step were measured on 2b0ddfeff; E2 then
rebased onto cce795b37, which adds 3eda5f031's library change and the `-O2`
test compiler between them. The running block is one variable of a new record, `RunningBlock`: its
operations, the position of the next and its ending. The same record is a
stack entry's payload (`RunBlock`), a suspended call's block and a call's
entry. So a swap moves a whole block, and no site can replace a block's
operations while keeping a stale position or ending. A step is
`block = { block | next = block.next + 1 }`, which reuses the record's cell.

- A join pushes the running block and its arm, and the edge runs. A loop
  pushes the running block and the loop, and its body runs.
- A call saves the running block in `Suspended` and pushes nothing.
- An edge's ending, an arm's yield and a break resume the block below.
- A match tail pushes the arm and runs the edge; a recur runs the body.
- `Step`, `next_step` and `entered_blocks` are gone.

Steps, by the counter adapted to E2's loop, are identical to the parent's on
all three workloads, as is every other count, and so is each workload's C.
Instructions per step at `-O2`, the median of three interleaved rounds, less
`baseline.brp`'s:

| Workload | Steps | Parent | E2 | Change |
| --- | --- | --- | --- | --- |
| `table.brp` | 1,800,025 | 3,198 | 2,653 | −17.0% |
| `dict.brp` | 3,031,565 | 3,196 | 2,618 | −18.1% |
| `sieve.brp` | 4,320,991 | 3,010 | 2,519 | −16.3% |

Both sides were built with `cc -std=c11 -O2` from each revision's
`blorp/build/blorp.c`, on an Apple M4 with macOS 26.7.1 and Apple clang
21.0.0, and run as `blorp compile <workload> -o <file> --library-root
blorp/standard_library` under `/usr/bin/time -l`. The raw rounds are in the
worktree's `build/evalspeed/e2-instructions.txt`.

The step's record update still costs four reference-count operations: the
reused cell releases the operation list and the ending, and the new record
acquires them again. A scratch variant that kept the position in a variable of
its own, and so held it twice, ran 3.2% fewer instructions per step on
`table.brp`, 0.8% on `dict.brp` and 2.0% on `sieve.brp`. That is the cost of
record-cell reuse in `own` and `emit`, which could move the fields an update
keeps, so it is recorded here and the representation stays one record.

**E2's allocation cost, and Keith's decision.** `RunningBlock` holds a List
and a union, so it is a heap record, where the old `Control` union carried the
same fields inline. Each call, join and loop entry therefore allocates one:
the Dict workload's test-compiler allocations rose from 2,261,881 to 3,099,545
net of its baseline, about 279 more per insertion (+36%). The fixed-input
self-compile against cce795b37, 5 rounds: allocations +0.10% (13,877 more,
from computing the compiler's own constants), peak heap unchanged,
instructions -0.23%, and the C identical. That exceeds E2's allocation ceiling
of +0.05%. Keith decided on 2026-12-01 to keep the record ("Keep the record")
rather than hold the block as three loop variables, which would avoid the
allocations but let the three disagree; the ceiling is +0.11% by that
decision. Storing a record of several counted fields inline, as a union's
payload already is, would remove the cost, and is recorded as a compiler
follow-up.

### E1b, after E1: plain builtin functions

`declared_call_target` could make every builtin-bodied function's direct call
a runtime call, not only the five that reuse an operand. That is the other
45% of the Dict workload's wrapper calls: −17% more of its steps, by the
spike.

The plain builtins need more than the primitives do:

- generic operations (`list.get`, `list.length`) need the callee's type
  arguments, as `admit_call_type` gives the three List updates today;
- results such as `Option[UInt8]` from `string.byte_at` need their union's
  layout requested, since no written signature does it.

E1b is measured and planned after E1, not briefed now.

### After E2

Measure again, then decide among these:

- **E1b**, as above.
- **Record-cell reuse.** `{ r | ... }` would reuse a uniquely owned record's
  cell in place. The L3 review estimated about 1.5× for the evaluator, and it
  helps every program. It is a compiler change in `own` and `emit`, so it
  gets its own plan.
- **Per-step temporaries.** The run loop resets four `Option`s and `List`s on
  every step (`evaluate.brp:1588-1591`).
- **A compiled form**, as CTFE_PLAN.md's "Later" records.

## Code

**E1.** At a trait-method call, preparation requests the selected body's
instance (`specialize.brp:4105-4114`):

```blorp
model.TraitMethod(method):
    match method.selected_method_body(semantic, checked.traits, call.span):
        Err(error):
            Err(error)
        Ok(selected):
            selected.body.prepare_body_instance(selected.arguments, checked, prepared, call.span)
```

and translation calls it (`:4727-4738`):

```blorp
Ok(selected):
    context.keys
        .runtime_instance(selected.body, selected.arguments, call.span)
        .map(pure func(id): UserFunction(id))
```

After E1 both ask the selected body first. A builtin body requests nothing
and is translated to its operation. Any other body is an instance, as before:

```blorp
-- Preparation.
Ok(selected):
    match checked.builtin_operation(selected.body):
        Some(_):
            Ok(prepared)
        None:
            selected.body.prepare_body_instance(selected.arguments, checked, prepared, call.span)

-- Translation.
Ok(selected):
    match context.builtin_operation(selected.body):
        Some(operation):
            operation.concrete_operation(context, call.span).map(pure func(concrete): RuntimeFunction(concrete))
        None:
            context.keys
                .runtime_instance(selected.body, selected.arguments, call.span)
                .map(pure func(id): UserFunction(id))
```

**E2.** Today a step goes through `next_step` (`evaluate.brp:1419-1432`):

```blorp
match controls.get(top - 1):
    Some(RunBlock(operations, next, ending)):
        match operations.get(next):
            Some(operation): Ok(Operate(operation, RunBlock(operations, next + 1, ending)))
            None: Ok(Finish(ending))
```

and the loop stores the rebuilt block (`:1592-1596`):

```blorp
match controls.next_step(top, call):
    Ok(Operate(operation, advanced)):
        controls = controls.set(top - 1, advanced)
```

After E2 the loop holds the running block:

```blorp
-- The innermost block: its operations, the next to run, and its ending.
-- The block stack holds the blocks below it.
var operations: List[own.OwnershipOperation] = entry.operations
var next = 0
var ending: BlockEnding = entry.ending

while outcome.is_none():
    match operations.get(next):
        Some(operation):
            next = next + 1
            -- ... the step, as today
        None:
            -- ... the ending, as today; entering or leaving a block swaps
            -- these three with the block stack
```

## Alternatives rejected

- **A fast path in `evaluate` for wrapper calls.** It would repeat in the
  evaluator a fact `check` owns, and native code would keep its wrappers.
- **Building the test compiler, or only `evaluate`, at `-O2`.** Constants
  would evaluate 6 to 8 times faster in tests. But the compiler is one
  translation unit, so `evaluate` cannot be optimized alone. The test
  compiler is the diagnostics build, and building all of it at `-O2` takes
  longer.
- **A builtin String hash.** It would cut a Dict insertion's steps, but
  `Hashable for String` is ordinary Blorp (`standard_library/string.brp:93`).
  E1b removes most of its cost, the `byte_at` and `byte_value` round trips.
- **A bytecode machine now.** A flat array per function, with integer jumps,
  would also make a step cheaper. E2 removes the same copies with a much
  smaller change. Revisit it if E2 falls short.

## Scope and non-goals

- E1 touches `check` (the elaboration's builtin variant), `specialize`
  (preparation, translation and the shared concretization), the README's
  limit figure, and the tests that pin emitted C or instances, such as
  `int.add` in `test_emit/test_builtin_functions.brp` and
  `test_specialize/test_constant_instances.brp`.
- E2 touches only `evaluate.brp` and its tests.
- Not in scope:
  - E1b;
  - the five operations L3 left unhosted, which wait for Keith's libm
    decision;
  - emit still writing C for functions only initializers reach;
  - record-cell reuse.

## Risks and unknowns

- **E1 changes every program's C.** No program's output changes, but
  exact-C tests and fixture compile ceilings move. The fixpoint holds because
  B and C share the change.
- **E1's layouts.** A primitive returns an Int, a Float, a UInt8, a String or
  the designated `Bool`. Today the `Bool` instance may be requested only
  through a wrapper's written `-> Bool`, so E1's preparation requests each
  builtin call's result layout itself, and a test covers a program whose only
  comparison is an unannotated `a == b`. E1b has the same trap for its
  `Option` and `Result` results.
- **E2's offsets.** E2 shifts every offset into the block stack. The tests
  below pin each place that reads the stack.
- **The estimates.** E1's figures come from the spike and its counts, so they
  are measured, not guessed. E2's are an upper bound from self-time samples.

## Dependencies

None. E1 and E2 are independent. E1 goes first because it removes the most
steps. Neither needs a seed rotation: E1 changes how the compiler compiles,
not a primitive.

## Testing

- **E1.**
  - An exact-C test: Int `+` emits `blorp_int_add` at the call, and no
    `int.add` wrapper is emitted.
  - A trait method used as a callable value still has its wrapper, and the
    callback runs.
  - `==` and `<` on Int and Float produce `Bool`, and String `+` moves its
    left operand when that is its last use.
  - A module whose only comparison is `if a == b`, with no written `Bool`,
    compiles and runs.
  - A constant that runs too long in a loop of Int additions keeps its
    message and points at the user's call, as today.
  - The oracle fixtures (`test/test_compile/fixtures/constant/oracle/`) still
    agree. Breaking E1 so that `+` targets subtraction must fail the integers
    oracle.
  - A too-long failure inside library code still points at the user's call.
- **E2.**
  - The constant-evaluation suite
    (`test/test_common/test_codegen/test_evaluate/`) and the oracles pass
    unchanged.
  - New cases:
    - a loop in a caller, with a callee that runs too long, names the
      caller's loop;
    - a nested loop;
    - a call inside a join arm.
- **Commands.** Run the focused suites with
  `make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<files>`,
  then `make -C blorp test INSTRUCTION_CHECK=on`.

## Acceptance criteria

The workloads are `dict.brp` (3,000 insertions), `table.brp` (100,000) and
`sieve.brp` (100,000), from the scratchpad's `evalspeed/`; the brief copies
them into the worktree's `build/evalspeed/`. Steps are counted by re-applying
the spike's counting diff to both the parent and the candidate. Instructions
come from `/usr/bin/time -l` with an `-O2` build of each.

- **E1.**
  - The counter shows no call into a primitive trait-method wrapper.
  - Steps fall by at least 25% on `table.brp`, 20% on `sieve.brp` and 15% on
    `dict.brp`.
  - Every fixture's output is unchanged.
  - Fixed-input self-compile instructions do not rise. The candidate is built
    by the seed, so this row measures specialize's new question against the
    fewer instances it then lowers.
- **E2.**
  - The instructions per step fall by at least 15% on `dict.brp` and
    `table.brp`.
  - The steps are identical, by the same counter.
  - Every failure text is byte-identical.
- **Both.** The component suites' CPU time is reported against a back-to-back
  run of the parent. The estimate is in D3.
- **Each landing.** The ceilings hold, the gates pass, and CI is green.

## Ceilings

These bind the fixed-input row of `scripts/self-compile-cost PARENT CANDIDATE
--rounds 5`. The line ceilings are estimates from these sketches, so
exceeding one stops the landing for a growth audit.

| Landing | Instructions | Allocations | Peak heap | Production lines | Test lines |
| --- | --- | --- | --- | --- | --- |
| E1 | +0% | +0.05% | +0.1% | +70 | +260 (was +150) |
| E2 | +0.1% | +0.11% (was +0.05%, Keith 2026-12-01) | +0.1% | +70 | +100 |

**E1's test ceiling was corrected on 2026-11-30** by the coordinator, under
the standing delegation for routine budget corrections (`../AGENTS.md`), from
+150 to +260. The growth audit found work the sketch missed, not bloat: the
new suite needs a harness that runs a source over the real library through
every phase, the evaluator and `emit` (about 96 lines), and the tests the plan
requires. The audit's trims were made first: two tests that overlapped
existing coverage were cut, from +306 to +252.

## Decisions for Keith

Keith accepted all three on 2026-11-29, as recommended.

- **D1. E1 changes every program's C.**
  - Recommended: yes. A primitive trait-method call becomes its operation
    everywhere, and its wrapper is emitted only for a use as a value.
  - The alternative is a fast path inside `evaluate`, which repeats check's
    fact there.
- **D2. Order.**
  - Recommended: E1, then E2. Then measure, and choose among E1b, record-cell
    reuse, the per-step temporaries and a compiled form.
- **D3. What to expect.**
  - E1 and E2 together are estimated at about 0.6 times the Dict workload's
    evaluation cost: 0.79 × 0.78. That recovers about 40% of L4's +16.6 s,
    leaving the component suites about +5% over pre-L4.
  - Recommended: accept that as these two landings' goal. Getting back to
    pre-L4 needs E1b and record-cell reuse too, which are planned after the
    measurement.

## Measurements

**Setup.** An Apple M4 on macOS 26.7.1 with Apple clang 21.0.0. The compiler
was built from 655b5158a (L4 on main) with `clang -std=c11 -O2 -g`. The
samples are 1 ms `sample` runs over 1.9 s and 1.6 s.

**The counter.** Steps were counted by a scratch variant of `evaluate.brp`,
never to land, which ends evaluation with a diagnostic naming its counts once
a constant's steps exceed 1,000:

- the run loop's steps, its value definitions, the calls among those and the
  runtime-operation calls among those;
- joins, loops, owner acquisitions and drops; the remaining steps are block
  endings;
- the calls into a wrapper, by label, with the steps each costs: the
  wrapper's operations and its return.

The scratch counter recognises a wrapper by its body's shape: parameters, one
runtime call, and owner steps. That is acceptable in a scratch counter, and
it is why E1 reads check's fact instead.

| Workload | Steps | Calls | Runtime calls | Wrapper calls | Their steps | `-O2` instructions |
| --- | --- | --- | --- | --- | --- | --- |
| `dict.brp`, 3,000 insertions | 3,913,077 | 1,051,582 | 564,140 | 399,519 | 1,512,735 | 12.39 G |
| its key-building baseline | 57,013 | 21,002 | 15,001 | 6,000 | 21,000 | 0.25 G |
| `table.brp`, 100,000 | 2,600,025 | 900,004 | 700,002 | 200,000 | 800,000 | 8.24 G |
| `sieve.brp`, 100,000 | 5,908,295 | 1,381,143 | 790,225 | 397,142 | 1,588,568 | 17.84 G |

The Dict workload's wrapper calls, by label:

| Label | Calls |
| --- | --- |
| `int.add` | 85,388 |
| `int.multiply` | 68,605 |
| `string.byte_at`, `string.byte_value` | 53,962 each |
| `list.get` | 39,817 |
| `int.equals` | 35,293 |
| `list.length` | 22,923 |
| `int.less_than` | 14,524 |
| `string.length`, `int.remainder` | 8,456 each |
| `string.equals` | 8,101 |

`table`'s are `int.multiply` and `int.add`, 100,000 each. `sieve`'s are
`int.add` (202,986) and `int.less_than` (193,459), with 697 others.

**Derived figures.**

- A Dict insertion is (3,913,077 − 57,013) / 3,000 = 1,285 steps, at
  (12.39 G − 0.25 G) / 3.856 M = 3,150 instructions a step.
- E1's share: the primitive trait-method calls' steps, at the measured 3.79
  steps per Dict call and 4 per `table` and `sieve` call.

The workloads, the counter's diff (`counter-wt/`) and the raw samples are in
the session scratchpad's `evalspeed/`; E1's brief copies them into the
worktree.
