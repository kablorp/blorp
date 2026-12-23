# Finish the structured-race checkpoint

## Problem and status

`codex/first-language-continue` builds on checkpoint `c1d237064` (branch
`codex/first-language`, parent finalized scheduler prerequisite
`39f7807debb82b9e9b05687239af8bf4a85eef27` including permission prerequisite
`a773c6b60`) for 5e2 (`first:`, `First`, `cancelled()`). **5e2 is ready**:
code commit `6e07acfab` is approved by all independent reviews (Round-1
code/soundness + ergonomics/docs, Round-2 soundness, and final `6e07acfab` +
official cost evidence verification), passes full macOS `make -C blorp test`
(5,429/5,429, 0 leaks) and Linux CI (`linux-arm64-clang` 4,620/4,620,
`linux-arm64-gcc` 4,620/4,620, `tsan` 91/91), passes every official
`self-compile-cost --rounds 3 --stage2` ceiling, and has Keith's approval on
the `+1,757` production line delta (2026-12-13). No main merge or remote push
has occurred; 5f proceeds from this branch.

All checkpoint gates and official cost ceilings now pass on
`codex/first-language-continue` (`6e07acfab`):

- **Official `self-compile-cost --rounds 3 --stage2` (`cost-final-24b/report.txt`):**
  fixed-input allocations `16,431,033 -> 16,429,298` (**`-0.0106%`**), peak
  heap `232,763,429 -> 232,763,466` B (**`+0.0000%`**), retired instructions
  (median of 3) `16,410,683,661 -> 16,433,660,420` (**`+0.1400%`**, well below
  the `+0.30%` cap), stage-2 instructions **`-0.0261%`**, and byte-identical
  fixed-input C in both stages, SHA256
  `ca23e20e082fc84aef8151b12a79b6d1ffa12f2a9a15c2a99994b4ce4be1c6a0`.
- **Compile-allocation ceilings (`attr/simulate-attribution.txt`,
  `platform-final.log`):** `terminal/input` passes without changing its ceiling
  (`142,311 <= 142,450`). `simulate/pure_tasks_serial` (`83,122`, control with
  `time: Duration` `82,854`) and `simulate/nested_console_admission` (`108,217`,
  control `107,941`) are attributed 98.7%–98.8% to Decision 11's `first.brp` ->
  `time: Duration` import and updated under `jobs.brp`'s `measured + 15%`
  policy (`71,386 -> 95,591` and `98,664 -> 124,450`).
- **Formatting, reviews, and full macOS gates (`full-test-final-24b.log`):**
  all retained fixtures and edited `.brp` files are formatted
  (`make -C blorp format-check` and `git diff --check` pass); both independent
  reviews (code/soundness + ergonomics/docs) and Round-2 blocker verification
  passed; full `make -C blorp test` on `6e07acfab` passes **5,429 `[PASS]`, 0
  failures, 43/43 zero-leak reports**.
- **Line counts over `39f7807de` (at `6e07acfab`):** **`+1,757` production**
  (`+157` over Keith's `+1,600` ceiling after review fixes and the 24-byte
  `ParserState` instruction fix; flagged for Keith's confirmation) and
  **`+2,057` tests** (necessary regression coverage), recorded in `FIBERS_PLAN.md`.

## Implemented behavior and code

The real fixture `test/test_compile/fixtures/first/deadline.brp:21` contains:

```blorp
func run() -> String:
    answer = first:
        work()
        timeout(deadline())

    match answer:
        Finished(value): value
        Timeout: "timeout at ${elapsed().to_nanoseconds()}"
```

Under `simulate(9, run)` its output is `deadline`, then `branch`, then
`timeout at 1000000`: the deadline expression evaluates once before branch
environments, even when the clause is last. Losing sleepers are cancelled
and joined before the block returns. The result fixture prints
`outside: False` and `2:kept:2:void`, checking captured List owners, losing
owned results, generic results and Void erasure.

Each module using `first:` must directly import the designated `first` module;
the compiler does not automatically load it. Branches are bare impure
expressions of the same type. A block is a binding initializer or a final
body value. Pure branches, mutable captures, resource/scoped captures and
escaping propagation are rejected. A timeout requires Clock permission.
`cancelled()` is impure, permission-free, and False off a fiber.

Follow the existing producer-to-consumer path:

- `syntax/parse.brp:304` packs header state into the 4-byte `Enclosure` enum
  (`Unbracketed`, `UnbracketedHeader`, `Bracketed`, `BracketedHeader`) so
  `ParserState` stays 24 bytes, and caches `concurrent_word`/`first_word`/
  `select_word` once per module on heap-allocated `ParserInput`, so `if first:`
  and `match second < first:` keep their ordinary name meaning without copying
  488-byte `NameTable` on hot paths. Parsed race lines retain source order and
  spans.
- Loading publishes the exact configured `first.brp` module identity.
  Checking validates its `First` and imported `Duration` declarations;
  checked `BlockRace` carries that designation. Do not infer authority from
  module spelling or a similar-looking union.
- `codegen/specialize/specialize.brp:374` publishes:

  ```blorp
  fixed record RaceResult {
      owner: UnionInstanceId,
      finished: Int,
      timeout: Int
  }

  record TaskRace {
      first: FunctionInstanceId,
      more: List[FunctionInstanceId],
      has_deadline: Bool,
      result: RaceResult
  }
  ```

  Duration already erases to Int64. Its nominal proof is consumed before
  erasure; do not restore an imaginary concrete Duration variant layout.
  Branch signatures remain authoritative for the common result type.
- Lowering evaluates the deadline before captures; both call-chain
  optimizations treat RaceTasks as a barrier. Ownership borrows/pins branch
  environments through the wait. Verification checks the task ABI,
  concrete First variants and optional Int64 deadline.
- `codegen/emit/emit.brp:2464` emits adapters that move the winner's owned
  result and destroy losing results. The wait joins losers and retires the
  timer before selecting the only initialized result slot. Void has no slot.
  The scheduler invariant helper now states its C11 `_Noreturn` contract.
- Formatter, grammar, lexer expectations, README and LSP contextual tokens
  are updated. LSP reads retained parsed spans through `lsp/syntax_tokens.brp`.

All source paths above are relative to `blorp/src/`, unless stated otherwise.

## Evidence already available

All logs below are relative to `build/first-language/`:

- `compiler-final-01.log`: pinned-seed normal and diagnostic builds. Current
  diagnostic SHA256 is
  `7fbb69a052cf7993ffd1a00f473bb542ab0ec65d0220d7b4e3048fbdefac95b2`;
  baseline diagnostic SHA256 is
  `3b74255e50407d5db817df0435089e357f0c9eccf734411017d67922bdd4cf9a`.
- `final-components-01.log` and `final-component-selection.json`: owning
  lexer/parser, grammar, checker/permissions, specialize/lower/own/verify,
  formatter, LSP and library-permission suites. First/phase tests passed.
  Four stale lexer/builtin-help expectations were corrected without losing
  assertions; their successful rerun is `final-components-fixes.log`.
- `final-platform-01.log`: seven new first fixtures pass; only the three
  existing compile-ceiling failures above remain. It also includes macOS
  fiber 47, scheduler 57 and blocking 29 passing cases.
- `race-lower-bite-run.log`: removing the RaceTasks chain barrier makes the
  no-environment deadline test fail by evaluating it twice. The source was
  restored and `race-lower-green-run.log` passes.
- `self-probe-base.log`, `self-probe-candidate.log`: preliminary checkpoint
  fixed-input accounting only (superseded by the official `cost-final-24b/`
  `--rounds 3 --stage2` measurement recorded above).
- `example-costs-with-packages.json`: matched own-library fixture compiles
  give 62,236 → 83,522, 85,982 → 108,650 and 142,318 → 142,908 allocations,
  respectively. The output path differs from the harness, explaining the
  one-allocation difference from its samples. Both source fixtures match.
  The simulate C changes only by `_Noreturn`; terminal C is identical.
  Importing `first` now also loads `time: Duration`; attribute the added
  compile work before deciding whether a fixture ceiling should change.
- `checkpoint-format-check.log`: the four outstanding format failures.

The fixed-input probe ran each absolute diagnostic executable from the
baseline worktree (`.../monotonic-fiber-waits/blorp`), with the same argv:
`blorp/build/blorp-test compile blorp/src/main.brp --library-root
blorp/standard_library -o build/first-language/self-probe.c` and
`BLORP_LEAK_CHECK=strict`. Python subprocess's `executable=` selected each
binary while preserving argv[0]. The baseline tree provides the input and
library for both runs. This probe does not replace the official cost tool.

## Proposed continuation, testing and acceptance

Steps 1–6 (attribution + Fixes 1–3, formatting, compile-ceiling resolution,
full macOS `make -C blorp test` at 5,429/5,429, independent code/soundness +
ergonomics/docs reviews + Round-2 soundness check, 24-byte `ParserState`
instruction fix, official `self-compile-cost --rounds 3 --stage2` at
`-0.0106%` allocs / `+0.0000%` peak / `+0.1400%` instructions / identical C,
final reviewer verification of `6e07acfab` + cost evidence, Keith's line-count
approval, and Linux CI `linux-arm64-clang` / `linux-arm64-gcc` / `tsan`) are
all complete on `codex/first-language-continue`. 5e2 is ready to land when
publication is requested; 5f proceeds from here.

No threshold is waived by saving this checkpoint. Do not land or push main
until the required gates and review are complete and publication is requested.

## What comes next and handback

After 5e2 is ready, take **5f: cancellable natives** in FIBERS_PLAN. It covers
process capture/output/run cancellation, queued-job outcomes, launch-after-
cancellation behavior, child descriptor-limit restoration, and migration
from `Command.timeout` to `first:` deadlines. Its process primitive change
requires the documented add → rotate → switch/delete sequence; do not remove
the old seed contract prematurely. Resource/lent captures remain **5k**.
Networking work should use these cancellation contracts rather than bypass
the scheduler, ownership, permission or resource boundaries.

Return the branch/commit, fixes, exact gate results, matched costs, line
counts and remaining limitations. If the fixed-input budget cannot be met
without changing the approved model, report the measured cause and bounded
options to Keith. Do not silently raise a ceiling or widen the increment.
