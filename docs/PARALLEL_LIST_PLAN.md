# `parallel` over a `ParallelList`: concurrency landing 3b

Status: landing 3b is done; the module is now `parallel_list.brp` (see
"Module rename" at the end). Keith chose the API on 2026-11-30; step 0,
steps 1 to 3 and the parallel compaction for `filter` landed as the results
sections below record.

The name `parallel` is final: Keith chose it on 2026-11-30, over
`in_parallel`. Its cost, stated in section 1, is that no program can use
`parallel` for a local, a parameter or a function.

Probe sources, emitted C, binaries and the run record (host, toolchain,
commands, run order, samples, output identity) are in the main checkout's
`build/parallel-list/evidence/`, in `RUN_RECORD.md`. A probe is a copy of
`standard_library` with a `parallel.brp` and one prelude row, run with the
compiler built from `8a26f5b70`.

## Problem

`values.parallel_map(f)` is the only parallel operation, so a map then a
filter takes two calls and builds an intermediate List between them:

```blorp
-- today
import:
    concurrency: parallel_map

evens = values.parallel_map(square).filter(is_even)   -- filter runs serially

-- wanted: one region, no import
evens = values.parallel(pure func(items): items.map(square).filter(is_even))
```

## Decisions

The API is Keith's: `parallel[A, B](values: List[A], pipeline: pure
(ParallelList[A]) -> ParallelList[B]) -> List[B]`; `ParallelList` is opaque,
with `map` and `filter`; no `to_list`; input order; fusion deferred;
`.parallel_map` removed with no shim. This note settles the rest.

### 1. Module and names

One module, `standard_library/parallel.brp`, holding `ParallelList`,
`parallel`, `map`, `filter` and two private natives.

(Renamed `parallel_list.brp` on 2026-12-01; see "Module rename" at the end.)

- **Free names.** `lex.brp:810-839` reserves neither `parallel` nor
  `ParallelList`. No `parallel/` folder exists, and none may: the loader
  refuses `a.brp` beside `a/`. A module and a function that share a spelling
  compile.
- **Why not `concurrency.brp`.** The reason is the surface: the pure region
  lives here, and landing 5's impure `concurrently` and
  `ConcurrentList` live with the fibers, so each import says which kind of
  work it runs. `concurrency.brp` stays loaded only for blocks (no longer:
  a block needs no module, `CONCURRENCY_PLAN.md`, "Block targets").
- **Prelude.** One row, `parallel: parallel, ParallelList`; a selected type
  brings its functions as UFCS methods, and `ParallelList methods` beside it is
  rejected ("name selected more than once"). The prelude is read for every
  program, `src` included, so the pinned seed reads `parallel.brp` once the row
  exists (see the landing sequence).
- **The reservation, in full.** A prelude name cannot be a user's function,
  type, local binding or parameter. `parallel = 3` and `func build(parallel:
  Bool)` are both refused today with the false text "`parallel` is already a
  function in this module" and help "choose a different name for this
  binding"; `max` has the same text now (probe `max_param`). No `.brp` file in
  the repository uses either name. Keith accepted the reservation with the name; step 0c
  makes the message true.

### 2. The type

```blorp
-- Parallel-safe operations on a List. Only `parallel` makes or consumes one.
union ParallelList[T]:
    private Underlying(List[T])
```

It holds the List and is erased, as `Bytes` is, so `parallel` and each
operation copy nothing. User code can neither build nor open one: probes
`construct` and `matchopen` give "ParallelList.Underlying is private to module
parallel". It cannot escape, because `parallel` unwraps the pipeline's result
type and nothing else returns one.

### 3. Shared names

`map` and `filter` can share List's names. The probe compiles
`items.map(square).filter(is_even)` with both imported through the prelude and
resolves each by receiver. Inside `parallel.brp` the module imports `list:
List methods` and calls List's by receiver.

### 4. `map` reaches the native as a known callback

Confirmed. The probe wraps the native in `parallel.map`, called from a lambda
passed to `parallel`. The emitted C has `blorp_map_11_piece` calling
`blorp_f_11`, which is `p1.square`, directly, and `blorp_map_13_piece`
calling `p1.is_even`. The wrapper is instanced per callback, takes only the
List, and the erased union allocates nothing. Allocations, strict-leak build,
4 threads: `values.parallel_map(work)` and `values.parallel(pure
func(items): items.map(work))` both report 20,002 allocations, 0 leaked, peak
heap 1,648. An empty input allocates nothing. The native needs no change.

### 5. `filter`

**Native.** `concurrency.parallel_filter`, in the `concurrency.` namespace with
the other pool natives, declared private in `parallel.brp`:

```blorp
private pure func parallel_filter[A](values: List[A], keep: pure (A) -> Bool) -> List[A]:
    builtin("concurrency.parallel_filter")
```

**Contract.** Pure; a `List[A]` and a `pure (A) -> Bool`; a `List[A]` of the
kept elements in input order. The callback borrows each element; a kept element
is acquired for the result, as `list.concat`'s per-type element copy does
(`emit.brp:385`, `4283`).

**C strategy: flags and block counts, a serial prefix, then a parallel
copy.** Step 1 compacted serially; the compaction landing made the copy
parallel ("Compaction results"). The run function:
1. returns the empty root for an empty input;
2. splits the input into blocks of ceil(count / 1,024) elements, so at most
   1,024, and allocates one buffer: an offset per block, then a flag byte per
   element;
3. runs `blorp_join_range` over the blocks with a piece that stores, for each
   element of its blocks, 1 for a kept element and 0 otherwise, and each
   block's kept count. Flags are bytes, not bits: neighbouring bits at a piece
   boundary would be written by two threads, a race. Pieces cover whole
   blocks, so no two threads write one count;
4. turns the counts into each block's first slot in the result, serially, and
   sums them. None kept: free the buffer and return the empty root. All kept:
   free the buffer and return the input with one retain, with no copies.
   Otherwise allocate the result at the kept count, run `blorp_join_range`
   over the blocks again, each piece copying and acquiring its blocks' kept
   elements to their slots, and free the buffer.

Allocations, at every thread count: 0 for empty input; 1 for all-kept (the
buffer); 1 for none kept (the buffer); 2 otherwise. Output order is input
order: within a block by index, and across blocks by the prefix's slots.

**Rejected.** *A List per piece, then a concatenation:* pieces depend on which
threads fall idle, so the allocation count would vary with threads, which
landing 3 promised never to do. *A parallel compaction in v1:* see 10. *A
fixed block size:* an input under one block runs on one thread, however
costly its callback ("Compaction results").

**Rotation.** The seed rejects an unknown label ("unknown builtin operation")
and predates `1fe75bbd0`. The compiler learns the label first, a seed built
from that commit is pinned, and only then does the prelude read the module.

**Restriction.** The label is admitted in `LibraryModule` and
`ConcurrencyModule`, as `parallel_map` is today after `1fe75bbd0`, which
stays. A user module is refused. There is no new module role.

### 6. Purity and diagnostics

**The gap.** `ParallelList.map(read_text)` today gives (probe `impure_map`):

```
12:54: error: a pure callable type requires a pure function
help: pass a pure function, or make the expected callable type impure
```

The help is false for a library function: the user cannot change its parameter.
The same text is wrong today for `List.map`, `filter`, `any`, `all`, `find` and
`sort_by`.

**General fix, step 0a.** Key on the callee's module kind, an explicit fact. For
a pure callable parameter declared in a library module, an impure callback is
reported as `<function> needs a pure function: <callee> is impure`, help
`use a for loop for impure work`. A callee in the user's own modules keeps
today's text, where making the parameter impure is a real fix. The pooled
distinction (`pooled_callbacks`, `ImpureParallelCallback`) is untouched and
waits for landing 5, where the help names `concurrently`; step 0a's text
subsumes what it says until then.

| Case | Message | Help | Span |
| --- | --- | --- | --- |
| Impure function or method to `map`, `filter` or `List.map` | `map needs a pure function: read_text is impure` | `use a for loop for impure work` | the argument |
| Impure pipeline lambda | `pure callback requires a pure lambda` (exists) | `write pure func for this callback` | the lambda |
| Impure named pipeline | `parallel needs a pure function: shout is impure` | `use a for loop for impure work` | the argument |
| A user module declaring either native | `concurrency.parallel_filter is private to the standard library` | `call filter on the ParallelList inside parallel(values, pipeline)` | the `builtin` operation |

The last row replaces `concurrency.parallel_map is private to the concurrency
library` / `import parallel_map from concurrency`, which is false once the map
leaves `concurrency.brp`. `parallel` is not marked as pooling its callbacks:
its pipeline runs on the caller's thread.

**B1: wrong pipelines teach the wrong fix, step 0d.** `values.parallel(square)`,
`pure func(items): 3` and `pure func(items): [1, 2]` all report "cannot infer
the type parameter from the argument", help "pass a value whose type determines
the declared type parameter", because `B` occurs only inside the result's
`ParallelList` and the argument mismatch is never reached. A wrong callback to
`List.map` reports instead `argument type does not match the parameter type`,
help `use an expression of type pure (Int) -> U here` (probe `list_wrong_cb`).
The change: when a call's inference cannot complete and an argument failed to
unify with its parameter type, report that argument's mismatch before the
uninferable-parameter error. The two raising sites are
`call_inference_ready` (`inference.brp:353`) and the `CompleteInference` arm
(`inference.brp:1478`). I read those two, not the worklist that decides when an
argument is unified, so the first action of 0d is a spike confirming where the
mismatch is available. Expected output for `values.parallel(square)`: `argument
type does not match the parameter type`, help `use an expression of type pure
(ParallelList[Int]) -> ParallelList[B] here`.

**S1: the arity help, step 0b.** `values.parallel().map(square)`, the rayon and
Java reflex, gives "argument count does not match the function parameters",
help "pass one expression for each declared parameter; UFCS supplies the
receiver first". The help becomes `parallel takes values and pipeline; UFCS
supplies values, so write values.parallel(pipeline)` in general form: it names
the declared parameters, then the count passed.

### 7. What a ParallelList refuses

| Try | Error |
| --- | --- |
| `items[0]` | `indexed field access requires a tuple`, help `use a tuple value with a literal index, such as value[0]` (a List gets the same) |
| `items.length()` | `no method length for ParallelList[Int] is in scope`, help `use a value of a declared receiver type, or import a function accepting this type`, with six candidate notes |
| `for item in items` | `for iterable must be a List, an Int range or a ChannelReceiver`, help `iterate a List value, a ChannelReceiver, or write start..end with Int bounds` |
| `items.append(2)` | `no method append for ParallelList[Int] is in scope` |

Accurate, but none teaches "call methods after `parallel(...)`". A
type-specific help needs a per-type message table, a new mechanism, so I
recommend leaving it to the README and the `parallel` docstring, and flag it
as Keith's call.

**S2.** A block-body pipeline needs an annotation: without it, "block lambda
needs a complete result type" (probe `block_body`). The README shows both forms:

```blorp
evens = values.parallel(pure func(items): items.map(square).filter(is_even))

evens = values.parallel(pure func(items: ParallelList[Int]) -> ParallelList[Int]:
    squares = items.map(square)
    squares.filter(is_even)
)
```

### 8. Migration

No shim. Callers of `.parallel_map` at `8a26f5b70`:

| File | Change |
| --- | --- |
| `README.md` (8; section 1069-1099, pool paragraph 1102) | rewrite around `parallel`, both lambda forms, the refusals |
| `standard_library/README.md` (3) | add `parallel`; `concurrency` loses the map |
| `test/test_compile/concurrency.brp` (3); `fixtures/concurrency/map_*.brp` (8 files) | file names stay; drop the import; `x.parallel_map(f)` becomes `x.parallel(pure func(items): items.map(f))` |
| `fixtures/constant/oracle/callables.brp` (2) | same; the evaluator handles the new call target |
| `test_concurrent_blocks.brp` (22), `test_parallel_maps.brp` (4), `test_builtin_functions.brp` (1), `test_conformance.brp:304`, parse tests (3), `driver.brp:207` | label lists and sources |
| `CONCURRENCY_PLAN.md` "Usage" (119-145) | examples; landing results stay as history |
| `NEXT.md` (35, 71) | status |

Before and after, `map_named.brp`:

```blorp
import:
    concurrency: parallel_map
    console/output: print
...
    squares = values.parallel_map(square)

-- after
import:
    console/output: print
...
    squares = values.parallel(pure func(items): items.map(square))
```

## Landing sequence

| Step | What | Gates and measures |
| --- | --- | --- |
| 0. General diagnostics | four separate commits: **0a** the library-callee message; **0b** arity help names the declared parameters; **0c** the true message for a binding or parameter that reuses a prelude name, `` `max` is provided by the prelude, so a binding cannot use it ``, help `choose a different name for this binding`; **0d** B1. They help `List.map` and every prelude function, and land before 3b | `make -C blorp test` each; no seed change (diagnostics only) |
| 1. Compiler and module | the label through syntax, builtins, check, specialize (`FilterElements(MapCallback)`), own, verify, evaluate, emit; `parallel.brp` added **not** in the prelude, so the seed never reads it; the e2e fixtures import it explicitly | `make -C blorp test`; Seed CI; self-compile ceilings below |
| 2. Rotation | pin a seed built from step 1's commit | all three gates in `blorp/AGENTS.md` |
| 3. Prelude, removal, docs | the prelude row; `parallel_map` removed from `concurrency.brp`; the migration; README | `make -C blorp test`; Seed CI; `self-compile-cost`; the map-only gate |

Step 1 may land the module because a module is loaded only when imported; the
seed reads `parallel.brp` only at step 3, after rotation. Fixtures written at
step 1 lose their explicit import at step 3.

## 10. Costs

**Map-only pipeline against `parallel_map`** (probes `cost_*`, `-O2`,
instructions retired, three runs each; raw samples in `RUN_RECORD.md`):

| Workload, threads | `parallel_map` (median) | `parallel(... map)` | Difference |
| --- | ---: | ---: | ---: |
| Heavy, 1 | 8,163.8 M | 8,169.3 M | +0.07% |
| Heavy, 4 | 8,116.8 M | 8,134.2 M | +0.21% |
| Light, 1 | 76.7 M | 76.5 M | -0.3% |

**The gate runs on the light workload (20,000 calls of 100 elements) at
`BLORP_THREADS=1`:** the heavy one hides the wrapper and 4 threads swing 505 M
to 914 M from pool wakes. The mechanism is three pass-through calls per
`parallel` call (`parallel`, the pipeline, the wrapper) with no dup or drop, so
the difference is a few dozen instructions a call. Ceiling: +1% instructions
and identical allocations at 1, 4 and unset threads. The pool's idle spin,
which makes 4-thread instruction counts noisy, belongs in `CONCURRENCY_PLAN.md`
as a landing-2b finding; it is not 3b's to fix.

**`filter`'s scaling.** Target: at least 3.0x at 4 threads for a CPU-bound
predicate (`map` gave 3.48x), exact output against `List.filter` at all thread
counts, and the allocation counts in 5.

**When to stop deferring the parallel compaction.** Measure three workloads,
CPU-bound Int, cheap Int and cheap String (each kept String costs an atomic
acquire), as wall time at 4 threads interleaved as landing 3 ran it (seven
runs after a warm-up), plus a 1-thread instruction comparison against
`List.filter`. If the serial pass is over 5% of a workload's 4-thread time, or
1-thread filter is slower than `List.filter`, open the parallel compaction as
its own landing. Its design is recorded: pass 1 accumulates per-block kept
counts as it writes flags, so no third pass is needed; a serial prefix over
blocks then lets pass 2 copy blocks in parallel.

**Self-compile cost, step 1.** `parallel.brp` is not loaded by `src`, so the
compiler's C must be identical. Landing 3 reached +0.0476% instructions and +1
allocation. Ceilings on the fixed-input row: allocations at most +2,
instructions at most +0.10%, C identical. Filter jobs join the existing
`pool_jobs` list (`emit.brp:4107`); a separate List would cost about 0.1%,
because each extra List `program_inventory` carries is dup'd and dropped once
per operation.

**Self-compile cost, step 3 (the prelude row).** Measured with the scratch
library: C identical (`cmp`, 33,115,094 bytes), instructions +0.10% (78,947.6 M
to 79,026.7 M, three runs each, spread 0.1%), allocations +0.051%, peak heap
+0.010%. Ceilings: +0.3% instructions, +0.1% allocations, +0.05% peak heap.
E2e compile ceilings are each program's measured cost plus 15%
(`harness.brp:319`), so a +0.05% row cannot approach one; step 3 confirms by
running the suite.

**Lines.** Estimated from sketches, so exceeding a ceiling triggers a growth
audit. Landing 3's native cost +533 production and +725 tests; its eight
fixtures were +277 of those tests.

| Step | Production | Tests, by kind |
| --- | ---: | --- |
| 0a | +40 | +60: the six List functions, the user-module case |
| 0b | +30 | +40 |
| 0c | +25 | +40: local, parameter, function, type |
| 0d | +40 (spike first) | +70: `parallel(square)`, a lambda returning an Int, one returning a List |
| **Step 0** | **+135** | **+210** |
| 1 | +310: emit job +130, label, contract and restriction +60, specialize +25, verify +35, evaluate +10, own +5, `parallel.brp` +45 | +770: fixture library root +140 (precedent 143), verify +110, check +60, emit and label lists +50, about 12 e2e fixtures at 3 thread counts +410 |
| 2 | 0 | 0 |
| 3 | -5 | +100: refusals and diagnostics in 7, less the rewrites |

Ceilings: step 0, +170 production and +260 tests; step 1, +380 and +900; step 3,
+10 and +140.

## 11. Tests and bites

Each is shown to bite by breaking the protected behavior. Steps in brackets.

- **[0a]** Each of `map`, `filter`, `any`, `all`, `find`, `sort_by` with an
  impure function; a user-module callee keeps the old text. Bite: key on
  nothing and the user case changes.
- **[0b]** The arity help for `values.parallel().map(square)` and a plain
  function; **[0c]** each binding kind; **[0d]** the three wrong pipelines,
  each with exact message, help and span.
- **[1] Order.** `filter` and `map` over 10,000 Ints at 1, 4 and unset threads,
  six positions and the sum; bite: write kept elements in reverse.
- **[1] Emptiness.** Empty, all-kept (1 allocation, no copies), all-rejected
  (1) and mixed (2), with exact counts; bite: skip the buffer's free, which
  leaks in the strict build.
- **[1] Owning elements.** Strings kept and rejected, balanced, ASan; bite: omit
  a kept element's acquire.
- **[1] Known callbacks.** A named function, a lambda capturing a List, and a
  stored closure through `filter`; a `map` then `filter` then `map` chain equal
  to List's; bite: verify's pinned-parameter check removed.
- **[1] Nesting.** `parallel` inside a callback and inside a block's task.
- **[1] Check and restriction.** A user module and a library module declaring
  either native; a fixture library root.
- **[1] Verify.** Landing 3's cases for the filter call: wrong result, owned
  parameter, second and third parameters, a closure of the wrong type.
- **[1] ThreadSanitizer.** The fixtures at 4 threads; bite: a piece that writes
  the length, or a flag stored as a bit.
- **[3] Refusals.** Each row of 7 with its message; the lambda forms in 7.
- **[3] Identity.** Every fixture other than the migrated ones compiles to the
  same C as the base.

## Settled by the coordinator after review

- **No teaching help per type for the refusals in 7.** The ergonomics review
  found the same texts equally unhelpful for a plain `List` (`items[0]`,
  `length`), so they are not this design's problem. The general fix, a note
  on "no method X for T" that lists T's methods in scope ("ParallelList[Int]
  has map, filter"), is a follow-up of its own, outside 3b.

## Step 0 results

Step 0 landed as one commit: the four diagnostic fixes 0a to 0d. Brief, logs
and bites are in the main checkout's ignored `build/parallel-list/`
(`STEP0_BRIEF.md`, `step0-evidence/`, `land-step0-logs/`).

- **Bites:** reverting each fix fails only its own cases. 0a fails the
  impure-callback cases for the List functions, 0b the two arity cases, 0c the
  local and parameter cases, and 0d its three pipeline cases. The review's
  fallback cases (a callable value, a trait method, discarded `_` parameters)
  fail when the general help is removed.
- **Self-compile cost** (`self-compile-cost 82c9e024d 886a15d6b --rounds 3`):
  - fixed input: allocations +0.0000% (ceiling +0.01%), instructions +0.0855%
    (ceiling ±0.3%), C identical (`11263e6cae71ac7b`);
  - own source: allocations +0.26%, instructions +0.23%, from the compiler's
    own new code.
- **Lines:** production +267 net, tests +404 net. The coordinator corrected
  the ceilings twice under the standing delegation:
  - **+170 to +240 production, +260 to +350 tests.** The fixes came to +239
    and +347. The growth audit found a `CallbackOwner` union, which keeps a
    library callee apart from a user one as an explicit fact, and the
    formatter laying test lists out one item a line. Accepted.
  - **+240 to +270 production, +350 to +410 tests.** The review's fixes added
    28 production and 57 test lines: the general help's three fallback cases,
    and splitting `render_library_callback`, because `?=` cannot appear inside
    an `if` branch.
- **Gate:** on `c3866538b`, after the e2e ceiling reset, `make -C blorp test
  INSTRUCTION_CHECK=on` passed 4,064 checks with none failed
  (`land-step0-logs/gate3.log`); CI run 46562047214.

## Step 1 results

Step 1 is one commit, written on `f80826996` and replayed onto `60308b415`
(record reuse L1, which also changes own and emit) to land: the
native `concurrency.parallel_filter` through every phase, and
`standard_library/parallel.brp`, which no prelude row imports yet. Brief and
evidence are in the main checkout's ignored `build/parallel-list/`
(`STEP1_BRIEF.md`, `step1-evidence/`).

- **The call names its Bool.** Specialize makes
  `FilterElements(MapCallback, DesignatedBoolean[VariantInstanceId])`, not
  `FilterElements(MapCallback)`: emit tests a result against the designated
  True, and evaluate keeps an element by it, as a `while` loop names its Bool,
  rather than assuming True is tag 0. Verify checks the two constructors cover
  one union and the callback returns it.
- **The contract.** `PurePredicateRuntimeType(Element, DesignatedBoolean[Variant])`
  is the callback's type, so `RuntimeType` gained the `Variant` parameter
  `RuntimeResult` has, and each phase derives the Bool from its own
  designation, as for `BooleanResult`.
- **Emit.** The filter job is section 5's: byte flags, then a serial count and
  compaction. Map and filter share `PieceCall`, how a piece calls its
  callback. 804 of the 814 e2e fixtures compile to the same status, stderr
  and C as `f80826996`'s compiler; the 10 that differ are the new ones.
- **Evaluate.** Map and filter share one pass over the List. A filter result
  that is not a Bool fails as a compiler fault instead of being dropped.
- **No fixture library root.** `parallel.brp` is in the real library, so every
  e2e fixture compiles against a library module declaring both natives. Check
  covers the user, library and concurrency modules with in-memory library
  sources, as `parallel_map`'s case does.
- **Allocations,** strict build, every thread count: empty 0; all kept 2 and
  none kept 2 (the input and the flags); some kept 3 (the input, the flags and
  the result).

**Bites** (`step1-evidence/bites/`), each in its own build:

| Change | Result |
| --- | --- |
| Kept elements written in reverse | five fixtures' output reversed |
| The flags not freed when some are kept | strict build: 1 leaked |
| A kept element not acquired | `filter_strings` output corrupt; `filter_nested` crashes |
| Own's pin removed | verify: "pinned instance has an owned parameter"; the borrow case fails |
| Own's pin and verify's check removed | ASan heap-use-after-free at 1 and 4 threads |
| Verify's Bool check removed | the no-Bool callback case fails |
| The native unrestricted | the user-module case fails |
| Library modules refused | the library, shape and impure-filter cases fail |
| Evaluation keeps rejected elements | "same as the constant: False" |
| Flags packed eight to a byte | TSan 2 to 3 races a run; wrong output in two of three |

**Timing** (`step1-evidence/timing/`): Apple M4, macOS 26.7.1, Apple clang
21.0.0, `-O2`, landing 3's harness, seven interleaved runs after a warm-up,
load average 3.5. Every configuration printed the same output as `List.filter`.

| Workload | `List.filter` | 1 thread | 4 threads | Speed-up | Serial pass at 4 threads |
| --- | ---: | ---: | ---: | ---: | ---: |
| CPU-bound Int, 100,000 | 0.5381 s | 0.5361 s | 0.1453 s | 3.69x | 0.07 ms, 0.0% |
| Cheap Int, 1,000,000 x 21 | 0.0454 s | 0.0277 s | 0.0257 s | 1.08x | 13.29 ms, 52.4% |
| Cheap String, 200,000 x 11 | 0.0272 s | 0.0198 s | 0.0201 s | 0.98x | 1.79 ms, 8.7% |

The serial pass (count, compaction and the flags' release) was timed in an
instrumented copy of the emitted C (`instrument.py`). At 1 thread the filter
retires 0.03%, 53% and 21% fewer instructions than `List.filter`. **The serial
pass exceeds 5% of two workloads' 4-thread time, so section 10 opens the
parallel compaction as its own landing.**

**Cost,** `self-compile-cost f80826996 f7d31e45b`, fixed-input row:

| Measure | Base | Step 1 | Change | Ceiling |
| --- | ---: | ---: | ---: | ---: |
| Allocations | 13,660,745 | 13,660,745 | +0 | +2 |
| Peak heap, bytes | 202,412,577 | 202,412,577 | +0 | |
| Instructions, `--rounds 3` | 14,645,656,722 | 14,679,041,687 | +0.2280% | +0.10% |
| Instructions, `--rounds 5` | 14,638,293,594 | 14,658,163,305 | +0.1357% | +0.10% |
| Instructions, `--rounds 5`, landed on `60308b415` | 14,741,894,978 | 14,760,251,906 | +0.1245% | +0.15% |

The fixed-input C is identical (`4ab6f9acb97a4b6e`); stage 2 is -0.0269%;
own source +0.4378% allocations, +0.5172% instructions. On the landing base,
allocations and peak heap are again +0 and the C is again identical
(`49598dd1b4b43e79`; `land-cost.log`, load average 4 to 6). **The coordinator
corrected the instruction ceiling from +0.10% to +0.15%** under the standing
delegation, the smallest figure the 5-round readings meet. The reason is what
was measured: the change adds no work the compiler executes, and the excess
appears only in its optimized build, at +0.07% on a quiet host and +0.12% to
+0.14% under load. The investigation (`step1-evidence/cost-investigation/SUMMARY.txt`) found no
added work: profile-instrumented builds of both compilers execute +0.006%
blocks and +0.005% calls on the fixed input, `-O0` builds differ by +0.02%,
and neither `RuntimeType`'s width (a record payload changed nothing) nor
`CallTarget`'s (56 bytes in both) is the cause. Plain `-O2` links measured
with seven alternating rounds read +0.069% to +0.076%; the script read more
under load average 4 to 6 from other sessions. What remains is the C
compiler's `-O2` treatment of the changed source.

**Lines** (`step1-evidence/lines.txt`), net from `f80826996`: production +352
(ceiling +380): emit +116, evaluate +55, library +59, check, namespace and
syntax +57, specialize +33, verify +31, own +1. Tests +718 (ceiling +900):
fixtures +273, e2e cases +123, verify +213 (the map suite's helpers now
shared), check +103, label lists +6. Evaluate is over its sketch (+10), for
the shared pass and its fault.

**Sanitizers,** the ten fixtures' C (`macos-sanitizers/`, `linux/`):
- **ASan and UBSan,** `-Werror`, at memory diagnostics 0 and 1, 1 and 4
  threads: no report, and every diagnostics run balances under the strict
  leak check. Apple clang 21 on macOS; clang 18.1.3 and GCC 13.3 on arm64;
  GCC 13.3 on amd64.
- **ThreadSanitizer** at 4 threads, `-O1` and `-O2`, three runs each, finds
  nothing with Apple clang, clang 18 or GCC 13. GCC rejects the pool's
  `atomic_thread_fence` (landing 2b's `JOIN_RUNTIME`) under `-Werror=tsan`,
  since its TSan does not model fences, so its builds add `-Wno-tsan`.

**Gate:** on `f7d31e45b`, `make -C blorp compiler && make -C blorp test
INSTRUCTION_CHECK=on` exits 0 with 4,099 cases passed and none failed
(`gate.log`). Replayed onto `60308b415`, whose added and removed lines are
identical, it exits 0 with 4,134 passed and none failed (`land-gate.log`);
CI run 46600525838 covers the landing branch.

**Follow-ups:** the parallel compaction (above); and building a ParallelList
in user code is refused with the help "build the ParallelList with a function
parallel exports, such as map", which is false, since only `parallel` makes
one.

## Step 2 results

`blorp/bootstrap.env` pins `blorp-seed-ef89a0b4a403`, the seed main's CI built
and published from step 1's commit (run 46607226543), so the seed knows
`concurrency.parallel_filter` and step 3's prelude row may read
`parallel.brp`. The three gates `blorp/AGENTS.md` names for a rotation ran on
this commit, on `a4d657b2b`: the test gate passed 4,138 cases with none failed,
the fixpoint proof found 819 of 819 fixtures identical, and the bootstrap
tests passed 38. Their logs are in the main checkout's ignored
`build/parallel-list/step2-evidence/replay/`, beside a first run on
`ef89a0b4a`.

## Step 3 results

Step 3 is one commit: the prelude row `parallel: parallel, ParallelList`;
`parallel_map` gone from `concurrency.brp` with no shim; the native's
restriction message made true; every caller and the docs migrated. Brief and
evidence are in the main checkout's ignored `build/parallel-list/`
(`STEP3_BRIEF.md`, `step3-evidence/`).

- **Resolution.** After `2c5c39450`, `items.map(f)` on a ParallelList and
  `values.map(f)` on a List both resolve by receiver through the prelude
  (`test_parallel_list_surface.brp`, `src` itself compiled with the row).
- **The message.** "concurrency.parallel_map is private to the standard
  library", help "call map on the ParallelList inside parallel(values,
  pipeline)". Admission is unchanged: library and concurrency modules.
- **Migration.** The nine `map_*` fixtures, `captured_record_updates` and
  the oracle fixture call `parallel`; step 1's ten `filter_*` fixtures lost
  their import; the check, verify and driver suites were rewritten. A
  one-line pipeline wraps `map`; fixtures whose callback is a block lambda
  use the annotated block form. `grep -rn parallel_map blorp docs` now finds
  only the native's label, its restriction text, its tests and plan history.
- **Refusals** (`test_parallel_list_surface.brp`, exact message, help and
  span): `items[0]` (the index), `length` and `append` (the method name),
  `for` (the iterable), a block pipeline with no annotation (the lambda),
  and both lambda forms accepted beside List's own `map` and `filter`. The
  reservation, `parallel = 3` and a parameter `parallel`, gets 0c's message
  naming `parallel` (`test_binding_diagnostics.brp`).
- **Identity.** With the base compiler and base library against the
  candidate's: 798 of 819 fixtures compile to the same status, stderr and C.
  The 21 others are the 20 migrated fixtures (the base has no prelude
  `parallel`) and `test_entry/missing_library_import`, whose message names
  the library path. The same fixtures through the base compiler with the
  candidate's library: 819 of 819.
- **Map-only gate** (light workload, `-O2`, `BLORP_THREADS=1`, five runs
  each): `parallel_map` 76.0 M median, `parallel(... map)` 76.0 M, within
  0.05% (limit +1%). Allocations are 20,002 with 0 leaked and peak heap
  1,648 bytes at 1, 4 and unset threads, for both.
- **Self-compile cost** (`self-compile-cost 94feeb4d1 f2b13c8b9 --rounds 3`).
  The fixed-input row compiles the base's own source and library, so it
  does not read the new prelude: C identical, allocations and peak heap +0,
  instructions -0.09%. The own-source row reads it: allocations +0.0455%
  (ceiling +0.1%), peak heap +0.0094% (+0.05%), instructions +0.031%
  (+0.3%), and its C is 747 bytes smaller (34,030,347 to 34,029,600).
- **Small programs** (strict leak check, test compilers, median of three
  after a warm-up): hello world 429.48 M to 441.52 M instructions (+2.8%),
  39,955 to 40,947 allocations (+2.5%); `orderable/int_float` 486.2 M to
  498.1 M (+2.5%), 51,984 to 52,996 allocations (+1.9%). Each e2e compile
  ceiling held.
- **Lines.** Production -6 net (ceiling +10); tests +148 net: the new
  refusals suite is +149 and the reservation cases +38, against rewrites
  that shrank by 39. **The coordinator corrected the test ceiling from +140
  to +150** under the standing delegation: the reservation cases, which the
  brief added after section 10's sketch, are the overage, and the review
  found no case to cut.
- **Gate:** `make -C blorp compiler && make -C blorp test
  INSTRUCTION_CHECK=on` exits 0, 4,146 passed and none failed. After review,
  two test names in `test_concurrent_blocks.brp` were renamed to say
  `ParallelList.map`, and that suite passed again (29 of 29).
- **Left for landing 5.** Check's pooled-callback marking (`pools_callbacks`,
  `PooledCallee` and the `ImpureParallelCallback` message, which still says
  "parallel_map needs a pure function") now marks only the private
  `parallel_map` in `parallel.brp`, whose callback is a pure parameter, so no
  user program reaches it. Landing 5 repurposes it for `concurrently` or
  deletes it, as section 6 planned.

## Compaction results

The parallel compaction for `filter` is one commit: emit's filter job, two e2e
fixtures with their cases, and this record. Brief and evidence are in the main
checkout's ignored `build/parallel-list/` (`COMPACTION_BRIEF.md`,
`compaction-evidence/`).

- **The design** is section 10's: pass 1 writes the flags and each block's
  kept count, a serial prefix gives each block its first slot in the result
  and the total, and pass 2 copies each block's kept elements to its slots,
  acquiring each, on the pool. Section 5 records the C. The offsets share the
  flags' allocation, so the allocations are step 1's at every thread count:
  the twelve filter fixtures' strict counts equal step 1's compiler's, 0, 2,
  2 and 3 with the input for the four small ones, and 85 and 106,180 for the
  two new ones.
- **Blocks of ceil(count / 1,024), not a fixed size.** The brief fixed the
  block size. Measured, any fixed size gives up step 1's scaling on small
  CPU-bound inputs: an input under one block runs on one thread, however
  costly its callback, which section 10's 3.0x target covers. The implementer
  stopped with the measurements, and the coordinator chose C on 2026-12-01: at
  most 1,024 blocks, which bounds the serial prefix and the bookkeeping at
  1,024 offsets, and a block per element for an input of up to 1,024, which
  splits as finely as a map. C keeps every invariant the brief set: the
  partition depends on the count alone, pieces cover whole blocks, there is
  one bookkeeping allocation and the allocation counts do not change. From
  the final run (below), 4-thread seconds; A and B have the local copy but
  not the length-bounded loops:

| Option | CPU-bound 100,000 | Cheap Int | Cheap String | CPU-bound 2,000 |
| --- | ---: | ---: | ---: | ---: |
| Step 1 | 0.1395 (3.73x) | 0.0267 | 0.0207 | 0.0744 (3.49x) |
| A: blocks of 4,096 | 0.1461 (3.59x) | 0.0134 | 0.0204 | 0.2624 (1.01x) |
| B: blocks of 256 | 0.1454 (3.56x) | 0.0139 | 0.0199 | 0.0891 (2.94x) |
| C: at most 1,024 blocks | 0.1431 (3.65x) | 0.0135 | 0.0206 | 0.0793 (3.33x) |

- **Two code-generation findings,** each at one thread, Apple clang 21,
  `-O2`, on the cheap Int workload.
  - With two `blorp_join_range` calls, clang no longer inlines it into the
    run function, so each piece runs through a pointer, and a flag's byte
    store may change the job, whose address escaped: every field was
    reloaded per element, +29% instructions against step 1. Each piece now
    reads a local copy of the job.
  - With a block size known only at run time, a loop from a block's first
    index to its last kept clang from unrolling the copy, +18% instructions
    (407.1 M against 345.5 M). Clang's remarks show "unrolled loop by a
    factor of 8 with run-time trip count" for a loop over offsets below the
    block's length, and nothing for the index-bounded loop; the likely cause
    is that LLVM's unrolling preferences for Apple's AArch64 cores allow
    almost no instructions to compute a trip count, and `last - first` needs
    more than the length does. Ruled out, each within 0.4% of 407 M: the
    size hoisted into a `const` local, the bound written `size < count -
    first`, unsigned bounds, a bound carried from block to block, and the
    size rounded to a multiple of 64. Vectorization is not the cause either:
    with it off, the index-bounded form still retired 86 M more than blocks of
    1,024. The piece functions compile to the same loops in both forms; the
    gap is in the one-thread path inlined into the run function.

**Timing** (`compaction-evidence/timing/final/`): Apple M4, macOS 26.7.1,
Apple clang 21.0.0, `-O2`, step 1's harness, seven interleaved runs after a
warm-up, load average 8.8 to 6.7 from other sessions. Every configuration
printed the same output as `List.filter`. The fourth workload is workload
1's predicate over 2,000 Ints, twenty-five times, the evidence for C.

| Workload | `List.filter` | 1 thread | 4 threads | Speed-up | Serial work at 4 threads | 1-thread instructions against step 1 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| CPU-bound Int, 100,000 | 0.5177 s | 0.5222 s | 0.1431 s | 3.65x | 0.007 ms, 0.0% | -0.03% |
| Cheap Int, 1,000,000 x 21 | 0.0515 s | 0.0189 s | 0.0135 s | 1.40x | 0.032 ms, 0.2% | -4.90% |
| Cheap String, 200,000 x 11 | 0.0287 s | 0.0211 s | 0.0206 s | 1.02x | 0.026 ms, 0.1% | -3.51% |
| CPU-bound Int, 2,000 x 25 | 0.2663 s | 0.2641 s | 0.0793 s | 3.33x | 0.028 ms, 0.0% | +0.15% |

The serial work is the run function's time outside its two pool passes (the
bookkeeping's and the result's allocations, the prefix and the releases),
timed in an instrumented copy of the emitted C (`timing/instrument.py`); in
step 1 it was 48.9% and 8.2% of the cheap workloads' 4-thread time in the same
run. The filter alone, 21 calls at 4 threads, fell from 20.4 ms to 6.4 ms on
cheap Int, and from 3.7 ms to 3.2 ms on cheap String; the rest of those
workloads builds their inputs on one thread. At one thread the filter retires
0.13%, 55.5%, 23.7% and 0.03% fewer instructions than `List.filter`. A
focused rerun at 4 threads, load average 5: CPU-bound 100,000, step 1 0.1424
s and C 0.1423 s; 2,000, 0.0755 s and 0.0759 s.

**Bites** (`compaction-evidence/bites/`), each in its own build:

| Change | Result |
| --- | --- |
| Pass 1's pieces over elements, adding to their block's count | TSan 16 to 28 races a run (`filter_blocks`); once, wrong output and 4 leaked |
| An inclusive prefix | wrong output (`512 False`); String fixtures crash; ASan heap-buffer-overflow |
| A kept element not acquired in pass 2 | `filter_strings` output corrupt; ASan heap-use-after-free |
| The bookkeeping not freed when some are kept | strict build: 1, 4 and 8 leaked |

**Sanitizers,** the twelve filter fixtures' C (`compaction-evidence/sanitizers/`),
with step 1's scripts:
- **ASan and UBSan,** `-Werror`, at memory diagnostics 0 and 1, 1 and 4
  threads: no report, and every diagnostics run balances under the strict
  leak check. Apple clang 21 on macOS; clang 18.1.3 and GCC 13.3 on arm64;
  GCC 13.3 on amd64.
- **ThreadSanitizer** at 4 threads, `-O1` and `-O2`, three runs each, finds
  nothing with Apple clang, clang 18 or GCC 13 (`-Wno-tsan`, as step 1).

**Identity.** Base compiler `62af5b928` against this one, every e2e fixture
with the candidate's library: 809 of 821 compile to the same status, stderr
and C. The 12 others are the filter fixtures, every one that calls `filter` on
a ParallelList.

**Cost,** `self-compile-cost 62af5b928 7849fc1bc --rounds 5 --stage2`, load
average 3.1 to 6.5 (`compaction-evidence/cost.log`):

| Measure | Base | Compaction | Change | Ceiling |
| --- | ---: | ---: | ---: | ---: |
| Fixed-input allocations | 13,450,938 | 13,450,938 | +0 | +0 |
| Fixed-input peak heap, bytes | 203,793,156 | 203,793,156 | +0 | |
| Fixed-input instructions, `--rounds 5` | 14,643,541,936 | 14,645,096,752 | +0.0106% | +0.15% |
| Stage-2 instructions, `--rounds 5` | 14,736,180,507 | 14,732,529,300 | -0.0248% | reported |

The fixed-input C is identical (`7586ae5550ed8ee4`), as is the stage-2
compiler's; stage-2 allocations and peak heap are +0. Own source: +0.0197%
allocations, +0.0112% peak heap, +0.1627% instructions.

**Lines** (`compaction-evidence/lines.txt`), net from `62af5b928`: production
+50 (ceiling +80), all in emit; tests +123 (ceiling +200), the two fixtures
+95 and their cases +28.

**Gate:** on `7849fc1bc`, `make -C blorp compiler && make -C blorp test
INSTRUCTION_CHECK=on` exits 0 with 4,148 passed and none failed (`gate.log`).
This record's cost, lines and gate paragraphs were added after it; nothing
else changed.

## Module rename

Keith, 2026-12-01: "the modules should be called parallel_list.brp and
concurrent_list.brp. Generally, we want to orient modules around types where
possible." `standard_library/parallel.brp` became `parallel_list.brp`, and the
prelude row `parallel_list: parallel, ParallelList`. Messages now say "module
parallel_list". Landing 5's `ConcurrentList` follows in `concurrent_list.brp`
(`CONCURRENCY_PLAN.md`). The sections above keep the old name as history.
