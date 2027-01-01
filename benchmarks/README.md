# blorp Benchmarks

Performance benchmarks comparing Blorp with C, Go, OCaml, and Python.

## Quick Start

```bash
# Build the Blorp compiler first.
make -C blorp compiler

# Run the default benchmark suite
bash benchmarks/bench.sh

# Run a single benchmark
bash benchmarks/bench.sh fib

# List available benchmarks
bash benchmarks/bench.sh --list
```

## Layout

Benchmarks are organized by language so each language can have its own timing
and build setup:

```text
benchmarks/
  blorp/<name>.brp      # the benchmark programs; one table column
  c/<name>.c            # comparison programs, optional per benchmark
  go/<name>.go
  ocaml/<name>.ml
  python/<name>.py
  args/<name>.txt        # optional shared CLI args
  inputs/<name>.py       # optional generator of a large input file
```

The benchmark name is the filename without the extension. A benchmark must have
a Blorp source file; C, Go, OCaml, and Python counterparts are optional. A
program without a Blorp source compares nothing to Blorp and does not belong here.

### The blorp column

The `blorp` column uses `blorp/build/blorp` and the explicit
`blorp/standard_library` root. A recipe that compiles `blorp/src/main.brp` with
another compiler must first run
`make -C blorp build/generated/embedded_library.brp build/generated/build_stamp.brp`
(`make -C blorp compiler` does), because the compiler's source imports those
generated modules. Set `BLORP_COMPILER` to select another compiler
executable. A missing compiler is an error for any run that builds a benchmark;
languages without a counterpart show `-`. Listing the workloads needs no
compiler.

The ports are `numeric_loop`, `fib`, `binary_trees`, `compiler_ast`,
`list_ops`, `compiler_emit`, `word_count`, `nbody`, `mandelbrot`, `rbtree`,
`rbtree_ck`, `json`, `base64`, `sha256`, `knucleotide`, `csv`, `bf` and
`dict_ops` (over the `dict` module, iterating `D.values` because a
Dict has no `for` loop yet). They share inputs, iteration counts and result
checksums with whichever of the C, Go, OCaml and Python counterparts exist. The two accumulator probes under Extra
Benchmarks are Blorp-only: they compare no other language. The `vs C`, `vs Go`,
`vs OCaml` and `vs Py` notes are that language's elapsed time divided by
Blorp's, so a value above 1.0x means Blorp was faster.

`rbtree` and `rbtree_ck` follow the pair of the same names in the Perceus paper
(Reinking, Xie, de Moura, Leijen, PLDI 2021). `rbtree` inserts keys N down to 1
into a persistent red-black tree and counts the `True` values. The tree is
uniquely owned, so a reference-counting language can reuse each dropped node
for the node that replaces it. `rbtree_ck` keeps every Fth version alive, so
most nodes on a rebuilt path are shared with a kept version and cannot be
reused: it shows what sharing costs. Reuse is Blorp's design aim here, but
today almost none of it fires, so Blorp allocates alike in both. The `C` column
of `rbtree` is imperative: an in-place insert with parent pointers that mutates
one tree, the way the paper compared against C++'s `std::map`. It is a ceiling,
not the same algorithm, and `rbtree_ck` has no C column because an imperative
tree cannot keep old versions.

The tree and AST ports declare their trees as unions that contain themselves,
which Blorp stores on the heap, one counted node per tree node, leaves
included.

`list_ops`, `compiler_emit`, `base64` and `sha256` compare the current
libraries as well as code generation. Blorp List updates copy, its
filter/reverse/sort helpers use temporary immutable algorithms, and the fold
port uses an explicit summing loop instead of `fold_left`. Its String emitter
has no capacity reservation and uses fresh concatenations and temporary integer
strings. These comparisons are provisional. They do not isolate compiler
quality.

`base64` times each language's codec: Blorp's `base64` module, Go's
`encoding/base64` and Python's `base64` (native code in `binascii`) against
hand-written C and OCaml loops. `sha256` likewise compares Blorp's `sha256`
module, Go's `crypto/sha256` and Python's `hashlib` against hand-written C and
OCaml; Go uses the ARMv8 SHA-256 instructions on arm64 and Python's `hashlib`
uses OpenSSL, so those two columns measure hardware or native code, not the
language.

## Default Benchmark Suite

These run when the filter is omitted or set to `all`.

| Benchmark | What it tests | Languages |
|-----------|--------------|-----------|
| `numeric_loop` | Collatz sequence (1M numbers), arithmetic loops | blorp, C, Go, OCaml, Python |
| `fib` | Recursive fib(40), function call overhead | blorp, C, Go, OCaml, Python |
| `dict_ops` | Hash map build/lookup/remove/iterate | blorp, Go, OCaml, Python |
| `list_ops` | List append/sort/filter/fold/reverse/concat | blorp, Go, OCaml, Python |
| `binary_trees` | Allocation-heavy binary tree construction/checking | blorp, C, Go, OCaml, Python |
| `rbtree` | Persistent red-black tree (Okasaki insert) of 2M keys, uniquely owned so a rebuilt path can reuse its nodes (in Blorp, almost none does yet); the C column is an imperative in-place tree, not the same algorithm | blorp, C, Go, OCaml, Python |
| `rbtree_ck` | The same tree keeping every 10th version alive, so subtrees are shared and cannot be reused; Blorp shows no allocation difference from `rbtree` yet | blorp, Go, OCaml, Python |
| `compiler_ast` | Recursive AST construction, immutable tree rewrites, and pattern matching | blorp, Go, OCaml |
| `compiler_emit` | C-like code emission and generated-text checksumming | blorp, Go, OCaml |
| `word_count` | Read a generated 40 MB text, split on runs of space, tab and newline (the input holds no other whitespace), lowercase, count in a String-keyed hash map, rank by count then word. Python's `split`, `lower` and `Counter` run in C inside CPython | blorp, C, Go, OCaml, Python |
| `nbody` | Float arithmetic over a List of five plain records (n-body simulation, 5M steps) | blorp, C, Go, OCaml, Python |
| `mandelbrot` | Float escape-time loop over a 3000 by 3000 bitmap (at most 50 iterations a pixel), packed 8 pixels to a byte and checksummed with FNV-1a; one thread | blorp, C, Go, OCaml, Python |
| `json` | Read a generated 27 MB compact JSON document (230,000 coordinate entries), parse it into the language's generic JSON tree, sum x, y and z over the entries, render the tree back to compact JSON (byte for byte the input). Blorp's `json` module keeps each number's exact spelling, so its walk parses each float and its render writes the spelling back, where Go and Python convert floats once at parse and format them at render; Go decodes into `any` and its `Marshal` sorts keys, which the input already has sorted; Python's `json` speedups run in C. OCaml and C are left out: neither has JSON in its standard library, and a hand-written parser would compare a different thing | blorp, Go, Python |
| `base64` | Encode a generated 1,000,001-byte buffer to RFC 4648 base64 text and decode it back, 100 times, checking each round-trip (provisional: current libraries). Blorp, Go and Python use their standard libraries (Python's `binascii` is C; Go's codec is portable Go); C and OCaml have none, so each writes the three-bytes-to-four-digits loop from the RFC | blorp, C, Go, OCaml, Python |
| `sha256` | Hash a generated 1 MiB buffer 64 times, each round with the previous digest written over its first 32 bytes, and print the final digest (FIPS 180-4; provisional: current libraries). Blorp, Go (`crypto/sha256`, hardware SHA instructions on arm64) and Python (`hashlib`, OpenSSL) use their standard libraries; C and OCaml write the compression function from the standard | blorp, C, Go, OCaml, Python |
| `knucleotide` | Read a generated 15 MB FASTA file, take the `>THREE` sequence, count every k-mer of lengths 1, 2, 3, 4, 6, 12 and 18 in a String-keyed hash map (a substring key per position; C and Go point into the input instead), print the 1-mer and 2-mer frequencies as integer-computed percentages, then five fixed counts (Computer Language Benchmarks Game rules, single threaded). C counts in a hash table written for the port | blorp, C, Go, OCaml, Python |
| `csv` | Read a generated 66 MB RFC 4180 file (900,000 records of six fields, LF line endings, the note column always quoted and some notes holding commas, doubled quotes and line breaks), parse every record with the language's CSV library, count the records, sum an integer column, sum an amount column in integer cents, count records per category (printed sorted) and total the decoded note bytes. Blorp's `csv.parse` returns every row at once, where Go's `csv.Reader` and Python's `csv.reader` stream records; Python's reader runs in C. OCaml and C are left out: neither has CSV in its standard library | blorp, Go, Python |
| `bf` | An interpreter for the eight-command tape language: parse a generated 481-byte program into folded operations with precomputed bracket targets, run it on a 30,000-cell byte tape (about 290 million operations), print the output length and a checksum. A tight dispatch loop with array indexing and in-place mutation | blorp, C, Go, OCaml, Python |

`nbody` prints its two energies as integers scaled by 10^9 and rounded to
nearest, because Blorp has no fixed-decimal Float formatting. All ports use one
operation order. C, Go and Blorp never fuse a multiply and an add; OCaml 4.14
fuses on arm64, which favours it slightly and which the rounding hides.

`mandelbrot` prints N, the set pixels and an FNV-1a checksum of the packed
bytes, not a PBM file. All ports use one operation order. C, Go and Blorp never
fuse a multiply and an add; OCaml 4.14 fuses on arm64, and its output matched
the contract on this host, which is observed rather than guaranteed.

`bf` runs the program `benchmarks/inputs/bf.py` writes (nested counting loops
that add two cells into each other, printing two bytes per round), which each
port reads from the last argument. All five parse it into operations, fold runs
of `+`/`-` and `>`/`<` into one operation with a count, precompute each
bracket's partner and dispatch over the operation list. Cells wrap modulo 256,
and the checksum is 32-bit FNV-1a over the output bytes. `,` is not used.

`benchmarks/python/json.py` shares its name with Python's `json` module, which
it imports. The harness runs it from another directory, so the import finds the
real module; run it by hand from another directory, or with `python3 -P`. The
same holds for `benchmarks/python/base64.py` and `benchmarks/python/csv.py`.

## Extra Benchmarks

These are listed by `bench.sh --list` and can be run directly, but they are not
included in `bench.sh all`.

| Benchmark | What it tests | Languages |
|-----------|--------------|-----------|
| `control_flow_accumulators` | List accumulators updated in join arms (`in_arms`), across inner-loop entry (`nested`) and in a flat loop (`flat`), with a `none` startup control; arguments are the mode and the append count | blorp |
| `helper_accumulators` | Accumulators threaded through a helper parameter: List append (`list_helper`), String append (`string_helper`) and List `set` on a fixed table (`set_helper`), with a `none` startup control; arguments are the mode and the update count | blorp |

## Timing Model

`bench.sh` first compiles all compiled-language binaries for the selected
benchmark set into a temporary directory. Timed execution remains
benchmark-major, so the comparison table still runs `fib` across
blorp/C/Go/OCaml/Python before moving to the next benchmark.
Blorp-generated C and the C comparison programs are compiled and linked at
`-O2`; this is a benchmark setting, not a substitute for output validation.

The harness does not time benchmarks from the outside. It runs a
language-specific instrumented entry point, and that entry point prints a
machine-readable line to stderr:

```text
BENCH name=fib lang=blorp seconds=0.123456789
```

The harness parses those `BENCH` lines. By default each benchmark runs once;
when `BENCH_RUNS` is greater than 1, the harness reports the best timed run.
This excludes shell overhead, process launch time, and dynamic-loader startup
from the measured result.

For `fib`, `numeric_loop`, `dict_ops`, `list_ops`, `compiler_ast`,
`compiler_emit`, `word_count`, `nbody`, `rbtree`, `rbtree_ck`, `json`,
`mandelbrot`, `base64`, `sha256`, `knucleotide`, `csv` and `bf`, the
sample runner checks exact stdout on every warmup and timed run before
accepting its `BENCH` marker. Their expected outputs are recorded in
`benchmarks/bench_run.py`. `binary_trees` also checks every result, allowing
only the existing spaces-versus-tabs formatting difference. Its contract uses
the shared depth-15 argument. Other rows do not yet have an output contract in the
sample runner.

`BENCH_ALLOC_STATS=1` builds a separate diagnostic binary for Blorp.
Timed samples always use normal binaries with memory diagnostics disabled.
Allocation runs use the runtime's strict leak-check mode and fail the benchmark
on diagnostic errors. The counts are Blorp allocator calls. The reported `bytes` field is live bytes at exit, not total bytes allocated.

`BENCH_RESOURCE_STATS=1` runs every timed sample under macOS `/usr/bin/time -l`
and appends each language's minimum retired instructions and maximum peak
resident set size to the row. These counters cover the whole process, including startup, so
a millisecond workload is dominated by process launch. Warmups run without the
timer. Other platforms' `time` commands do not report retired instructions, so
`bench.sh` refuses to start there rather than omit them.

The current runners instrument the full benchmark `main` body. That means
benchmark-specific setup and output are included unless the source factors them
out before entering `main`. If a benchmark needs narrower hot-section timing,
prefer moving setup outside the measured function inside that language's source
or runner rather than reintroducing shell timing.

## Environment Variables

```bash
PYTHON=python3.11               bash benchmarks/bench.sh   # Use specific Python
GO=go1.22                       bash benchmarks/bench.sh   # Use specific Go
OCAMLOPT=ocamlopt               bash benchmarks/bench.sh   # Use specific OCaml native compiler
CC=gcc                          bash benchmarks/bench.sh   # Use specific C compiler
BLORP_COMPILER=/path/compiler   bash benchmarks/bench.sh fib # Select the Blorp compiler
BENCH_RUNS=5                    bash benchmarks/bench.sh   # Timed runs per language (default: 1)
BENCH_WARMUPS=1                 bash benchmarks/bench.sh   # Untimed warmup runs (default: 0)
BENCH_ALLOC_STATS=1             bash benchmarks/bench.sh   # Separate allocation runs for Blorp
BENCH_RESOURCE_STATS=1          bash benchmarks/bench.sh   # Retired instructions and peak RSS (macOS)
BENCH_VERBOSE=1                 bash benchmarks/bench.sh   # Print build logs on failures
```

## Adding a New Benchmark

1. Add `benchmarks/blorp/<name>.brp`.
2. Optionally add `benchmarks/c/<name>.c`, `benchmarks/go/<name>.go`,
   `benchmarks/ocaml/<name>.ml`, and `benchmarks/python/<name>.py`.
3. If every language should receive the same CLI args, add
   `benchmarks/args/<name>.txt`.
4. If the benchmark needs a large input, add a generator
   `benchmarks/inputs/<name>.py` (see Generated inputs below).
5. Add `<name>` to `ALL_BENCHMARKS` in `benchmarks/bench.sh`, or to
   `EXTRA_BENCHMARKS` if it should be runnable and listed but excluded from
   the default `all` suite.
6. Add its exact expected output to `EXPECTED_OUTPUTS` in
   `benchmarks/bench_run.py`, so every port is checked for the same result.
7. Run `BENCH_RUNS=1 BENCH_WARMUPS=0 bash benchmarks/bench.sh <name>` to verify
   the source builds and reports a `BENCH` line.

### Generated inputs

A benchmark that needs more input than a command-line argument can carry has a
generator, `benchmarks/inputs/<name>.py`. It is Python with only the standard
library, takes one argument (the output path) and must write the same bytes on
every machine and Python version: a fixed seed and its own PRNG (the word_count
generator uses SplitMix64 and integer arithmetic), never `random` or floats.

`bench.sh` runs the generator once per invocation, before any build or timed
run, and writes `build/benchmark-inputs/<name>.txt` at the repository root (the
ignored `build/` directory). Next to it, `<name>.txt.generator-sha256` holds the
SHA-256 of the generator source that wrote it. The generator is skipped while
the stamp matches the source, so editing the generator regenerates the file, and
the file is written under a temporary name and renamed, so an interrupted run
leaves no half-written input. The harness never deletes anything.

Every language receives the input path as the last argument, after the shared
arguments from `args/<name>.txt`; a port reads `argv[argc - 1]`. Reading the
file is part of each language's timed run. That is fair because every port
reads the same file, and the read is small next to the work it feeds (for
word_count, under 1% of Blorp's instructions).

## Performance Notes

blorp compiles to C with ARC memory management. Common overhead sources are:

1. **Reference counting** — heap objects carry ARC bookkeeping.
2. **Bounds checking** — collection accesses are bounds-checked unless proven.
3. **Copy-on-write** — mutation operations check uniqueness at runtime.
4. **String construction** — immutable string operations need fusion, COW, or
   builder-like paths to avoid repeated copying.

## Recording Results

Keep a benchmark run's full record (neutral platform label such as
`macOS arm64`, revisions, flags, input hash, commands, samples, output
identity) in conversation/PR notes or under the ignored `build/` directory; the
commit message carries only the headline numbers. There are no report files.
Raw samples, logs, manifests, copied C and per-run directories stay under the
ignored `build/` directory.
