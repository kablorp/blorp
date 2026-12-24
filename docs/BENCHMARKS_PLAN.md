# Benchmarks plan, 2026-12-24

Keith asked on 2026-12-23 for more comparisons with other languages, now that
more of the language is mature, and started batch one on 2026-12-24:
`rbtree` and `rbtree_ck`, `nbody`, `word_count` and `json`. Each benchmark is
ported from its published rules, not copied, and compares Blorp with C, Go,
OCaml and Python as `benchmarks/README.md` describes.

## Batch one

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
