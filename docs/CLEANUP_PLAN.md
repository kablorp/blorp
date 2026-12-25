# Cleanup plan, 2026-12-22

Keith asked for an exhaustive cleanup audit of the runtime, the compiler and
the standard library. It looked for:
- legacy code;
- excess and redundant code;
- code that recent language changes would simplify;
- redundancy across areas.

This document ranks what the audit found and proposes landings. Keith picked
L1 to L3 on 2026-12-22, and they landed together, then L4, part of L5 and
L6, and on 2026-12-23 the one-pass UTF-8 change, two of L7's items, the
fixed-union markers, the membership change, specialize's instance buckets,
the name table identity on append and the fixed records; **nothing else
here is approved.**
Keith's standing rule for audits applies: "focus on correctness and long-term
maintainability. Only high ROI changes should be considered." Each landing
below is one change, gets its own brief and review, and lands only when Keith
picks it.

## Summary

The code is already lean.
- Scripted scans over every area found almost no dead code:
  - of 557 runtime C names, every one is used;
  - of 1,158 top-level names in loading and the tools, only one is unused;
  - every standard library native is bound and used;
  - no checker error variant goes unraised.
- `da7503958` and `a9b3db46e` removed most of what an audit would have found.

What remains is mostly **the same job written several times**:
- small text helpers copied module by module;
- hand-written failure loops that the existing helpers already cover;
- repeated system-call idioms in the runtime C;
- two or three spellings of one permission fact;
- a few places where the compiler copies a library function it could call.

There is also:
- **one finished migration with its shim still in place**, the
  `_library_prelude.brp` rename;
- **one block of unreachable validation**, in the lexer;
- **one real test gap**, the constant evaluator's debug quoter.

The recommended landings L1 to L11 remove about **1,100 production lines**,
under 1% of the 204,000 audited. Their value is that each job is then written
once. Four landings need a `blorp/scripts/self-compile-cost` comparison first,
and they say so.

## Recommended landings, ranked

Sizes are estimates from reading, in production lines.
- Each landing gets the usual code review.
- Each landing that touches the compiler gets matched self-compile numbers
  where it says "measure".
- None needs a seed rotation; each was checked against the pinned seed,
  `e8fad17d6`.
- The finding IDs point into the reports listed under "Method".

### L1. Finish the `_library_prelude.brp` rename

- **Where:**
  - `src/common/analysis/load/load.brp:93-94`
    (`LEGACY_FOUNDATION_METHODS_PATH`, commented "Temporary fallback until a
    seed that reads `_library_prelude.brp` is pinned");
  - `:300` and `legacy_methods_path`;
  - `:2236-2246` (`foundation_methods_path`);
  - `:1365-1378` and `:1566-1576` (`target_is_legacy_methods`, threaded
    through `import_diagnostic`).
- **Change:**
  - rename `standard_library/_methods.brp` to `_library_prelude.brp`;
  - delete the fallback and the Bool;
  - update the seven mentions in `standard_library/README.md` and the comments
    in `bool.brp`, `result.brp` and `string.brp`.
- **Why now:** `d385f8c1c`, which taught the loader the new name, is an
  ancestor of the pinned seed. So the condition the comment waits for has held
  since 2026-12-21.
- **Size:** about −45. **Risk:** low. **Evidence:** LOAD-1, verified.
- **Landed:** −53 production lines, all in the loader. The seed builds the
  compiler with the renamed module. The seven reduced test libraries were
  renamed too.

### L2. Remove dead code and stale claims

**Dead code**, each checked to have no use beyond its definition:
- `manifest_load_failure`, at `load.brp:157`.
- `BLORP_JOIN_MAX_THREADS`, at `runtime/join.brp:23`.
- `blorp_carrier.id`, written at `scheduler.brp:1336` and never read.
- The discarded `scheduler` parameter of `blorp_poller_wait_idle`, at
  `poller.brp:40` and `:554`.
- About 50 unused imports in `check/`, and a few in the library.
  - Unused imports are not errors (Keith, 2026-10-02), so they collect.
  - Eight spot checks all held.
- `load_test_program_with_sources`, a test-only copy of
  `load_program_with_sources` (LOAD-4).

**Stale claims:**
- `float32_rounding.brp:3` says the seed has no Float32. It has had one since
  `877c5f8d4`.
- `permissions.brp:185` mentions "Phase 2+".
- Four comments cite "host GRAMMAR" sections of a document not in the
  repository (`lex.brp:2125`, `:2303`, `names.brp:13`).
- `emit.brp:4913` writes a "Phase 3 (MANIFEST_PERMISSIONS_PLAN.md) hook"
  comment into the C of every mocked function. Move it to a Blorp comment.
- `random.brp:55` says "Blorp has no hexadecimal literals". It has them
  (`d47242f85`), and a pattern that reaches the top bit is negative in a
  signed type. So write the constants as hex:
  - `GOLDEN_GAMMA` as `0x9E37_79B9_7F4A_7C15`, and the other mix constants
    the same way;
  - `dict.brp:65` `HASH_SPREAD`, which is the same value;
  - `string.brp:27`, the FNV basis `0xCBF2_9CE4_8422_2325`.

  Check that the C is identical.
  - `NEXT.md` keeps the `string.brp` and `dict.brp` constants decimal "until
    the next seed rotation", because the compiler imports both modules.
  - That rotation happened on 2026-12-21: the pinned seed `e8fad17d6`
    contains `d47242f85`. So this closes that follow-up.

**Size:** about −120. **Risk:** low. **Evidence:** RC-12, RC-13, RC-14,
LOAD-4, CHK-2, SYN-10, PV-8, RIO-9, XT-6 and SYS-7.

**Landed**, smaller than estimated, at −17 production lines:
- **Imports.** Only seven of the 70 candidates in `src` were unused. A selected
  type also makes its module's methods available, so a type named nowhere in
  the text can still be needed; the other 63 failed to compile without their
  selection. Library modules were left alone for the same reason.
- **Kept:**
  - `blorp_carrier.id` is read by `scheduler_test.c`.
  - `load_test_program_with_sources` pairs with `load_program_with_sources` as
    `load_test_program` pairs with `load_program`; sharing their body would
    need a helper returning three values to save about ten lines.
  - The emitted Phase 3 comment is deleted by the permission-guards L5 branch,
    so editing it here would only conflict.
- **Evidence:** the compiler's C is byte-identical before and after, except the
  four runtime strings edited, which shrink by exactly the removed text. A
  probe using `random` and `dict` gives identical C with the hex constants.

### L3. Test that the evaluator's debug quoter matches the runtime's

- **The two quoters:**
  - The constant evaluator's `debug_quote_constant` (`evaluate.brp:1263-1300`)
    must produce the bytes of the runtime's `blorp_debug_quote_string`
    (`runtime/string.brp:374-406`), or a folded `debug` string differs from
    an unfolded one.
  - Both quote correctly today.
- **The gap:**
  - Only `\n` in a constant is tested on the evaluator side (`debug_e2e`).
  - The `\u{xx}` branch for other control bytes, and DEL, are untested there.
- **Change:** add one end-to-end case that folds a constant containing ESC,
  `\u{01}` and DEL, and compares it with the same text built at run time.
- **Size:** test only. **Risk:** none. **Payoff:** correctness; it guards a
  mirror that nothing else checks. **Evidence:** XT-2, verified.
- **Landed:** `debug_e2e` prints the text both ways.

### L4. One spelling of each permission fact

- **The manifest's list.** Its unknown-permission help
  (`analysis/load/manifest.brp:457-462`) lists the twelve permission names by
  hand, in a different order from `ALL_PERMISSIONS` and from the parser's
  `VALID_PERMISSIONS_HELP` (`parse.brp:3111`). Build it from
  `ALL_PERMISSIONS`.
  - The help text's order changes, so update its test.
- **`allow` and `disallow`.** Their spelling from `PermissionScopeKind` is
  written in five places:
  - `parse.brp:3070`;
  - `check/render.brp:2424` and `:2913`;
  - `check/permission/render.brp:111`;
  - `format/layout.brp:1732`.

  Make it one function beside the type in `syntax/permissions.brp`.
- **`Domain(gateway, ...)` names.** They are rendered twice:
  - `manifest_spec_names` in `analysis/assemble.brp:242`;
  - `capability_display_names` in `check/permission/render.brp:154`.

  Keep one.
- **Size:** about −40. **Risk:** low. **Payoff:** correctness; a new
  permission or scope can no longer be spelled one way in one message and
  another way elsewhere. **Evidence:** PV-1 and SYN-4, verified.
- **Landed**, at −14 production lines and +47 test lines:
  - `PermissionScopeKind` is in `syntax/syntax.brp`, not `permissions.brp`, so
    `scope_keyword` sits beside it there.
  - `VALID_PERMISSIONS_HELP` moved from the parser to `permissions.brp`, and
    the manifest uses it. Only the manifest's message was tested, not its help;
    the test now checks both.
  - `permission_names_with_gateways` in `permissions.brp` names a set of whole
    domains and gateways. The audit missed a third copy, in
    `manifest_excess_names`, which named each uncovered gateway on its own. So
    a dependency's excess read `Network(a), Network(b)` where the checker reads
    `Network(a, b)`. All three now call the shared function, and a test covers
    the grouped form.
  - Less came out than estimated, because the shared function's comment and
    the formatter's layout of its non-empty test take back most of the
    savings.

### L5. The compiler calls the library instead of copying it

- **Percent encoding.** The language server's percent encoding and decoding
  (`lsp/protocol.brp:318-420`) becomes `url.brp`'s `percent_encode` and
  `percent_decode_bytes`.
  - The encoded sets are identical except `/`, which `url.brp` encodes and
    the server keeps, so the server encodes each path segment.
  - Do not switch to `to_url`, which would change which URIs the server
    accepts.
- **The offset converter.** `codepoint_to_byte_offset`
  (`manifest.brp:152-176`, 25 lines) becomes
  `text.slice(0, n).byte_length()`, using the code-point slice from
  `d2ee6d390`.
- **Line and column.** `render_text_location` (`cli/report.brp:34-54`) counts
  line and column by hand. It becomes `positions.brp`'s `position_of`, as
  `assemble.brp:170` (`written_place`) already does.
  - They differ only on a carriage return. The lexer rejects every one in a
    module; a manifest may hold one.
  - Build the line index per located span. Once per file needs a cache in the
    renderer, which wants approval and a measured need; a report locates few
    spans, and the old loop rescanned from the file's start for each.
- **Size:** about −140. **Risk:** low.
  - Measure: the compiler newly imports `url`, which adds one library module
    to every self-compile.
- **Evidence:** XT-3, XT-4, LOAD-2b, SYN-1 and SYN-7. Three auditors found
  each of these independently.
- **Ceilings**, set before implementing on 2026-12-22, against `c20ea0a8d`
  with `blorp/scripts/self-compile-cost --rounds 3`:
  - The fixed-input row's allocations, peak heap and retired instructions rise
    by at most 0.1%. None of the replaced code runs in a successful compile,
    so this row should not move.
  - The own-source row is reported, not held. It grows by compiling `url.brp`;
    growth above 1% in allocations or instructions goes to Keith before
    landing.
  - Production lines fall by at least 80.
- **Measured**, the whole of L5 (`33e7f371e`, kept on branch
  `claude/cleanup-l5-percent`) against `c20ea0a8d`, with `--rounds 3`:

  | Row | Allocations | Peak heap | Instructions |
  |---|---|---|---|
  | fixed input | +0.00% | +0.00% | +0.30% |
  | own source | +5.84% | +0.16% | +10.80% |

  - The fixed-input C is identical. That run shared the machine with a
    compiler build, so its instruction figure is re-measured below.
  - **The cause is the constant evaluator, not the size of `url.brp`.**
    `percent_encode` reads `COMPONENT_ENCODINGS`, whose builder `encodings`
    calls `String.contains` once for each of 256 bytes. In a constant
    initializer those 256 calls cost about 2.8 billion instructions, about
    166,000 for each byte the search compares. With the `-O2` compiler on an
    Apple M4, a one-line program that calls `percent_encode` compiles in 2.64
    billion instructions and 0.16 s. One that calls only `to_url` takes 0.26
    billion, and one without `url` takes 0.13 billion.
  - So every program that uses `percent_encode` or `to_query` pays about
    0.15 s more to compile, and the compiler's self-compile would too.
    Rewriting `url.brp` to dodge the evaluator would bend the library around a
    compiler limit, so the fix belongs in the evaluator.
  - The offset and location parts import nothing new.
- **Measured**, the offset and location parts alone (`3a070f91f`) against
  `c20ea0a8d`, with `--rounds 3`, on a quiet machine:

  | Row | Allocations | Peak heap | Instructions |
  |---|---|---|---|
  | fixed input | +0.00% | +0.00% | −0.10% |
  | own source | −0.03% | −0.02% | +0.58% |

  - The fixed-input C is identical.
  - The own-source instruction figure is within this run's noise. The base
    compiler compiling its own source in both rows did identical work, and
    the two medians differ by 0.37%.
  - These parts remove 43 production lines, under the floor of 80 set for the
    whole of L5.
- **Landed** without the percent-coding, as Keith chose on 2026-12-22. The
  percent-coding waits on branch `claude/cleanup-l5-percent` until the
  evaluator builds `url.brp`'s tables cheaply; it would remove about 100 more
  lines.

### L6. Remove the lexer's unreachable UTF-8 validation

- **The dead code.** `lex.brp:526-566` and `:709-813` validate UTF-8 in full:
  - bad lead bytes, overlong forms, surrogates and values above U+10FFFF;
  - three diagnostics (`:147-156`, `:368`).

  But the lexer reads a `String`, and "A `String` is an immutable sequence of
  valid UTF-8 bytes" (`README.md:747`). So none of that can fire.
- **The evidence.**
  - Its tests are commented out, with a TODO saying no invalid input can reach
    the lexer (`test_lex/pipe_strings.test.brp`).
  - The parser (`parse.brp:1380`) and `positions.brp:33` already rely on the
    guarantee.
- **What the lexer still needs:** the width of a scalar for literals, and a
  comment's scalar value for the C1 and line-separator rules.
- **Size:** about −150, +25. **Risk:** low.
  - Measure: the lexer is on every self-compile.
  - If decoding comment scalars through `codepoint_at` raises allocations,
    keep a 15-line decoder that doesn't validate.
- **Evidence:** XT-1, likely. The `README` guarantee is verified, but not
  every runtime string producer was read.
- **Landed**, at −156 production lines and +26 test lines:
  - **The premise holds.** Every runtime producer of a `String` checks its
    bytes or builds them from valid pieces:
    - file reads, directory entries, argv, the environment, process
      capture, the `PATH` lookup and `Bytes.to_text` validate;
    - `byte_slice` refuses a cut inside a character, and `from_codepoint`
      refuses surrogates;
    - the language server validates each message body, and its JSON decoder
      refuses unpaired surrogates.

    A source that is not UTF-8 stops when loading reads it, with "contents
    are not valid UTF-8". A new CLI test covers that boundary in place of
    the lexer's commented-out tests.
  - **One width function.** `positions.brp` had its own copy of the lead-byte
    width, and the parser found a scalar's end a third way. Both now call
    `utf8_scalar_bytes` in `syntax.brp`, as the lexer does. Comments decode
    with a short decoder that does not validate.
  - **Cost:** allocations −0.07% on the compiler's own source and identical
    on the fixed input, whose C is identical. Retired instructions are within
    noise:

    | Run | Rounds | Fixed input | Own source | Load average |
    |---|---|---|---|---|
    | 1 | 11 | +0.28% | +0.34% | about 250 |
    | 2 | 21 | +0.04% | +0.20% | about 140 |
    | 3 | 21 | −0.11% | +0.03% | about 30 |

    Each side's quartiles spread 0.5% to 1.3%. Nothing in the change could
    add work at that scale: the changed decoding runs only for non-ASCII
    characters, and the compiled sources hold 10 in 6.8 MB. Measured with
    `blorp/scripts/self-compile-cost` at `-O2` on an Apple M4, base
    `913451a28`, candidates `b34b35b5c` (run 1) and `7420142cc` (runs 2 and
    3), this change before its squash and before and after its review
    fixes. Raw samples are in `build/cleanup/l6-cost`, `l6-cost2` and
    `l6-cost3`.

### L7. Small duplicates in the checker and specialization

Each item is independent and could be its own commit.
- **The mock-target walk.** It is written twice, in `bodies.brp:8893-9025`
  and `recursion.brp:1456-1560`. The targets are the bindings' targets with
  duplicates removed, so keep one walk. About −65.
- **`chained_operand`.** It is defined twice, in `permission/eval.brp:1862`
  and `specialize.brp:3488`. Both are exhaustive over `CallTarget` and apply
  the same rule. Move one into `check/model.brp`. About −15. Allocation in
  `specialize` falls.
- **`merge_hint`.** Its `TupleEquality` and `NominalEquality` arms are
  identical (`inference.brp:588-639`). About −30.
- **Accepted-type loops.** The "every argument accepted" loop is written three
  times in `inference.brp`, at `:1316`, `:1325` and `:1343`. Make it one
  `accepted_types` function. About −25.
- **Permission work stacks.** The three `{items, depth}` work stacks in
  `permission/structure.brp`, `trace.brp` and `mocks.brp` become one
  `WorkStack[item]` in `utils/stack.brp`. `push_rev` and `push_trace_rev`
  differ only in their wrapper's arguments. About −70.
- **CLI option readers.** The `--library-root`, `--packages-root` and
  `--release` readers are copied in `launch.brp:74`, `compile_command.brp:102`
  and `doc_command.brp:140`. Their five-line help block is repeated in four
  help texts. About −45.

**Size:** about −250. **Risk:** low; there is no behaviour change. **Evidence:**
XS-10, XS-6, CHK-5, XS-11, XS-7 and SYN-3, verified.

- **Landed** 2026-12-23 with two of the six items; on 2026-12-23 Keith chose
  to land those and drop the rest.
  - **`merge_hint`.** One `merged_hints` merges the arguments for the
    callable arm as well as the tuple and nominal arms.
  - **Accepted-type loops.** One `accepted_types` serves
    `tuple_inference_type` and `substituted_nominal`. The loop the audit
    placed at `:1343` wraps each type rather than accepting it, so it is a
    different job and stays.
  - **Not done:**
    - the mock-target walk was already shared: `collect_mocked_targets` in
      `bodies.brp` calls `collect_scoped_frames`;
    - the two `chained_operand`s differ on purpose: the permission
      evaluator returns the operand itself to avoid allocating a record per
      link, and specialization returns a `CallLink` carrying the inner call.
      Sharing only the rule saves no lines;
    - the shared work stack would save about 12 lines;
    - the shared CLI option reader would save about 20 lines for more
      indirection, and a shared help block reads worse than each command's
      own.
  - −24 production lines and no test lines.
  - **Cost:** allocations and peak heap are identical on the fixed input,
    whose C is identical, and −0.02% on the compiler's own source.
    Instructions moved −0.26% on the fixed input and −0.07% on the own
    source, within noise. Measured with `blorp/scripts/self-compile-cost
    --rounds 21` at `-O2` on an Apple M4, base `535d04a5a`, candidate
    `b86061e66`, this change before its rebase and squash. Raw samples are
    in `build/cleanup/l7-cost`.

### L8. Move the cold failure loops onto the existing helpers

- **The loops.** `blorp/src` has 254 `var failure: Option[...]` loops.
- **The sample.** A classification of 93 of them, scaled to the rest with
  about ±8 per class, found:

  | Class | Loops |
  | --- | --- |
  | Exactly `translated_list` | about 15 |
  | Exactly `first_error` | about 7 |
  | A helper plus `enumerate` or `zip` | about 33 |
  | Fits a new state-threading fold | about 33 |
  | Genuinely bespoke | about 165 |
- **Change:** convert the first three classes, about 55 loops, except the hot
  ones:
  - `expressions.brp:1220` and `:1242`;
  - `lower.brp:577` and `:610`;
  - `own.brp:4272` and `:4823`;
  - `model.brp:202`;
  - `specialize.brp:1119` and `:2311`.
- **Size:** about −200. **Risk:** medium, for cost.
  - The 2026-11-17 audit converted 17 loops and measured +0.38% instructions,
    from closure allocation.
  - Proposed ceiling: no more than +0.3% instructions and +0.3% allocations.
  - Measure before and after.
- **Not included:** forwarding `Err(e): Err(e)` arms (CHK-3). `?=` cannot
  stand inside a `match`, `if` or loop (`README.md:3220`), so most of the 150
  sites would need `.and_then` closures. That costs allocations for little
  gain.
- **Evidence:** XS-1, CHK-1, CHK-4, CHK-5 (declarations), MID-2 and RIO-6.

### L9. Shared system-call idioms in the runtime C

- **`EINTR` retries.**
  - `BLORP_FS_RETRY` (`runtime/fs.brp:79`) has 47 uses. Because it lives in the
    file-system fragment, other runtime files write 23 hand loops instead:
    `tcp.brp`, `process.brp`, `console.brp`, `poller.brp`, `blocking.brp`,
    `terminal.brp` and `connection_ceiling.brp`.
  - Hoist the macro into an always-emitted fragment under a neutral name, and
    use it.
- **Non-blocking descriptors.** The `F_GETFL`/`O_NONBLOCK` pair is open-coded
  six times beside `blorp_process_nonblocking`, at:
  - `termination.brp:57`;
  - `terminal.brp:443`;
  - `blocking.brp:320`;
  - `tcp.brp:102` and `:662`.
- **A duplicated function.** `blorp_process_cancelled` and
  `blorp_console_cancelled` are identical.
- **Poller adaptors.** The four in `tcp.brp` (`:253`, `:367`, `:428`, `:507`)
  differ only by event and cancellable flag. Make them one.
- **Size:** about −90. **Risk:** medium.
  - Emitted C changes for every program that uses I/O.
  - Measure with stage-2 compilers, because `self-compile-cost` runs the seed's
    runtime.
  - Run the runtime probes and the networking end-to-end suite on macOS and on
    the Linux image.
- **Evidence:** RIO-1, RIO-3, RIO-4, RC-1 and the RC cross-area suspects. Two
  auditors found these independently.

### L10. One set of byte helpers in the library

- **The copies.** Small ASCII helpers are copied module by module:
  - a hex-digit decoder, ten times, in `hex`, `json`, `toml`, `url`,
    `network/http`, `ip_address`, `_certificate_names`, `display_width` and
    the language server;
  - `byte_is`, eight times;
  - `within`, six times;
  - the `membership` table builder, three times;
  - `segment`/`piece`, four times.
- **Change:**
  - add one internal module, `_ascii.brp`, holding these;
  - have `json`, `toml`, `url`, `media_type`, `http`, `ip_address` and the rest
    import it;
  - leave the per-module byte constants, which document intent.
- **The compiler's copies stay.** The compiler cannot import `_` modules
  (`load.brp:1411`).
- **Size:** about −230, +60. **Risk:** low.
  - The copies agree today, so behaviour does not change.
  - The library adds import edges, so compare the library suites' time in
    `make -C blorp test`.
- **Evidence:** STDLIB-1 and SYS-4.

### L11. `url` recognizes IP addresses with `network/ip_address`

- **The copy.** `url.brp:529-606` has its own `is_ipv4`, `is_ipv6` and
  helpers, used once at `:634`.
- **Change:** `network/ip_address.to_ip_address` accepts the same text except
  bare IPv4, so guard it with a colon test.
- **Size:** about −70. **Risk:** low to medium. Add a differential test over
  the existing `url` cases first.
- **Evidence:** XT-5, likely.

### One-pass UTF-8

Found after the audit: on 2026-12-23 Keith asked for runtime cleanups with a
performance component, and picked this one ahead of L9.

- **Problem.** Every runtime path that turns outside bytes into a String
  validated them with `blorp_utf8_is_valid`, which counts their scalars and
  drops the count, then counted them again in `blorp_string_from_bytes`. The
  validator also took one byte at a time, though most text is ASCII.
- **Change.**
  - `blorp_utf8_validate_count` skips whole 8-byte words of ASCII from the
    start of each ASCII run, until a word holds a non-ASCII byte.
  - `blorp_string_from_utf8` validates, counts and builds in one pass. File
    reads, argv, the current directory, environment variables and
    `Bytes.to_text` use it. Directory entries and process output pass the
    validator's count to the String they build.
  - Two paths still validate apart from building, and get the skip: `lines`
    validates every line before it allocates their list, and the `PATH`
    search validates a directory that it then joins to the program's name.
- **Measured** in instructions per byte to validate and count. Host Apple M4,
  Apple clang 21.0.0, `-O2`, 20 repetitions; retired instructions from
  `/usr/bin/time -l`, less a run that only reads the input.

  | Input | Bytes | Before | After |
  | --- | --- | --- | --- |
  | Every non-test `.brp` under `src/` and `standard_library/` | 6,869,508 | 6.90 | 0.86 |
  | French prose, 11.6% of bytes non-ASCII | 6,920,000 | 7.69 | 4.38 |
  | CJK text | 9,000,000 | 12.59 | 12.71 |
  | Latin text with an accent in every word | 4,500,000 | 9.04 | 9.16 |

  - At `-O0` the source falls from 21.11 to 2.12 and French from 22.95 to
    11.24.
  - A simpler skip, tried at every byte, cost CJK 12% and the accented
    Latin 8%. Trying it only from the start of an ASCII run keeps both within
    1.3%.
- **Tests.** The String runtime suite adds two C tests:
  - `utf8_validate_count_across_words` puts each valid and invalid case after
    0 to 16 ASCII bytes, then ends the input or follows it with 9 or 16
    more, so that the skip runs both before a case and after it.
  - `string_from_utf8` checks that both counts are set, and that bytes that
    are not UTF-8 make nothing.

  With only the skip's mask changed to miss each word's top byte, the first
  of these fails and the suite's other 82 tests pass.
- **Landed** 2026-12-23: +35 production lines, most of them the skip and its
  comment, and +85 test lines.
  - `blorp/scripts/self-compile-cost --rounds 3 --stage2`, base `365259981`,
    candidate `cb8175e45`. That is this change before its review fixes,
    which touched only a C comment and a test.
  - Allocations and peak heap are identical on the fixed input and in
    stage 2, and the stage-2 compilers emit identical C. The own source
    differs by −0.001%.
  - Instructions moved −0.26% on the fixed input, −0.51% on the own source
    and +0.05% in stage 2, all within noise at load averages near 100. A
    self-compile reads at most the 6.9 MB measured above, so the most it can
    save is about 41 million instructions, 0.2% of stage 2, which this
    noise hides.
  - Raw samples are in `build/cleanup/utf8/cost`.

### Fixed unions

Asked for by Keith on 2026-12-23: find the ordinary unions that should be
fixed unions.

- **Problem.** `fixed union` is a checked promise that a union stays plain
  data. Without it, adding a String or List payload silently turns an inline
  union into an owning one. 387 non-generic ordinary unions in production
  code (`blorp/src` and `blorp/standard_library`, no `*.test.brp`) carried no
  marker, and most never needed to be ordinary.
- **Method.** Mark all 387 `fixed`, compile with the base compiler, remove
  the marker from each union a "fixed union payload must be stored inline"
  error names, and repeat until the compile succeeds. This ran on the
  compiler (`src/main.brp`), then on a program importing each public library
  module (which loads their private modules), then on every library
  `*.test.brp` as a test suite. The last step found `_test_runner`'s three
  unions, which the first two never load. Generic unions were not touched.
  The two scripts that did this lived in the ignored `build/` and are not
  kept.
- **Counts.**
  - Newly fixed: 24 in the compiler, 10 in the library.
  - Still ordinary because the checker rejects them: 353, each holding a
    String, List, other managed payload or an ordinary record.
  - Kept ordinary by choice: none. No comment on a qualifying union says it is
    to carry managed data later.
  - Blocked by an ordinary record: 48 non-generic ordinary records hold only
    plain data (of 846), and fixing them lets 5 more unions qualify:
    `BindingError`, `ExpectedTypeSite`, `Next`, `OwnedArgument` and
    `PureTaskCall`. Measured on a scratch copy; it also fixes 48 records, so
    whether records follow is Keith's decision. Keith approved the records
    on 2026-12-23; see "Fixed records" below, which counts 47 records and 4
    unions (`Next` holds `Bytes`).
  - `*.test.brp`: 19 ordinary unions in 15 files, and about 11 of them would
    qualify (`debug.test.brp` holds a union that contains itself, so it stops
    the compile there). Not changed.
- **Identity.** The marker changes no layout. With one compiler (the base
  build), the C of the compiler's source at `c9e10aeaa` and at this change
  have the same number of lines, and differ in 7 lines, which are the
  embedded library's source text: each `BLORP_STATIC_STRING` holds a library
  file, longer by 6 bytes for each `fixed ` added. With those strings masked
  the two files are identical. The `media_type`, `http` and `http_client`
  test suites, compiled by one compiler against both library trees, give
  byte-identical C.
- **Landed** 2026-12-23: +0 production lines, +0 test lines (34 lines
  changed, none pushed past width 100).
  - `blorp/scripts/self-compile-cost c9e10aeaa HEAD --rounds 3`, candidate
    `c2c1b7b4d` before this record was added.
  - Fixed input: C identical, allocations and peak heap identical,
    instructions 22,901,534,967 to 22,889,291,384 (-0.05%).
  - Own source: allocations +112 (+0.0005%, the library text it embeds),
    instructions -0.20%, within noise at this load.
  - Raw samples are in `build/fixed-unions/cost`.

### Fixed records

Approved by Keith on 2026-12-23, after the fixed unions: "Yes, mark the
records fixed".

- **Problem.** `fixed record` is a checked promise that a record stays plain
  data. An ordinary record that holds only plain data carries no promise: a
  String or List field added later changes its storage class and nothing
  says so. It also cannot be a field of a fixed type, so it kept five unions
  from qualifying. The scratch count of 48 in "Fixed unions" was a
  scratch-copy estimate; this change re-derived it.
- **Method.** The fixed unions' fixpoint, records first. Mark every
  non-generic ordinary record in production code (`blorp/src` and
  `blorp/standard_library`, no `*.test.brp`), compile with the base
  compiler, remove the marker from the record each "fixed record field must
  be stored inline" error lands in, and repeat. The compiler reports one
  error per compile, so about 200 compiles ran. Records whose own text
  names a String, List, Dict, Set, Bytes or function field were unmarked
  without a compile, since the checker must reject them. Targets, in order:
  the compiler (`src/main.brp`, which reaches `lsp`, `format`, `doc`, `run`
  and `test`), a scratch program importing each public library module, and
  every library `*.test.brp` as one test-suite compile. Then the same loop
  for unions, then records again. A full round of both changed nothing.
  Coverage was checked by appending a fixed record with an ordinary-record
  field to each edited file and requiring the compile to name it: all 25
  edited files are reached. `debug` was left out of the import program (its
  one function name clashes with `float32.log`); it declares no record.
  The scripts lived in the ignored `build/fixed-records/` and are not kept.
- **Counts.**
  - Newly fixed records: 47, of 829 non-generic ordinary ones: 40 in the
    compiler, 7 in the library (`http`: `Status`, `Limits`, `ValueLine`,
    `StatusLine`; `time`: `Fraction`; `wav`: `WavFormat`;
    `network/_certificate_paths`: `Search`).
  - Newly fixed unions: 4, all in the compiler: `BindingError`,
    `ExpectedTypeSite`, `OwnedArgument` and `PureTaskCall`. `Next`
    (`http_server`) stays ordinary: its `KeepOpen(Bytes, Int)` holds a
    `Bytes`.
  - Still ordinary because the checker rejects them: 782 records, 568 of
    which hold a String, List, Dict, Set, Bytes or function and 214 a field
    of an ordinary record or union (`Span`, `TypeRef`, ...) or a generic
    type such as `Option`; and 351 unions.
  - Kept ordinary by choice: none. No comment on a qualifying record or union
    says it is to carry managed data later. `http.Status` and `http.Limits`
    are the only public ones, so the promise is now part of their API: a
    managed field added to `Limits` later removes the marker.
  - Uncovered files: none. The 20 generic records, the generic unions and
    every `*.test.brp` were not touched.
- **Identity.** The marker changes no layout. With one compiler (the base
  build), the C of the compiler's source at `2f6770880` and at this change
  have the same number of lines (378,224) and differ in 4 lines, each a
  `BLORP_STATIC_STRING` holding a library file, longer by 6 bytes for each
  `fixed ` added (7 in all). With those masked the two files are identical.
  The `http`, `http_client`, `time` and `wav` test suites, compiled by one
  compiler against both library trees, give byte-identical C; `http_client`
  reaches `_certificate_paths`.
- **Landed** 2026-12-23: +0 production lines, +0 test lines (51 lines
  changed in 25 files, none pushed past width 100).
  - `blorp/scripts/self-compile-cost 2f6770880 79c073a5e --rounds 3`, run at
    a host load of 13 to 17, so the instruction rows carry its noise; the
    candidate is this change's code before its record was added.
  - Fixed input: C identical, allocations (20,878,921) and peak heap
    (294,557,799 bytes) identical, instructions 22,647,861,973 to
    22,672,903,208 (+0.11%, within noise: the three base rounds alone span
    22,556 M to 22,965 M, and the compilers are built from the same C bar
    the embedded library text).
  - Own source: allocations +220 (+0.0011%, the library text it embeds),
    peak heap +1,167 bytes, instructions +0.09%.
  - Raw samples are in `build/fixed-records/cost`.

### Sub-linear membership checks

Asked for by Keith on 2026-12-23: find the membership checks that are not
sub-linear.

- **Problem.** `List.contains` and `index_of` scan the list. Where the list
  grows with the program and is checked once per item of something else that
  grows, the phase is quadratic. The compiler never used `Set`.
- **Method.** With `contains` and `index_of` renamed in `list.brp`, the
  checker named every call on a List: 92 sites in 31 files, one of them in
  the library (`path.brp`, a literal). Hand-written scans (`.any`, `.find`, a
  `for` loop looking for an equal element) were found by a native sample of a
  self-compile and of a 4,000-test program, charging each `equality for T`
  frame to its caller.
- **Change.** Five scans now use a hash:
  - `traits.summarize_family` scanned the equality candidates for each goal;
    each round now builds a `Dict[TypeHead, EqualityCandidate]` once.
  - `declarations.contains_itself` keeps its expanded occurrences in a
    `Set[StoredOccurrence]` and `first_reentry` its visited types in a
    `Set[TypeRef]`, with new `Hashable` implementations for both.
  - `source_walk.with_file` scanned every file found so far; the walk now
    carries a private `PendingWalk` with a `Set[Path]`.
  - `emit.with_entry` deduplicated callable entries with `.any`; they are now
    a `Set[CallableEntry]`.
- **Sites left alone.** 47 are bounded (a literal or closed list, a
  variant's fields, a capped list). 36 grow but are checked a bounded number
  of times per compile, body or request. 7 have the quadratic shape but no
  measured cost: `check/recursion.brp:848`, `check/bodies.brp:8250, 8815`,
  `check/signatures.brp:474` (`tests.functions`) and
  `check/permission/solve.brp:406, 963, 1009`. A `Set` for `tests.functions`
  moved a 4,000-test compile by 0.8%, within noise, and was reverted.
- **Evidence.** Samples of one self-compile, before and after:
  `summarize_family` 49 to 0, `contains_itself` 48 to 0, `first_reentry` 13
  to 0. The other two show on larger inputs:
  - `blorp format --check`, instructions per file at 1,000, 4,000 and 16,000
    files: 475 K, 529 K, 813 K before; 412 K, 390 K, 383 K after.
  - `blorp test` of one file of 250, 1,000 and 4,000 tests, without the C
    compile: 0.83 G, 2.77 G, 15.47 G before; 0.79 G, 2.69 G, 13.94 G after.
- **Landed** 2026-12-23: production +136 −80 (net +56, ceiling +80), test
  lines 0.
  - `blorp/scripts/self-compile-cost c9e10aeaa acbda1400 --rounds 3` (the
    candidate is this change's code before its record was added):
    fixed-input C and peak heap identical, allocations 20,458,495 to
    20,471,365 (+0.063%), instructions −1.56% (median of 3); own source
    allocations +0.40%, instructions −1.33%.
  - Ceiling correction, made by the coordinator under the standing
    delegation: fixed-input allocations +0.05% to +0.07%. The 12,870 new
    allocations are the hash tables themselves, one Set per declaration
    walked and one Dict per round; +0.05% was set before any measurement,
    and they buy −1.56% instructions.
  - Raw samples are in `build/membership/`.
- **Not fixed, for later.** Each needs a design, not a swap:
  - `names.same_name_table` compares a module's whole name table for each
    module appended, about 1% of a self-compile; fixed in "Name table
    identity on append" below.
  - `specialize.find_instance` compares every instance in a digest bucket,
    and every instance of a generic record shares one bucket, about 2%;
    fixed in "Specialize's instance buckets" below.

### Purity markers

Asked for by Keith on 2026-12-23: find the pure functions that are not
marked `pure`.

- **Problem.** Outside `*.test.brp`, `blorp/src` has 114 plain `func`
  declarations and `blorp/standard_library` 199. A plain function that calls
  nothing impure would look the same as one that does I/O.
- **Method.** Mark all 313 `pure func`, compile, remove the marker from each
  function the checker names, and repeat until the compile passes. A compile
  checks a library body only when the program reaches it, so the loop ran
  over the compiler, every library test suite and a whole-library check like
  `test_standard_library/whole_library.test.brp`; without that last one, 19
  functions that do I/O, such as `create_directory`, stayed `pure`.
- **Result.** None is newly pure: the checker rejects all 313, so no code
  changes.

  | | Plain `func` | `builtin` gateway | Calls an impure function | Takes a resource type | Uses `check_permission` | Calls an impure callable |
  | --- | --- | --- | --- | --- | --- | --- |
  | `blorp/src` | 114 | 0 | 114 | 0 | 0 | 0 |
  | `blorp/standard_library` | 199 | 74 | 62 | 37 | 23 | 3 |

- **Test files.** 6 of the 582 plain `func` in test files could be `pure`
  (`matches`, `expect`, `expected_tables`, `greeting`); they are left as they
  are.

### Specialize's instance buckets

Keith picked this from the membership audit's adjacent findings on
2026-12-23.

- **Problem.** Specialize indexes its function and record instances by a
  digest that only narrows a full-key comparison. A function's digest was
  its body alone, so every instance of a generic function shared one bucket;
  a record's was its origin and argument count, so every 2-tuple did. Each
  lookup compared the key with the whole bucket.
- **Change.** A function instance is indexed by its body and its type
  arguments, which are concrete when it is indexed and hash with the
  checker's `TypeRef` hash. Callables stay out, since `find_runtime_instance`
  looks up without them. A record slot is indexed like a union slot, by what
  it instantiates and each argument's head, which a pending argument and the
  instance it resolves to share; one `slot_digest` now serves both.
- **Tests.** `instance_digest.test.brp` gains a record bucket shared by
  arguments with one head, a record slot indexed while its argument was
  pending, and a function bucket shared by `same[Int]` and `same[UInt8]`.
  They count instances, so a digest that disagreed with equality would show as
  a duplicate; they pass before the change too, whose coarser digests could
  not disagree.
- **Landed** 2026-12-23: production +68 −32 (net +36, ceiling +40), test
  +68 −3. Ceilings set before measuring: C identical, allocations within
  +0.1%, instructions down.
  - `c707d3f7a`, measured below, is this change's code before its tests,
    record and two docstrings were added.
  - `blorp/scripts/instruction-profile 7cf43e792 c707d3f7a` (cachegrind,
    exact): −1.28% retired instructions, emitted C identical.
    `slot_has_record_key` 30.2 M to 9.1 M, the function key comparison
    11.3 M to 2.0 M, `list.equals` 152.6 M to 102.7 M.
  - `blorp/scripts/self-compile-cost 7cf43e792 c707d3f7a --rounds 5`, load
    average about 23: fixed-input C and peak heap identical, allocations
    +0.0035%, instructions −0.29%; own source allocations +0.019%,
    instructions −1.11%.
  - Raw samples are in `build/buckets/`.

### The ceiling walk leaves the ownership verifier

`verify.brp` was 7,263 lines, about 970 of them the walk that enforces a
manifest's `restrict_to` ceiling, which is permission policy and not
ownership.

- **Change.** The walk moves unchanged to `verify/policy.brp`.
  `verify_with_policy` is gone: `generate_c` verifies, then checks the
  ceiling on the `VerifiedProgram` when the manifest declares one, so the
  check cannot run on an unverified program. `payload_value` and
  `transfer_value` move to `own`, beside the unions they read, which replaces
  emit's private copy.
- **Landed** 2026-12-23: production +1103 −1019 (net +84), test +39 −26;
  `verify.brp` 7,263 to 6,262 lines. The line trigger was +60 and was
  corrected to +85 by the coordinator: about 70 lines are the new module's
  import block, which no cut of the walk avoids.
  - `blorp/scripts/self-compile-cost 8b8b97631 455b03658 --rounds 5`:
    fixed-input C, allocations and peak heap identical; instructions −0.48%
    fixed input and −0.14% own source, which for identical work is the
    day's noise.
  - Raw samples are in `build/self-compile-cost/`.

### One family for the Option-returning primitives

Seven pure primitives return the designated Option of a scalar or String.
Each was its own variant of `ParsedRuntimeOperation` and `RuntimeOperation`,
so `StringParseInt` was named in 24 places in 8 files and every phase
repeated seven arms that differed only in the name.

- **Change.** `OptionalOperation` names the seven, with one wrapper variant
  per union (`OptionalBuiltin`, `OptionalCall`), as `SystemOperation` has. A
  phase that treats them alike matches the wrapper once; contract, help,
  evaluate and emit still match every member, with no default arm. An eighth
  such primitive costs about 13 places in 5 files.
- **Landed** 2026-12-23: production +90 −134 (net −44, ceiling −30 or
  better), test +30 −20. Ceilings: C identical, allocations and
  instructions within +0.3%.
  - `blorp/scripts/self-compile-cost 8b8b97631 0c965f1fa --rounds 5`, twice
    (the first on `4cd28603b`, the same code before a comment changed):
    fixed-input C, allocations and peak heap identical both times;
    fixed-input instructions −0.06% and +0.47%, own source +0.54% and
    −0.85%. The signs disagree between runs, and a pure code move measured
    the same day swung −0.48%, so this is noise, not a cost.
  - Raw samples are in `build/self-compile-cost/`.
- **Followed by** `PlainOperation` for the value-in, value-out primitives,
  below.

### Name table identity on append

The other hot spot the membership audit left, beside specialize's instance
buckets.

- **Problem.** `append_module` checked that a parsed module was lexed against
  the assembly's own name table by comparing the two tables' whole key lists,
  quadratic in modules times names. Deleting the check moves a self-compile
  from 33,350,899,518 to 33,038,546,503 instructions (−0.94%, cachegrind,
  `blorp/scripts/instruction-profile`, Linux `-O2 -fno-inline`, emitted C
  identical), the most any replacement can save.
- **Why not an identity or generation number.** Blorp values have no
  reference identity, and two extensions of one table that add different
  spellings have the same length, parent and generation. A constant-time
  stamp either confuses those siblings or is a hash, which can collide. The
  defect was a fact stored twice: the lexed and parsed module carried its
  base table beside the assembly's.
- **Change.** `parse_next_module(assembly, module, source, hole)` lexes and
  parses against the assembly's names and returns a `PendingModule`, a
  `private_create` record of the module and that assembly. `append_module`
  takes it and appends to the assembly it holds, so the tables cannot differ
  and nothing compares them. `LexedProgram` and `ParsedModuleContents` lose
  `base_names`, and `names.same_name_table` is gone. The 15 test helpers that
  lexed, parsed and appended by hand call `parse_next_module`, and the shared
  `parse` helper takes source text. `test_analysis/assemble.test.brp` checks
  the identity rejection's exact diagnostic and that a module keeps its
  assembly's IDs; breaking either behavior fails only its test.
- **Cost the compiler imposes.** The ownership pass makes a parameter owned
  only when its function rebuilds that parameter's own type
  (`own.call_facts`). `append_module` rebuilds the assembly, not the
  `PendingModule`, so it borrows the pending module and the assembly inside
  stays shared. In a self-compile that costs one allocation per module, the
  `PendingModule` record itself. In `lookup_errors/append_modules`, whose
  assembly was unique, each append also builds a new assembly record and
  template list: its runtime pin moves 1,155 to 1,345.
- **Ceiling correction, made by the coordinator under the standing
  delegation: fixed-input allocations from 'not up' to +0.001%.** The 167 new
  allocations are one `PendingModule` per module. The ownership pass borrows
  it, and that compiler cost is recorded, not designed around. In exchange
  the change removes the duplicated base table and the comparison, for
  −0.94% instructions and −4 production lines.
- **Landed** 2026-12-23: production +53 −57 (net −4, ceiling +25), test
  +206 −362.
  - `blorp/scripts/self-compile-cost 7cf43e792 4b9869944 --rounds 5`; the
    candidate's production code is this change's.
  - Fixed input: C and peak heap identical, allocations 20,714,542 to
    20,714,709 (+167, +0.0008%, one `PendingModule` per module),
    instructions 23,621,484,745 to 23,399,466,423 (−0.94%, median of 5).
  - Own source: allocations +164, peak heap −0.002%, instructions −0.55%.
  - Raw samples are in `build/name-table/`.

### One result record for the parser

`parse.brp` declared `ParsedItem[item]` and `ParsedList[item]`, then 38 more
private records of the same shape, `{ payload, next: ParserState }`, each
under its own name and field name (`BinderResult.binder`, `ParsedType.written`,
`BlockResult.block`).

- **Change.** The 38 are gone. A single or optional payload is a
  `ParsedItem[T]` (`.item`), a list payload a `ParsedList[T]` (`.items`). The
  checker inferred every literal; no annotation was added. Records that carry
  a span or a second payload stay.
- **Landed** 2026-12-23: production +309 −529 (net −220, stop above −100),
  no test change. Ceilings: C identical, instructions within +0.3%.
  - `blorp/scripts/instruction-profile 70df36c3c 6e856c2b5`: emitted C
    identical; 18,531,865,064 against 18,531,865,213 instructions (+149,
    all in start-up argument and path handling, none in a compiler function).
    A parser with identical counts in every function allocates identically.

### Mocked instances come from the checker's targets

Specialize walked every translated body after translation
(`collect_mocked_functions` and five helpers) to list the instances that mock
frames target. The checker already hands it the mock targets, and each
resolves with the `find_runtime_instance` call the frames themselves use.

- **Change.** `mocked_instances` looks each checked target up; the walk is
  gone. The list is a superset in one case: a function that is reached, but
  whose only mock frame sits in a body nothing reaches, is now listed and gets
  an unused hook in a test build. Every consumer tests membership or
  emptiness. Its order is now the checker's target order.
- **Landed** 2026-12-23: production +25 −137 (net −112, stop above −80), no
  test change. Ceilings: C identical, instructions within +0.3%.
  - `blorp/scripts/instruction-profile 70df36c3c e88aefa5c`: emitted C
    identical; instructions +0.0019% (18,531,865,064 to 18,532,214,771), all
    of it allocator layout in the C library; specialize +29.
  - The superset case ran as six programs (dead frame, uninstantiated generic
    frame, generic, callable-parameter and trait-method targets): each
    compiles, verifies and passes.
- **Not done.** Of the four permissions cuts assessed, this was the only one
  worth making. Folding Pass 0 into the eval walk saves about 280 lines but
  reports flow errors before placement and ceiling errors; scope erasure in
  specialize and a worklist fixpoint cost more than they save.

### One family for the plain value primitives

28 integer, float and string primitives are pure, nongeneric and take values
to a value: no element type, no designated result, no permission. Each was a
variant of `ParsedRuntimeOperation` and again of `RuntimeOperation`, so check
and specialize each carried about 27 arms that passed one through unchanged.

- **Change.** `PlainOperation` in `syntax.brp` names the 28, with one wrapper
  per union (`PlainBuiltin`, `PlainCall`), as `OptionalOperation` has. Check's
  `accepted_operation` and specialize's `concrete_operation` have one arm for
  the family; the effect, permission and native-call matches take it as one
  pattern. Contract, help, evaluate and emit still match every member, with no
  default arm. The name is not "direct": `is_direct_runtime_target` and
  `DirectAudio` already mean other things.
- **Landed** 2026-12-23: production +392 −573 (net −181, stop above −90),
  test +267 −244, the growth being import lists. Ceilings: C identical,
  instructions within +0.3%.
  - `blorp/scripts/instruction-profile 0f7e18087 e9598834f` (the same code
    before the rename): emitted C identical; instructions −0.0020%
    (18,208,113,651 to 18,207,742,004). `evaluate.apply_operation` +248k and
    `emit.c_callable` +84k pay for the nested match.
- **Follow-up** 2026-12-24: `runtime_contract` has one `PlainCall` arm that
  states `PureEffect` and `ValueResult` once; `plain_signature` gives each
  member's parameters and result. Production +77 −118 (net −41).
  - `blorp/scripts/instruction-profile 3b5c8ad97 a6ed42691`: emitted C
    identical; instructions +0.0165% (18,376,466,471 to 18,379,502,323).
  - `blorp/scripts/self-compile-cost 3b5c8ad97 a6ed42691 --rounds 2`:
    allocations +0.046% (21,127,372 to 21,137,132), peak heap unchanged. The
    signature record and its mapped parameter list are the cost.

### One walk for a body's calls and creations

Check and specialize ask each body for the calls it makes and for the
callables and constants it creates. `append_calls` and `instance_requests`
answered in two walks, each listing every node's children.

- **Change.** `append_uses` walks once and returns `BodyUses { calls,
  requests }`: calls after a node's children, requests before them, as each
  list was. The `--release` pair is fused the same way. A test pins the call
  order; no node can be a request with a request below it, so request order
  is pinned as source order.
- **Landed** 2026-12-24: production +87 −130 (net −43), test +38 −2.
  Hypothesis: about −0.3% instructions.
  - `blorp/scripts/instruction-profile 0f7e18087 9aa9b9875` (the same code
    before renames and comments): emitted C identical; instructions −1.12%
    (18,208,113,651 to 18,003,729,636). `child_expressions` halves, and the
    list drops, appends and concats it fed go with it.
  - Sharing only the top-level flatten (`d712f8f55`) gave −0.07%: the cost
    was the per-node child lists, not the flatten.
- **Not done.** The plain and `--release` walkers stay two functions; one
  would put a predicate call on every node of the plain path.
- **Follow-up** 2026-12-24: `function_calls`, which only tests called, is
  gone (production −8); tests read `function_uses(function).calls`.

## Decisions for Keith

These are not routine cleanups. Each changes behaviour or a public API, or
adds machinery.

1. **Merge `process.Exit` and `terminal.RunExit`** (SYS-1).
   - The two have the same three variants.
   - Their `Cancelled` differs: `process` kills the child's process group,
     while `terminal` kills only the child.
   - Merging is an API change, and that difference must be kept or named.
2. **A position-aware `toml.parse`** (LOAD-2).
   - `manifest.brp:180-340` re-scans `blorp.toml` line by line only to place
     error spans. It misses multiline strings and dotted keys.
   - Spans from `toml.parse` would delete that scanner, but it is a library
     design change.
3. **TOML and `time` disagree on second 60** (STDLIB-5).
   - `toml.brp:765-950` rejects a leap second that `time.to_instant` accepts.
   - Pick one rule.
4. **A state-threading fold helper** (XS-1 class c2), such as
   `folded(values, start, step) -> Result[acc, e]`.
   - It would convert about 33 more cold loops.
   - It is one more helper to learn.
5. **Production code kept only for tests** (MID-4), about 100 lines:
   - `own.brp`'s `Labelling` variants `AllBorrowed` and
     `AllOwnedExceptPinned`, `insert_function` and `EveryCallBorrows`;
   - `unconsumed_owned_labels`;
   - `specialize`'s `runtime_signature` and `specialize()` wrappers.

   The `Labelling` variants may be deliberate test oracles.
6. **Merge the two overlap unifiers** (CHK-6, CHK-2 and XS-4).
   - `model.brp`'s `patterns_overlap` and `inference.brp`'s `types_overlap`
     apply the same rule, and no case was found where they differ.
   - Replacing one saves about 90 lines, after a differential test. Worth a
     spike.
7. **Library modules with no consumer in the repository** (STDLIB-11):
   - `glob`, `argument_parser`, `media_type`, `Set`, `toml.render`, the
     `sum_*` functions and `result.errors`.

   They are public library API under `LIBRARY_DOMAINS_PLAN.md`. The audit
   recommends keeping them, and lists them only because they were flagged.
8. **The verifier's manifest ceiling** (PV, design question).
   - `verify_with_policy` receives `manifest_coarse_ceiling`
     (`generate_c.brp:62`), which widens `Network(a.b)` to all of `Network`.
   - So the verifier checks less finely than the checker's gateway narrowing.
   - Confirm this is the intended split.

## Not recommended now

- **Merging the scheduler's three idle and park mechanisms** (RC-11): high risk.
- **Starting the join pool's workers with `blorp_thread_start`** (RC-20): it
  changes their signal masks.
- **Sharing the three PRNGs or the three `getentropy` calls**: their failure
  policies differ on purpose.
- **Generating the native error-code tables from one side** (XT-8): about 52
  codes, already pinned by literal tests. Generating them costs more than it
  saves.
- **One quoter for `json` and `toml`** (STDLIB-3, XT-10): they differ on DEL,
  and the compiler could not share the result.
- **Sharing the `blorp test` protocol constants between `_test_runner.brp`
  and `src/test`** (SYN-6): the compiler cannot import `_` modules. A shared
  argument-list builder (XT-7) is optional and small.
- **Mapping `concrete_operation` generically** (MID-3): it only moves 180
  lines.
- **A node enumeration for the concrete IR** (MID-1):
  - It would serve two of five walks.
  - All five are exhaustive, so they cannot drift silently.
  - The checked tree already has `child_expressions`.
- **One type substitution** (XS-3): the strict-by-owner and lenient versions
  are different rules.
- **Loops over `ALL_PERMISSIONS` in place of the 12-way permission ladders**
  (PV-2, SYN-5): about −60 lines, but they sit on a costed path. Measure
  first if wanted.
- **`RuntimeRequirements`' 40 Bool fields** (RIO-7): restructuring them is
  churn, not payoff.
- **The SHA-1, SHA-256 and SHA-512 drivers taking the word size as a
  parameter** (SYS-2): `_sha512` works on 64-bit words and 128-byte blocks, so
  it is not a copy. Small payoff.
- **The compiler's CLI on `argument_parser`**: it changes every usage message.
  L7's shared option reader, the cheap step, was dropped as not worth its
  indirection.
- **`display_width` in the formatter**: the formatter's one column per code
  point is a separate measure, and switching it would change formatting.

## Checked and justified

These look like duplicates but are required, so they should not be
re-investigated:
- **The constant evaluator's mirrors of runtime semantics** (debug quoting,
  Float operations). The evaluator cannot call C. L3 adds the missing test.
- **The verifier re-deriving facts beside the checker and `own`.** It is
  independent on purpose. Its `restrict_to` walk shares nothing with
  `permission/eval.brp` beyond name rendering.
- **`callable_types.type_may_carry_callable` and the verifier's
  `callable_holders`.** They answer the same question over different type
  models, for independence.
- **Cycle detection in `assemble`, `specialize`, `verify` and the checker.**
  These are different graphs.
- **`nearest_float32`, used only by tests.** `INT32_FLOAT32_PLAN.md` keeps it
  as an independent oracle, "so a wrong rounding cannot verify itself".
- **The reserved words.** `detach`, `foreign`, `alias`, `from` and `try` have
  no parser use, and are reserved in `grammar.ebnf` on purpose.

## Method

- **Pass 1:** ten Sonnet auditors read one area each, against `AGENTS.md`,
  `docs/CODE_STYLE.md` and a shared brief:
  - the runtime's concurrency core;
  - the runtime's I/O C and the emitter;
  - syntax and the small commands;
  - loading, namespaces and the tools;
  - the checker's core;
  - the checker's declarations and diagnostics;
  - permissions and the verifier;
  - the middle end;
  - the library's systems modules;
  - the library's core modules.
- **Pass 2:** two cross-area agents checked the overlaps between areas. Each
  one only one auditor had raised, or that none had confirmed.
- **Pass 3:** the coordinator verified every claim this plan rests on, against
  the code at `99d082d62`.
  - Two claims were overstated and are corrected above: SYN-10 counted 4
    "GRAMMAR" comments, not 29, and SYS-2 is not a copy.
- **Coverage:**
  - Every area had a scripted unused-name scan.
  - The long bodies of `parse.brp`, `bodies.brp`'s `elaborate_value`, most of
    `own.brp`'s insertion and the crypto arithmetic were read only in part. So
    a later pass there could find more.

The raw reports, with every finding's evidence, are in the ignored
`build/audit-2026-12-22/` of the `cleanup-audit` worktree and of the main
checkout:
- `BRIEF.md`;
- one report per area;
- `cross-text-data.md` and `cross-compiler-structure.md`.
