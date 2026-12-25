# Blorp

Read the repository's parent [AGENTS.md](../AGENTS.md) in full, then this
file; both apply. [docs/README.md](../docs/README.md) defines the supported
language and owns runnable commands; [grammar.ebnf](grammar.ebnf) is its
grammar, and [README.md](README.md) describes the compiler's architecture,
measurement tools and bootstrap.

## Scope

The pinned Blorp seed builds the current compiler. All active Blorp tests
are self-hosted, and every test file is selected and run. Compiler source
stays within the eventual bootstrap subset: no concurrency, parallelism, tensors
or dimension types, debug blocks, numeric widths other than Int64, UInt8, Int32,
Float64 and Float32, doctests, channels or FFI. Tuples and static traits are supported by
the current seed; their use in compiler implementation remains bounded by each
reviewed task. A compiler module may declare a `builtin(...)` body to call a
primitive no library function exposes, as `evaluate` does to delegate each
operation: checking verifies its label and signature, so a renamed primitive
fails loudly, but the seed must host the label, so a new primitive reaches
compiler source only after a seed rotation (`docs/CTFE_PLAN.md`, "Changing a
primitive"). Compiler source writes arithmetic, ordering and equality with
their operators; String `+` calls Addable. Other operations use concrete
functions such as `concat`, and pattern matching. Boolean logic calls the
`and`, `or` and `not` functions of the `bool` library module.

Each increment starts from a small executable fixture and its expected
behavior, including rejections. Define only the grammar and rules that
example needs. Migrate one complete producer-to-consumer path at a time and
remove the replaced representation in the same change.

## Principles

These govern design and review. A change that breaks one is incomplete.

1. **Establish each fact once, at the right stage, and never recompute it.**
   The earliest phase with the information produces the fact, validates it
   and publishes it immutably in that phase's sealed product, with one
   authority per fact. Consumers read it: they do not repeat name
   resolution, rejoin a signature, or recheck established arity, purity or
   types. Transient facts may be discarded after validation. A change to a
   fact's representation names its producer, owner, lifetime and consumers.
2. **Keep the model small, and do not encode the same fact twice.**
   Use a variant or an identity type when cases carry different data or when
   two fields could otherwise disagree. Two empty tags used only as a
   switch are usually a `Bool` whose field name is the concept. Prefer
   construction-time checks over parallel lists and optional fields with
   hidden coupling, but do not add a type, helper or layer beyond what the
   current example needs; single-use indirection counts against a design.
3. **Keep code readable and structure discoverable.** Module and type names
   state their phase and concept, so a reader finds where a fact lives
   without searching. Each concept has one home; public surfaces are as
   narrow as their users; functions follow
   [CODE_STYLE](../docs/CODE_STYLE.md).
4. **Carry meaning in types and identities, never in spellings.** After
   parsing and interning, do not recover semantics from names, prefixes,
   sigils or source positions; spelling lookup is for diagnostics and external
   names. Keep spelling, binding, declaration and layout identities
   distinct; equal raw ids from different authorities prove nothing.
5. **Phases flow one way through sealed products.** Each phase consumes its
   predecessor's published product and publishes its own; no module depends
   on a later phase. Frozen namespace facts, accepted semantic facts and
   body-local inference state are separate products, not one bag of
   optional authorities. After loading, the whole pipeline, including
   diagnostic rendering, is pure: the shell owns filesystem, environment,
   clock, process and printing; loading publishes the complete parsed
   program and source inventory; reports and measurements return as data.
6. **Do no needless work.** This is not optimization: avoid repeated scans,
   per-byte allocation, copying a growing collection per step, and
   rebuilding what a phase already published. Build locally, freeze once and
   borrow downstream. Add a table or cache only for a measured repeated
   query, with its complete key, lifetime and cost measured against the
   simpler alternative. A wrapper union or record can still allocate;
   check generated C before spreading a carrier. Never special-case code
   to move a counter, and never distort a sound model to avoid an
   unmeasured host-compiler cost.
7. **Reject errors at the earliest phase that can detect them,** in the
   phase that owns the rule, with exact message, help and span.

## Get approval before adding mechanisms or implicit behavior

A request for tests, robustness or a foundation does not authorize extra
infrastructure. Get explicit user approval before adding, beyond the agreed
design:

- another framework, pipeline layer, registry, cache, controller or parallel
  implementation path;
- test execution that bypasses a fixture's normal entrypoint, rewrites
  emitted code, calls generated internal symbols, or adds an assertion
  program in another language;
- hidden inputs, automatic fallback or repair, environment-dependent
  semantics, or conventions a consumer must infer instead of receiving as
  typed data or configuration.

When asking, give a concrete example of the need, the simpler direct option,
and the mechanism's scope, cost and validation. Approval covers that
mechanism only; existing explicit authorization still counts. Local helpers, direct phase tests and routine changes within
the approved design need no further approval. If no approved mechanism meets
a requirement, report the limitation instead of adding one.

## Validation

Commands, from the repository root:

```bash
make -C blorp compiler                  # build the compiler from the pinned seed
make -C blorp test                      # components and native e2e
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<paths>   # one suite
make -C blorp test-target-e2e TARGET_E2E_SUITES=<names or paths>          # chosen e2e suites
make -C blorp test-runtime-tsan         # threaded runtime suites under ThreadSanitizer (Clang; CI's Linux x64 job)
make -C blorp test-runtime-tsan TARGET_TSAN_SOURCES=<paths>               # chosen ThreadSanitizer suites
scripts/blorp-fixpoint --prove          # A builds B, B builds C; B == C, A and B agree on fixtures
bash blorp/test/test_bootstrap/test_bootstrap.sh   # bootstrap resolver and Makefile recipes
bash benchmarks/bench.sh <name>           # cross-language speed table (see benchmarks/README.md)
```

Run `blorp/build/blorp format <files>`, which `make -C blorp compiler` builds,
on the `.brp` files you changed before committing them; the landing's format
check, `make -C blorp format-check`, fails on any unformatted file.
Do not run `blorp format blorp`: it would rewrite the generated, unformatted
`blorp/build/generated/embedded_library.brp`.

The compiler embeds the standard library through that generated module, which
`make -C blorp compiler` and `test-compiler` build first. A compile of
`blorp/src/main.brp` by anything else (a seed command, a benchmark recipe)
needs `make -C blorp build/generated/embedded_library.brp` beforehand. Tests
and the build pass `--library-root blorp/standard_library`, so they test the
library on disk; the freshness test fails when the module is stale.
With `BLORP_LINK_CACHE` and `BLORP_LINK_TOOLCHAIN` in the environment, the
test compiler's and the driver's C builds reuse a binary that the same command
built from the same C (`scripts/cached-link`). `scripts/ci` sets them in its
test lanes; a build here leaves them unset and compiles every time.

**Tests.** Compiler tests are Blorp test files, not a test `main` or Python.
There are two sanctioned shell tests.
[test/test_bootstrap/test_bootstrap.sh](test/test_bootstrap/test_bootstrap.sh) tests the
download, verify and cache failure modes of `scripts/blorp-compiler-bootstrap`
and the Makefile recipes with fixture releases, which is shell tooling tested
in shell. CI runs it after `make -C blorp test`; porting it to a Blorp
program is a separate change.
[test/test_scripts/test_ci_status.sh](test/test_scripts/test_ci_status.sh)
starts `scripts/ci` against a fake Docker and tests what `scripts/ci status`
lists. The CI image has no `git`, which it needs, so it runs here.
Standard library unit tests live as sibling `*.test.brp` files alongside the
modules they test under [standard_library/](standard_library/) (for example
`standard_library/json.test.brp` and `standard_library/network/http.test.brp`);
compiler-assisted library audits and type-checker suites remain under
`test/test_standard_library/` for now. Remaining compiler and tooling suites live
in [test/](test/) mirroring `src/`, while migrating incrementally toward sibling
`*.test.brp` files: a test of `src/<a>/<b>/<name>.brp` is in
`test/test_<a>/test_<b>/`, in a `test_<name>/` subfolder when the module has many
suites (`src/common/syntax/lex.brp` is tested in
`test/test_common/test_syntax/test_lex/`). `src/main.brp` is tested in
`test/test_main/`, with the `blorp` command as a user runs it; `blorp compile`
end to end is `test/test_compile/`, `src/format/` is `test/test_format/`, and
`test/test_lsp/` tests `src/lsp/`. Other subjects outside `src/` get folders
under `test/`: `test_scripts/` tests `scripts/`, `test_driver/` tests the test
driver, `test_bootstrap/` tests the bootstrap resolver and `test_grammar/` tests
the EBNF. [test/test_layout/](test/test_layout/) enforces which production
directory under `src/` may import which, and fails for a non-test `.brp` file
under `src/` that no layer owns (sibling `*.test.brp` files cannot be imported
by production code). Code that is not a test lives in a folder without the
`test_` prefix: [test/driver/](test/driver/) is the test driver and
[test/support/](test/support/) holds the helper modules several test folders
share. A helper used by one folder lives in that folder.
A component suite is a test file, `NAME.test.brp` with `test` and `assert`
([README](../docs/README.md#tests)), listed in `COMPONENT_SOURCES`. The driver runs each program with
`--blorp-test REPORT 0 verbose`, so a crash or timeout names the test that was
running.
`make -C blorp test` builds the test compiler, `blorp/build/blorp-test`
(memory diagnostics on), runs the explicit component selection
(`COMPONENT_SOURCES` in [test/driver/driver.brp](test/driver/driver.brp))
through its test files, and runs the self-hosted native
e2e selection. `test-target-components` runs that selection
with the already-built test compiler, which `make -C blorp compiler` or
`test-compiler` links; `TARGET_COMPONENT_SOURCES=<paths>` makes it run
exactly those suites instead. Every `*.test.brp` file under
`blorp/standard_library/`, `blorp/src/`, `blorp/packages/`, `blorp/scripts/`
and `blorp/test/`, outside `fixtures` folders and hidden directories, is
selected: a full run fails before it builds anything, naming each file that
none of the driver's source lists (`COMPONENT_SOURCES`, `PLATFORM_SUITES`,
`LANGUAGE_SUITES`, `TSAN_SOURCES`) names. Add a new suite to its list, or
delete it.
Rejections check exact message, help and span. Embedded programs use aligned
multiline strings with exact contents; keep quoted escapes where they make
the bytes clearer, such as CRLF or malformed indentation. Using multiline
literals in tests does not add them to the pilot's input grammar.

**End-to-end.** The cases are in [test/test_compile/](test/test_compile/), with
programs in [test/test_compile/fixtures/](test/test_compile/fixtures/), and the
driver that runs them is [test/driver/driver.brp](test/driver/driver.brp); the
runner API the cases share (`Program`, `verify_program` and the rest) is
[test/driver/harness.brp](test/driver/harness.brp), which holds no case.
`make -C blorp test-e2e` runs the native cases and process-runtime checks in two
groups, each an explicit list in the driver: `test-e2e-platform`, the suites whose
results can differ by platform or C compiler (the runtime's C, the natives that call
the OS and the programs that use them), and `test-e2e-language`, the language
fixtures. Each suite is an ordinary `.test.brp` file (using `test`, `assert`,
`testing.skip`, [test/driver/e2e.brp](test/driver/e2e.brp), and
[probe_cache.brp](test/test_common/test_codegen/test_runtime/probe_cache.brp))
listed in `PLATFORM_SUITES`, `LANGUAGE_SUITES`, or `TSAN_SOURCES`, with shard
strategy `ByCase` (`--shard`) or `ByFile` (`--shard-files`). A check that needs
the compiler, the C compiler or the work directory runs through
`check_in_context` in `test/driver/e2e.brp`, whose `check_program`,
`check_rejection` and `check_unpublished*` are built on it.
`make -C blorp test-target-e2e TARGET_E2E_SUITES="wav toml"` runs only those
suites: a suite of `blorp/test/test_compile/` by name, or any suite in
`PLATFORM_SUITES` or `LANGUAGE_SUITES` by its path, runtime suites included.
`make -C blorp test-runtime-tsan TARGET_TSAN_SOURCES=<paths>` runs only the
ThreadSanitizer suites at the given paths. Like `test-target-components`, both use
the already-built test compiler. Make runs
`prepare-e2e` once per group before starting `TEST_SHARDS` drivers (4 by default; `TEST_SHARDS=1` runs one) to
validate the fixture binary cache and pre-build the group's
`--test-suite` binaries once ([TEST_SPEED_PLAN.md](../docs/TEST_SPEED_PLAN.md), T4a).
Each shard then
runs its slice of the pre-built `--test-suite` binaries with explicit
`BLORP_E2E_*` environment variables.
The shards share the binary cache, so a program's name must be unique in its run,
which `build_program` checks.
The driver's approved orchestration entry is an ordinary `main(args)` that
runs the `--test-suite` binaries and the component programs. Make builds it once
per invocation with the compiler under test and passes a mode (`components`,
`prepare-e2e`, `e2e-platform`, `e2e-language`, `e2e-selected` or
`runtime-tsan`), the shard or group, the exact compiler and C compiler paths, the C
compiler's stack-probing flag (`STACK_PROBE_FLAG`), link libraries where needed,
and for `e2e-selected` the suite names as argv; the driver makes its own e2e work
directory with `files/temporary_directory`'s `with_temporary_directory`. This
narrow entry exception does not authorize alternate fixture mains or assertion
frameworks.
Port bounded suites incrementally through ordinary test files and real fixture
mains. Existing fixture parity checks compare compiler outputs only;
they do not establish native execution. Keep artifacts under ignored `build/`.

**The direct C exception.** Unit tests of target runtime helpers under
`test/test_common/test_codegen/test_runtime/` may be C, compiled and run by a
`.test.brp` suite. This includes String and generated concrete aggregate
helpers for supported records, unions and collections, as explicitly approved
on 2026-10-13. Tests use the same pure
production runtime/emission fragments as normal compilation and test-local
allocator wrappers that delegate to actual allocation/free. Observe allocation
occurrences independently; never dereference freed objects. Tests may also
rename system calls around the included runtime text, with wrappers that
record each call and pass it through, return an injected failure, or act
once before passing it through: a stall or a flush of the input queue, to
make one interleaving deterministic (Keith, 2026-11-28). This permits
runtime-helper tests, not calls to generated language functions or a language
fixture's alternate main, and authorizes no production tracing.

**Memory management.** Each memory increment adds granular unit tests at
every affected phase boundary, including intermediate analyses, plus
separate runtime tests, without weakening production APIs for tests. Test
ownership insertion and independent verification separately, including
malformed ownership IR the verifier must reject. Test each invariant in a
named test with small typed inputs and observable outputs;
phase tests do not run the whole compiler. End-to-end success,
sanitizers, balanced counts and coverage do not replace them.

**Oracles and evidence.**

- Prove each regression test's oracle by breaking the protected behavior and
  watching it fail. Require exact outcomes, not "some error". Use an
  independent native check for values exit status cannot represent, and
  readiness handshakes rather than sleeps.
- When an increment adds accumulating nesting, add a moderately sized stress
  case, compile it with supported C toolchains at default limits, and
  record emitted nesting depth. Readable C is not a goal.
- Inventory claims cover every supported declaration form and report
  unsupported syntax; an empty inventory proves nothing.
- Reduce a failure to a small reproduction before blaming the phase where it
  surfaced, and report host-compiler defects explicitly.

**Costs.** E2e tests own their compile allocation ceilings;
change a ceiling only with measured evidence stated in its commit message, and
do not special-case code for a small allocation change. Every cost claim follows
the parent's measurement rules: matched, serial baseline and candidate runs
against one frozen baseline, covering the targeted boundary
and the whole compilation, with source, binary, flags, inputs and output
identity. The full record goes in the owning plan and raw samples under
`build/`; the commit message carries only the headline numbers.
`blorp/scripts/self-compile-cost` measures the whole compilation. Its
fixed-input row, where both compilers compile the base's source (the
candidate's, with `--fixed-input candidate`, when the candidate rejects the
base's), is the row self-compile ceilings bind; the own-source row grows with
the source itself and is reported, not held. A change to what the compiler
emits (runtime fragments, ownership, code generation) also reports the
`--stage2` rows, which the other rows cannot show; they are reported, not held,
unless the owning plan sets a ceiling on them. Measure once per landing, on the
final commit, with `--rounds 3`: allocations and peak heap are deterministic,
and the rounds only steady the instruction median. Use `--rounds 5` when an
instruction result lands within 0.05% of its ceiling. A data-model refactor
commit inside a multi-commit landing is also measured against its own parent.
Check an artifact's inputs and toolchain before reusing it, and run cheap
publication checks early. Until self-compilation works, label owned-input
measurements as proxies and say what they omit.

**Which gates a change runs.** This paragraph is the one statement of the rule;
other documents point here.

- Before review, a change under `blorp/` runs the suites that own it.
  `make -C blorp test` is not required: the landing's before-landing jobs
  run the format check, the components and the platform e2e here, and the
  language fixtures run only on Linux, after landing, so a fixture that
  fails only on macOS is not caught before landing.
- `scripts/land` runs the CI jobs around every landing (`docs/CI_PLAN.md`, C3 to
  C5). Before it lands a commit, it runs the before-landing jobs: natively
  here, the format check, the components and the platform e2e; and
  `scripts/ci --host mac-studio`, the two arm64 lanes without the language
  fixtures, and the ThreadSanitizer suites. After landing, it starts
  `scripts/ci --after` on mac-studio, which runs only what before-landing
  skipped: `test-e2e-language` on both arm64 lanes, full `make test` on
  `linux-amd64-gcc`, and `bootstrap` (without re-running `tsan` or the seed
  jobs). A failed after-landing run stops the next landing until its fix
  lands with `--fixes`. The records are the evidence: `build/land/` and
  `build/ci/` in the landing's worktree, and `scripts/land status` for
  mac-studio's. That lists every run mac-studio is doing, a landing's
  before-landing run included, so run it before a timed measurement there to
  see whether the host is busy. `scripts/ci` runs any of the jobs by hand,
  here or with `--host mac-studio`. While mac-studio is unreachable,
  landings run the before-landing jobs here and push by hand, and the
  after-landing jobs run on GitHub (`docs/CI_PLAN.md`, L6a).
- After each push to main, `.github/workflows/after-landing.yml` builds
  every target's seed with `scripts/blorp-seed-build`, whose B must emit the
  C it was linked from, and when every job has passed it publishes the
  release `blorp-seed-<commit12>` on GitHub (`docs/CI_PLAN.md`, L6b). A
  change to `scripts/blorp-seed-build` runs both its parts here
  (`scripts/blorp-seed-build c`, then `b`).
- The suites under compiler B are `scripts/blorp-seed-qualify`'s steps,
  after the same build, run on demand by `scripts/land release [COMMIT]`
  (`scripts/ci --release`) on both Linux targets: A and B agree on every
  fixture, and the components and native e2e pass under B, then the release
  goes into mac-studio's `~/blorp-releases/`. Whether it stays once
  mac-studio is back is Keith's decision (L6b).
- `scripts/blorp-fixpoint --prove` runs to debug a failed seed job. A seed
  rotation changes `bootstrap.env` to a release that `after-landing.yml`
  published, so it runs all of these gates against the new pin
  (`scripts/README.md`, "Rotating the seed pin").
- `bash blorp/test/test_bootstrap/test_bootstrap.sh` runs when the change
  touches `scripts/blorp-compiler-bootstrap`, `blorp/Makefile` or
  `blorp/bootstrap.env`. `bash blorp/test/test_scripts/test_ci_status.sh` runs
  when it touches what `scripts/ci status` lists or what `scripts/land` reads
  from it.
- `blorp/scripts/tls-suites/run` judges the client's TLS with four public suites,
  after a change to it and before a release. They are downloads, so they run
  by hand ([its README](scripts/tls-suites/README.md)).
- A docs-only change needs link and path checks and `git diff --check`, not a
  compiled gate.

While iterating, the implementer runs the narrow suites that own the change,
and their logs are the evidence that review cites. Code review applies to
every change, and the reviewer checks that evidence. A test-runner runs the
owning suites only when they have not run on the final commit: the logs are
missing or incomplete, or the code changed after they ran. `scripts/land`
runs the before-landing jobs on every attempt, after any rebase, so a landing
re-runs nothing by hand when main moves.

Archiving a chat can also archive its managed worktrees. Git snapshots exclude
ignored build evidence. Before archiving, preserve and verify every artifact
still borrowed by another task in the main checkout's ignored evidence directory.
