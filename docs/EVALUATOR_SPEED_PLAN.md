# Make the constant evaluator faster

Status: approved on 2026-11-29. It follows Keith's decision 10 in
[`CTFE_PLAN.md`](CTFE_PLAN.md#keith-2026-11-29): L4 landed whole, and making
the evaluator faster comes next. Two soundness review rounds shaped it, and
the spike they asked for is under [Measurements](#measurements). Keith
accepted D1 to D3 as recommended ("Accept all"). There are two landings, E1
and E2, and one candidate after them, E1b. E1 landed on 2026-12-01 as
c7758c1f8, and E2 as f573daaad. The measurement after E2, on 2026-12-18, chose
E1b. It was planned from a spike and had one soundness review. Keith accepted
D4 and D5 on 2026-12-18, as recommended ("Accept both"). E1b lands with its
record below, and the evaluator pauses after it.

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

### E1b: a builtin function's direct call is its operation

E1b does for a direct call what E1 did for a trait-method call: when the
callee's body is a builtin, the call becomes a call of its operation. After
E1, these calls are what remains of the wrapper calls, such as
`string.byte_at` and `string.byte_value` in a String's hash: 21% of the Dict
workload's steps, and 22% of `PROGRAM_NAMES`'s.

- **Where: in `specialize`, not `check`.** The earlier sketch put E1b in
  check's `declared_call_target` (`check/callables.brp:189`), which already
  makes the five update builtins `RuntimeTarget`s. But `check` does not know a
  generic callee's type arguments, and `specialize` already has what E1 built.
  `builtin_method` names a selected body's operation. `concrete_operation`
  makes that operation concrete under the body's own substitution. A direct
  call is a selected body too: `DeclaredBody(declaration)` with the call's
  concrete type arguments. So E1b adds no fact and no new concretization.
- **One predicate for every call.** `selected_builtin(functions,
  mocked_targets, selected)` answers whether a selected body runs as its
  operation. It says no when a test mocks the body, and otherwise asks
  `builtin_method`. E1's two trait-method sites call it too, so the mock check
  is written once instead of in four places. The spike did not make this
  refactor. It wrote a separate `declared_builtin` for direct calls, so its
  pair of a mock check and `builtin_method` appears three times.
- **Preparation.** `prepare_call`'s `UserFunction` arm asks before
  `prepare_user_call`. A failure to make the type arguments concrete is
  reported, as `prepare_user_call` reports it. The spike folded it into "not
  a builtin" and left `prepare_user_call` to report it. A builtin needs no
  instance, and its result needs no layout request of its own: preparation
  already requests every expression type of the caller, as E1 found for
  `Bool`. The `Option[UInt8]` of `string.byte_at` is such a type.
- **Translation.** `translate_call`'s `UserFunction` arm asks as soon as the
  type arguments are concrete, before it translates callable operands. A
  builtin gives `RuntimeFunction(concrete)`. The concretizing call is the one
  E1's trait-method arm makes, so it moves into a function both arms use. The
  spike nests the arm about 12 levels deep, so the instance lookup that
  follows moves into its own function.
- **What keeps its instance:**
  - a builtin used as a callable value, which `operand_requests` still
    requests;
  - the natives that call back into Blorp (`simulate`, `parallel_map`,
    `parallel_filter`, `fiber_map`, `fiber_each`, `accept_each`) and
    `debug.log` and `debug.to_string`. `builtin_method` already excludes them
    by variant. These six are the library's only builtins with a callable
    parameter.
  - a function a test mocks, at both preparation and translation, so the mock
    still intercepts every call.
- **Ownership.** As in E1, `own` passes a runtime call's operands by the
  operation's rule (`reuses_first_operand`). The five update builtins are
  already direct from `check` and are untouched.
- **Failures.** As in E1, the calls running when a constant fails no longer
  include the wrapper. A failure is reported at the nearest call in the
  user's source, and the depth falls by at most one.
- **Every program's C changes.** A builtin function's wrapper is emitted only
  for a use as a value. The baseline program's C falls from 39,067 to 38,744
  bytes, and the Dict workload's from 106,527 to 103,181.

**The spike, 2026-12-18,** is `a52aad7e5` on the local branch
`claude/e1b-spike`, on main at 08df46169. It adds +56 production lines in
`specialize.brp` once formatted (78 added, 22 removed): a `declared_builtin`
helper and the two arms. It has no tests. Steps, by the measurement's counter:

| Workload | Before | After | Change |
| --- | --- | --- | --- |
| `dict.brp`, 3,000 keys | 3,037,585 | 2,406,362 | −20.8% |
| `dict.brp`, 10,000 keys | over the limit | 6,017,049 | fits |
| `PROGRAM_NAMES` | 50,004 | 39,247 | −21.5% |
| `sieve.brp` | 4,320,991 | 4,319,727 | −0.03% |
| `table.brp` | 1,800,025 | 1,800,025 | 0 |

**The tests the change moves.** On the spike, `make -C blorp test-e2e`
passes all 1,335 cases, so no program's behaviour changes. `make -C blorp
test` fails 65 of the component tests, in 20 groups. Each reads the wrapper
an ordinary call no longer instantiates:

- 63 build their input around a builtin-bodied function's instance:
  - they find the runtime call inside it: `fs.write_text`,
    `process.capture_command` and `system.current_directory`, through
    `test/support/fs_write_inputs.brp`, `process_capture_inputs.brp` and
    `current_directory_inputs.brp`, in the specialize, lower, own and verify
    suites;
  - they write its owned form by hand: `length` in
    `test_verify/test_borrowed_projections.brp`;
  - they look for it as the program's one instance that owns a parameter, in
    `test_verify/test_task_joins.brp`;
  - or they pin its C, such as
    `blorp_fs_write_text(blorp_vl_0,blorp_vl_1,&blorp_runtime_2_error)`, whose
    value names were the wrapper's parameters (14 in the emit suite).
- One pins a loop's iteration count at the operations limit, which rises from
  41 to 58, as E1's did.
- One pins the span of an unhosted operation in a root-module builtin, in
  three cases: `float32.pow`, `float32.sqrt` and `float32.to_int`. Each
  failure now points at the user's call, such as `f32_pow(2.0, 3.0)`, not at
  the builtin's name in the wrapper. Its text is unchanged.

The landing moves each input to the direct call, which is the path programs
now take. Where a test's subject is the wrapper itself, it keeps the wrapper
by using the function as a value. It updates the pinned count and spans.
`test_task_joins.brp` needs a user function with a managed parameter, since
the `length` wrapper was its program's only instance that owned one.

The verify suite's 33 cases matter most. They are the one independent check
of the Result and out-parameter shapes of a runtime call, and every program
now makes those calls directly. So each moved input keeps every case it had:
the accepted forms, and each rejection (a wrong slot, a double drop, an early
drop, and the rest), now on the direct call.

Compile instructions with an `-O2` build of each, median of 3 rounds:
`dict.brp` −19.1%, `table.brp` −0.5%, `sieve.brp` −0.1%. The baseline program
(`print("0")`) falls 3.6%, because the library's wrapper instances are no
longer specialized, lowered and emitted. Instructions per step rise
slightly on `dict.brp`, from 2,617 to 2,665, since the steps E1b removes are
cheap ones. About 3,000 wrapper-shaped calls remain in the Dict workload,
about one per insertion. The counter does not name its callees; they are
probably one-operation functions written in Blorp, which E1b leaves alone.

Fixed-input self-compile against 08df46169, 5 rounds (`self-compile-cost
08df46169 05bcadb69 --rounds 5`, before formatting): allocations −0.52%,
peak heap −0.24%, instructions −0.84%. The fixed-input C differs, as every
program's does. Own source: allocations −0.49%, instructions −0.82%. The
compiler gains at once, because it compiles the library's wrapper instances
for every program it builds. Its own C, built by the seed, gains further
after a seed rotation carries E1b.

**E1b, measured 2026-12-18,** on 7257b3dfc, its parent at landing, at +60
production lines (`specialize.brp`: the shared `selected_builtin`,
preparation's `prepare_direct_call`, and translation's `builtin_target` and
`direct_instance`) and +246 test lines. The predicate's mock check is written
once, for all four sites. Breaking the direct arm to run `string.byte_length`
as `string.codepoint_length` failed the constant oracle, and ignoring the mock
list in `selected_builtin` failed the new mock suite and two of the older
ones. A failure to make a direct call's type arguments concrete is reported at
the call, where `prepare_user_call` gave a caller-dependent argument its
request's span; no checked program reaches it.

Steps, by the counter on the parent and the candidate: `dict.brp` 3,037,585 to
2,406,362 (−20.8%), `PROGRAM_NAMES` 50,004 to 39,247 (−21.5%), `sieve.brp`
4,320,991 to 4,319,727, and `table.brp` unchanged. A 10,000-key Dict now takes
6,017,049 steps, inside the limit. The wrapper-shaped calls that remain, 3,066
in `dict.brp` and 78 in `PROGRAM_NAMES`, all go to `_base.greater_than`, the
trait method written in Blorp as `right.less_than(left)`; none goes to a
builtin's wrapper. Fixed-input self-compile against 7257b3dfc, 5 rounds:
allocations −0.52%, peak heap −0.23%, instructions −0.81%; the C differs, as
every program's does. Own source: allocations −0.48%, instructions −0.63%.
`make -C blorp test`: 5,406 passed, none failed.

### After E2

Measure again, then decide among these. The measurement on 2026-12-18 chose
E1b; the rest are recorded under [Measurements](#measurements).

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
- E1b touches `specialize` (the predicate, preparation and translation) and
  the tests named under "The tests the change moves". The README's limit
  figure is for a table of Ints, whose steps E1b does not change.
- Not in scope:
  - folding check's five direct update targets into E1b: they set ownership
    in `check`, and they cannot be mocked;
  - one-operation functions written in Blorp, which would need inlining;
  - the five operations L3 left unhosted. Keith decided on 2026-12-21 that
    the libm functions stay refused, and CTFE_PLAN.md's L5 hosted the exact
    ones on 2026-12-21;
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
- **E1b and mocks.** A mocked builtin must keep its instance, or a test's
  mock silently stops intercepting. The predicate checks the mock list first
  on both sides, and a test mocks a builtin-bodied function.
- **E1b and the native callbacks.** A builtin that calls back into Blorp
  must keep its instance. `builtin_method` excludes the six by variant, so a
  seventh would need adding there. The same is true of E1 today.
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
- **E1b.**
  - An exact-C test: a direct `list.get` and `string.byte_at` call emits the
    runtime call, and no wrapper for either is emitted.
  - A generic builtin called from a generic function instantiated at two
    types runs each instance's operation.
  - A module whose only use of `string.byte_at`'s `Option[UInt8]` is an
    unannotated `match` compiles and runs.
  - A test that mocks a builtin-bodied function still sees the mock, from a
    direct call and from a generic caller.
  - A builtin used as a callable value keeps its wrapper, and the callback
    runs.
  - A 10,000-key Dict constant compiles, and a constant calling an unhosted
    builtin function keeps its message and points at the user's call.
  - The oracle fixtures still agree, and making E1b select the wrong
    operation fails one.
  - Preparation's report of type arguments it cannot make concrete is an
    internal error, which a checked program does not reach. If the
    implementer finds a source that reaches it, a test pins that preparation
    reports it, not that the call silently loses its builtin.
- **Commands.** Run the focused suites with
  `make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<files>`,
  then `make -C blorp test`.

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
- **E1b.** The workloads are rebuilt in the 2026-12-18 measurement; the brief
  carries their source.
  - The counter shows no call into a builtin function's wrapper on
    `dict.brp` or `PROGRAM_NAMES`.
  - Steps fall by at least 18% on `dict.brp` and on `PROGRAM_NAMES`.
  - Every fixture's output is unchanged.
  - Every moved test keeps its cases. A verify input moved to the direct call
    keeps each rejection it had.
  - Every failure text is unchanged. Only the spans of the unhosted
    root-module builtins move, to the user's call.
  - Fixed-input self-compile instructions fall.
- **Each landing.** The ceilings hold, the gates pass, and CI is green.

## Ceilings

These bind the fixed-input row of `scripts/self-compile-cost PARENT CANDIDATE
--rounds 5`. The line ceilings are estimates from these sketches, so
exceeding one stops the landing for a growth audit.

| Landing | Instructions | Allocations | Peak heap | Production lines | Test lines |
| --- | --- | --- | --- | --- | --- |
| E1 | +0% | +0.05% | +0.1% | +70 | +260 (was +150) |
| E2 | +0.1% | +0.11% (was +0.05%, Keith 2026-12-01) | +0.1% | +70 | +100 |
| E1b | −0.5% (spike −0.84%) | −0.3% (spike −0.52%) | +0% | +60 | +250 |

E1b's ceilings are set from the spike. Its cost ceilings require a gain, since
the spike shows one: a landing that falls short has lost something the spike
had. Its production ceiling comes from the spike's compiled and formatted +56
lines. The spike did not share the predicate with E1's sites, which should
remove lines, nor add the error report and the extracted instance lookup,
which add a few; the landing measures all of it against +60. Its test ceiling
is an estimate: about 120 lines for the new tests under Testing, and the rest
for moving the 65 tests' inputs, which the spike did not do. Most of that is
edited in place, and the hand-written wrapper in
`test_borrowed_projections.brp` goes away. Exceeding either line ceiling stops
the landing for a growth audit.

**E1's test ceiling was corrected on 2026-11-30** by the coordinator, under
the standing delegation for routine budget corrections (`../AGENTS.md`), from
+150 to +260. The growth audit found work the sketch missed, not bloat: the
new suite needs a harness that runs a source over the real library through
every phase, the evaluator and `emit` (about 96 lines), and the tests the plan
requires. The audit's trims were made first: two tests that overlapped
existing coverage were cut, from +306 to +252.

## Decisions for Keith

Keith accepted D1 to D3 on 2026-11-29, and D4 and D5 on 2026-12-18, all as
recommended.

- **D4. E1b changes every program's C, as D1 did.**
  - Recommended: yes. A builtin function's direct call becomes its operation
    everywhere, and its wrapper is emitted only for a use as a value. Every
    compile gains, by 3.6% on the smallest program.
  - The alternative is to change only constant evaluation, which would repeat
    the fact in `evaluate`, as D1's alternative would have.
- **D5. After E1b, pause the evaluator.**
  - Recommended: yes. After E1b, evaluating `PROGRAM_NAMES` costs about 0.1G
    instructions, under 0.5% of a self-compile. The other candidates are
    recorded under Measurements with their measured share. None is worth
    a landing until a user's constant needs it.
  - The alternative is to plan the per-step temporaries next, at about 7% of
    a step.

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

### After E2, measured 2026-12-18

On main at 08df46169, Apple M4, macOS 26.7.1, Apple clang 21.0.0. Instructions
come from `make`'s `-O2` compiler under `/usr/bin/time -l`, median of 3
interleaved rounds. Steps come from a scratch counter built at `-O1`, which
also counts calls into one-operation builtin wrappers and the steps they cost.
The machine was under load from other sessions, which moves wall time, not
instruction counts. The `evalspeed/` workloads were lost in a scratchpad
cleanup, so `table.brp` and `sieve.brp` were recovered from the session's
record and the Dict workload was rebuilt: `entries(count)` sets
`"key" + index.to_string()` to `index` in a `{}` Dict, 3,000 times. Programs
now write `func main() -> Void:` and `allow Console:`.

| Workload | Steps | E2's steps | Instr/step | E2's |
| --- | --- | --- | --- | --- |
| `table.brp`, 100,000 | 1,800,025 | 1,800,025 | 2,640 | 2,653 |
| `sieve.brp`, 100,000 | 4,320,991 | 4,320,991 | 2,519 | 2,519 |
| `dict.brp`, 3,000 keys | 3,037,585 | 3,031,565 (the lost workload) | 2,622 | 2,618 |

Nothing has moved since E2. A Dict insertion is 995 steps, about 2.6M
instructions. Since the limit counts steps, a Dict constant tops out near
7,500 keys; one of 10,000 keys stops at the limit.

**Wrapper calls** were 182,207 of the Dict workload's 267,064 calls, costing
643,487 steps (21.2%). They were 3,162 of `PROGRAM_NAMES`'s 4,579 calls, at
11,069 of its 50,004 steps (22.1%), and about none in `table.brp` and
`sieve.brp`. `PROGRAM_NAMES` is the only constant of the compiler's own over
1,000 steps: about 0.13G instructions, or 0.6% of a fixed-input self-compile.

**Where a step's time goes:** `sample` at 1 ms on the `-O2` compiler, on
`table.brp` at 400,000 elements, with self time for the whole compile. The
Dict workload gave empty stacks under `sample` three times, and table never
did; the cause was not found.

| Self time | 2026-12-18 | 2026-11-29, before E1 and E2 |
| --- | --- | --- |
| Dup and drop helpers | 27.8% | 40.7% |
| The run loop (`run_initializer`) | 29.0% | 23.8% |
| `malloc`, `free` and `bzero` | 11.3% | 4.5% |
| List helpers, and `list.get` | 7.3% | 7.0% |

The hottest drops are `ConstantValue` (6.1%), the run loop's `outcome` (3.0%),
`Slot` (4.8% with its `List.set`), and the two `Option`s the loop resets each
step (about 3.9%). The candidates after E1b, by this profile:

- **Per-step temporaries:** about 7% of a step.
- **Inline multi-field records:** the `malloc` growth is E2's heap
  `RunningBlock`, one per call, join and loop entry, which Keith accepted on
  2026-12-01.
  Inline records would recover it, and would help every program.
- **A compiled form:** nothing measured here calls for it.

