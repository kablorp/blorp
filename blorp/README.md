# The compiler, library and tools

This directory holds Blorp's compiler, standard library, tests and the
compiler's own scripts. Official packages live at the repository root in
[`packages/`](../packages/README.md) ([`postgres`](../packages/postgres/README.md),
[`routing`](../packages/routing/README.md),
[`yaml`](../packages/yaml/README.md)).
[`docs/README.md`](../docs/README.md) defines the language and the commands
that build, run and test programs.

The compiler is in [`src/`](src/): `main.brp` dispatches each command to its
folder (such as `compile/`, or `format/` with the formatter), and `common/` holds
what the commands share (the front end, the analysis and code-generation
phases, and command-line reporting). Programs compile
against [`standard_library/`](standard_library/), indexed in
[`standard_library/README.md`](standard_library/README.md) (with API contracts
in source docstrings, viewable via `blorp doc <module>`) and whose pure unit tests
live beside their modules as `*.test.brp` files (OS-touching standard library tests
live in `test/test_system/`). Remaining compiler, e2e and
tooling tests are in [`test/`](test/), and [`grammar.ebnf`](grammar.ebnf) is
the formal grammar. [`Makefile`](Makefile) builds the compiler and runs the
tests.
This file describes the compiler's architecture, its measurement tools and
its bootstrap. The rules for working on the compiler are in
[AGENTS.md](AGENTS.md).

## Compiler architecture

[`src/main.brp`](src/main.brp) reads the command word and dispatches to
[`compile/compile_command.brp`](src/compile/compile_command.brp),
[`format/format_command.brp`](src/format/format_command.brp) or
[`lsp/lsp_command.brp`](src/lsp/lsp_command.brp). The compile
command loads the program, runs the pure pipeline
([`generate_c`](src/common/codegen/generate_c.brp)) and writes the C:

```text
lex -> parse -> load -> namespace -> check -> specialize -> lower -> own -> verify -> evaluate -> emit
```

Load drives lexing and parsing of each module, and checking begins by
building the namespace.

`src/` has `compile/`, `run/`, `test/`, `format/` and `lsp/`, one folder per
command (each holds its `*_command.brp`: options, help text and shell),
`common/`, and the entry point `main.brp`. `common/` holds what the commands share, one folder per
layer. `utils/` holds helpers with no Blorp knowledge. `syntax/` is the front
end both tools share:
the lexer, the parser, and the token, source and name tables they build.
`analysis/` holds load, namespace and check (plus `assemble.brp` and
`ids.brp`). `codegen/` holds the phases after checking, specialize through
emit, plus `runtime` for the C fragments `emit` embeds, and `generate_c`, the
pipeline from a parsed program to C. `cli/` holds what the commands' command
lines share: exit statuses, usage errors and diagnostic reports. `launch/` links
a loaded program and runs it on this terminal, for `run/` and `test/`. `format/`
is the formatter and the format command. Layers import only downward: `utils/`
imports itself; `syntax/` imports `utils/`; `analysis/` imports `syntax/` and
`utils/`; `codegen/` imports `analysis/`, `syntax/` and `utils/`; `cli/`
imports `syntax/` and `utils/`; `launch/` imports them all. A command folder imports itself and
`common/`, never another command or `main.brp`; `format/` imports only
`common/syntax/`, `common/cli/` and `common/utils/`, never `analysis/` or
`codegen/`. `main.brp` imports the commands and `common/cli/`. Inside
`analysis/` and `codegen/`, a folder imports only earlier folders; compiler
imports are relative paths, and bare paths name library modules. Only the
shell is impure: it reads modules with `fs.read_text`,
prints diagnostics and writes the output with `fs.write_text`. Everything in
between, diagnostic rendering included, is pure and reads no filesystem,
environment or clock. Each phase consumes its predecessor's sealed product and
returns a new one or its first error.

[`src/format`](src/format/format.brp) is not a phase: the
[formatter](../docs/README.md#formatting) lexes and parses one file with the front end and
prints its tree, taking comments, blank lines and literal spellings from the
source between tokens. It imports only `common/syntax/`, `common/cli/` and `common/utils/`.

[`src/lsp`](src/lsp/server.brp) is not a phase either. `protocol.brp` frames
messages and converts JSON-RPC to and from `Json`, `positions.brp` converts
byte offsets to and from protocol positions, and `tokens.brp` classifies and
encodes semantic tokens: it lexes the open text again and takes each name's
type from the analysis's name uses and declarations. `server.brp` is pure: it
keeps the open documents and answers one message at a time, joining a name's
use to its declaration for definitions and references, and when a document
needs analysing it asks the transport, `lsp_command.brp`. For each request the
transport loads that root with the open documents as snapshots and the
embedded standard library, runs `analyze` and hands the files read and the
analysis or its diagnostics back as data. The server names library
locations by the loader's `library_relative_path`,
and answers content requests from the embedded library table.

The output is replaced atomically, as by
[`write_text`](standard_library/README.md#the-file-modules): a symlinked output
keeps the link, the mode is preserved, a hard link keeps the old contents, and
a device or FIFO is refused. The output's directory must be writable. If the
final directory flush fails the compiler reports "could not write", although
the output may already be new.

### Phases

1. **Lex** ([`lex`](src/common/syntax/lex.brp)) turns one module's bytes into tokens with
   byte spans. It extends the shared name table, minting one `NameId` per
   identifier spelling; identifier tokens carry only that id, and reserved
   words and punctuation become keyword and symbol tokens, so later phases
   never compare spellings. Layout becomes NEWLINE, INDENT and DEDENT tokens.
2. **Parse** ([`parse`](src/common/syntax/parse.brp)) builds each module's syntax, each
   node with its span; direct and UFCS calls stay distinct. It recognises
   contextual words such as `fixed` by the ids the name seed gives them.
   [`assemble.brp`](src/common/analysis/assemble.brp) seals the modules and name table
   into a sealed `ParsedProgram`, issues declaration ids once (functions,
   records, unions and owner-qualified variants) and fixes the module
   dependency order, rejecting import cycles.
3. **Load** ([`load`](src/common/analysis/load/load.brp)) reads the root, `_base.brp`, the
   prelude, `_library_prelude.brp` and every imported module once per logically normalized path
   (symlinks are not resolved), lexes and parses each, and publishes the
   `ParsedProgram` with the source inventory diagnostics render from.
   `load_program_with_sources(root_path, library, packages, sources, probe)` accepts frozen
   `SourceFile` contents for file-backed modules, including unsaved files.
   Paths use the same working directory and lexical normalization as loading;
   duplicate normalized paths and NUL-containing caller paths reject through
   `SourceLoadFailure`; `DuplicateSourcePath` reports the normalized path.
   Supplied contents are authoritative, including invalid or empty text. They
   apply to every file-backed module, including a `--library-root` directory
   library's modules and its foundation and prelude files; embedded library
   modules retain their embedded contents. Normalization is lexical and
   case-sensitive, so `A.brp` and `a.brp` are distinct keys even on a
   case-insensitive filesystem. A row for a path outside the root's directory,
   or for a module nothing imports, is accepted and unused.
4. **Namespace** ([`namespace`](src/common/analysis/namespace/namespace.brp)), the first step
   of checking, gives each module one frozen scope in dependency order: its
   declarations, its imports and its implicit source: the prelude for a user
   module, and `_library_prelude.brp`'s methods for a library module. A spelling
   denotes at most one entity per space: functions and constructors share the
   value space, types have their own, and an alias claims both.
   [`builtins.brp`](src/common/analysis/namespace/builtins.brp) validates the foundation and
   designates `Bool`, `Option` and `Result` by name and exact constructors.
5. **Check** ([`check`](src/common/analysis/check/check.brp)) validates every declaration,
   reachable or not, and publishes a `CheckedProgram` or a `CheckFailure`. It
   accepts declarations, constant annotations, signatures, traits and
   implementations, then constants and bodies, with expression-local
   inference; a constant's initializer is checked as a pure body. It checks
   every user body and every default a resource type
   inherits, and any other library body only when a constant, a
   structural-equality template or a checked body can reach it; a trait call
   on a type parameter reaches every implementation of that member. Every
   checked call carries its resolved target and complete
   substitution, every local read a function-owned `BindingId`, and every
   constructor its union and variant ids; matches are proved exhaustive.
   Every record and union declaration is published with whether it contains
   itself, records first.
   Operators become trait calls, Dict literals calls, and interpolation String
   concatenation. [`permission/solve.brp`](src/common/analysis/check/permission/solve.brp)
   (with sibling modules under `src/common/analysis/check/permission/`)
   enforces default-deny permissions, non-escalation, and placement rules over
   checked bodies before permission scopes are erased for specialization.
   [`render.brp`](src/common/analysis/check/render.brp) and
   [`permission/render.brp`](src/common/analysis/check/permission/render.brp)
   turn a failure into diagnostics.
6. **Specialize** ([`specialize`](src/common/codegen/specialize/specialize.brp)) expands the
   call graph reachable from `main` and from every user module's constant into
   concrete instances, one per
   declaration and complete list of type arguments, phantom ones included. Its
   `SpecializedProgram` holds those functions and the record, union and List
   layouts they need, children before parents. No type parameter or trait
   reaches later phases. It also decides representation from each type's own
   fields: an inline record, a record by value that owns one counted value, a
   counted record (one that contains itself or whose copy would acquire more
   than one counted value), a boxed union, or an inline union with or without
   owned children. Each reached constant gets one instance and its
   initializer one function instance. It computes the order in which
   evaluation computes them, dependencies first, and rejects a constant that
   depends on itself, through any read, call or held function ("constant `A`
   depends on itself").
7. **Lower** ([`lower`](src/common/codegen/lower/lower.brp)) publishes ordered value
   definitions with function-owned `ValueId`s, separate from the bindings that
   name them. Matches become selection graphs over typed places that enter one
   shared body per arm; bound matches and `if` become joins with typed carried
   values, and loops carry values through their headers. A loop or join hands
   out only the carried values that later code reads, which checking recorded
   ([`body_bindings`](src/common/analysis/check/body_bindings.brp)). A match with no test
   whose pattern binds nothing or only the scrutinee itself, as `_`, `(_, _)`,
   `Unit.Only` and any pattern on an erased union do, instead continues its
   block with that arm, so it costs what a plain binding does. A match on a
   tuple literal, as in `match (left, right):`, builds no tuple when its
   elements are distinct values: each element's value is a root of the
   selection and stands for that field's place, as in OCaml's
   `for_multiple_match`. A literal that names one value twice is built.
8. **Own** ([`own`](src/common/codegen/own/own.brp)) inserts reference counting: acquisitions,
   drops, borrows and transfers, each obligation named by an `OwnerId`. Every
   stored managed occurrence gets its own obligation, and an argument stays
   alive until the call's result owner exists. A managed parameter is owned
   when its value can reach an in-place update (`append`, `set`, `concat`,
   String `+`, `append_int`) or another owned parameter, or when its function
   rebuilds it: the parameter is a heap record or a union that contains
   itself, an arm of a match on it builds a value of its type, or a block
   reads one of its fields and then builds one, and owning it lets that value
   fill its cell (below). A call moves the caller's owner there at its last
   use. These labels change where a program copies, never what it computes.
   An obligation ends at its last use, where a move takes it or a drop ends
   it, except one that a loop iteration inherits but never reads, such as a
   field a `while` condition read: that one ends at the back edge. So an
   update (`append`, `set`, `concat`, `+`) reuses its operand when no later
   code can read the old value and no such owner still holds it; otherwise it
   copies. A record or tuple that is a heap object (one that holds more than
   one String, List, function or heap-stored value, or contains itself), and
   a lambda bound to a name, allocate each time they are built, with one
   exception. When an owner of such a record ends and the same block later
   builds a record of the same type, with no `break` or `continue` between,
   `own` pairs the two, as it pairs an owner of a union that contains itself
   with a later value of that union, of any variant: at run time the drop
   keeps the record's cell or the union's node if nothing else holds it, and
   the construction fills it. A constant read borrows the constant's static
   storage, which is never freed.
9. **Verify** ([`verify`](src/common/codegen/verify/verify.brp)) checks the ownership IR
   independently and alone produces a `VerifiedProgram`. It rejects dead or
   wrong owners, invalid borrows, undischarged obligations, calls that disagree
   with their callee's labels, malformed selection graphs, unbuilt tuples
   whose values do not stand for each field exactly once, and reused cells not
   filled exactly once later in the block that released them, and checks the
   entrypoint conventions. It never repairs the IR. Its proof that no layouts
   form a by-value cycle also yields the aggregate order, every record and
   union after the layouts it stores by value, which the `VerifiedProgram`
   carries. When the manifest declares a `restrict_to` ceiling, the ceiling check
   ([`policy`](src/common/codegen/verify/policy.brp)) then walks the verified
   program and rejects any reachable runtime operation outside it.
10. **Evaluate** ([`evaluate`](src/common/codegen/evaluate/evaluate.brp)) computes
   each constant once, in the dependency order specialization proved, by
   running its initializer's verified ownership IR. Each primitive calls the
   compiler's own operation of the same label, so a constant holds what the
   same code computes at run time. It applies the language's limits on
   operations, elements and depth, rejects a value that holds a capturing
   closure, and alone produces the `ConstantTable` that emission writes as
   static data.
11. **Emit** ([`emit`](src/common/codegen/emit/emit.brp)) projects the verified program to C
   without repeating any check; retains and releases are exactly the explicit
   operations, and record and union definitions follow the verified aggregate
   order. Each constant's value becomes static data.

### C conventions

- Functions are `blorp_f_N`, one per instance. Each definition is preceded by
  a comment naming its source, `/* module.function */`,
  `/* module.function lambda */` or `/* equality for Type */`, so profiles read
  directly. Instances of a generic function share the label.
- `Int` is `int64_t`, with `INT64_C` literals and `INT64_MIN` for the minimum.
  `Void` is a zero `uint8_t`. A union of bare variants is a C enum; any other
  union is a struct of an enum tag and a C union of one field struct per
  variant with fields. Inline and by-value records are structs passed by
  value; counted records, Lists and Strings are counted heap objects.
- A String literal is a function-local writable static String
  (`BLORP_STATIC_STRING`), read as its address. Its bytes are a C string
  literal, in which a quote, a backslash and a question mark are escaped, the
  last so that no trigraph forms, and any byte outside printable ASCII is a
  three-digit octal escape. A text over C's 4,095-character limit for a literal
  is a list of decimal bytes instead. Its count starts at a base with the top
  bit set; without memory diagnostics nothing writes it again, since retain
  and release skip a String whose count is at or above it. With them, a read
  retains, and a counter of static objects off their bases lets a strict leak
  check require each to be back at its base at exit.
- A constant is a `static const` C value named `blorp_k_N`, which a read
  copies. A String, a nonempty List (`BLORP_STATIC_LIST`), a counted record or
  a boxed union in it is a writable static object at a base count, linked by
  its address, and an empty List is its layout's `[]` root. A read borrows the
  value, so nothing counts it until an owning use acquires it.
- Floating-point contraction is off (`#pragma STDC FP_CONTRACT OFF` for Clang,
  GCC's `fp-contract=off` pragma), so each operation rounds separately.
- The function bodies, and only they, sit between `#pragma GCC diagnostic`
  lines that turn off the C compiler's unused-variable, unused-parameter and
  unused-label warnings, since a body leaves some locals and parameters unread
  and a loop leaves a label unused when nothing recurs or breaks, so a label no
  jump reaches is not an error there either. The runtime, the constants and the wrapper stay checked.
- A wrapper calls the entrypoint as `int main(void)` or
  `int main(int argc,char **argv)` and exits through `blorp_program_finish`.
- Runtime helpers are emitted only when used, and the C has no indentation. A
  Blorp function's definition is a line for its signature, a line for each
  operation, each selection node and arm, and each loop's `break` label, and a
  line for its closing brace; its prototype is a line of its own. A guard
  walker, a job, an adapter and a runtime helper are one line each.

## Measuring

Generated C has two modes. By default (`-DBLORP_MEMORY_DIAGNOSTICS=0`)
allocation is plain `malloc` and `free`; with `-DBLORP_MEMORY_DIAGNOSTICS=1`,
as `make -C blorp test` builds the compiler, the runtime counts every
allocation and release.

### What a program costs to build

```sh
blorp/scripts/compile-report INPUT.brp [--compiler PATH] [--library-root DIRECTORY] [--cc PATH]
                             [--rounds N] [--top N] [--output DIRECTORY] [-- CC_ARGUMENT ...]
```

[`compile-report`](scripts/compile-report) (Python 3) answers where the wait
for one program goes. It compiles the program to C, links that C at `-O0`
as `blorp run` does and at `-O2` as `blorp run --release` does, and prints
the fastest of `--rounds` runs of each step, with the compile's retired
instructions where the host counts them. It then charges every byte of the
C to the module whose function it is in, by the `/* module.function */`
label on each emitted function. The C before the first label is the runtime,
the type declarations and the helpers generated for them; no label divides
it, so it is one row. The equality functions and debug formats the compiler
derives belong to no module and share another. A label names a module by
its file's name alone, so two files of one name in different folders share
a row, and a derived constructor, labelled `Union.Variant`, is listed under
its union's name. Times are wall-clock and move with the host's load;
compare instructions and bytes between runs. A program whose link needs
more than `blorp run`'s base flags (TLS or audio) takes them after `--`. It
does not time the phases inside the compile: `blorp compile --timings` does,
printing the milliseconds of loading and of each phase
([docs/README.md](../docs/README.md)).

### Where the tests' time goes

`blorp test --timings` lists each test of a directory with the time it took, the
slowest first, and then the directory's load, compile, link and run
([docs/README.md](../docs/README.md)). The test driver, which `make -C blorp test`
and its narrower targets run, always prints a timings line and the three slowest
tests for each of its programs. A program that fails to compile or link prints none:

```text
  timings test/test_test [unit]: compile 2210.004 ms, link 9120.113 ms, run 311.870 ms
  slowest test/test_test/directory_end.test.brp:60:1 "a report lists the tests" 0.212 ms
```

A component program has all three steps on one line. An end-to-end program is built
once, with a `compile` and `link` line, and each shard that runs it adds a `run`
line; its `link` is short when the binary cache already holds the program, and
the shards' `run` lines carry the same name. `grep timings` on a gate log lists
every program's steps. Times are wall-clock and move with the host's load.

### Leak check

```sh
blorp/build/blorp compile program.brp --library-root blorp/standard_library -o program.c
clang -std=c11 -O0 -fstack-clash-protection -DBLORP_MEMORY_DIAGNOSTICS=1 -fsanitize=address,undefined program.c -o program -lm -lpthread
BLORP_LEAK_CHECK=strict ./program
```

On macOS, write `-fstack-check` for `-fstack-clash-protection`: Apple's clang
probes the stack by default, but not under `-fsanitize=address` unless asked.

With `BLORP_LEAK_CHECK=strict`, a diagnostic build prints two lines to stderr
as it exits, `blorp: leak check: N allocs, N releases, N leaked, N bytes` and
then `blorp: peak heap: N bytes`, and exits with status 99 unless allocations
and releases balance and nothing is live. `BLORP_LEAK_CHECK=quiet`, which
`blorp test` sets, makes the same check with the same status, but prints nothing
when everything balances. Any other value of `BLORP_LEAK_CHECK` is an error. Immortal objects are checked too: every
static object, a String literal or a constant's String, List, record or union,
must be back at its base reference count (else
`blorp: leak check: unbalanced static objects: N`), and the shared empty List
must have no owners left (else
`blorp: leak check: unbalanced empty list owners: N`).

The peak heap is the most bytes the program had requested and not yet
released at any one time, counted at each allocation and resize. It leaves out
the runtime's header and the allocator's rounding, which differ between
platforms and C libraries, so it depends only on what the program allocates
and repeats exactly from run to run for a program that runs no tasks at
once. Each thread counts on its own, so that threads allocating at once do
not wait for one another, and adds its bytes to a shared total once they
move by more than 1 MiB. So with one thread allocating the peak is exact,
and with n threads it is within (n − 1) MiB of the true peak, above or below,
and varies from run to run. n counts every thread that has allocated: tasks
on the pool, and the helper threads that run a fiber program's blocking
calls, such as file reads, including helpers that have since ended. Memory ceilings are set on it, not on the
process's peak memory footprint, which varies by a few percent between runs.

### Allocation sites

```sh
clang -O0 -g -fno-omit-frame-pointer -DBLORP_MEMORY_DIAGNOSTICS=1 program.c -o program -lm -lpthread
BLORP_ALLOCATION_SITES=sites.txt BLORP_LEAK_CHECK=strict ./program ...
blorp/scripts/allocation-sites sites.txt program [program.c] [--top N]
```

With `BLORP_ALLOCATION_SITES=REPORT`, a diagnostic build records a 16-frame
`backtrace()` for every allocation and resize, keyed by stack, and writes the
table to `REPORT` at exit, with or without the leak check. Each line is
`count bytes resizes resized_bytes frame...`, most frequent first, with frames
innermost first as offsets from the executable's load base. An unwritable path
exits 1 at start. The variable needs `<execinfo.h>` and an image-base API
(macOS, and Linux with glibc) and is rejected elsewhere.

[`allocation-sites`](scripts/allocation-sites) (Python 3, with `atos` on
macOS or `addr2line` on Linux) symbolizes the report afterwards, since static
functions are not in the dynamic symbol table. It charges each stack to its
first `blorp_f_N` frame and prints the top sites by count, and by site and
immediate helper (the runtime function called, or `(direct)` for the
allocator). Given the C file it shows each site's `/* module.function */`
label. Recording stacks is slow, so use it for attribution, not timing. Keep
frame pointers, which macOS `backtrace()` follows; inlining merges helpers
into callers.

### Self-compile cost

```sh
blorp/scripts/self-compile-cost BASE CANDIDATE [--rounds N] [--optimize LEVEL] [--output DIR]
                                [--fixed-input base|candidate] [--stage2]
```

Compares two git revisions' cost compiling Blorp. It builds each from the
pinned seed in a detached worktree (normal and `-DBLORP_MEMORY_DIAGNOSTICS=1`
binaries at `--optimize`, default `-O2`). For two workloads, the base's
source compiled by both compilers (so only the compiler differs) and each
revision's own source, it prints strict-leak-check allocations (a leak fails
the run) and peak heap, and the median retired instructions of `--rounds`
(default 11) alternating runs from `/usr/bin/time -l` or `perf stat`. It also
says whether both compilers emit identical C for the fixed input. With
`--fixed-input candidate` the fixed input is the candidate's source instead,
for a candidate that rejects the base's, such as one that removes a builtin
label the base's library still uses; the columns and the sign of each change
still read from base to candidate, and the identity line names that input. A
compiler's own runtime comes from the pinned seed, so the peak heap reads
`missing`, with a note, for a revision whose seed predates the peak heap line.

Every compiler above is linked from C the pinned seed emitted, so a change to
what the compiler emits (runtime fragments, ownership, code generation) does
not reach the compiler being measured. `--stage2` adds a stage-2 workload for
such a change. Each side's compiler compiles the fixed input, that C is linked
at `--optimize`, normally and with `-DBLORP_MEMORY_DIAGNOSTICS=1`, and the
resulting compilers are measured on the fixed input like the others, with a
`stage-2 fixed-input C` identity line and `stage 2` table rows. It costs two
more links per side and a whole extra workload, one strict run and `--rounds`
timed compiles per side; its C comes free from the fixed-input runs. Compare a
figure only within its row: the stage-2 peak heap differs from stage 1's by a
few bytes, because `argv[0]` is longer. Without the flag the output is
unchanged.

Each run has its own directory,
`blorp/build/self-compile-cost/<base>-<candidate>/run-<random>/`, so
concurrent runs, of one pair or of several, do not touch each other's
worktrees or binaries. Raw samples stay under `--output`, by default that
directory; the run prints which before it builds. Concurrent runs need
different `--output` directories. Nothing deletes old samples (a run keeps
about 240 MB, or about 380 MB with `--stage2`, mostly emitted C), so delete
the `run-*` directories you no longer need. A run removes its worktrees when it ends; after a killed one,
`git worktree remove --force` those left in its directory.

### Instructions by function

```sh
blorp/scripts/instruction-profile BASE CANDIDATE [--top N] [--optimize FLAGS] [--output DIR]
                                  [--fixed-input base|candidate]
```

[`instruction-profile`](scripts/instruction-profile) says where a change's
fixed-input instructions go, when `self-compile-cost` shows how many. It
builds both revisions from the pinned Linux seed in one Docker container, with
no network, and runs each compiler on the fixed input under
`valgrind --tool=cachegrind --cache-sim=no`. That counts every retired
instruction exactly, so one run per side is enough and the differences have no
sampling noise. It prints the total and whether the emitted C is identical,
then the `--top` functions (default 30) whose instructions rose and fell most,
and the change by module. Each Blorp function is named by the label emit
writes on it (`module.function`, `module.function lambda` or
`equality for Type`). Record and union helpers are numbered by type, which the
C does not name, so they are counted by kind (`blorp_record_dup_N`), and a rise
in one does not say which functions call it more; callgrind with
`--separate-callers=1`, on compilers built from the kept C, does. Inlined functions
count in their callers; `--optimize "-O2 -fno-inline"` keeps them apart.

The container's image, `blorp-profile`, is the CI image of the base's
`scripts/ci-image/Dockerfile` plus valgrind. Building it once downloads
valgrind and Ubuntu's package lists. Seeds come from the seed store
`scripts/ci` uses. The counts are of a Linux build, so they attribute a macOS
`self-compile-cost` change rather than reproduce it. A run takes several
minutes. Its directory, `blorp/build/instruction-profile/<base>-<candidate>/run-<random>/`
unless `--output` names one, keeps `report.txt`, every function's counts in
`functions.tsv`, the cachegrind output, the build logs and both generated
compilers' C.

### Self-compile attribution

```sh
blorp/scripts/attribution/run [--output DIRECTORY] [--stage STAGE]... [--top N]
```

[`attribution/run`](scripts/attribution/run) measures the compiler compiling
itself (macOS and Apple Clang; several minutes). It reports List and String
update copies by Blorp function and C statement, atomic reference-count
operations by kind and source, allocations by kind and site, a `sample`
profile of an `-O2` self-compile, and the cycles that plain counts save over
atomic ones. Its stages are `build`, `markers`, `copies`, `rc`, `allocations`,
`profile`, `timing` and `report`, which `--help` describes. Raw data and the
markdown tables go to the ignored `build/attribution/`.

The `markers` stage builds a compiler from a scratch copy of `src` whose
`emit.brp` is patched to mark each reference-count operation with its source;
the `copies` and `rc` stages rewrite the generated C. The emit patcher replaces
the two functions that emit ownership operations, keeping the signatures it
finds, and reads each owner's kind from the blocks that `own` publishes, so
changes to how emit writes C leave it working. Renaming those functions, or a
change to the ownership IR or to the runtime helpers' C shapes, can still
break a patcher, and no gate runs them. A patcher that no longer fits stops its
stage and says what it expected; update it in
[`patch_emit_markers.py`](scripts/attribution/patch_emit_markers.py) or the
instrumenter.

## Bootstrap

`make -C blorp` builds the compiler with a pinned seed: an earlier compiler,
published as a release. [`bootstrap.env`](bootstrap.env) names the release
tag, its source commit and a SHA-256 digest for each native target (macOS
ARM64, Linux x64 and Linux ARM64).
[`scripts/blorp-compiler-bootstrap`](../scripts/blorp-compiler-bootstrap)
takes the seed for this machine from its cache, or downloads it when the
cache lacks it, verifies the digest and runs
it on `blorp/src/main.brp` to produce `blorp/build/blorp.c`, which `make`
links. The compiler's own source can use only what the seed supports.

The embedded standard library is a generated module,
`blorp/build/generated/embedded_library.brp`, which `src/common/analysis/load/load.brp`
imports. The seed builds [`scripts/embed_library.brp`](scripts/embed_library.brp),
and `make -C blorp compiler` runs it whenever a library file, a library folder
or the generator changes. It embeds every non-test `.brp` file under the
library at any depth (skipping sibling `*.test.brp` files), named by its path
below the root, such as `files/read.brp`. Anything that
compiles `src/main.brp` directly (a benchmark recipe, a seed build) must run
`make -C blorp build/generated/embedded_library.brp build/generated/build_stamp.brp`
first. The second module, which `src/main.brp` imports, holds what
`blorp version` adds to `0.0.1.dev`. `make` writes it with nothing to add, so
that a commit that leaves the compiler's source alone leaves its C alone too;
a release's build ([`scripts/blorp-seed-build`](../scripts/blorp-seed-build))
writes its commit's date and hash there. The generated files are not formatted, and the repository formatting
gate does not walk `blorp/build`; format the files you changed rather than
running `blorp format blorp`. The gate's roots are `blorp/scripts`, `blorp/src`,
`blorp/standard_library`, `blorp/test` and `packages`.

`scripts/blorp-fixpoint --prove` checks that the compiler reproduces itself:
the seed builds A, A builds B and B builds C. B and C must emit identical C,
and A and B must agree on every fixture. After each push to main, the
after-landing workflow checks that B reproduces its C on every target, and
publishes the seeds when every job passes; `scripts/blorp-seed-qualify`
also runs A and B on every fixture and the components and the e2e selection
under B. [AGENTS.md](AGENTS.md) says when a change runs which.
Artifacts stay under `blorp/build/fixpoint/`.

A seed rotation moves the pin forward. Once the after-landing workflow has
published a release with every target's seed, one change updates the tag, source
commit and all three digests in `bootstrap.env` together, after the gates
[AGENTS.md](AGENTS.md) names for a pin change pass against the new pin.
[scripts/README.md](../scripts/README.md#rotating-the-seed-pin)
describes the resolver, its cache and the rotation in full.
