# blorp

A compiler for a functional programming language with static purity and permission tracking, algebraic data types, and exhaustive pattern matching.

## Where Things Live

- [`blorp/AGENTS.md`](blorp/AGENTS.md): compiler design principles, build/test commands, test layout, and validation gates. Read this next.
- [`docs/README.md`](docs/README.md) and [`blorp/grammar.ebnf`](blorp/grammar.ebnf): supported language reference and formal grammar.
- [`blorp/README.md`](blorp/README.md): compiler architecture, measurement tools, and bootstrap.
- [`docs/CODE_STYLE.md`](docs/CODE_STYLE.md): function, parameter, binding, and naming shape.
- [`docs/DECISIONS.md`](docs/DECISIONS.md) and [`docs/ROADMAP.md`](docs/ROADMAP.md): lasting architectural decisions and open work.
- [`packages/README.md`](packages/README.md) and [`scripts/README.md`](scripts/README.md): official standalone packages and repository scripts.

## Language Principles

Priorities, in order: **safe, understandable, expressive, simple, fast, easy to learn, predictable for tools to generate and humans to debug.**

[`docs/README.md`](docs/README.md) defines the supported language today. A few principles below also guide planned features not yet implemented (`detach`, SIMD, range types `..#N`, and `foreign func`; `detach` and `foreign` are already reserved keywords).

### Safety
1. **No runtime panics — operations succeed by design.** Division by zero yields `0`, integer overflow wraps, and there is no `null`. Reserve `Option`/`Result` for genuinely fallible operations. Infrastructure faults (OOM, fiber stack overflow) are acceptable; language operations are infallible.
2. **Value semantics — no shared mutable state, no cyclic data.** Assignment copies, closures capture by value, and record updates create new records. Cycles are structurally impossible, so ARC needs no cycle collector.
3. **Thread-safe by default.** Atomic reference counts, value semantics, and typed channels (`channel`) make thread safety the only option.

### Understandability
4. **Purity and permission tracking.** `pure func` is compiler-enforced (local `var` mutation is allowed; closures cannot capture `var`s). Impure operations carry static capability permissions checked at `allow` boundaries.
5. **Immutability by default.** `x = 5` is immutable; `var x = 5` opts into local mutation explicitly.
6. **Pattern matching with exhaustiveness checking.** Missing cases are compile errors; pattern matching is the primary branching construct.

### Expressiveness
7. **Expressions over statements.** `if` and `match` return values; the final expression in a body is its result; `?=` propagates `Option`/`Result` explicitly.
8. **UFCS for composition.** `x.f(args)` desugars to `f(x, args)`, enabling left-to-right chaining without OOP or pipeline operators.
9. **Flat traits, no inheritance.** Operator overloading (`Addable`, `Equatable`, etc.) and generic bounds (`t: Orderable`) keep polymorphism flat and predictable.

### Simplicity
10. **Minimize ceremony.** Do not force unwrapping operations that can be infallible (`length` returns `Int`, not `Option[Int]`).
11. **Readable syntax.** Indentation-based blocks (`:`), named methods for booleans (`a.and(b)`, `a.or(b)`, `a.not()`), `{...}` for records/dicts, and `[...]` for lists.

### Speed
12. **Deterministic ARC + COW, no GC.** Values free deterministically at refcount zero; uniquely owned collections update in place.
13. **Compiles to C.** Native performance via clean, UB-free C that host optimizers handle well (with SIMD and `foreign func` planned).
14. **Static safety with graduated escape hatches.** Checked access (`get`) when static proof is unavailable, with static range bounds (`..#N`) planned.

### Easy to Learn / Tool-Friendly
15. **Structured concurrency.** `concurrent:`, `first:`, `pipeline:`, and `ensemble:` scope and join/cancel tasks automatically (with `detach` planned for explicit fire-and-forget).
16. **Clean C interop (planned).** Single-declaration `foreign func` for application code.

### For Agents

Use these principles as tiebreakers:
- Prefer **safety** (1–3) over brevity, **understandability** (4–6) over clever expressiveness, and **simplicity** (10–11) over micro-optimizations unless measured gains are substantial.
- When in doubt, ask: *"Does this make generated code easier to write right and human code easier to read and debug?"*
- If docs, tests, and implementation disagree, trust tests and implementation first, then update stale docs in the same change.
- **No flimsy heuristics.** Represent correctness-critical distinctions explicitly in types, AST/IR, parser/checker rules, or named config — not name/prefix guessing.
- **No magic values.** Name non-obvious limits, sentinels, and protocol constants at the narrowest useful scope, or document their external ABI/spec source.
- **Types should not disagree with themselves.** Prefer a variant with payload over coupled `Bool` + `Option` fields, but do not mint a two-case empty union where a named `Bool` is clearer.

## Documentation and Privacy Standards

- **Reference-only `docs/`:** Permanent files under [`docs/`](docs/) are limited to `README.md`, `DECISIONS.md`, `ROADMAP.md`, and `CODE_STYLE.md`. Do not add new top-level files under `docs/` without maintainer approval.
- **No permanent plans or session logs:** Do not commit long-lived `*_PLAN.md` files, review transcripts, dated status logs, or raw benchmark tables. Keep working plans in conversation/PR context and distill only lasting architectural choices into 2–5 lines in [`docs/DECISIONS.md`](docs/DECISIONS.md) or inline comments.
- **No duplicating `blorp doc`:** Module `---` doc blocks are the API reference (`blorp doc <module>`). Keep folder `README.md`s short indexes and guides.
- **Prune shipped roadmap items:** Remove completed entries from [`docs/ROADMAP.md`](docs/ROADMAP.md) in the commit that ships them.
- **No personal or machine-identifying details:** Never put real names, personal emails, private hostnames, local paths (`/Users/...`, `/home/...`), or machine/OS build fingerprints in docs, comments, tests, or commit messages (`LICENSE` files excepted). Use neutral labels (such as "maintainer", `macOS arm64`).

## Naming

Function, parameter, binding shape, and compiler-enforced casing live in [`docs/CODE_STYLE.md`](docs/CODE_STYLE.md) (`CapitalizedCamelCase` for types/variants/traits, `UPPER_SNAKE_CASE` for constants, `lower_snake_case` for values, functions, fields, and type parameters like `t` or `value`).

- Name concepts and invariants, not implementation accidents.
- Avoid cryptic abbreviations and single-letter names unless locally universal (`i` for a short loop index, `t` for a generic type parameter).
- Match surrounding subsystem style, and expose compiler phase/ownership in internal names where it prevents confusion (parsed, checked, specialized, lowered, emitted).
- Tests should name the behavior or regression they protect, not just the API they call.

## Development Rules

### Make it work, make it right, make it fast

Work in that order, and make the change right before committing:
- **Work:** correct behavior covered by tests.
- **Right:** follows [`docs/CODE_STYLE.md`](docs/CODE_STYLE.md), encodes each fact once, and passes review.
- **Fast:** optimize only with measurements.

Do not bend a sound design to avoid an unmeasured compiler cost; measure with `blorp/scripts/self-compile-cost`, keep raw samples under ignored `build/`, and report headline numbers in the commit message. Compiler data-model refactors require matched before/after self-compile allocations and retired instructions plus separate production and test line counts; investigate or rescope significant regressions rather than hiding them.

### Before writing code
1. **Write a failing test first.** Prefer TDD; every bug fix adds a regression test that fails before the fix and passes after.
2. **One change per change.** Fix a bug, add a feature, or run a bounded semantics-preserving preparatory refactor — not all at once. If you cannot describe the change in one sentence, split it.
3. **Check precedent and build a fast loop.** Follow surrounding error, API, and naming patterns. Iterate on the narrowest repeatable command before running full suites.

### While writing code
4. **Reject mistakes at the earliest phase.** Syntax in parsing, names in loading/namespace, types/permissions in checking — never defer semantic checks to codegen unless specialization forces it (and document why). Give every diagnostic a clear message, span, and actionable help for first-time users.
5. **Respect phase boundaries.** Keep `lex`/`parse`, `load`/`namespace`, `check`, `specialize`, `lower`, `own`, `verify`, `evaluate`, and `emit` strictly separated (`blorp/README.md` and `blorp/src/common/codegen/generate_c.brp` own the exact pipeline).
6. **Prefer coherent pre-0.1 behavior over compatibility shims.** Remove superseded forms cleanly and update all `blorp/standard_library/`, `packages/`, test, and doc call sites in the same change.
7. **Measure, don't guess.** Use Blorp's documented tools (`self-compile-cost`, `instruction-profile`, `compile-report`, `allocation-sites`, `attribution/run`, and `BLORP_LEAK_CHECK=strict`; see [`blorp/README.md`](blorp/README.md)). Prefer deterministic signals (allocations, retired instructions, peak heap) before latency claims.
8. **Document non-obvious "why"s and surface rough edges promptly.** Report tooling friction or likely compiler bugs while context is fresh instead of quietly building workarounds.

### After writing code
9. **Prove it works.** Supply passing test evidence (asserting exact error message text on failure paths), read generated C for codegen changes, or report matched before/after measurements.
10. **Keep docs and grammar in sync.** Update `docs/README.md`, `blorp/grammar.ebnf`, `docs/DECISIONS.md` (if lasting), and `docs/ROADMAP.md` in the same commit.
11. **Keep commit messages short.** One-line subject plus a brief body: what changed, why, and headline numbers (no issue IDs, personal names, pasted tables, or gate lists).
12. **Get every change reviewed before commit.** Run `code-reviewer` on every change (no "trivial" exceptions) and `test-runner` whenever owning gates have not run on the final commit.

## Validation And Agent Coordination

[`blorp/AGENTS.md`](blorp/AGENTS.md) owns build/test commands, test layout, and which gates each change runs. Keep large logs under ignored `build/` and share only relevant excerpts and paths. Before pushing to `main`, run `make -C blorp test` locally (which builds `blorp/build/blorp-test` and runs `format-check`, components, and both e2e groups) plus `blorp/build/blorp-test doc --check` on touched module folders (`./blorp/standard_library`, `./blorp/src`, `./packages`), and `scripts/ci` for local Linux/TSan checks when needed. On push to `main`, `.github/workflows/after-landing.yml` runs Linux CI and publishes `blorp-seed-<commit12>`.

### Agent Coordination
- Subagent definitions live in `.claude/agents/`: `compiler-expert` (default implementer for compiler/runtime/codegen), `code-reviewer` (required pre-commit review), and `test-runner` (runs owning gates when missing on the final commit).
- Keep briefs concise and bounded: state the problem and reproduction, proposed solution and owning phase, relevant `file:line` context, scope/non-goals, and runnable acceptance criteria. Run quick local commands (such as `make -C blorp compiler`) directly rather than spawning a subagent.
- Review by concern: soundness and code quality on every change, ergonomics/syntax on user-facing designs, and measured verification on performance work. A second review round is for blockers or soundness findings only.
- Keep subagent reports concise and reproducible: build/pass-fail counts and failure table (`test-runner`), severity-sorted findings with `file:line` evidence and verdict (`code-reviewer`), or exact commands, provenance, raw sample path, and accept/reject verdict (performance work).
