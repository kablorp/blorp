# Blorp

Read the repository's parent [AGENTS.md](../AGENTS.md) first; both apply.
[`docs/README.md`](../docs/README.md) defines the supported language and CLI
commands, [`grammar.ebnf`](grammar.ebnf) is the formal grammar, and
[`README.md`](README.md) describes the compiler's architecture, measurement
tools, and bootstrap.

## Scope

The pinned Blorp seed ([`bootstrap.env`](bootstrap.env)) builds the current
compiler; all active Blorp tests are self-hosted. Compiler source may use any
language feature the pinned seed supports (including concurrency, channels,
structural tuples, and static traits when warranted), while avoiding ad-hoc
`debug` blocks. New language features and primitive labels reach compiler source
only after a seed rotation.

Only [`standard_library/`](standard_library/) may declare `builtin(...)` bodies
(`check` rejects them elsewhere). Compiler source uses operators for arithmetic,
ordering, equality, and `String` `+`, `bool`'s `and`/`or`/`not` methods for
boolean logic, and concrete helpers + pattern matching elsewhere. Migrate one
complete producer-to-consumer path at a time and delete replaced representations
in the same change.

## Principles

These govern compiler design and review; a change that breaks one is incomplete.

1. **Establish each fact once, at the right stage, and never recompute it.**
   The earliest phase with the information validates the fact and publishes it
   immutably in that phase's sealed product with one authority. Downstream
   consumers read it without repeating resolution or rechecking arity, purity,
   or types. Any representation change names its producer, owner, lifetime, and
   consumers.
2. **Keep the model small, and do not encode the same fact twice.** Use a
   variant or identity type when cases carry different data or two fields could
   disagree; use a named `Bool` rather than two empty tags for a plain switch.
   Prefer construction-time validation over coupled parallel lists, and avoid
   single-use indirection or extra layers beyond what the task needs.
3. **Keep code readable and structure discoverable.** Module and type names
   state their phase and concept; each concept has one home; public surfaces
   stay narrow; code shape follows [`docs/CODE_STYLE.md`](../docs/CODE_STYLE.md).
4. **Carry meaning in types and identities, never in spellings.** After parsing
   and interning, never recover semantics from names, prefixes, sigils, or
   source positions (spellings are for diagnostics and external names). Keep
   spelling, binding, declaration, and layout identities distinct.
5. **Phases flow one way through sealed products.** Each phase consumes its
   predecessor's sealed product and publishes its own; no module imports a later
   phase. Keep frozen namespace facts, accepted semantic facts, and body-local
   inference state separate. After loading, the compiler pipeline (including
   diagnostic rendering) is pure: the CLI shell owns OS I/O and printing.
6. **Do no needless work.** Avoid repeated scans, per-byte allocation, copying
   a growing collection per step, and rebuilding published facts — build
   locally, freeze once, and borrow downstream. Add caches only for measured
   repeated queries. Check generated C before spreading wrapper carriers, never
   special-case code to move a counter, and never distort a sound model for an
   unmeasured host-compiler cost.
7. **Reject errors at the earliest phase that can detect them,** in the owning
   phase, with exact message, help, and span.

## Get approval before adding mechanisms or implicit behavior

Get explicit user approval before adding, beyond the agreed design:
- a new framework, pipeline layer, registry, cache, controller, or parallel path;
- test execution that bypasses a fixture's normal entrypoint, rewrites emitted
  code, calls generated internal symbols, or adds an assertion program in
  another language;
- hidden inputs, automatic fallback/repair, environment-dependent semantics, or
  untyped inferred conventions.

When asking, state a concrete example of the need, the simpler direct option,
and the mechanism's scope, cost, and validation. Local helpers, direct phase
tests, and routine changes within an approved design need no extra approval.

## Validation

Commands, from the repository root:

```bash
make -C blorp compiler                                              # build compiler + test-compiler from pinned seed
make -C blorp format-check                                          # check formatting across blorp/ and packages/ (needs built compiler)
blorp/build/blorp-test doc --check ./blorp/standard_library ./blorp/src ./packages
make -C blorp test                                                  # format-check + components + packages + both e2e groups (memory diagnostics on)
make -C blorp test-packages                                         # test standalone official packages under packages/
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=<paths>
make -C blorp test-target-e2e TARGET_E2E_SUITES=<names or paths>
make -C blorp test-runtime-tsan                                     # threaded runtime suites under Clang TSan
make -C blorp test-runtime-tsan TARGET_TSAN_SOURCES=<paths>
scripts/blorp-fixpoint --prove                                      # A -> B -> C; B == C, A/B agree on fixtures
bash blorp/test/test_bootstrap/test_bootstrap.sh                    # bootstrap resolver + Makefile recipes
bash blorp/test/test_scripts/test_ci_status.sh                      # scripts/ci status
bash blorp/test/test_scripts/test_install.sh                        # scripts/install.sh
bash benchmarks/bench.sh <name>                                     # cross-language benchmark (see benchmarks/README.md)
```

Format changed `.brp` files with `blorp/build/blorp format <files>` before
committing (never run `blorp format blorp`, which rewrites generated files
under `blorp/build/` and intentionally unformatted fixtures in
`FORMAT_EXCLUDED`). Any direct compile of `blorp/src/main.brp` outside `make`
must first build `blorp/build/generated/embedded_library.brp` and
`blorp/build/generated/build_stamp.brp` (see [`README.md`](README.md#bootstrap)).

**Test layout and targets.** Compiler, standard library, and package tests are
self-hosted `*.test.brp` files using `test` and `assert`
([`docs/README.md`](../docs/README.md#tests)). Three sanctioned shell scripts
test shell tooling: `test/test_bootstrap/test_bootstrap.sh`,
`test/test_scripts/test_ci_status.sh`, and `test/test_scripts/test_install.sh`.

- Standard library pure unit tests live beside their modules as sibling
  `*.test.brp` files under [`standard_library/`](standard_library/)
  (OS-touching standard library tests live in `test/test_system/`, and
  compiler-assisted audits remain in `test/test_standard_library/`).
- Standalone official packages (`postgres`, `routing`, `yaml`) live under
  [`../packages/`](../packages/), each with its own `blorp.toml` and `tests/`
  directory, tested via `make -C blorp test-packages`.
- Compiler and tooling suites live under [`test/`](test/) organized by
  permission tier and CI gate so [`blorp.toml`](blorp.toml) lists disjoint
  directory roots: pure unit suites mirror `src/` (`test_common/...`,
  `test_doc/`, `test_driver/`, `test_format/`, `test_grammar/`, `test_lsp/`,
  `test_standard_library/`, `test_test/`), file-touching component suites live
  in `test_files/`, `test_layout/`, `test_packages/`, and `test_scripts/`,
  command-running component suites live in `test_commands/`, `test_dep/`, and
  `test_main/`, and non-test helpers live without a `test_` prefix
  (`test/driver/`, `test/support/`).
- [`test/test_layout/`](test/test_layout/) enforces layer import boundaries
  under `src/` and rejects unowned non-test `.brp` files.
- Every `*.test.brp` under `standard_library/`, `src/`, `scripts/`, and `test/`
  (outside `fixtures/`) must belong to exactly one target in
  [`blorp.toml`](blorp.toml) (paths relative to `blorp/`), which enforces its
  `restrict_to` permission ceiling. `TARGET_COMPONENT_SOURCES`,
  `TARGET_E2E_SUITES`, and `TARGET_TSAN_SOURCES` take `blorp/`-relative paths
  (or `test/test_compile/{platform,language}/` suite names).
- `make -C blorp test` runs `blorp/build/blorp-test` (memory diagnostics on)
  across `format-check`, component targets, standalone official packages
  (`test-packages`), and the two e2e groups (`e2e-platform` and
  `e2e-language`), sharded across `TEST_SHARDS` drivers (default 4;
  `TEST_SHARDS=1` runs one). Compiler e2e suites live in
  `test/test_compile/platform/` and `test/test_compile/language/` (fixtures in
  `test/test_compile/fixtures/`); `e2e-platform` also includes runtime, CLI,
  and script suites under `test/test_e2e/` (`runtime/`, `main/`, `scripts/`),
  and ThreadSanitizer probes live in `test/test_tsan/`. E2e suites use
  `test/driver/e2e.brp` and keep program names unique per run for the shared
  binary cache.
- Rejections assert exact message, help, and span. Use aligned multiline
  strings for embedded programs, keeping quoted escapes where exact bytes
  matter (such as CRLF or malformed indentation). Keep test artifacts under
  ignored `build/`.

**Test time.** A CI job should take at most 8 minutes, and the goal is 5. Split or
speed up a job that outgrows this; do not raise its `timeout-minutes` to fit.
- Most component time is the C compiler, whose cost follows the size of a
  program's C. Each directory of each target is one program, and a compiler
  suite's program carries a copy of every phase it imports, so a new directory
  or target can cost a minute under GCC. Add one only where the layout rules
  above call for it.
- An e2e program is compiled once and its C built twice, with sanitizers: under a
  second for a small fixture, up to 15 for one that serves HTTP. Each of its runs
  is a process with its own arguments and exit status, so add a case as a run of
  a program that already imports the module. Give it its own program only when
  the build must differ: permissions, library root, headers or allocation ceiling.

**The direct C exception.** Unit tests of runtime helpers under
`test/test_e2e/runtime/` and `test/test_tsan/` (with probes in
`test/test_common/test_codegen/test_runtime/`) may be C compiled and run by a
`.test.brp` suite, including `String` and generated concrete aggregate helpers.
They must include the pure production runtime/emission fragments with
test-local allocator or syscall wrappers (to observe allocations without
dereferencing freed memory, inject faults, or force deterministic
interleavings). This does not authorize calling generated language functions,
alternate fixture mains, or production tracing.

**Memory management, oracles, and costs.**
- Each memory-management increment adds granular phase-boundary unit tests
  (testing ownership insertion and independent verification separately,
  including malformed ownership IR the verifier must reject) plus separate
  runtime tests, without weakening production APIs.
- Prove every regression test's oracle by watching it fail without the fix.
  Assert exact outcomes, use readiness handshakes instead of sleeps, stress-test
  accumulating C nesting depth under supported C compilers, and reduce failures
  to a small reproduction before blaming a phase (report host-compiler defects
  explicitly).
- E2e tests own their compile allocation ceilings; update a ceiling only with
  measured evidence in the commit message. Use
  `blorp/scripts/self-compile-cost` (`--rounds 3`, or `--rounds 5` within 0.05%
  of a ceiling; add `--stage2` for emission/runtime/ownership changes). The
  fixed-input row binds self-compile ceilings (use `--fixed-input candidate`
  when a candidate rejects the base's source); own-source and `--stage2` rows
  are reported alongside. Measure data-model refactors against their immediate
  parent, and keep raw samples under ignored `build/`.

**Which gates a change runs.** This list is the single source of truth; other
documents point here.

- **Before review (`blorp/` or `packages/`):** owning test suites plus
  `make -C blorp format-check`.
- **Before pushing to `main`:** `make -C blorp test` (which runs `format-check`,
  components, `test-packages`, and both e2e groups) and
  `blorp/build/blorp-test doc --check` on touched module folders
  (`./blorp/standard_library`, `./blorp/src`, `./packages`). Run `scripts/ci`
  for local Linux Docker lanes and ThreadSanitizer when touching platform,
  concurrency, or runtime code.
- **After push to `main`:** `.github/workflows/after-landing.yml` runs Linux
  after-landing lanes, verifies self-reproducing seeds via
  `scripts/blorp-seed-build`, and publishes `blorp-seed-<commit12>`. Changes to
  `scripts/blorp-seed-build` run its `c` and `b` steps locally (followed by
  `make -C blorp compiler` to clear the build stamp).
- **Seed rotation (`blorp/bootstrap.env`):** full `make -C blorp test`,
  `test_bootstrap.sh`, and `scripts/blorp-fixpoint --prove` against the new pin
  ([`scripts/README.md`](../scripts/README.md), "Rotating the seed pin").
- **Shell tooling changes:** run `test_bootstrap.sh` (`blorp-compiler-bootstrap`,
  `blorp/Makefile`, `blorp/bootstrap.env`), `test_ci_status.sh` (`scripts/ci`),
  or `test_install.sh` (`scripts/install.sh`).
- **TLS changes / pre-release:** run `blorp/scripts/tls-suites/run` by hand
  ([its README](scripts/tls-suites/README.md)).
- **Docs-only changes:** relative link/path checks and `git diff --check`
  (plus `blorp/build/blorp-test doc --check` when touching module docstrings);
  no compiled gate needed.

Iterate with narrow owning suites and cite their logs in review. Every change
gets a `code-reviewer` pass before commit; run `test-runner` when owning gates
have not run on the final commit.
