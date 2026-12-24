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
