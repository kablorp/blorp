# Benchmarks plan, 2026-12-24

Keith asked on 2026-12-23 for more comparisons with other languages, now that
more of the language is mature, and started batch one on 2026-12-24:
`rbtree` and `rbtree_ck`, `nbody`, `word_count` and `json`. He asked for batch
two on 2026-12-25: `mandelbrot`, `base64`, `sha256`, `knucleotide`, `csv` and
`bf`. Each benchmark is ported from its published rules, not copied, and
compares Blorp with whichever of C, Go, OCaml and Python it has, as
`benchmarks/README.md` describes.

## Batch one

### Batch one sweep

All five on one compiler, `64d7dbcab` (main after the batch landed), measured
together on 2026-12-24 on the MacBook Air (Apple M4) at load averages 4 to 5,
far quieter than the per-benchmark runs below (8 to 19). Each row is
`BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh
<name>`: seconds are the best of five, instructions the minimum, and every run
passed its output contract. The sections below keep each benchmark's rules,
allocation counts and generated-C findings.

Seconds:

| Benchmark | Blorp | C | Go | OCaml | Python |
|-----------|------:|--:|---:|------:|-------:|
| `word_count` | 0.665 | 0.117 | 0.266 | 0.600 | 0.586 |
| `nbody` | 0.411 | 0.162 | 0.172 | 0.179 | 13.36 |
| `rbtree` | 2.427 | 0.121 | 1.133 | 0.266 | 5.602 |
| `rbtree_ck` | 2.547 | - | 1.217 | 0.513 | 6.214 |
| `json` | 0.435 | - | 0.446 | - | 0.543 |

Retired instructions (G):

| Benchmark | Blorp | C | Go | OCaml | Python |
|-----------|------:|--:|---:|------:|-------:|
| `word_count` | 11.34 | 1.15 | 4.43 | 9.22 | 11.07 |
| `nbody` | 5.33 | 2.21 | 3.42 | 3.85 | 312.1 |
| `rbtree` | 60.29 | 1.65 | 38.43 | 4.21 | 123.6 |
| `rbtree_ck` | 60.59 | - | 45.68 | 7.55 | 128.1 |
| `json` | 8.65 | - | 11.08 | - | 12.23 |

Peak RSS (MB): `word_count` Blorp 574 (C 45, Go 176, OCaml 52, Python 440);
`nbody` all under 17; `rbtree` Blorp 259 (C 98, Go 241, OCaml 103, Python
273); `rbtree_ck` Blorp 632 (Go 731, OCaml 378, Python 809); `json` Blorp 515
(Go 420, Python 251).

What the batch shows, Blorp against Go in time:
- `json` matches Go (0.97x) with 22% fewer instructions.
- `word_count` (2.5x) loses its time in splitting and lowercasing, which
  allocate per word, and holds every word in a List (574 MB).
- `nbody` (2.4x) allocates nothing per step; its gap is per-element access:
  each read is bounds-checked and copies the whole record through an Option,
  and each update rebuilds the whole record.
- `rbtree` (2.1x, and 9.1x OCaml) is the largest gap: node reuse almost never
  fires, `balance`'s tuple scrutinee allocates, `Leaf` is a heap node, and a
  read-only walk counts references. `rbtree_ck` allocates the same, so the
  Perceus contrast is not reproduced yet.

Raw logs are in the worktree's ignored `build/sweep/`.

### Second sweep, 2026-12-25

Every benchmark in the harness on main at `05f43e8ca`, which includes tuple
literal scrutinees (`60df18661`), measured on 2026-12-25 on the same MacBook
Air (Apple M4) with the same command and flags as the first sweep, one name
per run. Every run passed its output contract. The host was busier than for
the first sweep: load averages ran from 16 down to 4 over the run, the highest
during `word_count` and `nbody`, so seconds roughly doubled in every column
there and are not comparable with the first sweep. Retired instructions are.

Batch one, retired instructions (G):

| Benchmark | Blorp first | Blorp now | Change | C | Go | OCaml | Python |
|-----------|------------:|----------:|-------:|--:|---:|------:|-------:|
| `word_count` | 11.34 | 11.68 | +3.0% | 1.17 | 4.48 | 9.26 | 11.18 |
| `nbody` | 5.33 | 5.34 | +0.3% | 2.21 | 3.43 | 3.86 | 312.8 |
| `rbtree` | 60.29 | 33.73 | -44.1% | 1.66 | 39.98 | 4.23 | 123.6 |
| `rbtree_ck` | 60.59 | 34.12 | -43.7% | - | 45.29 | 7.24 | 128.1 |
| `json` | 8.65 | 8.70 | +0.6% | - | 11.13 | - | 12.24 |

The other columns moved less than 1%, except on `word_count`, where C, Go
and Python moved +1.0% to +1.7%, and the collected runtimes' `rbtree` and
`rbtree_ck` (Go +4.0% and -0.8%, OCaml -4.1% on `rbtree_ck`), whose
collectors vary with load.

The other seven benchmarks have no earlier sweep. Retired instructions (G):

| Benchmark | Blorp | C | Go | OCaml | Python |
|-----------|------:|--:|---:|------:|-------:|
| `numeric_loop` | 0.941 | 0.940 | 0.951 | 2.283 | 102.7 |
| `fib` | 2.890 | 3.157 | 5.523 | 4.699 | 186.0 |
| `dict_ops` | 0.990 | - | 2.530 | 2.326 | 9.919 |
| `list_ops` | 1.602 | - | 3.741 | 3.620 | 11.13 |
| `binary_trees` | 3.056 | 2.952 | 2.716 | 0.395 | 15.85 |
| `compiler_ast` | 0.041 | - | 0.091 | 0.039 | - |
| `compiler_emit` | 0.021 | - | 0.041 | 0.066 | - |

Seconds, best of five:

| Benchmark | Blorp | C | Go | OCaml | Python |
|-----------|------:|--:|---:|------:|-------:|
| `word_count` | 1.537 | 0.471 | 0.718 | 1.444 | 1.804 |
| `nbody` | 0.889 | 0.302 | 0.354 | 0.352 | 24.74 |
| `rbtree` | 2.023 | 0.172 | 2.180 | 0.402 | 5.616 |
| `rbtree_ck` | 1.447 | - | 1.589 | 0.492 | 6.455 |
| `json` | 0.519 | - | 0.461 | - | 0.556 |
| `numeric_loop` | 0.103 | 0.103 | 0.153 | 0.240 | 5.821 |
| `fib` | 0.207 | 0.177 | 0.254 | 0.214 | 7.888 |
| `dict_ops` | 0.047 | - | 0.127 | 0.129 | 0.356 |
| `list_ops` | 0.068 | - | 0.181 | 0.207 | 0.442 |
| `binary_trees` | 0.130 | 0.122 | 0.061 | 0.018 | 0.705 |
| `compiler_ast` | 0.0018 | - | 0.0033 | 0.0009 | - |
| `compiler_emit` | 0.0007 | - | 0.0014 | 0.0028 | - |

Peak RSS is within 1 MB of the first sweep for batch one (`word_count` 575
MB, `rbtree` 259 MB, `rbtree_ck` 632 MB, `json` 515 MB). As in the first
sweep, the `list_ops` and `compiler_emit` cells are provisional: they compare
the current libraries as well as code generation.

What the second sweep shows:
- Tuple literal scrutinees took 44% of `rbtree`'s and `rbtree_ck`'s
  instructions: Blorp now retires fewer than Go on both (0.84x and 0.75x),
  and ran slightly faster than Go at this load (0.93x and 0.91x), where the
  first sweep's quieter run had it 2.1x slower. OCaml still retires 8x fewer
  on `rbtree`;
  node reuse, which still rarely fires, is the rest of that gap.
- `word_count` retires 3.0% more instructions than at `64d7dbcab`. Its C,
  Go and Python columns moved +1.0% to +1.7% between the sweeps with no code
  change, so part of the rise may be host state; a paired run of both
  compilers would separate the two. The cause is not yet found. Since this
  sweep, `Dict.update` (`995c6bec7`) took `word_count` from 11.69 G to
  10.70 G instructions.
- Blorp retires the fewest instructions of any column on `fib`, `dict_ops`,
  `list_ops` and `compiler_emit`, and matches C on `numeric_loop`.
  On `binary_trees` it is within 12% of C and Go in instructions but 2.1x
  Go in time, and 7.7x OCaml in instructions, whose collector allocates by
  bumping a pointer.

Raw logs are in the sweep worktree's ignored `build/sweep/`.

### Why rbtree and word_count are slow

Keith asked on 2026-12-24 why `rbtree`'s node reuse does not fire and why
`word_count` is slow. Every number below comes from the same MacBook Air (M4,
macOS 26.7.1) at load averages 5 to 12, compiled by `64d7dbcab` with
`-O2 -march=native -flto`. Allocation counts come from a
`-DBLORP_MEMORY_DIAGNOSTICS=1` build with `BLORP_LEAK_CHECK=strict`, and
instructions are whole-process figures from `/usr/bin/time -l`. `rbtree` runs
with N = 2,000,000, and `word_count` reads the harness's generated input. The
variants and the measuring scripts are in the ignored `build/diagnosis/`.

**The allocator sets the price of each allocation.** A C loop over 5.5 million
16-byte blocks measures a system `malloc` and `free` pair at about 485
instructions, whether the blocks are freed at once or kept live (2.67 G and
2.69 G in all). Go and OCaml allocate by moving a pointer. Keith's standing
rules exclude pools, free lists, mimalloc and third-party code, so the
remaining lever is making fewer allocations.

#### rbtree

| Variant of `balance` | Instructions | Allocations | Per insert | Peak RSS |
|---|---:|---:|---:|---:|
| As landed: `match (color, left, right)` | 64.3 G | 121.3 M | 60.7 | 258 MB |
| Matched one value at a time, by hand | 33.8 G | 62.7 M | 31.3 | 258 MB |
| The same, with one shared `EMPTY: Tree = Leaf` | 31.6 G | 60.7 M | 30.3 | 130 MB |
| As landed, built by the tuple spike below | 33.9 G | 62.7 M | 31.3 | 258 MB |

Why reuse does not fire, in order of cost:
- **The tuple scrutinee.** Lowering builds `(color, left, right)` as a heap
  record, with a dup for each field, on every `balance` call; each arm then
  drops it. Matching one value at a time halves both instructions and
  allocations, and it also lets the balancing arms reuse `left`'s or
  `right`'s cell.
- **The drop and the construction are in different functions.**
  `insert_below` drops the old node and `balance` builds the new one, so each
  level of the path frees one node and allocates another. Reuse pairs a drop
  with a construction in the same function, as Perceus does, so this code
  shape cannot reuse even in principle.
- **`Leaf` is a heap node.** Payload-free variants of a self-containing union
  are allocated. A shared constant saves one allocation per insert and halves
  peak memory.
- **Reuse also stops at a nested branch.** A probe
  (`build/diagnosis/rbtree/nested_probe.brp`) shows a drop paired with a
  construction directly in a match arm, but not with one inside an `if` in
  that arm. `rbtree` never takes that path, so it costs this benchmark
  nothing.

A sample profile of the shared-`Leaf` variant puts about 69% of samples in
`malloc` and `free`.

**The tuple spike.** A spike (branch `worktree-agent-ad7264f4530be01fa`, commit
`54ae3714f`, base `4a266048c`, never lands) keeps a tuple literal scrutinee
unbuilt: lowering evaluates its fields as separate selection roots, as OCaml's
`Matching.for_multiple_match` does, and verify checks that the roots stand for
each field exactly once. A literal that names one value twice, or a match on a
variable, still builds the record. Named records cannot be matched, so in the
language this means tuple literals only. A tuple holding at most one counted value
(a String, a List, a node) is already a C struct; only a tuple holding two or
more is a heap record today (`docs/README.md`, how records are stored).

| | Result |
|---|---|
| `rbtree` | allocations 121.3 M to 62.7 M (−48%), instructions 64.3 G to 33.9 G (−47%), output identical, no leaks |
| Self-compile, stage 2 | allocations −0.58%, instructions −0.38% |
| Self-compile, fixed input | allocations +0.33%, instructions +0.20% (the new pass's own work) |
| Production lines | +732 / −274, net +458, across lower, own, verify, emit and evaluate |
| Test lines | net +962, about 900 of them new suites |

`blorp/scripts/self-compile-cost 4a266048c 54ae3714f --rounds 3 --stage2`
produced the self-compile rows, and the stage-2 C is identical. After a seed
rotation the net self-compile effect would be about −0.25% allocations, a sum
of the two rows rather than a measurement. The smallest form the spike found
is 330 to 360 net lines, and it gets there by dropping verify's independent
check of the roots.

**Landed.** The spike was brought to review quality and landed on 2026-12-25
as "Match a tuple literal without building it", keeping verify's independent
check of the roots. Net +403 production lines (lower +165, verify +141, own
+67, evaluate +22, emit +8) and +1,204 test lines. Measured on the same
MacBook Air against base `3b5c8ad97`:

| | Result |
|---|---|
| `rbtree`, N = 300,000 | instructions 8.37 G to 4.40 G (−47.4%), output identical |
| `rbtree`, N = 100,000 | allocations 4,767,913 to 2,483,959 (−47.9%), no leaks |
| Self-compile, stage 2 | allocations 20,034,039 to 19,917,651 (−0.58%), peak heap equal, instructions −0.14% |
| Self-compile, fixed input | allocations +0.33%, peak heap +0.26%, instructions +0.19% |
| Self-compile, own source | allocations +0.76%, peak heap +0.69%, instructions +0.55% |

`blorp/scripts/self-compile-cost 3b5c8ad97 f84815ba1 --rounds 3 --stage2`
produced the self-compile rows (`f84815ba1` is the change before its last
structural review fixes), and the stage-2 C is identical. Instruction deltas
under about 1% are within this host's noise. A literal that names one value
twice, or a match on a tuple variable, still builds the tuple.

**A tree over a List instead.** Keith asked what a balanced tree stored in a
List would give. A port of the C benchmark's red-black tree to a
`List[Node]` of `fixed record`s linked by index
(`build/diagnosis/rbtree/list_tree.brp`) gives the same count with 1.74 G
instructions, 5 allocations in all, 79 MB and 0.42 to 0.49 seconds. That is
37 times fewer instructions than the persistent tree and faster than Go, but
it keeps no old versions: keeping one, as `rbtree_ck` does, would copy the
whole List on the next write. C's port takes 1.65 G instructions, about 1.1 G
of them its 2 million `malloc` calls; Blorp's remaining gap is per-access cost
(an unverified reading: bounds checks, whole-record copies through `get_or`
and an atomic reference-count check on each `set`, as in `nbody`).

#### word_count

The port makes 12.8 million allocations for 5.5 million words, 2.33 per word;
Go makes about 0.7.

| Variant | Instructions | Allocations |
|---|---:|---:|
| As landed | 12.13 G | 12,826,614 |
| Scan the bytes only | 0.89 G | 6 |
| Scan, plus `byte_slice` for each word | 4.05 G | 5.5 M |
| As landed, but lowercase the whole text once before splitting | 8.08 G | 5,498,542 |

- **Making each word** costs about 575 instructions, nearly all of it the
  `malloc` and `free` inside `byte_slice`. The scan itself is about 20
  instructions per byte. Go's words share the input's memory.
- **Lowercasing** costs two allocations for each word with a capital letter
  (about two thirds of them): `to_ascii_lowercase` fills a `List[UInt8]`, then
  copies it into a String. Lowercasing the whole text once gives the same
  output with a third fewer instructions; it changes the port's algorithm, so
  the port keeps lowercasing per word.
- **Counting** hashes and probes the Dict twice per word, once in `get_or` and
  once in `set`. Go's `counts[w]++` does one lookup.
  `Dict.update` (2026-12-25) looks the key up once, and the port now counts
  with it: 11.69 G instructions to 10.70 G (−8.5%) by
  `BENCH_RUNS=3 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh
  word_count`, the old and new counting line on one compiler, same output.
  `blorp/scripts/self-compile-cost db16d4bd6 9f23fa474 --rounds 3 --stage2`
  shows no cost from `set` sharing its store with `update`: fixed-input and
  stage-2 allocations and peak heap are equal, instructions within +0.2%
  (noise), and the C is identical.

#### Options under Keith's bar

Keith set the bar on 2026-12-24: bounded, safe changes; a medium or large
refactor only for more than about 50% in allocations or instructions.

| Option | Size | Measured or estimated gain | Standing |
|---|---|---|---|
| `to_ascii_lowercase` in C, one allocation | small, plus a seed rotation | `word_count` allocations −28% (12.8 M to 9.2 M), instructions an estimated −20 to −25% | bounded |
| A Dict update that looks the key up once | `Dict.update`, about 20 library lines | `word_count` instructions −8.5% | landed 2026-12-25 |
| One shared node per payload-free variant | small runtime and emission change | `rbtree` −1 allocation per insert, −6.5% instructions, −50% RSS; self-compile allocations −1.55% | bounded; needs a parallel probe, since shared nodes' counts would be written from many threads |
| Tuple literal scrutinees left unbuilt | net +403 production lines | `rbtree` −47% instructions, −48% allocations; self-compile stage 2 −0.58% allocations | landed 2026-12-25 |
| Reuse across a nested branch | medium, in own | none measured | dropped: no benchmark takes the path |
| Substring views | large runtime change | not measured | dropped: a view keeps its whole parent alive |

### word_count and generated inputs

Harness: a benchmark may have a generator `benchmarks/inputs/<name>.py`. `bench.sh`
runs it once per invocation, before any build or timed run, into
`build/benchmark-inputs/<name>.txt`, skips it while the stamp file next to the
input holds the SHA-256 of the generator source, and passes the input path to
every language as the last argument. `json` is meant to reuse it.

Input rules (after Ben Hoyt's "count words" comparison; every port is written
afresh and uses only its language's standard library):

- `benchmarks/inputs/word_count.py`, SplitMix64 with seed 20261224 and integer
  arithmetic only. SHA-256 of the generator:
  `e3cbdbf313312c7113caea1777795ee4666338d98ffa56cb61d3266fc830c151`.
- 40,000,007 bytes of ASCII: 5,498,499 words drawn from 30,000 made-up
  lowercase words (one to four syllables) with weight `2^40 / rank`, each word in
  lower, upper or title case at random, separated by runs of one to three of
  space, tab and newline.
- Work: read the file, split on runs of space, tab and newline (Go's
  `strings.Fields` and Python's `split` also split on other whitespace, which
  the input never holds), lowercase ASCII, count in the language's hash map,
  sort by count descending then word ascending, print the total, the distinct
  count and the top 10 (`EXPECTED_OUTPUTS` in `benchmarks/bench_run.py`). The
  top word is `si` with 505,884.
- Python's `str.split`, `str.lower` and `Counter` run in C inside CPython. The C
  port is a simple open-addressing table plus `qsort`; Go uses `strings.Fields`
  and `map[string]int`; OCaml scans by hand (no split on runs) into a `Hashtbl`.

Measurement:

- Host: MacBook Air (Apple M4), shared and loaded: `uptime` showed load averages
  `14.34 17.84 19.65` before and `11.94 16.64 19.10` after the run.
- Revision: `8f0a22c65` plus this change. Clang 21.0.0, Go 1.27.1, OCaml 4.14.2,
  Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh word_count`
  (times are the harness's reported figure; instructions are the minimum and peak
  RSS the maximum over the timed runs).

| Language | Seconds | Peak RSS | Instructions retired |
|----------|--------:|---------:|---------------------:|
| blorp    | 1.514 | 574 MB | 11.40 G |
| C        | 0.281 | 45 MB  | 1.14 G  |
| Go       | 0.621 | 176 MB | 4.43 G  |
| OCaml    | 1.556 | 51 MB  | 9.26 G  |
| Python   | 1.293 | 436 MB | 11.11 G |

Blorp is about 2.4x slower than Go on elapsed time and 2.6x on instructions;
instructions are the steadier figure on this host. Other single runs under load
ranged from 2.7 s to 4.4 s for Blorp.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 12,826,614
allocations, 12,826,614 releases, 0 leaked.

#### What the Blorp column shows

Time split, from scratch copies of the port that stop after each phase
(`/usr/bin/time -l`, minimum of two, retired instructions of the whole process):

| Phase | Instructions | Share |
|-------|-------------:|------:|
| read and UTF-8 validation | 0.10 G | under 1% |
| split on whitespace runs | 4.2 G | 36% |
| `to_ascii_lowercase` of every word | 4.9 G | 42% |
| `Dict` updates (`get_or` then `set`) | 2.3 G | 20% |
| rank (two stable `sort_by` over 30,000 entries) | 0.15 G | 1% |

- Allocations: 2.33 per word (12.83 M for 5.50 M words). `byte_slice` allocates one
  String per word, and a word that has an upper-case letter (two thirds here)
  allocates twice more in `to_ascii_lowercase`, a `List[UInt8]` and then the
  String made from it. A lowercase word is returned unchanged.
- Peak RSS is 574 MB because `split_words` keeps every word of the 40 MB text
  (5.5 M Strings) alive before counting.
- Library gaps worked around, none fixed here: there is no split on runs of
  whitespace (`split` takes one separator, so the port scans with `byte_at` and
  `byte_slice`, which costs about 770 instructions per word); `and`, `or` and `not`
  are `Bool` methods, so the scan condition is written `(a).and(b)`; tuples have
  no ordering, so ranking is two stable `sort_by` calls (word, then descending
  count) instead of one tuple key; `to_ascii_lowercase` goes through a byte list.
  The two largest costs, the scan and the lowercase, are the follow-up candidates
  for Keith.

### nbody

Rules: the Benchmarks Game's n-body. Five bodies (Sun, Jupiter, Saturn,
Uranus, Neptune) with the standard positions, velocities and masses; the Sun's
momentum offset to zero; energy; N steps of dt = 0.01 (pairwise velocity
update with `distance^3 = d2 * sqrt(d2)`, then every position); energy again.
Every port uses the same operation order. C, Go and Blorp never fuse a
multiply and an add: C pins `FP_CONTRACT OFF`, as Blorp's generated C does,
and Go wraps each product in `float64()`. ocamlopt 4.14 fuses on arm64 and has
no flag to stop it, so OCaml's energies differ in their last bits and it gains
a little speed. Output is the energies times 10^9, rounded to nearest, as
integers, which hides that difference, so all five print the same numbers.

Size: `benchmarks/args/nbody.txt` is `5000000` steps. C takes about 0.3-0.5 s
and Python about 25-45 s, so Python stays in, though it dominates the
benchmark's run time.

```text
nbody energy before: -169075164
nbody energy after: -169083134
```

(1,000 steps give the published -169087605.)

Measurement: Apple M-series host, macOS, Apple clang 21.0.0, Go 1.27.1,
OCaml 4.14.2, Python 3.14.4; source revision 8f0a22c65 plus this change.
Load averages (`uptime`) were 12-14 during the table run (shared host), so
the time ratios are approximate; the instruction ratio, 2.4x C, is steadier.

```text
BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh nbody
```

| Language | Seconds (best of 5) | Peak RSS (bytes) | Instructions retired |
|----------|--------------------:|-----------------:|---------------------:|
| blorp    | 0.7907 | 1,392,640 | 5,342,987,413 |
| C        | 0.2922 | 1,359,872 | 2,212,580,330 |
| Go       | 0.3135 | 4,325,376 | 3,430,180,403 |
| OCaml    | 0.3254 | 4,505,600 | 3,855,962,991 |
| Python   | 23.77 | 16,613,376 | 312,856,113,842 |

Blorp is 2.7x C in time and 2.4x in instructions; Python is 80x C.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check): `allocs=6 releases=6
leaked=0 bytes=0` for the whole run.

Generated C (`blorp compile ... --library-root blorp/standard_library`):
- `Body` is a plain `struct blorp_r_0` of seven doubles, passed and returned
  by value. A `List[Body]` is a heap list with the structs stored inline.
- Every `List.set` compiles to `blorp_list_set_take_left_0_r0`. The list is
  uniquely owned along the loop, so it writes in place (one atomic refcount
  load per call), and never copies the list. Together with the totals above,
  a step allocates nothing: six allocations over 5,000,000 steps are setup.
- Element reads are bounds-checked in the inner loop: `get_or` calls
  `blorp_list_get`, which tests the index, copies the 56-byte struct, wraps it
  in an Option union that the match then unwraps, and the default `NO_BODY` is
  copied as an argument on every call. There are 2 reads and 2 sets per pair
  and 1 read and 1 set per body for positions.
- The loop range checks, the `blorp_int_add` index increments and the Float
  operations (plain C `*`, `+`, `sqrt`) are fine; the C compiler sees flat
  control flow with gotos.

Where the time goes (read from the C, not profiled): the 2.4x instruction gap
is the per-element access cost, not the arithmetic. C updates fields of
`bodies[i]` in place, while Blorp reads whole structs, rebuilds a whole new
`Body` for each update (copying the four unchanged fields), and stores it back
through a checked, refcount-tested `set`. Finding for Keith: a bounds-check
free or in-place field update on a uniquely owned List element would remove
most of it; this change does not touch the compiler.

### rbtree and rbtree_ck

The pair is from the Perceus paper (Reinking, Xie, de Moura, Leijen, PLDI
2021). It tests Blorp's central memory claim: when a block drops the last
reference to a node of a self-containing union and then builds a value of that
union, the new value fills the dropped node (`docs/README.md`, Unions).

Rules, as implemented in every port:

- A persistent red-black tree from Int keys to Bool values with Okasaki's
  insertion: insert red, rebalance the four red-red shapes on the way up,
  blacken the root.
- `rbtree N`: insert keys N down to 1 with value `key % 10 == 0`, count the
  `True` values and print `rbtree count: <count>`.
- `rbtree_ck N F`: the same, and after each insert where `key % F == 0` push
  the current tree onto a list. It prints
  `rbtree_ck count: <count> trees: <length of the list>`.
- The C column of `rbtree` is imperative (CLRS in-place insert with parent
  pointers, one malloc per key, freed at the end), the way the paper compared
  against C++'s `std::map`. `rbtree_ck` has no C port.
- Python keeps nodes as 5-tuples `(color, left, key, value, right)`; Go uses
  structs and pointers under its collector; OCaml uses variants.

Sizes: `N = 2,000,000` for both, `F = 10` for `rbtree_ck`
(`benchmarks/args/rbtree.txt`, `rbtree_ck.txt`). The paper's 4,200,000 took
Blorp 18 s on this loaded host (OCaml 2.5 s, Python 44 s, same load); that
is 3.9 times Blorp's 4.6 s at 2,000,000 for 2.1 times the work, so load moved
those numbers too. At 2,000,000 the fastest persistent port (OCaml) takes
about 0.6 s, inside the 0.3–1.5 s target, and C about 0.2 s, below it. N
stays at 2,000,000 rather than lifting C into the window, because a larger N
pushes Python towards the 60 s limit and Blorp past 10 s. Python finishes in
about 12 s.
`F = 10` keeps 200,000 versions alive; at N = 2,000,000 the largest peak RSS is
Python's 0.81 GB, under the 1.5 GB limit (measured at F = 10 and F = 100 for
N = 1,000,000 first: 0.31 GB and 0.15 GB for Blorp).

Measured on a shared Apple Silicon Mac under load, at revision 8f0a22c65 plus
this change (Go 1.27.1, OCaml 4.14.2 `-O3 -unsafe`, Python 3.14.4, Apple
clang 21, all C at `-O2 -march=native -flto`). `uptime` before the rbtree run:
load averages 9.10 15.22 18.44; after it 12.77 14.36 17.58; after rbtree_ck
9.40 12.27 16.24.

```text
BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh rbtree
BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh rbtree_ck
```

(`bench.sh` takes one benchmark name, so the two run one after the other.)
Seconds are the best of 5 timed runs; instructions are the minimum and peak
RSS the maximum over those runs.

| Benchmark | Language | Seconds | Peak RSS (MB) | Instructions (G) |
|-----------|----------|--------:|--------------:|-----------------:|
| rbtree | Blorp | 4.557 | 258.6 | 60.75 |
| rbtree | C (imperative) | 0.191 | 97.9 | 1.64 |
| rbtree | Go | 2.795 | 220.1 | 39.95 |
| rbtree | OCaml | 0.622 | 102.6 | 4.26 |
| rbtree | Python | 12.010 | 255.2 | 123.96 |
| rbtree_ck | Blorp | 5.845 | 631.3 | 65.35 |
| rbtree_ck | Go | 2.234 | 765.8 | 47.29 |
| rbtree_ck | OCaml | 0.884 | 377.9 | 7.30 |
| rbtree_ck | Python | 9.481 | 808.7 | 128.59 |

Blorp is 7.3 times slower than OCaml, the fastest persistent port, on `rbtree`
(6.6 times on `rbtree_ck`), 1.6 times slower than Go and 2.6 times faster than
Python. The Python `rbtree_ck` run came out faster than its `rbtree` run, so
the host load moved more than the mechanism here; the instruction counts are the
steadier signal.

Allocation counts, from `BENCH_ALLOC_STATS=1 BENCH_RUNS=1` (strict leak check
passed, 0 leaked):

| Benchmark | Allocations | Per insert |
|-----------|------------:|-----------:|
| rbtree | 121,345,673 | 60.7 |
| rbtree_ck | 121,545,675 | 60.8 |

#### What the generated C shows

Read from `blorp compile benchmarks/blorp/rbtree.brp --library-root
blorp/standard_library -o x.c`. The Blorp ports were written idiomatically
(`fixed union` color, self-containing `union` tree, `pure` functions, `match`
on `(color, left, right)`), not shaped around the compiler.

- Reuse is nearly absent in `rbtree`. `balance` takes all five parameters
  borrowed, so it never owns a node to drop and has no `blorp_union_reuse`; it
  builds one or three new nodes with `blorp_union_make`. `insert_below` reuses
  the dropped Leaf cell in its Leaf arm, but its Node arm drops the old node
  (`blorp_union_drop`) at the head of the arm and then calls `balance` with
  borrowed arguments, which allocates fresh nodes; the arm's own nested build,
  a plain `make`, runs only for an equal key, which this benchmark never
  inserts. Only `insert` reuses (the root, once per insert).
- Because nothing reuses, `rbtree` and `rbtree_ck` allocate alike: 60.7 and
  60.8 allocations per insert (the extra 200,002 come with the kept list). The
  benchmark does not show reuse winning, so the paper's contrast is not
  reproduced; the remaining gap is reuse that does not fire, not sharing.
- `match (color, left, right)` allocates the scrutinee. The 3-tuple holds two
  counted pointers, so it is a heap record (`blorp_record_make_0`): one
  allocation plus two `blorp_union_dup`s and a `record_drop` on every `balance`
  call, roughly half of the allocations per level by reading the C (not
  measured). `balance` compiles to about 570 lines of C with 71
  `blorp_union_dup` calls, so the match also re-reads fields and dups per arm.
  Blorp has no or-patterns, so `balance` needs four arms where OCaml writes
  two.
- A new red node also needs two Leaf children, and Leaf is a heap node of the
  self-containing union, not a shared constant: one fills the dropped Leaf cell
  and one is a fresh allocation.
- `count_true` borrows its tree, yet dups both children of every node before the
  recursive calls and drops each after, so a read-only traversal pays two
  reference-count increments and two decrements per node.
- Findings, not fixes (compiler, runtime and library are untouched): owned
  parameters for `balance`/`insert_below` or reuse across nested blocks of a
  match arm; a tuple scrutinee that does not materialize; a static Leaf; no
  dup/drop pair around borrowed pattern bindings in a read-only traversal.
  Each is Keith's to pick up. A variant of `balance` without the tuple scrutinee
  was not measured here.

### json

Input rules (after Kostya's JSON benchmark, smaller; every port is written afresh
and uses only its language's standard library):

- `benchmarks/inputs/json.py`, SplitMix64 with seed 20261224 and integer
  arithmetic for every random choice. SHA-256 of the generator:
  `aadd21b74b85c1b54570adb8e570192c9ee16fcfbbaa20d28087aa9ca733bbd4`.
- 26,865,645 bytes of ASCII, one compact document with sorted keys:
  `{"coordinates":[{"name":"<8 letters> <4 digits>","opts":{"1":[1,true]},"x":..,"y":..,"z":..},...],"info":"some info"}`
  with 230,000 entries. Each float is `repr(k / 2**53)` for an integer k at least
  `2**40`, so none is below `2**-13` and neither Python nor Go writes an
  exponent.
- Work: read the file, parse into the generic tree (Blorp `json.parse`; Go
  `json.Unmarshal` into `any`; Python `json.loads`), sum x, y and z over
  `coordinates` in document order, render the tree to compact JSON (Blorp
  `render`; Go `json.Marshal`; Python `json.dumps(separators=(",", ":"))`), and
  print the count, the means as `round(mean * 1e9)` and the rendered byte length
  (`EXPECTED_OUTPUTS`). The means are 499699747, 500773651 and 500208605.
- The rendered text equals the input byte for byte: checked with scratch
  copies of the Python, Go and Blorp ports, each compared with `cmp`.
- C and OCaml are left out: neither has JSON in its standard library, and a
  hand-written parser would compare a different thing. Python's `json` uses its
  C speedups. Go's `Marshal` also escapes `<`, `>` and `&`, which the input
  never holds.

Measurement:

- Host: MacBook Air (Apple M4), shared and loaded: `uptime` showed load averages
  `8.39 12.20 12.81` before and `8.62 11.93 12.69` after the run.
- Revision: `564029a4b` plus this change. Clang 21.0.0, Go 1.27.1, Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh json`.

| Language | Seconds | Peak RSS | Instructions retired |
|----------|--------:|---------:|---------------------:|
| blorp    | 0.778 | 516 MB | 8.70 G  |
| Go       | 0.697 | 420 MB | 11.05 G |
| Python   | 0.902 | 251 MB | 12.25 G |

Blorp is about 1.1x slower than Go on elapsed time and uses 21% fewer
instructions. Single runs under load ranged from 0.75 s to 0.79 s for Blorp and
0.70 s to 1.06 s for Go, and Python took 0.56 s unloaded, so the elapsed times
are provisional until the batch's quiet-host sweep; the instruction counts are
the steadier figures.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 8,740,024
allocations, 8,740,024 releases, 0 leaked.

#### What the Blorp column shows

Time split, from scratch copies of the port that stop after each phase
(`/usr/bin/time -l`, retired instructions of the whole process):

| Phase | Instructions | Share |
|-------|-------------:|------:|
| read and UTF-8 validation | 0.07 G | 1% |
| `parse` | 5.07 G | 58% |
| walk (three `field_sum` passes, 690,000 `get_object`, `get`, `number_float`) | 0.55 G | 6% |
| `render` | 3.0 G | 34% |

- Allocations: 38 per entry. `json.segment` makes 18 of them (`byte_slice` of a
  key, string or number lexeme), the `Dict` internals 19 (`dict.entries` 8,
  `dict.appended` 6, `dict.dict` 4 and `fresh_index` 1, for the two objects per
  entry) and `parse_array` one. Reading allocates once.
- Parsing costs about 1.7 times what rendering does. Blorp retires 21% fewer
  instructions than Go but is not faster in elapsed time, and its peak RSS is
  516 MB (about 2.2 KB per entry, tree plus input); I did not investigate whether
  memory traffic explains the gap.
- A `JsonNumber` keeps its exact spelling, so every float costs one String
  allocation at parse and a `parse_float` of that String per walk; nothing
  converts at render, which is why render is cheaper than parse. The walk costs
  about 800 instructions per number read.
- No library gap needed a workaround: the getters, `Dict.get` and `number_float`
  compose as the sketch said. The only awkward spot is that `Option.and_then`
  needs an inline `pure func` for the `Dict.get` step, because `Dict.get` takes
  the dict first and the name is a captured argument.
- Follow-up candidates for Keith: the 18 `byte_slice` Strings per entry (a
  borrowed slice or one allocation per token class) and the per-object `Dict`
  cost (20 allocations for two small objects).

## Batch two

Batch two was measured with the compiler built from `05f43e8ca`, at load
averages between 5 and 21. Retired instructions (G), from the sections below:

| Benchmark | Blorp | C | Go | OCaml | Python |
|-----------|------:|--:|---:|------:|-------:|
| `mandelbrot` | 2.84 | 3.04 | 4.80 | 5.27 | 345.4 |
| `bf` | 7.50 | 3.99 | 4.83 | 11.53 | 215.7 |
| `sha256` | 7.81 | 3.28 | 0.14 | 10.00 | 2.77 |
| `csv` | 9.47 | - | 3.12 | - | 16.88 |
| `base64` | 18.35 | 2.48 | 2.53 | 7.58 | 11.78 |
| `knucleotide` | 44.70 | 5.53 | 10.67 | 60.42 | 114.79 |

Go's and Python's `sha256` use the CPU's SHA instructions, and Python's
`base64` and `csv` run in C; `base64` and `sha256` compare the current
libraries.

What batch two shows:
- A scalar loop costs Blorp nothing: `mandelbrot` retires fewer instructions
  than C, with six allocations in the whole run.
- `bf` (1.9x C) and `sha256` (2.4x C) pay for checked reads: every List read
  is bounds-checked and returns through an `Option`, and each of `sha256`'s
  32-bit rotates takes five operations and a mask.
- `base64` (7.4x C) is the library's per-byte work: each output digit is a
  one-character String appended by concatenation.
- `knucleotide` (4.2x Go) and `csv` (3.0x Go) allocate a String for every key
  or field, where C and Go point into the input, and `csv`'s `parse` holds
  every row at once (680 MB).

### mandelbrot

Rules: the Benchmarks Game's mandelbrot, single-threaded. An N by N bitmap of
the set over [-1.5, 0.5] by [-1, 1]: Cr = 2x/N - 1.5 and Ci = 2y/N - 1.0, at
most 50 iterations of z = z^2 + c from z = 0, a pixel that never has |z|^2 > 4.0
is set, and 8 pixels pack into a byte, first pixel in the high bit, the last
byte of a row padded with zero bits. The Benchmarks Game writes a PBM file; the
ports print a contract instead: N, the number of set pixels, and a 32-bit
FNV-1a checksum of the packed bytes in row order (kept in an Int with a mask,
so no port needs unsigned arithmetic).

Every port uses one operation order per iteration: `zi = ((2*zr)*zi) + ci`,
`zr = (zr2 - zi2) + cr`, `zr2 = zr*zr`, `zi2 = zi*zi`, escape when
`zr2 + zi2 > 4.0`. Only the first line and the squares-then-add could fuse. C
pins `FP_CONTRACT OFF` (as Blorp's generated C does), and Go wraps each product
in `float64()`. ocamlopt 4.14 fuses on arm64 and cannot be stopped. Its
output matched the contract on this host, but that is observed, not
guaranteed: another compiler or CPU could round a fused step differently and
change the checksum. All five columns agree here.

```text
mandelbrot size: 3000
mandelbrot set pixels: 3572354
mandelbrot checksum: 733123843
```

Size: `benchmarks/args/mandelbrot.txt` is `3000`. C takes about 0.3-0.45 s, and
Python about 14-21 s on this host, under the 30 s limit. (4,000 pixels would put
Python near 25-37 s.)

Measurement: Apple M-series host, macOS, Apple clang 21.0.0, Go 1.27.1, OCaml
4.14.2, Python 3.14.4; source revision 995c6bec7 plus this change, compiler
built from 05f43e8ca. Load averages (`uptime`) were 5 before the table run and
13 after it (shared host), so lead with instructions.

```text
BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh mandelbrot
```

| Language | Instructions retired | Seconds (best of 5) | Peak RSS (bytes) |
|----------|---------------------:|--------------------:|-----------------:|
| blorp    | 2,842,463,651 | 0.4949 | 1,409,024 |
| C        | 3,044,768,986 | 0.4351 | 1,359,872 |
| Go       | 4,800,381,243 | 0.5615 | 4,259,840 |
| OCaml    | 5,265,411,695 | 0.4912 | 4,489,216 |
| Python   | 345,406,007,853 | 21.11 | 16,138,240 |

Blorp retires 0.93x C's instructions and takes 1.14x C's time on this loaded
host; Python is 49x C in time.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check): `allocs=6 releases=6
leaked=0 bytes=0` for the whole run, all setup.

What the Blorp column shows (read from `blorp compile`, not profiled):
- The generated C opens with `#pragma STDC FP_CONTRACT OFF`, so the emitted
  loop never fuses, which is why the contract agrees without any change to the
  Blorp source.
- The pixel loop is flat. `stays_bounded` is a goto loop whose Float
  operations are `blorp_float_multiply`, `blorp_float_add` and
  `blorp_float_subtract`, plain C operators once inlined, in the written order.
  Its loop-carried values are six scalars in locals; nothing is boxed or
  allocated.
- The escape test and the loop condition each go through a call that returns
  Blorp's `Bool` enum (`greater_than`, `less_than`) and then a branch on the
  enum. They are one-line functions, so the C compiler inlines them under
  `-O2 -flto`, and the cost compared with C's `if (a > b)` is some extra moves
  in the unoptimized form only. `break` is a jump with a transfer of the loop's
  carried values, and the result is an enum compared once per pixel.
- Int bit operations (`bit_and`, `shift_left`) and the wrapping `int_multiply`
  of the checksum are small inline helpers, as for the other benchmarks.
- Unexplained: Blorp's column retires 7% fewer instructions than the C column,
  which uses the same compiler flags. It was not investigated; the C column's
  `long long` row and column counters and `popcount` are the visible
  differences.

### base64

Rules (RFC 4648 section 4: the standard alphabet, padded with `=`; every port
is written afresh):

- The input is a deterministic buffer of B bytes: a 32-bit LCG,
  `state = state * 1664525 + 1013904223 mod 2^32` from state 12345, each byte
  being bits 16 to 23 of the state after it steps.
- Work: R times, encode the buffer to base64 text, decode the text back, and
  compare the decoded bytes with the original.
- Contract (`EXPECTED_OUTPUTS`): B and R, the encoded length, 64-bit FNV-1a of
  the last encoded text and of the decoded bytes, printed as signed integers,
  and the number of rounds whose decoded bytes equalled the original. The
  encoded length is `4 * ceil(B / 3)`.
- Size: `benchmarks/args/base64.txt` is `1000001 100`. B is not a multiple of
  three, so the buffer ends in one `=`. 100 rounds take Blorp, the slowest
  compiled column, about 0.9 s, above the 0.3 s floor; Python takes 0.6 s.
  Every round is identical, so a compiler could in principle hoist the pure
  encode out of the loop; Blorp's and C's instruction counts scale with R, so
  neither did.

Columns (the benchmark is provisional: current libraries):

| Column | Codec | Acceleration |
|--------|-------|--------------|
| Blorp  | `base64` module (`to_base64`, `from_base64`), which also validates strictly | none; Blorp code |
| C      | hand-written from the RFC, three bytes to four digits, a 256-entry decode table | none; plain scalar C |
| Go     | `encoding/base64` `StdEncoding` | portable Go with no assembly, unrolled over wider groups |
| OCaml  | hand-written from the RFC, as C | none |
| Python | `base64.b64encode`, `b64decode(validate=True)` (`binascii`, C) | native code in CPython |

Python's total includes the Python-level generator and two FNV passes over
1.3 MB, about 0.4 s of its 0.6 s, so its column mostly measures the
interpreter, not the codec. C and OCaml leave the buffer, text and decoded
bytes in preallocated arrays; Blorp and Go allocate fresh ones each round.

Measurement:

- Host: MacBook Air (Apple M4), shared and loaded: `uptime` showed load
  averages `5.77 6.41 8.10` before and `7.85 6.88 8.23` after the run.
- Revision: `05f43e8ca` plus this change, compiler built from `05f43e8ca`.
  Clang 21.0.0, Go 1.27.1, OCaml 4.14.2, Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh base64`
  (with `BENCH_ALLOC_STATS=1` added for the allocation line).

| Language | Seconds | Peak RSS | Instructions retired |
|----------|--------:|---------:|---------------------:|
| blorp    | 0.932 | 11.3 MB | 18.35 G |
| C        | 0.104 | 4.8 MB  | 2.48 G  |
| Go       | 0.117 | 19.2 MB | 2.53 G  |
| OCaml    | 0.500 | 27.0 MB | 7.58 G  |
| Python   | 0.612 | 28.5 MB | 11.78 G |

Blorp retires 7.4 times C's instructions and 7.3 times Go's, and takes 9 times
C's elapsed time.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 211 allocations,
211 releases, 0 leaked, over 100 rounds. The inner loops allocate nothing
beyond the buffers: a `String` or `List` grows by doubling and
`concat_take_left` and `append_take_left` extend it in place.

#### What the Blorp column shows

Instruction split, from a scratch copy that stops after the encode
(`/usr/bin/time -l`, whole process; the setup, generating the buffer and two
hashes, is 0.03 G):

| Phase | Instructions per round | Per input byte |
|-------|-----------------------:|---------------:|
| encode | 117 M | 117 |
| decode | 66 M | 66 |
| C, encode and decode and compare | 25 M | 25 |

- Encode is `base64.encode`'s loop over 3-byte groups. For each group the
  generated C calls `group_at` (three `list.get_or` calls on the UInt8 List,
  each its own function returning through an `Option`), then `digit` four
  times. `digit` looks the digit up in a `List[String]`, so each one is a
  `list_get`, a `string_retain` of the one-byte String, a
  `blorp_string_concat_take_left` (a call that checks capacity and copies one
  byte) and a `string_release`. The two padding tests go through `f_30`, a
  `greater_than_or_equal` function, and a field read of `padded`. That is about 350
  instructions for a group where C's loop body is a dozen: three loads, shifts,
  and four table loads and stores.
- Decode is one pass per byte of text: `symbol_at` calls `byte_at` into an
  `Option`, looks the byte up in a `List[Symbol]` (a tagged union copied by
  value), matches the three variants, and appends each finished byte with
  `list_append_take_left`. The `% 4` and the position arithmetic are calls to
  the checked `blorp_int_remainder` and friends. About 50 instructions per text
  character against C's table lookup and three shifts.
- Both loops are as the library's source says: a table of one-character Strings
  and a Symbol table, with no `UInt8` buffer to write into. A `Bytes` builder
  that appends to a byte list, or a digit table of `UInt8` written into a
  preallocated list, would drop the String traffic; that is a library design
  question and not something the benchmark works around.
- No library gap needed a workaround. The one friction: `Bytes` has no way to
  build a value of a known length, so `generate` appends one `UInt8` at a time,
  which costs 0.03 G once.

### sha256

Rules (FIPS 180-4, SHA-256; every port is written afresh):

- The buffer is the base64 benchmark's: B bytes from a 32-bit LCG,
  `state = state * 1664525 + 1013904223 mod 2^32` from state 12345, each byte
  being bits 16 to 23 of the state after it steps.
- Work: hash the buffer; for each of the R - 1 later rounds, write the previous
  digest over the buffer's first 32 bytes and hash the buffer again. No round
  can be skipped, because each digest depends on the one before.
- Contract (`EXPECTED_OUTPUTS`): B and R, then the final digest in lowercase
  hex. `hashlib` over the same buffer and chain gave the digest that every
  column prints, and the C, OCaml and Blorp ports also agreed with `hashlib` for
  B of 55, 56, 57, 63, 64 and 1000 (one-block and two-block paddings).
- Size: `benchmarks/args/sha256.txt` is `1048576 64`: 64 rounds over 1 MiB, or
  1,048,576 blocks. Blorp takes about 0.9 s and C 0.4 s, above the 0.3 s floor;
  Python takes 0.3 s.
- The two constant tables (the 64 round constants and the 8 initial words) are
  the fractional parts of cube and square roots of primes that FIPS 180-4
  defines. The C and OCaml ports' tables were computed with integer roots, not
  copied from an implementation, and the digests above confirm them.

Columns (the benchmark is provisional: current libraries):

| Column | Hash | Acceleration |
|--------|------|--------------|
| Blorp  | `sha256` module | none; Blorp code |
| C      | hand-written from FIPS 180-4, scalar | none |
| Go     | `crypto/sha256` | the ARMv8 SHA-256 instructions on this arm64 host (hardware) |
| OCaml  | hand-written from FIPS 180-4, 63-bit ints masked to 32 bits | none |
| Python | `hashlib.sha256` | OpenSSL's, which uses the CPU's SHA instructions where it finds them (native, probably hardware here) |

The Go and Python columns therefore measure hardware instructions, not
language speed; the fair compiled-code comparison is Blorp, C and OCaml. Go
reaches 0.14 G instructions where C needs 3.28 G, and Python's 2.77 G is mostly
its Python-level buffer generator, not the hash.

Measurement:

- Host: MacBook Air (Apple M4), shared and heavily loaded: `uptime` showed load
  averages `13.94 9.68 9.11` before and `21.26 11.90 9.94` after the run, so the
  elapsed times below are noisy (a single earlier run gave OCaml 1.24 s against
  the 1.90 s best of five here); the instruction counts are the figures to
  read.
- Revision: `05f43e8ca` plus this change, compiler built from `05f43e8ca`.
  Clang 21.0.0, Go 1.27.1, OCaml 4.14.2, Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh sha256`
  (with `BENCH_ALLOC_STATS=1` added for the allocation line).

| Language | Seconds | Peak RSS | Instructions retired |
|----------|--------:|---------:|---------------------:|
| blorp    | 0.879 | 6.9 MB  | 7.81 G  |
| C        | 0.417 | 2.4 MB  | 3.28 G  |
| Go       | 0.042 | 5.4 MB  | 0.14 G  |
| OCaml    | 1.902 | 5.6 MB  | 10.00 G |
| Python   | 0.376 | 20.0 MB | 2.77 G  |

Blorp retires 2.4 times scalar C's instructions and 0.78 times OCaml's.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 2,097,542
allocations, 2,097,542 releases, 0 leaked: two per block (the 64-word message
schedule and the 8-word state) over 1,048,576 blocks, and 390 for the rest.

#### What the Blorp column shows

About 7,450 instructions per block against C's 3,130, or 116 against 49 for each
of the 64 steps.

- The 64 steps are one loop in `sha256.compress` whose eight working variables
  are loop-carried `int64_t` values, so they stay in registers; the loop
  allocates nothing. Each step calls `big_sigma_one`, `choice`,
  `big_sigma_zero` and `majority` as functions (which the C compiler can
  inline under `-flto`), and reads its two words with `list.get_or`: the round
  constant from a module-level `List[Int]` and the schedule word, each a
  `blorp_list_get` call that fills an `Option` and branches.
- Words are `Int`s whose upper 32 bits are zero, so a 32-bit rotate is
  `(w >> n | w << (32 - n)) & 0xFFFFFFFF`: five operations where C's
  `rotate_right` on a `uint32_t` is one `ror`, and each addition is followed by
  `& 0xFFFFFFFF`. Each step has six rotates, each masked, and a mask after each of the sums, that C does not.
- The schedule is built into a fresh `List[Int]` per block: `repeat(0, 64)`,
  16 `word_at` reads that each loop over four `get_or` byte reads, then 48
  `list_set_take_left` updates. That, and the eight-word state list written
  back at the end of each block, are the two allocations per block; the state
  is read by eight `get_or` calls up front and rebuilt by eight `bit_and`/`add`
  lines. C keeps both in a stack array.
- The blocks read the input in place (`word_at` on the `Bytes` list). Only
  `chained` copies the buffer: `slice` makes a 1 MiB copy and `+` appends it to
  the 32 digest bytes, so about two 1 MiB copies per round, 128 in all, against
  the other columns' 32-byte overwrite. That is a few million instructions
  against the 7.8 G.
- No library gap needed a workaround. The one friction is the `Bytes` chaining,
  which has no in-place overwrite of a prefix: `digest.to_bytes() +
  buffer.slice(32, buffer.length())` builds a new value each round, while
  `bytes + bytes` is in place for the left side.

### knucleotide

Rules: the Computer Language Benchmarks Game's k-nucleotide, single threaded,
ported afresh. Read a FASTA file, take the sequence after the `>THREE` header in
upper case, count k-mers in the language's hash map, print the 1-mer and 2-mer
frequencies, then the counts of five fixed k-mers. Every language counts with a
hash map: Blorp's `Dict`, Go's map, OCaml's `Hashtbl`, Python's dict and, in C, a
small open-addressing table written for the port (C has no standard one, and the
Game's C uses third-party khash, which this repository does not use). The Game's
programs also hash every k-mer for each length; so do these.

Output contract (`EXPECTED_OUTPUTS` in `benchmarks/bench_run.py`):

- For k = 1 then k = 2: one line `KEY PERCENT` per distinct k-mer, sorted by
  count descending then key ascending, then a blank line. The percentage is
  integer arithmetic, so no language's float formatting can differ:
  `scaled = (count * 200000 + total) / (2 * total)` (count over total in
  thousandths of a percent, half up; `total` is the number of k-mer positions),
  printed as `scaled / 1000`, a point and `scaled % 1000` padded to three digits.
- Then `COUNT<TAB>KMER` for GGT, GGTA, GGTATT, GGTATTTTAATT and
  GGTATTTTAATTTATAGT, counting every position (overlapping).

Input: `benchmarks/inputs/knucleotide.py`, written from the fasta program's
rules: the three sequences of 2n, 3n and 5n letters in lines of 60, the 287-letter
ALU repeat, the linear congruential generator (IM 139968, IA 3877, IC 29573, seed
42) running on through TWO and THREE, and the IUB and Homo sapiens cumulative
tables. The rules compare `cumulative >= last / IM` in doubles; the generator does
the same comparison in integers (probabilities in units of 1e-13, so
`cumulative * IM >= last * 10^13`), so every Python version writes the same
bytes; it differs from the doubles version only where a cumulative double is within
rounding error of `last / IM`. n is 1,500,000: 15,250,077 bytes, a 7,500,000-letter
THREE sequence. SHA-256 of the generator: `3b68b5a79dd66edc1abec262793bb96a51eae31c0088d05a54d689b249de5d6a`.

The generator's period is at most 139,968 (the LCG's modulus), so the sequence
repeats and there are at most about 140,000 distinct k-mers for any k: the hash
tables stay small and the work is almost all lookups of existing keys, as in the
Game. The 1-mer and 2-mer tables hold 4 and 16 keys.

Measurement:

- Host: MacBook Air (Apple M4), shared and loaded: `uptime` showed load averages
  `7.37 9.58 9.46` after the timed run (`13.99 11.93 10.13` a few minutes before,
  at the end of an earlier run).
- Revision: library of `995c6bec7` plus this change, compiler built from
  `05f43e8ca`. Clang 21.0.0, Go 1.27.1, OCaml 4.14.2, Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh knucleotide`.

| Language | Seconds | Instructions retired | Peak RSS |
|----------|--------:|---------------------:|---------:|
| blorp    | 2.957 | 44.70 G  | 75 MB |
| C        | 0.536 | 5.53 G   | 34 MB |
| Go       | 0.595 | 10.67 G  | 64 MB |
| OCaml    | 3.886 | 60.42 G  | 47 MB |
| Python   | 7.485 | 114.79 G | 62 MB |

Per k-mer position (52.5 M positions: 7.5 M for each of the seven lengths 1, 2, 3,
4, 6, 12, 18) Blorp retires about 850 instructions, C 105, Go 203, OCaml 1,150 and
Python 2,190. Blorp is 4.2 times Go's instructions and 5.0 times Go's elapsed time
(5.5 times C's) here; it is ahead of OCaml and Python. Elapsed time moves with load (one run, made while
another of mine was running, took 6.5 s for Blorp and 0.94 s for C); instructions
did not move (45.1 G against 44.7 G).

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 52,625,117
allocations, 52,625,117 releases, 0 leaked: one per k-mer position.

#### What the Blorp column shows

I read the generated C (`blorp compile --release`) for `count_kmers`; I did not split
the time by phase, so the cost attribution below is from the code, not a profile.

- The loop is flat. Each position calls `blorp_string_byte_slice`, which allocates
  a new String for the k-mer and returns it as an `Option`; the match retains it,
  `Dict.update` runs, and the String is released at once. That is the one
  allocation per position and the whole of the 52.6 M. C and Go hash the key in
  place (C keeps a pointer into the sequence; Go's `sequence[a:b]` is a header, not
  a copy), so they allocate nothing per position.
- `Dict.update` itself is in place: the specializer inlined the counting lambda,
  and `dict.stored` takes the existing-slot arm, which reuses the record cell and
  updates the value list with `blorp_list_set_take_left` rather than copying, so
  the table is not copied per update. The cost there is bookkeeping, not
  copying: `dict.probe` hashes the key (`blorp_f_72`), then for each probe step
  reads the slot list, reads the key list through `blorp_list_get` (a retain and
  later release of the stored key String) and compares Strings; `update` then
  reads the slot and the value list again and `stored` duplicates the
  four list fields it rebuilds the record from. The same lookup in C is a
  hash and one `memcmp`.
- Peak RSS is not the story here (75 MB against C's 34 MB): the whole text, its
  sequence copy and the small tables are all that is alive.
- Library gaps worked around: none needed. `split_once`, `replace` and
  `uppercase` extract the sequence in three calls. Ranking is two stable
  `sort_by` calls, as in `word_count`, because tuples have no ordering, and the
  three-decimal percentage is built from integers because Blorp has no fixed-decimal
  formatting and no zero-padding helper.
- Follow-up candidates for Keith: a borrowed or non-allocating substring key
  (the `json` and `word_count` records name the same cost: `byte_slice` Strings that
  live for one lookup), and the retain/release pairs in
  `Dict`'s probe.

### csv

Input rules (every port is written afresh and uses only its language's
standard library):

- `benchmarks/inputs/csv.py`, SplitMix64 with seed 20261225 and integer
  arithmetic for every random choice. SHA-256 of the generator:
  `4f18304fd28b70bf904dd30b8bd3c67c6af38c355f0f84778bb2c5434e71bd99`.
- 66,167,661 bytes of ASCII, a header and 900,000 records of
  `id,quantity,amount,category,name,note`, LF line endings. Go's `encoding/csv`
  turns a CRLF inside a quoted field into LF, so only LF reads back the same in
  every column. The `note` field is always quoted; about one note in eight holds
  a comma, one in eight a doubled quote and one in eight a line break, so the
  quoting rules run. No other column is quoted, which is what lets a column
  that no longer knows which fields were quoted measure "the quoted fields": the
  contract counts the decoded notes.
- The size is above the 20 to 40 MB the brief asked for. At 540,000 records
  (40 MB) Go took 0.13 s; the 0.2 s floor for Go's column needed 900,000.
- Work: read the file, parse every record (Blorp `csv.parse` with `Comma`; Go
  `csv.Reader.Read`; Python `csv.reader`), skip the header, and print the record
  count, the sum of `quantity`, the sum of `amount` in integer cents (the text
  without its point, parsed as an integer), the records per `category` in sorted
  order and the total byte length of the decoded notes (`EXPECTED_OUTPUTS`).
  Go and Python stream the file; Blorp's `parse` returns every row as a
  `List[List[String]]` at once.
- C and OCaml are left out: neither has CSV in its standard library. Python's
  `csv` is the C-accelerated `_csv`; the Python loop around it is interpreted.
- Like json, this compares the current libraries, not code generation alone.
- `benchmarks/python/csv.py` shares its name with the module it imports; the
  harness runs it from another directory, and by hand it needs `python3 -P`.

Measurement:

- Host: MacBook Air (Apple M4), shared and loaded: `uptime` showed load averages
  `5.42 6.41 8.16` before and `8.02 6.93 8.24` after the run.
- Revision: `05f43e8ca` plus this change. Clang 21.0.0, Go 1.27.1, Python 3.14.4.
- Command: `BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh csv`.

| Language | Instructions retired | Seconds | Peak RSS |
|----------|---------------------:|--------:|---------:|
| blorp    | 9.47 G  | 0.758 | 680 MB |
| Go       | 3.12 G  | 0.242 | 11.8 MB |
| Python   | 16.88 G | 1.314 | 16.3 MB |

Blorp retires 3.0 times Go's instructions and takes 3.1 times its elapsed time;
it retires 44% fewer instructions than Python and is 1.7 times faster. Its peak
RSS is the 66 MB text plus all 900,000 rows held at once (about 0.7 KB per
record), where Go and Python hold one record at a time. A single-run pass under
heavier load read 1.31 s (Blorp), 0.33 s (Go) and 1.49 s (Python), so elapsed
times are provisional; the instruction counts are the steadier figures.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check passed): 9,226,456
allocations, 9,226,456 releases, 0 leaked: 10.2 per record.

#### What the Blorp column shows

Sites, from `BLORP_ALLOCATION_SITES` and `blorp/scripts/allocation-sites` on a
`-DBLORP_MEMORY_DIAGNOSTICS=1` build of the generated C:

| Site | Allocations | Per record |
|------|------------:|-----------:|
| `csv.segment` (`byte_slice` of a field, or of a piece of a quoted field) | 5,626,426 | 6.25 |
| `string.replace` (the benchmark's own `replace(".", "")` on the amount) | 1,800,000 | 2.0 |
| `list.map` (`row.fields.map(field_value)`) | 900,001 | 1.0 |
| `csv.scan_row` (the row's `List[Field]`) | 900,001 | 1.0 |

- Per field the scanner takes one `byte_slice` String. The generated
  `scan_unquoted` loop runs `byte_at` through a runtime call that fills an
  `Option` (`blorp_string_byte_at_uint8`), then compares the byte with the
  delimiter, line feed, carriage return and quote through three calls to the
  compiled `bool.or` (`blorp_f_87`), each a branch on its first argument, so no
  comparison short-circuits and the C compiler has to inline all of it to do
  better. A quoted field starts from the `""` literal, takes one slice per run
  between doubled quotes and one more at the closing quote, joining them with
  `string_concat_take_left`; 0.25 extra slices per record come from the notes
  with a doubled quote.
- Every row is built twice: `scan_row` appends one `Field` record (decoded value
  and start byte, kept for `DuplicateHeader`) per field into a `List[Field]`,
  and `rows_from` then maps that list to a `List[String]` with `field_value`.
  That is one list allocation per row for a representation `parse` throws away,
  and the `Field` records themselves do not allocate. The row list is appended
  to the outer list, which `list.append_take_left` grows in place.
- `string.replace` accounts for 19.5% of the allocations: it is
  `split`-then-join shaped, two slices per call. That is the benchmark's own
  step, the way a careful user writes cents from `7144.62`; Go and Python do
  the same replace and allocate a string for it as well.
- No library gap needed a workaround: quoted fields with commas, doubled quotes
  and line breaks parse as documented. The program reads the notes through
  `List.get` on each row, which costs a bounds check and an `Option` per
  column and is not a measured cost here.
- Follow-up candidates for Keith: the 6.25 `byte_slice` Strings per record (a
  borrowed slice, or a scanner that slices once per field), the
  `List[Field]` that `parse` throws away, and a streaming reader, because
  holding every row costs the 680 MB peak.

### bf

Design: the common "compile to an operation list" interpreter for the
eight-command tape language (`> < + - . , [ ]`; every other character is a
comment). All five ports do the same work:

1. Read the program text from the last argument.
2. Parse it into a list of operations: runs of `+`/`-` fold into one `Add n`
   and runs of `>`/`<` into one `Move n` (folded across ignored characters,
   since those are not operations), `.` is `Out`, and each `[` and `]` becomes
   a jump holding the index of its partner, patched when the `]` is reached.
   `,` is not used by the program and is not an operation.
3. Run the operations on a tape of 30,000 byte cells (all zero) with a
   program counter and a tape pointer. Cell arithmetic wraps modulo 256. The
   program only visits cells 0 to 4; outside the tape the columns differ (C is
   undefined, Go panics, OCaml raises, Python wraps a negative index, Blorp
   reads 0 and drops the write), which this program never reaches.
4. Collect the output bytes; print their count and a 32-bit FNV-1a checksum
   (offset 2166136261, prime 16777619, masked to 32 bits).

The program is written for this benchmark; `benchmarks/inputs/bf.py` writes it
(481 bytes of text, SHA-256 of the generator `befec8437edd`). It sets the
outer counter (cell 0) to 200 with 56 minus signs, which wraps below zero, and
runs 200 rounds. Each round counts an inner counter (cell 1) down from 250. A
pass adds 3 to x (cell 2), then four times adds one of x and y (cell 3) into
the other, alternating, by the destructive-copy idiom through a scratch cell
(cell 4): `[->+>+<<]` then `>>[-<<+>>]`. Those loops run as many times as the
source cell's value, about 128 on average, which is where almost all the work
is. After each round it prints x and y as raw bytes (not printable, so only
the length and checksum are printed). The program text also holds comment
words that the parsers must skip. It parses to 80 operations and executes
287,210,414 of them, found by counting in a scratch Python interpreter.

Size: C takes about 0.4 s and Python about 12-19 s, under the 30 s ceiling even
on the loaded host.

```text
bf output bytes: 400
bf checksum: 242452660
```

Contract: every column prints exactly these two lines (`EXPECTED_OUTPUTS` in
`bench_run.py`); the sample runner checks them on every run. `bf` is in
`ALL_BENCHMARKS`.

Measurement: Apple M-series host, macOS, Apple clang 21.0.0, Go 1.27.1, OCaml
4.14.2, Python 3.14.4; source revision 995c6bec7 plus this change, Blorp
compiled by the `05f43e8ca` compiler. Load averages (`uptime`) were `7.99 10.48
9.73` before the table run and `7.41 9.62 9.48` after (shared host), so the time
ratios are approximate; lead with the instruction counts.

```text
BENCH_RUNS=5 BENCH_WARMUPS=1 BENCH_RESOURCE_STATS=1 bash benchmarks/bench.sh bf
```

| Language | Seconds (best of 5) | Peak RSS (bytes) | Instructions retired |
|----------|--------------------:|-----------------:|---------------------:|
| blorp    | 0.4530 | 1,458,176 | 7,503,223,241 |
| C        | 0.4105 | 1,458,176 | 3,986,226,664 |
| Go       | 0.3186 | 4,358,144 | 4,833,653,920 |
| OCaml    | 0.7945 | 2,457,600 | 11,531,124,017 |
| Python   | 12.28 | 16,433,152 | 215,680,995,113 |

Blorp retires 1.88x C's instructions (about 26 per executed operation against
14) but takes 1.10x C's time. I did not investigate why time closes the gap;
the host is loaded. Go is faster than C here, also uninvestigated. Python 3.14
is 30x C.

Allocations (`BENCH_ALLOC_STATS=1`, strict leak check): `allocs=20 releases=20
leaked=0 bytes=0` for the whole run, so the dispatch loop allocates nothing per
step. The count does not grow with the program's length; I did not break the 20 down by site.

#### What the Blorp column shows

Read from the generated C (`blorp compile benchmarks/blorp/bf.brp
--library-root blorp/standard_library`), function `bf.run`:

- Dispatch loop: a flat `goto` loop, with `pc`, `pointer`, `tape` and `output`
  carried in locals and the list pointers passed from iteration to iteration
  with no reference-count traffic. The `while` condition is one compare.
- Operation read: `operations.get(pc)` is `blorp_list_get_0_u5`, a call that
  bounds-checks and copies the 16-byte `Operation` out through a pointer; the
  result is then wrapped in an `Option[Operation]` struct (tag plus the
  operation) that the `match` immediately takes apart. C does a plain indexed
  load. `Operation` is a `fixed union`, so no reference counting happens for it.
- The match: the tag tests are a chain of `if` tests (`Some`, then
  `AddToCell`, `MovePointer`, `Output`, `JumpIfZero`, `JumpIfNonzero` in
  turn), not a `switch`, so reaching `JumpIfNonzero`, the loop's closing
  bracket and the most frequent operation here, takes five compares before the
  arm. C's `switch` is a jump table or a short compare chain.
- Tape reads: every `tape.get(pointer).get_or(0)` is `blorp_list_get_0_b`
  (bounds check, out-parameter), a second `Option[UInt8]` struct, and a call to
  `get_or` (`blorp_f_18`, small enough for clang to inline). The jumps read the
  cell this way and then compare it with zero.
- Tape writes: `AddToCell` reads the cell as above and writes it with
  `blorp_list_set_take_left_0_b`. The tape list is uniquely owned, so the set
  runs in place with one atomic refcount load and one bounds check, and does
  not copy the 30,000-byte list. It does not allocate (confirmed by the 20
  allocations in total). Cell wrap is a `uint8_t` add; the `Int` amount is
  narrowed with a cast.
- Pointer arithmetic and `pc + 1` are `blorp_int_add`, plain wrapping adds.
- Output: `append_take_left` on a uniquely owned list, amortized growth.

So the extra instructions are checks that C omits (two bounds checks and two
Option wrappings per cell touched, one of each per operation read, a tag chain
for the dispatch) rather than copying or reference counting.

Finding for Keith: a `get` whose result goes straight into a `match` or `get_or`
builds and unwraps an `Option` each time, and a checked `get` on a list the
loop already bounds is a check C does not make. Removing either would close
most of the gap; this change does not touch the compiler. I did not test
whether a `match` on an `Int` opcode would compile to a C `switch`; the union
is the idiomatic design here.
