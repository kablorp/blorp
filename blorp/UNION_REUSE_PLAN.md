# Reusing a uniquely owned union's node

Plan revision 3, 2026-12-01, written against origin/main `073485e66`. It
continues [`RECORD_REUSE_PLAN.md`](RECORD_REUSE_PLAN.md), whose Q1 put union
cells next "on the same cell identity". It folds in two soundness rounds.
Round 1 found 1 blocker (U2 as first drafted never changed a label), 3
should-fixes and 7 nits. Round 2 found B1's fix sound, and 2 should-fixes
and 1 nit. Evidence, commands and raw reports are in the main checkout's ignored
`build/union-reuse/`, starting with `RUN_RECORD.md`.

**Status:** done, 2026-12-01. Keith, on the outline: "Yes, include U2.
Yes, order sounds good." The order is a spike (S1), then U1, then U2. On
the plan: "Accept all", so Q1 to Q3 are decided as recommended.
- **S1 ran** (below). Keith reset the ceilings from it ("Accept
  recommendations"), and decided against drop sinking (Q3).
- **U1 landed** as `e02126bf9` ("U1 results", below).
- **U2 landed** as `27edbbf2b` ("U2 results", below).

## Problem

A function that matches a union value and builds a value of the same union
allocates a new node, even when nothing else holds the old one. Records
reuse their cell in that case since record reuse L1 (`0bfa05852`); unions
don't.

**Reproduction,** `build/union-reuse/chain.brp`:

```blorp
union Chain:
    Link(Int, Chain)
    End


pure func built(count: Int) -> Chain:
    var chain: Chain = End

    for value in 0..count:
        chain = Link(value, chain)

    chain


pure func doubled(chain: Chain) -> Chain:
    match chain:
        Link(value, rest): Link(value * 2, rest.doubled())
        End: End


pure func total(chain: Chain) -> Int:
    var sum = 0
    var cursor = chain
    var going: Bool = True

    while going:
        match cursor:
            Link(value, rest):
                sum = sum + value
                cursor = rest
            End:
                going = False

    sum


func main() -> Int:
    numbers = built(1000)
    print("${numbers.doubled().total()}")
    0
```

```sh
make -C blorp test-compiler
blorp/build/blorp-test compile build/union-reuse/chain.brp --library-root blorp/standard_library -o build/union-reuse/chain.c
clang -std=c11 -O2 -DBLORP_MEMORY_DIAGNOSTICS=1 build/union-reuse/chain.c -o build/union-reuse/chain-diag -lm -lpthread
BLORP_LEAK_CHECK=strict build/union-reuse/chain-diag
```

Today it prints `999000` with 2,003 allocations and a peak heap of 64,064
bytes: `doubled` copies all 1,001 nodes, and both chains are alive at the
peak. With node reuse it would make 1,002 allocations, and the peak would
hold about one chain, about 32,000 bytes.

`doubled`'s C today, abridged:

```c
/* chain.doubled */ struct blorp_u_0* blorp_f_2(struct blorp_u_0* chain){   /* borrowed: never dropped */
  edge:  rest=chain->payload...; blorp_union_dup_0(rest);                     /* the edge acquires rest */
  arm_0: next=blorp_f_2(rest);                                                /* borrowed recursion */
         blorp_union_drop_0(rest);
         result=blorp_union_make_0((struct blorp_u_0){.tag=Link,...});        /* a new node */
  arm_1: result=blorp_union_make_0((struct blorp_u_0){.tag=End});             /* a new node */
```

There are two causes, so there are two changes:
- **No pairing.** Own pairs a drop only with a record construction (L1).
- **No owner to drop.** `doubled` only reads `chain`, so own borrows it.
  When a function owns its scrutinee, own drops it at the start of each arm,
  in the arm's own list, before that arm's construction
  (`build/union-reuse/owned.brp`). L1's same-list pairing then fits.

**How much there is.** Compiling hello world, the compiler makes 44,456
allocations, about 4,483 of them union nodes (`hello-sites-report.txt`).
The top builders are type terms: `inference.inference_type`,
`parse.consume_named_type`, `signatures.resolve_signature` and
`model.primitive_ref`. Most are probably fresh nodes, which no pairing
touches. S1 measures how many pair.

## Background

- **Only boxed unions have a node.** `specialize` classifies each union
  instance (`ConcreteUnion`, `specialize.brp:287-290`). `PlainCases` and
  `OwningCases` are stored by value, with no cell. `BoxedCases`, an instance
  of a union that contains itself, is a counted node: every value, nullary
  variants included, is a pointer to one `struct blorp_u_N { references,
  tag, payload }` (`emit.brp:495`, `:2911`), whose payload is a C union. So
  one node fits every variant of its instance.
- **Static nodes are never unique.** A constant's node starts at
  `BLORP_STATIC_RECORD_REFERENCES` (`emit.brp:5229`, `memory.brp:36`).
- **L1's machinery** (`RECORD_REUSE_PLAN.md`, "Proposed solution").
  `publish_function` (`own.brp:3773`) pairs a `CountedFields` drop with the
  next construction of the same record in one list, unless a join between
  them may leave it (`may_leave`, `own.brp:3739`). The drop becomes
  `ReleaseForReuse(owner, cell, span)`, and the construction takes
  `ReusedCell(cell)`. Verify checks each cell. Emit gives the record
  `blorp_record_reuse_N` and `blorp_record_make_into_N`, and evaluate treats
  a release as a drop. L1 ran the pairing once, after label solving.
- **How a parameter becomes owned.** `call_facts` (`own.brp:4628`, called
  from `inserted_instances`, `:5134`) nominates parameters whose value can
  reach an in-place runtime operand, a kernel cell's owned operand or an
  owned callee position. `solve_labels` tries each nomination: `analyse`
  (`own.brp:4922`) inserts the function with it, and keeps it only if
  `reached_parameters` (`own.brp:4171`) finds the parameter's obligation
  consumed there. A drop consumes nothing (`own.brp:4365`). Labels only
  rise, and a flip re-queues the callers (`own.brp:5084-5094`).

## Proposed solution

**S1, a spike.** A throwaway branch, built from current main, implements U1
and U2 as simply as possible, so the ceilings come from compiled code, as
S0 did for records. It reports:
- the reproduction's allocations and peak heap;
- `self-compile-cost` (fixed input) and `--stage2`, for U1 alone and for U1
  with U2, under each of Q1's two nomination rules;
- the parameters U2 owns, and of those, the ones that end owned but never
  pair, by extending `unconsumed_owned_labels` (`own.brp:5243`);
- how many more pairings Q3's drop sinking would find in the fixed input;
- production and test lines per file, separately.

**U1: union cells.** L1's pairing, from "the same record" to "the same
counted type":
- **Own.** A pending release keeps its owner's `CountedCell`, a small fixed
  key that specialize computes. A `ConstructDefinition` of any variant of a
  boxed union pairs with the nearest pending release of that union in its
  list, exactly as a record construction does.
  Variants needn't match: an `End` node can be refilled as a `Link`.
- **Verify.** A release's owner must have a counted cell by verify's own
  `KnownValue`, and its fill must construct that same cell. The other L1 cell
  checks are unchanged.
- **Emit.** Each boxed union that some release names gets
  `blorp_union_reuse_N` and `blorp_union_make_into_N`, with the record
  pair's contract.
- **Evaluate.** It already treats a release as a drop; only its patterns
  for `ConstructDefinition` gain the cell (`evaluate.brp:450, 1187`).

**U2: owning a parameter whose node its function rebuilds.** Two parts:
1. **Nominate.** The scan nominates a parameter `p` whose type has a
   counted cell when, in one block of its function, either a join's
   scrutinee is `p` itself and one of that join's arms constructs `p`'s
   type, or the block reads a field of `p` and later constructs `p`'s type.
   Only `p` itself counts, never a value derived from it, since only `p`'s
   node is released.
2. **Confirm in label solving.** `analyse` runs the cell pairing on the
   insertion it just made, and `reached_parameters` treats a paired drop as
   consuming its owner, so a carrier's origin parameter is reached there as
   at a `ConsumedArgument`. The pairing is factored out of
   `publish_function` as `cell_pairings`, which both call. This withdraws
   L1's "never inside label solving": the pairing walk now runs once per
   analysis of a function with a nominated counted parameter, and U2's
   cost ceiling covers it.

So a label flips only where a pairing exists under the labels being tried.
Recursion then flips the recursive argument: once `doubled` owns `chain`,
`rest` moves into the call, and the callee's pairing confirms it.

**What an owned parameter costs.** A caller whose argument is its last use
moves it, which is free. A caller that keeps the value acquires it, and the
callee drops it where it used to borrow. If that caller passes its own
parameter, the flip can cascade, since `solve_labels` re-queues callers, up
to a pinned function or the first caller that keeps the value: an acquire
and a drop per call there, loops included. One more effect: a pairing found
while a callee is borrowed can vanish once the callee flips, as when a
tree insert's drop of `left` stops pairing after `left` moves into the
now-owned recursive call. Labels only rise, so such a parameter stays owned
and unpaired. S1 counts these.

**Why a count of 1 still means alone.** U1 adds no new way to share a node:
- every arm input is acquired on its selection edge, and no borrow crosses
  an edge (`own.brp:2511-2545`);
- verify rejects a release on an edge (`verify.brp:4431`);
- a payload acquired on the edge is at count 2 when the reuse helper drops
  the node's reference, so it is never freed under the arm;
- join tasks and parallel callbacks are pinned borrowed
  (`own.brp:4707-4725`), and their environment holds a count while they run;
- a static node never counts 1.

U2 only changes labels, which verify checks call by call. Labels change
where a program copies, never what it computes.

### Alternatives rejected

- **U1 alone.** The reproduction stays at 2,003 allocations, since
  `doubled` borrows its parameter.
- **Keying a release by its owner's `TypeRef`.** `TypeRef` contains itself
  (`ListType(TypeRef)`), so a `fixed record` can't hold it; the pending
  release and verify's held cell would become heap records, compared as
  boxed trees in a walk that now runs inside label solving.
- **A separate union-reuse IR.** One `ReleaseForReuse` and one cell type
  serve records and unions.

## Code

**The cell type,** `own.brp:140-157`, today:

```blorp
fixed union RecordCell:
    FreshCell
    ReusedCell(ReuseCell)


union OwnedValueOperation:
    ConstructRecordDefinition(RecordInstanceId, List[OwnedRecordField], RecordCell)
    -- ...
    ConstructDefinition(VariantInstanceId, List[StoredPayload])
```

After U1, it serves any counted construction:

```blorp
-- The cell a construction fills: a new one, or the one a release kept.
fixed union ConstructionCell:
    FreshCell
    ReusedCell(ReuseCell)


union OwnedValueOperation:
    ConstructRecordDefinition(RecordInstanceId, List[OwnedRecordField], ConstructionCell)
    -- ...
    ConstructDefinition(VariantInstanceId, List[StoredPayload], ConstructionCell)
```

**The counted-cell key,** in `specialize.brp` beside `union_variants`
(`:293`), so own and verify each ask specialize, not each other:

```blorp
-- A counted cell a release can keep and a construction refill: one
-- CountedFields record instance, or one boxed union instance, whose node
-- fits every variant. Only counted_cell builds one.
fixed union CountedCell:
    private CountedRecordCell(RecordInstanceId)
    private BoxedUnionCell(UnionInstanceId)


-- The counted cell a value of this type lives in, or None for a value
-- stored by value.
pure func counted_cell(
    value_type: TypeRef,
    records: List[ConcreteRecord],
    unions: List[ConcreteUnion]
) -> Option[CountedCell]:
    match value_type:
        RecordType(instance):
            match records.get(instance.record_number()):
                Some(CountedFields(_)): Some(CountedRecordCell(instance))
                _: None
        UnionType(instance):
            match unions.get(instance.union_number()):
                Some(BoxedCases(_)): Some(BoxedUnionCell(instance))
                _: None
        _:
            None
```

The cases are private, so a `CountedCell` always names a counted cell, and
own and verify compare keys with `==`.

**The pairing,** `own.brp:3716` and `:3860`. Today a pending release holds
a `RecordInstanceId`, and only a `CountedFields` drop becomes pending:

```blorp
DropOwner(owner, span):
    match owners.get(owner.owner_number()):
        Some(RecordType(instance)):
            match records.get(instance.record_number()):
                Some(CountedFields(_)):
                    pending = pending.append({ ... instance = instance ... })
```

After U1, a pending release holds its owner's key, and any counted owner
becomes pending:

```blorp
private fixed record PendingRelease {
    position: Int,
    owner: OwnerId,
    cell: CountedCell,
    span: Span
}

DropOwner(owner, span):
    match owners.get(owner.owner_number()):
        Some(value_type):
            match value_type.counted_cell(records, unions):
                Some(cell):
                    pending = pending.append({
                        position = position,
                        owner = owner,
                        cell = cell,
                        span = span
                    })
                None:
                    void
        None:
            void
```

At `own.brp:3814`, a construction looks for the key of its own type,
`definition.value_type.counted_cell(records, unions)`, which is a record's
for a record and its union's for a variant. `nearest_release` (`:3754`)
compares keys. An inline union's drop never becomes pending, so its
constructions never pair. `reused_operations` (`:3912`) rewrites a paired
`ConstructDefinition` as it does a record construction, and its count of
applied pairings still guards the rebuild.

**U2's confirmation,** `analyse` (`own.brp:4922`), today:

```blorp
reached ?= inserted.reached_parameters()
merged ?= current.owning_rows(reached)
```

After U2:

```blorp
-- A paired release consumes its owner, so a parameter whose node its own
-- function rebuilds is reached there.
pairings ?= inserted.cell_pairings(records, unions)
reached ?= inserted.reached_parameters(pairings.paired_owners())
merged ?= current.owning_rows(reached)
```

In `reached_parameters`, at `own.brp:4365`, a `DropOwner` whose owner is
paired marks its carrier's origin reached, as a consumed argument does. An
unpaired drop keeps today's meaning.

**U2's nomination,** in `call_facts`. The scan already visits each join's
arms as blocks after the block that encloses them. It passes each arm block
the counted parameter its join's scrutinee is, if any, and keeps a per-block
list of counted parameters whose fields the block has read:

```blorp
ConstructValue(_, _) | ConstructRecordValue(_, _):
    match definition.value_type.counted_cell(records, unions):
        Some(cell): reusing = reusing.nominate_rebuilt(block_parameters, cell)
        None: void
ReadRecordFieldValue(_, parent):
    block_parameters = block_parameters.with_read(parameter_of(parent))
```

`parameter_of` answers only for the parameter's own `ParameterValue`. The
scan needs the program's records and unions for `counted_cell`, so
`inserted_instances` passes them.

**Emit.** The release, `emit.brp:3058`, gains the union case beside the
record one:

```blorp
Some(UnionType(id)):
    number = id.union_number()

    match unions.get(number):
        Some(BoxedCases(_)):
            Ok(
                "${output}struct blorp_u_${number}* blorp_cell_${cell.reuse_cell_number()}=blorp_union_reuse_${number}("
                    .append_owner_name(owner)
                    .concat(");")
            )
        _:
            Err(render(span, MisusedReuseCell(cell)))
```

The construction, `emit.brp:1648-1654`, today builds every variant through
`append_union_value`. After U1 it branches on the cell there: a `FreshCell`
keeps today's call, and a `ReusedCell` on a boxed union writes
`blorp_union_make_into_N(blorp_cell_K, (struct blorp_u_N){...})`. A
`ReusedCell` on any other union, a payload-less enum included, is
`MisusedReuseCell`. `append_union_value`'s seven runtime-result callers
don't change. `program_inventory` (`emit.brp:4258`) collects
`reused_unions` beside `reused_records`, so only named unions get helpers:

```c
struct blorp_u_0* blorp_union_reuse_0(struct blorp_u_0* value){
  if(atomic_load_explicit(&value->references,memory_order_acquire)==UINT64_C(1)){
    unsigned depth=1;
    /* drop the live variant's payloads: the release body's own variant actions */
    return value;}
  blorp_union_drop_0(value);return NULL;}

struct blorp_u_0* blorp_union_make_into_0(struct blorp_u_0* value,struct blorp_u_0 fields){
  if(!value){value=blorp_memory_allocate(sizeof *value);if(!value)abort();
    atomic_init(&value->references,UINT64_C(1));}
  value->tag=fields.tag;value->payload=fields.payload;return value;}
```

The payload drops are the text `append_boxed_union_release` already builds
(`append_variant_actions` with `DestroyNested`), at the depth a top-level
drop releases at, as `append_record_reuse` (`emit.brp:1360`) does. A long
chain released through a reused node still goes through the depth-limited
release (`memory.brp:361-368`).

**Verify,** `verify.brp:2652`, today accepts only a `CountedFields` record:

```blorp
counted: Option[RecordInstanceId] = match known.value_type:
    RecordType(instance):
        match records.get(instance.record_number()):
            Some(CountedFields(_)): Some(instance)
            _: None
    _:
        None
```

After U1 it asks specialize, and the held cell (`ReleasedCell`,
`verify.brp:2614`) keeps the key:

```blorp
match known.value_type.counted_cell(records, unions):
    Some(counted):
        Ok(cells.append({ cell = cell, counted = counted, span = span, filled = False }))
    None:
        Err(verification_error(span, "cell ${number}'s owner holds no counted cell"))
```

`filled_cell` (`verify.brp:2681`) compares the construction's key with the
held one; a mismatch is "cell N is filled by a different record or union
than it released". The message for an uncounted owner changes from "counted record"
to "counted cell", and its test with it.

## Scope and non-goals

- **Touches:** specialize (the predicate), own, verify, emit,
  `emit/diagnostics.brp`, evaluate's two patterns, their tests (including
  the tests that build a `ConstructDefinition`: `test_managed_union.brp` and
  three others), e2e figures that move, `README.md` and `NEXT.md`.
  - The README's Records paragraph names boxed unions in its reuse sentence.
  - Phases item 8 names the new reason a parameter is owned.
  - The README's `retitle` sentence says its update allocates, but `Entry`
    holds one String and is stored by value; the plan checks that sentence
    and fixes it if stale.
- **Not in this plan:**
  - moving payloads out of a unique node instead of acquiring and releasing
    them;
  - pairing across lists or functions;
  - inline unions, which have no node, and kernel cells;
  - `scripts/attribution/patch_emit_markers.py`, which already matches the
    old two-field `ConstructDefinition`; U1's third field leaves it
    further behind, a known gap that NEXT.md lists.

## Risks and unknowns

- **Which constructions pair.** Only one directly in the arm's own list:
  - In `match chain: Link(v, rest): if v > 3: Link(v + 1, rest) else: End`,
    `chain` is dropped at the arm's start and both constructions sit in the
    nested `if`'s arms, another list, so neither pairs.
  - Tree insert and rebalance build under comparisons like that, so they
    gain nothing until Q3's drop sinking.
  - An arm that only reads its inputs late drops the scrutinee after its
    last read, not at its start (`own.brp:2806-2810`), and an abrupt arm
    takes no entering obligation (`:2925`).
  - `nearest_release` picks the latest drop of the type. In `owned.brp`'s
    `doubled_local` it would refill `rest`'s node, not `chain`'s: still one
    allocation saved.
  - Under `@tail_recursive` the parameters become loop headers
    (`lower.brp:3155-3185`), so U2 never applies there. U1 still refills a
    loop-carried node from the second iteration on.
- **How much the compiler gains.** Its union nodes are mostly new type
  terms. S1 may show a small stage-2 gain. The pattern that pays (map,
  filter, rebuild in place) lives mostly in user programs.
- **U2's costs,** above: acquires where callers keep a value, cascades,
  owned-but-unpaired parameters, and a pairing walk inside label solving.
  If S1 shows stage-2 instructions rising, narrow the nomination before
  landing, to the join form only for example.
- **Held nodes.** A released node is held until its construction, across
  the recursive call in `doubled`, so the peak counts one node per frame.
  The reproduction's peak still halves, because the copy no longer exists.
- **e2e figures.** U2 changes labels across the library, so some e2e
  allocation and instruction figures move both ways. Each rise needs its
  reason in the landing's record.

## Dependencies

None to land first: P0's owner types and L1's cells are on main.
Concurrency landing 6's channel step reuses its state only if it owns its
base (`NEXT.md`); U2 may make that automatic, which landing 6 then tests.

## Testing

All under `blorp/test/test_common/test_codegen/` unless named:
- **`test_own/`, U1:** a `test_union_reuse.brp` beside L1's suite:
  - an owned scrutinee pairs in each arm;
  - a variant refills another variant's node;
  - an inline union and a `fixed union` never pair;
  - a construction under a nested `if` in the arm doesn't pair;
  - a join that may leave between drop and construction blocks pairing;
  - a record drop never pairs with a union construction, nor the reverse.
- **`test_verify/`:** cells moved from real own output, each asserting exact
  message, help, kind and span:
  - a union release whose owner is inline;
  - a union cell filled by another union, or by a record;
  - L1's cases, for a union cell.
- **`test_runtime/`:** the record reuse suite's modes for a boxed union:
  - unique, shared and static;
  - `make_into` with `NULL`;
  - a long payload chain released through a reused node, at depth.
- **`test_own/`, U2:**
  - a parameter is owned when its join's arm rebuilds its type, and when a
    field read precedes a rebuild in one block;
  - a parameter only read stays borrowed;
  - a nominated parameter whose rebuild can't pair stays borrowed;
  - a derived value doesn't count;
  - recursion owns the recursive argument;
  - a taken or pinned instance keeps its borrowed ABI.
- **e2e** (`test/test_compile/`), each with its allocation figure and with
  output unchanged:
  - the reproduction;
  - a tree map, `Node(l.mapped(), v + 1, r.mapped())`, built in the arm;
  - a loop that reverses a chain;
  - a caller that keeps its chain and prints both;
  - a chain captured by `parallel` and by `concurrent:`, at 1 and 4 threads.
- **Mutations.** Each fails at least its own tests:
  - own pairs no union;
  - verify's type comparison removed;
  - the union helper's uniqueness check removed: only programs where a node
    has another holder fail;
  - `analyse`'s pairing removed: U2's tests fail, and the reproduction is
    back to 2,003.

Commands: the new suites by
`make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<paths>`,
then `make -C blorp test INSTRUCTION_CHECK=on`, then Seed CI by
`gh workflow run blorp.yml --ref <branch>`.

## Acceptance criteria

- After U2, the reproduction prints `999000` with at most 1,010 allocations
  (2,003 today) and a peak heap of at most 33,000 bytes (64,064 today).
- A caller that keeps its chain prints the same as today.
- Every new test passes, and each mutation above fails it.
- Fixed-input `self-compile-cost` and production lines are within the
  ceilings below; stage-2 is reported.
- For each of U1 and U2, `make -C blorp test INSTRUCTION_CHECK=on` exits 0,
  and Seed CI is green.

## Release strategy

S1 never lands. U1 and U2 land separately, U1 first, each one squashed
commit after review, gate and Seed CI. U2 changes labels and adds a
pairing walk to label solving; backing it out restores today's labels
without touching U1.

## S1 results

S1 is branch `spike/union-reuse`, local and never landed: U1 `6c68f7ce2`,
U2 with the block rule `ce5baf6c1`, and U2 with the broad rule `7d96f2c3a`,
from `bbb1e1657`. Its record is the main checkout's
`build/union-reuse-s1/RUN_RECORD.md`. Self-compile figures are 3 rounds
unless noted.

| Measure | U1 | U2, block rule, against U1 | U2, broad rule, against base |
| --- | ---: | ---: | ---: |
| The reproduction's allocations | 2,003 | 1,002 | 1,002 |
| The reproduction's peak heap, bytes | 64,064 | 32,032 | 32,032 |
| Fixed-input allocations | +0.011% | +0.925% | +5.261% |
| Fixed-input instructions | +0.023% (5 rounds) | +0.932% | +5.447% |
| Stage-2 allocations | −0.023% | −0.861% | −1.043% |
| Stage-2 instructions | −0.077% | −0.191% | −0.332% |
| Production lines | +147, verify +31 | +132 | +70 more |

- **Output.** A caller that keeps its chain prints the same, and in every
  run each stage-2 compiler emits the same C as the base's.
- **U2's labels.** The block rule owns 141 more parameters in the fixed
  input. 68 of them never pair, and 67 of those are callers passing their
  parameter into a newly owned position. No owned label is lost.
- **U2's pairings.** Record pairings rise from 260 to 331 and union
  pairings from 10 to 23. So U2 mostly serves records, which is L1's
  owned-update-base follow-up.
- **U2's cost.** About two thirds of its added allocations are the extra
  insertions label solving makes, a quarter is its bookkeeping, and 7% is
  the pairing walk. Twelve e2e allocation figures fall, for example the
  generic search tree from 101 to 54; no output changed.
- **Q3.** Of 1,679 arms that start with an unpaired counted drop, 2 at most
  could pair by sinking the drop.
- **S1 simplified verify,** which gained no new checks, so U1's verify
  lines will grow. Two tests pin a borrowed record update base, which U2
  owns on purpose: `test_record_reuse`'s "a borrowed base never pairs" and
  `test_borrowed_projections`' "a record update stores borrowed fields". U2
  updates them.

## Ceilings

**Keith reset these from S1 on 2026-12-01** ("Accept recommendations").
They bind U1 and U2.

| Measure | U1 | U2 |
| --- | --- | --- |
| Production lines: specialize, own, emit, evaluate, diagnostics | at most +180 | at most +200 |
| Production lines: verify | at most +60 (audit trigger) | none |
| `self-compile-cost` fixed-input allocations and instructions | at most +0.1%, at 5 rounds | at most +1.0% |
| Stage-2 allocations | reported | down at least 0.8% |
| Stage-2 instructions | reported | not rising |
| Stage-2 peak heap | reported | reported |
| The reproduction | 2,003 allocations, unchanged | at most 1,010 allocations and 33,000 bytes |

U2's label-solving cost is a recorded follow-up for compiler work (NEXT.md),
not a reason to narrow U2.

## U1 results

U1 landed as `e02126bf9`, "Reuse a uniquely owned boxed union's node", on
`075def614`. Its record is the main checkout's
`build/union-reuse-u1/RUN_RECORD.md`. Its last gate, on the same code before
a rebase over two planning-doc commits, passed 4,263 checks, and Seed CI run
46808859154 was green. It started from
S1's U1 diff and differs from it in three ways:
- **Verify** keys a fill by its own checked value for the construction, as
  it keys a release by its own `KnownValue`, and S1's untested key comparison
  now has the tests below.
- **Emit** writes a union's reuse helpers beside its release body, from the
  same payload-drop text, and only for a union some release names.
- **Own** recognises a fresh construction in one place, `refilled`; any other
  operation leaves its pairing unapplied, which the rebuild's count reports.

| Measure | Ceiling | U1 |
| --- | --- | ---: |
| Production lines: specialize, own, emit, evaluate, diagnostics | at most +180 | +142 |
| Production lines: verify | at most +60 | +17 |
| Fixed-input allocations | at most +0.1% | +0.0076% |
| Fixed-input instructions, median of 5 | at most +0.1% | +0.0704% |
| Stage-2 allocations | reported | −0.0228% |
| Stage-2 instructions, median of 5 | reported | −0.1791% |
| Stage-2 peak heap | reported | +0 |
| The reproduction | 2,003 allocations | 2,003, 64,064 bytes |

- **Lines.** specialize +29, own +25, emit +88, evaluate and diagnostics 0.
- **Cost,** measured on the same U1 source before its last rebases,
  `e021cde2d` against its parent `cce795b37`. Of main's commits since, only
  `f573daaad` touches `blorp/src`: the evaluator, where U1 changes two
  patterns. Each side's fixed-input instruction
  samples spread about 0.3%, and a run against `2b0ddfeff` before the rebase
  read −0.0186%, so +0.0704% is noise; allocations, which are exact, rise
  0.0076%. Stage-2 base samples spread 0.75%. Stage-2 C is identical to the
  base's. The compiler's own C has 10 union pairings in 3 unions, as S1
  found, and 257 record pairings on both sides.
- **Programs that own their union.** A loop reversing a 1,000-link chain it
  builds falls from 2,004 to 1,004 allocations; `doubled_local`'s shape
  (`recursive/reuse/owned_rebuild`, two calls) from 2,006 to 2,004; a chain
  captured by `parallel` and by `concurrent:` from 667 to 662, at 1 and 4
  threads. A caller that keeps its chain stays at 2,006, and every output is
  unchanged.
- **Existing e2e figures.** Four fall by one, output unchanged: in
  `match/int_literals`, `recursive/mutual`, `recursive/binary_tree` and
  `recursive/chain`, `main` drops a union value it built after its last read,
  and the next value of that union `main` builds refills its node.
- **Tests.** Own: an owned scrutinee pairs in each arm; a Link's node is
  refilled as an End; inline and `fixed` unions never pair; a construction
  under a nested `if` doesn't; a may-leave join blocks it; record and union
  cells never cross. Verify: an inline owner, a union cell filled by another
  union or by a record, and L1's cases for a union cell, which now share one
  set of scenarios with the record suite. Runtime: unique, variant refill,
  shared, static, `make_into` with `NULL`, and a 100,000-node chain released
  through a reused node.
- **Mutations.** Each fails its own tests: own pairing no union fails 4 of the
  6 own tests (the two "never pair" tests hold by design), all 14 verify
  tests, the runtime probe and three e2e figures; removing verify's key
  comparison fails the three tests of a cell filled by another type; removing
  the reuse helper's uniqueness check fails the shared and static probes and
  every e2e program where a node has another holder, `kept_rebuild` printing
  the kept chain's total as 999999.
- **README.** Besides the reuse sentence and Phases item 8, the `retitle`
  sentence was stale: `Entry` is a struct, so its update allocates nothing.

## U2 results

U2 landed as `27edbbf2b`, "Own a parameter whose node or cell its function
rebuilds", on `0f7c79c9c`. Its record is the main checkout's
`build/union-reuse-u2/RUN_RECORD.md`. Its last gate, on that commit, passed
4,293 checks, and Seed CI run 46829849390 was green. It ports
S1's block rule (`ce5baf6c1`) to the landed U1 and differs from it in three
ways:
- **`reached_parameters` takes the pairings** and checks a carrier's drop
  against them. S1 built a table of paired owners, which an analysis that
  ran no pairing passed empty.
- **The scan** finds a parameter by its own value with a loop rather than a
  closure, keeps each read parameter once per block, computes a
  construction's cell once, and shares one empty list between blocks.
- **The comments** at `cell_pairings` and `analyse` say that label solving
  now runs the pairing walk, withdrawing L1's rule, and that only a function
  that rebuilds a parameter runs it, which bounds its cost.

Its soundness review found no blocker, 4 should-fixes and 6 nits, all
applied before landing; its sanitizer and strict-leak probes matched the
base's output.

| Measure | Ceiling | U2 |
| --- | --- | ---: |
| Production lines: specialize, own, emit, evaluate, diagnostics | at most +200 | +142 |
| Fixed-input allocations | at most +1.0% | +0.9161% |
| Fixed-input instructions, median of 3 | at most +1.0% | +0.8519% |
| Stage-2 allocations | down at least 0.8% | −0.8688% |
| Stage-2 instructions, median of 3 | not rising | −0.6451% |
| Stage-2 peak heap | reported | +0 |
| The reproduction | at most 1,010 allocations and 33,000 bytes | 1,002, 32,032 bytes |

- **Lines.** own +183, −41; tests +444, −55.
- **Cost,** `self-compile-cost 77263ec88 <U2> --rounds 3 --stage2`, on the
  landing's source. Allocations are exact, and the same as before review:
  the review's changes leave the fixed input's C byte-identical. The
  instruction samples spread 0.12% (base) and 0.24% (candidate) on the
  fixed input, and 0.52% and 0.48% at stage 2; the run before review read
  +0.73% and −0.29%, with stage-2 spreads of 0.05% and 0.03%. Stage-2 C is
  identical to the base's. Own-source allocations rise 1.06% and
  instructions 0.95%, reported.
- **Labels,** from a probe that never lands, on the fixed input: 628 owned
  parameters without the rebuild rule and 774 with it, 146 more and none
  lost. 72 of the 146 never pair: 71 are callers that pass their parameter
  into a position U2 made owned, and are consumed there, and 1 is nominated
  itself and lost its pairing once a callee flipped. No owned parameter is
  left unconsumed. The rule nominates 90 parameters that nothing else does.
- **Pairings** in the fixed input's C: records 258 to 330, unions 10 to 23,
  and unions with reuse helpers 3 to 5.
- **E2e figures.** Eleven fall and none rise; every output is unchanged:
  - Dict compaction, `dict.rebuilt`, now owns the contents it compacts and
    refills their record: churn on 10 keys 2,517 to 2,016, churn on 1,000
    keys 117 to 96, the compaction boundary 43 to 38, 1,000 inserts 47 to
    39, the 65,536-key build 78 to 64, 100,000 absent keys 62 to 51 and the
    constant Dict oracle 57 to 55.
  - The two-payload tree 75 to 61 and the generic search tree 101 to 54.
  - `doubled_local` (`recursive/reuse/owned_rebuild`) 2,004 to 1,004, now
    that `rest` moves into an owned `doubled`, and the captured chain 662 to
    642 at every thread count, from its `doubled_local` calls.
  - A caller that keeps its chain (`kept_rebuild`) stays at 2,006: it
    acquires the chain for the owned call, so every node is shared.
  - New: the reproduction (`recursive/reuse/parameter_rebuild`) at 1,002,
    and a tree map that builds in its arms (`recursive/reuse/tree_map`,
    2,047 nodes) at 2,048, against 4,095 before U2.
- **Tests,** in `test_own/test_rebuilt_parameters.brp`: a parameter its
  join's arm rebuilds is owned, and one whose field a block reads before it
  rebuilds; a parameter only read stays borrowed, as does a nominated one
  whose rebuild can't pair; a field read doesn't nominate a construction in
  a nested arm; a derived value doesn't count; recursion owns the recursive
  argument; a taken instance keeps its borrowed ABI and releases nothing,
  the case the retired "a borrowed base never pairs" covered. The two tests
  that pinned a borrowed update base now assert that U2 owns it:
  `test_record_reuse`'s base pairs, and `test_borrowed_projections`' update
  acquires the field it keeps from its dying base.
- **Mutations,** each restored afterwards:
  - removing `analyse`'s pairing fails the three tests that expect an owned
    label and the two update tests, and the reproduction is back to 2,003;
  - removing the nomination fails the same five, and the reproduction is
    back to 2,003;
  - counting every drop as consumption fails "a nominated parameter whose
    rebuild can't pair" and three owned-parameter tests;
  - letting a derived scrutinee nominate fails "a derived value";
  - flipping pinned instances fails verification of the test driver itself
    ("pinned instance has an owned parameter");
  - nominating every counted parameter and counting every drop fails "only
    read", "can't pair" and "derived", and seven older tests;
  - a free callable not taken fails "a taken instance" and the older "an
    instance taken as a callable stays borrowed";
  - one `rebuilding` list for the whole function, not one per block, fails
    "a field read in a nested arm" and "a derived value".
  The last two change only own's source, which the unmutated compiler
  builds into the suites, so the suites run.
- **One ceiling corrected at landing.** Rebased onto SortedList
  (`d2e58003a`), whose new `sorted_list/searches` fixture had set its
  compile-allocation ceiling at its exact count, 79,463. U2's label solving
  adds 27 allocations to that compile, so the ceiling is now 79,490: a
  routine correction under the coordinator's standing delegation.

## Questions for Keith

All three decided on 2026-12-01, as recommended ("Accept all").

- **Q1. U2's nomination.** Decided: the block rule above. The
  alternative nominates every parameter with a counted cell, which also
  owns parameters the block rule never tries: in `f(p: Chain): n =
  p.total(); Link(n, End)`, `p`'s drop after its last read pairs with the
  `Link`. So the two rules differ in labels, caller acquires and
  allocations, not only in how much label solving tries. S1 reports the
  extra labels and their cost.
- **Q2. Ceilings.** Decided: reset from S1's measurements before U1, as
  for L1.
- **Q3. Drop sinking.** Should own move a scrutinee's drop from the start of
  an arm into each arm of a join that follows it at once, so that
  constructions under an `if` or a `match` pair too, as in tree insert?
  Decided after S1: no. It would add at most 2 pairings in the compiler.
  Tree insert in user code stays a known limit.
