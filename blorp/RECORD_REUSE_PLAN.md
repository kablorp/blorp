# Reusing a uniquely owned record's cell

Plan revision 3, 2026-11-30, written against origin/main `040f5d358`. It
folds in two soundness rounds. Round 1 found 1 blocker (owner types
computed twice), 6 should-fixes and 5 nits. Round 2 found L1 sound and
raised 2 should-fixes, both about how P0 builds and checks the owner
table. Evidence, commands and raw reports are in the main
checkout's ignored `build/record-reuse/`, starting with `RUN_RECORD.md`.

**Status:** done, 2026-11-30. Keith accepted Q1 to Q3 ("Agree with the
recommendations").
- **P0 landed** as `82c9e024d` (`RECORD_REUSE_P0.md`).
- **S0 ran** (below). Keith reset L1's ceilings from it ("Continue, reset
  ceilings").
- **L1 landed** as `0bfa05852` and meets every binding ceiling ("L1
  results", below).
- What the plan left out is under "Not in this plan"; union cells are next.

No seed rotation is needed.

## Problem

`{ base | field = value }` on a heap record allocates a new cell even when
this function owns `base` and nothing else holds it. A List updated the
same way reuses its storage, but a record doesn't.

**Reproduction.** `scratch/particle_sim_2` (copied to
`build/record-reuse/particle_sim_2.brp`) makes about 9,800 allocations a
frame, and 99.5% of them come from `dict.appended`. Its emitted C, with the
names shortened:

```c
/* dict.appended */
...contents->keys...; blorp_list_dup(keys);       /* project each field, acquiring it */
...
blorp_record_drop_5(contents);                    /* frees the cell; the Lists become unique */
keys = blorp_list_append_take_left(keys, key);    /* in place */
...
return blorp_record_make_5((struct blorp_r_5){keys, values, live, slots, ...}); /* a new cell */
```

**How widespread it is.** `build/record-reuse/pairable.py` counts record
makes whose function drops the same record type before its first make. It
gives a static upper bound, and it overcounts, because it ignores lists,
arms and `?=`:

| Compile | Allocations | Record makes | Pairable, at most |
| --- | --- | --- | --- |
| hello world | 42,824 | 20,919 (48.8%) | 4,111 (9.6%) |
| the compiler's own source | 13,557,794 | 5,697,318 (42.0%) | 880,090 (6.5%) |

Most record makes are fresh nodes, which this plan doesn't touch.

**The consumer.** Concurrency landing 6's channels wait for this
(`CONCURRENCY_PLAN.md`, rule 8, and `NEXT.md`). That rule also requires
leaving out kernel cells: retiring a cell destroys its lock, and a reused
cell would skip the lock's init.

## Background

- **The ask.** Keith, 2026-11-30: "Do this task here: Plan reusing unique
  heap records in record updates".
- **The List precedent** (`runtime/list.brp:459-490`). An operation that
  reuses its first operand receives operand 0's obligation at its last
  use (`InPlaceOperand`, `own.brp:1318`). Its `_take_left` helper checks
  the count, mutates in place when the List is unique, and copies and
  drops otherwise.
- **Record updates already drop the base first.** `lower_record_update`
  (`lower.brp:724-797`) projects the fields the update reads before its
  replacements run, "so a field accumulator reaches its in-place operand
  uniquely". So when this function owns the base, its `DropOwner` already
  comes before the construction, in the same operation list.
- **Layouts.** Only a `CountedFields` record, as `specialize` publishes it
  on `ConcreteRecord`, is a counted cell. A constant's cell sits at
  `BLORP_STATIC_RECORD_REFERENCES` (`UINT64_MAX/2`), so it is never unique.
- **The workaround so far.** `PARSER_STATE_PLAN.md` removed one such
  allocation by regrouping fields, and deliberately left the general
  policy alone.

## Proposed solution

Drop-then-construct reuse, the reuse half of Perceus, for records only, in
two landings.

**P0: own publishes owner types.** This is a preparatory change that
preserves behaviour:
- **`OwnedFunction` gains `owner_types: List[TypeRef]`, dense by `OwnerId`.**
  - `insert_ownership` builds it once from each finished function, after
    label solving: it walks the function as emit's `owner_types`
    (`emit.brp:2548`) does today.
  - It isn't filled where owners are created. `own` picks owner numbers in
    eight places (`own.brp:694, 899, 923, 1096, 1409, 1439, 2145, 2355`),
    three of those don't know the value's type, and `pass_arguments`
    renumbers a call's result (`:1437-1444`).
- **`verify` checks every row** where it introduces an owner: join and loop
  parameters (`verify.brp:2658`), owned definitions including parameters
  (`:2807`), and `AcquireOwner` (`:2907`), which also covers loop-entry and
  selection-edge acquisitions. Each row must equal verify's own
  `KnownValue` type. It also rejects a table whose length differs from
  `InsertedFunction.owner_count`.
- **emit reads the rows** and deletes its `owner_types`. Emit's
  `function_blocks` stays, since `program_inventory` uses it
  (`emit.brp:4234`).

The walk moves from emit to own, so the fact has one producer at today's
cost, and the reuse pairing can read it. P0's emitted C is identical:
verify already requires each payload, owned argument and edge output to
have exactly its slot's type, so every row is the type emit derives today.

**L1: reuse.**
1. **`own` pairs a drop with a construction.** In one operation list, a
   `DropOwner(o)` whose owner holds a `CountedFields` record `R` is
   followed later in that list by a construction of `R`, with no operation
   between them able to leave the list abruptly. The drop becomes
   `ReleaseForReuse(o, cell)`, and the construction takes `ReusedCell(cell)`.
   - Each construction pairs with the nearest earlier unpaired drop.
   - The pass runs once, in `insert_ownership`, after `inserted_instances`
     (`own.brp:4730-4744`), never inside label solving.
   - It returns a list unchanged, allocating nothing, when nothing in it
     pairs.
   - `reached_parameters` (`own.brp:3905`) treats `ReleaseForReuse` as
     `DropOwner`.
2. **`verify` checks each cell independently:**
   - it is defined once;
   - it is used by exactly one later construction of the same record
     instance, in the same list;
   - it is not held across an abrupt exit;
   - its owner is a `CountedFields` record, by verify's own `KnownValue`.

   `ReleaseForReuse` discharges its owner as `DropOwner` does, so verify's
   existing rule rejects any later use of a borrow of that owner
   (`verify.brp:428-441`). `verify_selection_edge` (`verify.brp:4132`)
   rejects it.
3. **`emit`** gives each record that some release names two helpers, which
   `program_inventory` (`emit.brp:4203`) collects:
   - `blorp_record_reuse_N`: when the count is 1, it drops the fields and
     returns the cell; otherwise it drops the value as today and returns
     `NULL`;
   - `blorp_record_make_into_N`: fills the cell, or a new cell when it is
     `NULL`.
4. **`evaluate`** treats `ReleaseForReuse` as `DropOwner`, and ignores the
   cell.

**Why a count of 1 means this owner is alone.** It rests on guarantees
`own` and `verify` already enforce:
- **Every borrow is backed by a live counted owner.** Verify rejects a
  borrow's use after its owner is discharged (`verify.brp:428-441`), and
  rechecks borrows after a consuming call (`verify.brp:1858-1916`).
- **A projection that outlives its base acquires its own count**
  (`own.brp:2144-2152`). So the helper's field drops release only the
  cell's own references, exactly as the release body does.
- **`own` never moves an owner that backs another argument of the same
  call** (`own.brp:1322-1328`).
- **`join` and `parallel_map` lend only for the length of the call,** and
  their callees are pinned borrowed (`verify.brp:513-599`). A task that
  acquires a captured record sees a count of at least 2, because the code
  around the block still holds the value (README, "Concurrent blocks").

The acquire load matches the `acq_rel` decrement, as the List helper's
does. When the count isn't 1, the helper does exactly what `DropOwner`
did, so shared values keep their value semantics.

**Holding a cell.** Between its release and its construction, a cell's
count is 1, its fields are dropped, and no owner refers to it. Every path
from the release must reach the construction, so both `own` and `verify`
refuse a pairing with an abrupt exit between them. A record update can't
produce one: `break` and `continue` can't appear in a value, and `?=` puts
the rest of the body in an arm rather than returning early. Holding the
cell keeps its bytes in the peak heap until the construction. So reuse can
raise the peak by one cell per pairing open at the peak, or one per stack
frame when a cell is held across recursion.

**Which updates reuse.** Only an update whose base this function owns and
nothing else holds. A function that only reads a record parameter borrows
it, so README's own `retitle(entry)` has no owner to drop and still
allocates. Inferring owned parameters for update bases is a named
follow-up.

### Alternatives rejected

- **A consuming update operation, like List `set`.** It would keep the base
  alive past the replacements. Then `contents.keys.append(key)` would copy
  `keys` on every insert, a regression far larger than the allocation
  saved.
- **Restructuring each record,** as the parser-state fix did. That's
  manual, and impossible for `Dict`'s four Lists.
- **Pairing only record updates (Q2),** marked by a new lowering fact. It's
  narrower, it adds a fact, and it misses rebuilds such as
  `{ x = old.x + 1, y = old.y }`.

## Code

**The ownership IR,** `own.brp:124-159`:

```blorp
-- A dropped record's cell, held from its release until one construction of
-- the same record fills it. Only the verifier establishes that pairing.
fixed union ReuseCell:
    private Underlying(Int)


fixed union RecordCell:
    FreshCell
    ReusedCell(ReuseCell)


union OwnedValueOperation:
    ConstructRecordDefinition(RecordInstanceId, List[OwnedRecordField], RecordCell)
    ...


union OwnershipOperation:
    ...
    DropOwner(OwnerId, Span)
    -- Discharges the owner as DropOwner does, keeping a unique record's cell.
    ReleaseForReuse(OwnerId, ReuseCell, Span)


record OwnedFunction {
    ...
    -- Each owner's type, dense by OwnerId (P0).
    owner_types: List[TypeRef]
}
```

**The pairing,** over each finished list, nested lists included:

```blorp
-- Pairs each construction of a counted record with the nearest earlier
-- unpaired drop of the same record instance in this list, if no operation
-- between them can leave the list abruptly. A list with no pairing comes
-- back as it was.
private pure func paired_reuses(
    operations: List[OwnershipOperation],
    owner_types: List[TypeRef],
    records: List[ConcreteRecord],
    first_cell: Int
) -> PairedOperations:
    ...
```

An `ExecuteJoin` may leave the list if any of its arms, or a join nested
inside them outside a nested loop, exits by `TransferLoop`, however deep.
An `ExecuteLoop` leaves only through its own `Break` or `Recur`
(`lower.brp:2903`; `verify.brp:237-239`). So a loop with its own `break`
between a release and a construction still pairs.

**The emitted C,** for `dict.appended`. This was spiked by hand in
`build/record-reuse/dict-appended-reuse.diff`, which names the cell
`blorp_reuse_0`; this plan's name is `blorp_cell_N`:

```c
/* before */
blorp_record_drop_5(blorp_owner_0);
...
const blorp_r_5 blorp_vl_16=blorp_record_make_5((struct blorp_r_5){...});

/* after */
blorp_r_5 blorp_cell_0=blorp_record_reuse_5(blorp_owner_0);
...
const blorp_r_5 blorp_vl_16=blorp_record_make_into_5(blorp_cell_0,(struct blorp_r_5){...});
```

**The helpers.** They are generated from `append_counted_release`'s field
loop (`emit.brp:1255`), so a field's drop has one source. Under deep
release that loop appends `,depth`, so the helper declares
`unsigned depth=1`, matching `drop_at(v,0)` calling `release(v,1)`:

```c
blorp_r_5 blorp_record_reuse_5(blorp_r_5 value){
    if(atomic_load_explicit(&value->references,memory_order_acquire)==UINT64_C(1)){
        unsigned depth=1;
        /* the field drops of blorp_record_release_5, without its free */
        return value;
    }
    blorp_record_drop_5(value);
    return NULL;
}
blorp_r_5 blorp_record_make_into_5(blorp_r_5 cell,struct blorp_r_5 fields){
    if(!cell){cell=blorp_memory_allocate(sizeof *cell);if(!cell)abort();
        atomic_init(&cell->references,UINT64_C(1));}
    /* the stores of blorp_record_make_5 */
    return cell;
}
```

Emission (`emit.brp:1364` and `:2917`):
- `ReleaseForReuse` declares the cell and calls the reuse helper;
- `ReusedCell` calls `make_into`;
- `FreshCell` emits exactly what it emits today.

A program with no reuse emits the same C as before.

## Scope and non-goals

- **Touches:**
  - `codegen/own/own.brp`, `verify/verify.brp`, `emit/emit.brp`,
    `emit/diagnostics.brp` and `evaluate/evaluate.brp`;
  - the README: "Records" gains "An update of a record this function owns
    and nothing else holds reuses its storage", and Phases item 8 (its "a
    record … that is a heap object … allocate[s] each time" sentence)
    names the exception;
  - `NEXT.md`, whose landing-6 prerequisite points here;
  - tests, and e2e allocation figures that fall.
- **Not in this plan:**
  - Union cells. Recursive unions gain the most, and they're next, on the
    same cell identity.
  - Inferring owned parameters for update bases.
  - Moving fields out of a unique base instead of acquiring and releasing
    them (drop specialization).
  - Pairing across lists or functions.
  - Kernel cells (`LockedValue`).

## Risks and unknowns

- **The benefit to the compiler itself needs stage-2 compilers.**
  `self-compile-cost` builds both compilers from the seed. It shows the
  pairing's cost, but not the benefit to the compiler's own code. The
  stage-2 method:
  - each side's compiler compiles the source;
  - the result is linked at `-O2`;
  - it compiles the source again.

  A prototype is in the main checkout's
  `build/concurrency/landing1-evidence/stage2/`.
- **Instructions could rise.** Each reuse adds an atomic load, and larger
  helpers can cross clang's inlining threshold, which cost concurrency
  landing 1 2.4%.
- **`?=` puts the rest of a body in an arm.** A drop and a construction
  separated by a `?=` are in different lists and never pair. That's one
  reason the 6.5% bound overcounts.
- **Allocation figures move.** Fixtures with exact run-allocation figures
  fall wherever a function updates a counted record it owns, `Dict` users
  especially. Each is re-derived, with the reason in its commit.
- **The pairing's reach.** If S0 finds pairings that hold a cell across
  long stretches, it reports them.

**S0, a spike that never lands.** Implement P0, `own`'s pairing and `emit`,
without `verify`, on a throwaway branch, within one day. It answers:
- the production line count;
- stage-2 fixed-input allocations, instructions and peak heap;
- particle_sim_2's per-frame allocations;
- whether any fixture's output changes, which would be a stop.

It continues only if it meets the stage-2 ceilings below. Otherwise it
reports back.

## Dependencies

- **No seed rotation.** No builtin label changes, and the helpers are C
  the compiler emits.
- **The compiler's own binary** gains at the next seed rotation.
- **Landing 6's channels** use this. Their state update reuses only if
  their channel step owns its base. Landing 6 checks that in its own
  tests.

## Testing

Write each test first and watch it fail; the narrow loop is the owning
suite.

- **Own** (`test_own/test_record_reuse.brp`, beside `test_dict_updates.brp`):
  - an update pairs its base's drop with its construction;
  - a read of the base afterwards prevents it;
  - a borrowed base never pairs, as in README's `retitle`;
  - by-value records and kernel cells never pair;
  - the nearest of two drops is chosen;
  - a statement `if` that breaks out of a loop prevents the pairing, and
    so does one two `if`s deep;
  - a value `if`, and a nested loop with its own `break`, don't prevent
    it.

  `test_ownership_transfer.brp:1583` looks for `DropOwner` of `Bag`. It
  accepts either `DropOwner` or `ReleaseForReuse`, and keeps its ordering
  assertion.
- **Verify** (`test_verify/test_record_reuse.brp`). Malformed IR is
  rejected with an exact message when a cell:
  - is used twice;
  - is never used;
  - is used for another instance;
  - is used in a nested list;
  - is used before its release;
  - crosses an abrupt exit;
  - comes from a non-counted owner;
  - sits in a selection edge.

  Also rejected:
  - a borrow of the released owner used afterwards;
  - an owner both released and dropped.

  Accepted: a cell held across a value join and across a loop.

  P0 adds two rejections: a row that disagrees with its owner's value,
  checked at each of the three places that introduce an owner, and a table
  of the wrong length.
- **Runtime** (`test_runtime/`, a direct C suite beside
  `list_reuse_suite.brp`). It takes the helper text from emit
  (`aggregate_runtime`), as that suite does:
  - unique: the cell comes back, with each field released once;
  - shared: `NULL`, the count falls by one, and the fields are untouched;
  - static: `NULL`;
  - `make_into` allocates only for `NULL`;
  - a record under deep release, one with an inline union, and one with a
    Void field.
- **End to end** (`test/test_compile/fixtures/`, under the strict leak
  check):
  - 10,000 updates of an owned record holding two Strings, with no
    allocation per update;
  - an aliased base, a base held in a List, and a base captured by a task
    in `parallel_map` and in a `concurrent:` block. Each prints old and new
    values unchanged, at `BLORP_THREADS=1` and unset;
  - a cell held across recursion;
  - a `Dict` built with 1,000 inserts, at a lower figure.
- **Mutations.** Prove each, then restore:
  - with the helper's uniqueness check removed, only the aliased fixtures
    fail;
  - with `own`'s abrupt-exit test removed, the loop tests fail, and
    `verify` rejects their IR.

Then the full gate, `make -C blorp test INSTRUCTION_CHECK=on`, and Seed CI,
whose fixpoint compares B and C. L1's gate ran with `INSTRUCTION_CHECK=on`
and passed, on the reviewed commit (`gate-4.log` in the evidence directory)
and again on the landed commit after a rebase (`gate-5.log`), so the plan's
original gate stands.

## S0 results

S0 was spiked on `spike/record-reuse-l1` (`d9c1dd65c`, from `82c9e024d`),
which never lands. Its evidence is in the main checkout's
`build/record-reuse-s0/`, starting with `RUN_RECORD.md`. It implemented
everything in L1 except verify's real cell checks.

| Measure | Base | Spike | Change |
| --- | ---: | ---: | ---: |
| Stage-2 fixed-input allocations | 13,576,116 | 13,192,041 | -2.83% |
| Stage-2 fixed-input instructions, median of 5 (two runs) | — | — | -1.055%, -1.091% |
| Stage-2 fixed-input peak heap, bytes | 201,523,239 | 201,523,241 | +2 |
| Stage-2 hello world allocations | 44,333 | 39,799 | -10.2% |
| particle_sim_2, 10 frames, allocations | 98,450 | 111 | — |
| `self-compile-cost` fixed-input allocations | 13,576,116 | 13,588,650 | +0.092% |
| `self-compile-cost` fixed-input instructions, median of 5 | 14,601,084,960 | 14,648,100,914 | +0.322% |
| Production lines, net | — | — | +369, verify stubs included (+8) |

- **No program's output changed.** The 29 e2e failures are all allocation
  figures that fell. One component test failed: the predicted
  `test_ownership_transfer.brp:1583`.
- **The compiler pairs in 256 places, in 195 functions,** for 94 records.
  None holds a cell across a loop or a join, and 63 hold one across a call.
- **Three ceilings were missed:**
  - Lines, at +369 against +260, with verify's checks still to come.
  - The allocation floor, at -2.83% against -3%. Of the pairings that
    find their cell shared at run time, 192,527 are in
    `specialize.prepare_written_type`, whose base is a payload of a
    borrowed parameter.
  - The pass's cost, at +0.32% against +0.2%. It is a separate walk over
    every operation, and a variant with pairing switched off measures
    -0.02%.

**Changes L1 makes from the spike:**
- The pairing is folded into P0's existing owner-type walk, rebuilding
  only the functions that pair.
- It runs in `publish_function`, so own's tests see what production
  publishes.
- verify checks that a released owner is a `CountedFields` record, through
  its own `KnownValue`, since emit trusts it.

## L1 results

L1's evidence is in the main checkout's `build/record-reuse-l1/`, starting
with `RUN_RECORD.md`. It was measured at `bc38ebc82` on `55982d615`, and again
by the coordinator at `1255223f4` on `daba2d42b`. The review's fixes after that
leave the emitted C unchanged. Lines are counted against the commit's parent.

| Measure | Base | L1 | Change | Ceiling |
| --- | ---: | ---: | ---: | --- |
| Production lines: own, emit, evaluate, diagnostics | — | — | +371 | at most +380 |
| Production lines: verify | — | — | +172 | at most +180 |
| `self-compile-cost` fixed-input allocations | 13,576,116 | 13,590,381 | +0.105% | at most +0.2% |
| `self-compile-cost` fixed-input instructions, median of 5 | 14,533,758,582 | 14,552,908,687 | +0.132% | at most +0.2% |
| The same at `1255223f4`: allocations | 13,608,347 | 13,622,621 | +0.105% | at most +0.2% |
| The same at `1255223f4`: instructions, median of 5 | 14,584,426,482 | 14,605,632,330 | +0.145% | at most +0.2% |
| Stage-2 fixed-input allocations | 13,576,116 | 13,192,041 | -2.829% | down at least 2.5% |
| Stage-2 fixed-input instructions, median of 5 | 14,547,140,083 | 14,394,435,158 | -1.050% | down at least 0.8% |
| Stage-2 fixed-input peak heap, bytes | 201,523,239 | 201,523,249 | +10 | at most +0.1% |
| Stage-2 hello world allocations | 44,333 | 39,799 | -10.2% | down at least 8% |
| particle_sim_2, 10 frames, allocations | 98,450 | 111 | — | at most 200 |

- **Tests** add 1,861 lines net: the own, verify and runtime suites, five
  e2e fixtures, and the 29 e2e allocation figures, which fell to exactly
  S0's values.
- **Output.** L1 pairs at S0's 256 sites; its C for the fixed input is the
  spike's once cell numbers are folded. No program's output changed, and
  particle_sim_2 prints the same at 1, 4 and 10 threads.
- **The first `self-compile-cost` run, with 3 rounds, measured +0.277%**
  (minimum to minimum +0.20%). Instruction counts on this host vary by about
  0.1% from run to run. A 21-round alternating harness with the same build
  recipe measured +0.14% to +0.17% across six sessions, and the 5-round run
  above +0.132%.
  - Most of the cost is the pairing: a variant with detection switched off
    measures +0.00%.
  - An executed-block profile (`-fprofile-instr-generate`) found no single
    hot spot. Two cheaper designs did not lower instructions, and were
    dropped: testing the loop exit only at a pairing, and a walk that
    carries only a flag, with verify's cells checked in a separate pass. The
    second cut executed blocks from +0.258% to +0.185%, but cost 66 more
    lines in own.
- **Mutations.** Removing the reuse helper's uniqueness check fails only
  programs where a record has another holder: the two new aliasing fixtures,
  the Dict cases whose copies must stay unchanged, a List snapshot case and
  the 64-module lookup program. With only the probe's helper text mutated,
  exactly the runtime suite's shared and static modes fail. Removing own's
  loop-exit test fails the two break tests, and verify rejects their IR:
  "cell 0 is held across a loop exit". Removing verify's search of a yielding
  arm for a nested join that leaves fails only its two-ifs-deep case.

## Ceilings

**Keith reset L1's ceilings from S0 on 2026-11-30** ("Continue, reset
ceilings"). The old figures were estimates from uncompiled sketches. Both
are kept here:

| Measure | P0 | L1, estimated (old) | L1, from S0 (binding) |
| --- | --- | --- | --- |
| Production (`blorp/src`) | at most +40 net (corrected to +80) | at most +260 net | own, emit, evaluate and diagnostics at most +380 net; verify at most +180 net, a growth-audit trigger, since its checks were not spiked |
| `self-compile-cost` fixed input | C identical; allocations and instructions each at most +0.1% | each at most +0.2% | allocations at most +0.2%; instructions at most +0.2%, with the folded walk |
| Stage-2 fixed input | — | allocations down at least 3%; instructions not up; peak heap at most +0.1% | allocations down at least 2.5%; instructions down at least 0.8%; peak heap at most +0.1% |
| Stage-2 hello world | — | allocations down | allocations down at least 8% |
| particle_sim_2, 10 frames | — | at most 1,000 allocations | at most 200 allocations |
| Tests | reported | reported | reported |

The peak-heap tolerance allows for cells held at the peak, which are small,
and number at most one per open pairing or stack frame.

## Questions for Keith

All three decided on 2026-11-30, as recommended.

- **Q1. Scope.** Decided: records first, with union cells next on the
  same cell identity. The alternative is both now, which doubles verify's
  cases.
- **Q2. Pairing rule.** Decided: any drop and construction of the same
  counted record in one list, with no abrupt exit between them. The
  alternative is record updates only, marked in lowering.
- **Q3. S0 first.** Decided: spike P0 and L1 before implementing, so
  the ceilings come from compiled code, and meanwhile promote the stage-2
  prototype into `blorp/scripts`. This is the second change
  `self-compile-cost` can't measure.
