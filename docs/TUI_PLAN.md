# Terminal UIs: styles, keys, a cell screen and the modes behind them

Status: approved, 2026-12-02. Keith accepted TU1 to TU7 as recommended
("Accept all seven"). Written against origin/main `f20d41368`.
- **Revision 1** was reviewed once for soundness and once for ergonomics.
- **Soundness:** 3 blockers, taken:
  - `Resized` on the one-bit wake pipe;
  - a decoder neither reset nor bounded;
  - a helper making two reads, which a `first:` branch cannot hold.
- **Ergonomics:** 0 blockers and 5 should-fixes, taken:
  - keys as Strings;
  - one event union with a record result;
  - a cursor;
  - arrow names that clash;
  - positions and the drawing call.
- Every nit is taken or answered below.
- **Revision 2's soundness round** confirmed the three fixes and found 4
  should-fixes, all taken in revision 3 with no further round needed:
  - bounded pending bytes;
  - truncated UTF-8 at expiry;
  - the lone-ESC wait under short timeouts;
  - the exit drain.

This plan owns the terminal-UI domain of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md), whose LD1 puts TUIs
first.

## Problem

A full-screen terminal program, such as an editor, a file manager or a
dashboard, cannot be written well in Blorp today.

| A program that tries to | Today |
| --- | --- |
| react to the arrow keys | Up arrives as `Typed` holding the bytes 27, 91, 65 (ESC `[` A), possibly split across two reads (`terminal.brp:226`). Nothing decodes it. |
| draw coloured, bold or reversed text, or place a cursor | No styling, and no cursor control. |
| redraw only what changed | No screen model: a program rewrites every line each frame. |
| align text containing CJK, emoji or accents | Nothing measures columns. |
| use the mouse, take a paste as one event, notice focus | No mode enables them, and nothing restores them. |
| notice a resize | It polls `terminal_size()`. |
| wait for a key and for background work at once | Not until landing 5's step 5k. |

## Background

- **`TERMINAL_INPUT_PLAN.md`:**
  - landing A landed as `468cff47d`;
  - landing B, the alternate screen, is being landed by the games session.
  - Its runtime keeps one state word.
  - Every take writes one byte to a wake pipe, the only record of
    "resumed", and `blorp_terminal_drain_wake` empties it
    (`runtime/terminal.brp:104-118`).
  - SIGKILL, SIGSTOP and SIGSEGV leave the terminal raw (`:150-156`).
- **`GAMES_PLAN.md` W6:** the key decoder, which the games session lands
  with this plan's names, and `print_inline`.
- **`FIBERS_PLAN.md`'s step 5k:** a `first:` branch may be one call on a
  lent resource. A losing call must consume nothing, and a write stays
  refused. 5k lands after landing B.
- **`LIBRARY_DOMAINS_PLAN.md`:**
  - LD6 and LD7: port the legacy algorithms, and reshape each API to
    today's rules;
  - no third-party code;
  - no dimensions;
  - frameworks stay out.
- **The legacy `terminal`** (`git show 01af568c7:standard_library/src/terminal.brp`)
  decorated Strings: `bold(s)`, `red(s)`, `styled(s, List[...])`, `table`,
  `pad_left`, `pad_right` and `progress_bar`. Its `tui` module predates
  this repository.
- **Patterns today:**
  - String literals match inside constructors;
  - `Union.Variant` patterns work;
  - record patterns by field name do not exist yet (`NEXT.md`).

## Proposed solution

### 1. Styles are data

- **Types.** A `Style` is a fixed record of two colours and six attributes,
  including `strikethrough`, which the legacy had. A `Color` is `Default`,
  a palette index, or RGB.
- **Colour names.** The sixteen terminal colours are named constants, such
  as `RED` and `BRIGHT_RED`. Identifiers are American; prose is free.
- **Line output.** `styled(text, style)` writes the SGR sequence, the text
  and a reset; `colored(text, color)` is its one-colour form.
  - The legacy's `styled(s, List[...])` is gone, and so are its thirty
    one-colour functions.
  - Other styles are record updates of `PLAIN_STYLE`.
- **Why data.** Escape codes inside a String break width and diffing.
- **Colour support.** Detecting it (`NO_COLOR`, `COLORTERM`) waits for
  environment variables (the domains plan's step 3).

### 2. Display width, from the Unicode Character Database

`display_width(text)` counts columns per code point:
- **0** for combining marks, format characters such as ZWJ, and other
  zero-width code points;
- **2** for East Asian Wide and Fullwidth, and for emoji with emoji
  presentation;
- **1** otherwise.

`truncate_to_width(text, columns)` and `pad_to_width(text, columns)` (which
pads on the right) use the same rule.

- **The generator** is a Blorp program in `blorp/scripts/`. It reads the
  UCD files of one pinned Unicode version, checked by SHA-256, and writes
  range constants, with Unicode's licence notice, into the library. The
  data is Unicode's, and the code is ours (TU2).
- **Not handled: grapheme clusters.** A ZWJ emoji sequence measures as its
  parts, as `wcwidth` does. The README says so.

### 3. Keys and events, decoded purely

**The types.**
- A `Key` is one of:
  - `Character(String)`, one code point, so `Character("q")` is a pattern;
  - `Enter`, `Tab`, `Backspace`, `Escape`;
  - `ArrowUp`, `ArrowDown`, `ArrowLeft`, `ArrowRight`, named so a game's
    own `Up` does not clash;
  - `Home`, `End`, `PageUp`, `PageDown`, `Insert`, `Delete`;
  - `Function(Int)`;
  - `Unrecognized(Bytes)`.
- A `TerminalEvent` is one of:
  - `KeyPressed(Key, Modifiers)`, where `Modifiers` is a fixed record of
    `shift`, `alt` and `control`;
  - `Pasted(String)`;
  - `Mouse(MouseReport)`;
  - `FocusGained` and `FocusLost`;
  - `Idle`, `Resumed`, `Resized` and `Closed`, the `read_input` outcomes,
    so one union carries everything a loop handles.

**Reading** (TU4, TU5). `read_events(terminal, decoder, timeout)` makes
exactly one `read_input` call and returns a record of events and the next
decoder.
- The decoder is pure Blorp and threaded, as `random`'s generator is.
- **A lone ESC.** The decoder counts how long it has waited with one
  pending.
  - The read's deadline is the smaller of the caller's timeout and what is
    left of a 25 ms constant.
  - A read that finds nothing adds its wait to the count. Once the count
    reaches 25 ms, the ESC becomes `Escape`; before that, the read returns
    `Idle` with the ESC kept, so a 16 ms frame loop gets `Escape` on its
    second frame.
  - No second read is made, so `read_events` is one call, which a 5k
    `first:` branch can hold. A losing call consumes nothing, and the
    caller keeps its decoder and its count.
- **Decoding is total and bounded.** The pure `decode(decoder, input, kind)`
  underneath:
  - aborts a CSI or SS3 sequence at ESC or a control byte;
  - caps a sequence's parameters and digits, saturating rather than
    wrapping, so mouse coordinates never go negative;
  - caps the bytes it holds: a sequence that reaches the cap comes back as
    `Unrecognized`, and the decoder returns to its ground state;
  - delivers a paste longer than a named cap as several `Pasted` events;
  - replaces invalid UTF-8 with U+FFFD in characters and pastes;
  - returns any other unknown sequence whole as `Unrecognized`.
- **Resets.** On `Resumed` and `Closed`, the decoder resets: pending bytes
  become `Unrecognized`, and an open paste ends with what it has. The
  give-back's `tcflush` dropped the rest, so nothing completes them.
- **What expires with the timeout:**
  - a lone ESC is `Escape`;
  - ESC and one byte that starts no sequence is that key with `alt`;
  - an unfinished CSI or SS3 is `Unrecognized`;
  - an unfinished UTF-8 character, alone or after ESC, is U+FFFD, with
    `alt` after ESC.
- **Bytes the console kept.** Bytes that `read_line` or `read_exact` left in
  the console's buffer reach a decoder that `Resumed` has just reset. That
  is accepted.
- **Recognized sequences:**
  - CSI and SS3 cursor and editing keys, including the `~` and letter forms
    of Home and End, with xterm's `;m` modifiers;
  - F1 to F12;
  - SGR mouse reports (1006), and legacy X10 ones, for a terminal that
    ignores 1006.
- **Control characters.** They are Ctrl+letter, but Tab, Enter (13) and
  Backspace (127) keep their names. ISIG stays on, so Ctrl-C, Ctrl-Z and
  Ctrl-\ never arrive as keys.
- **Sharing with windows.** The `Key` vocabulary is shared with W3's window
  adapter, which adds its own events (TU4).

### 4. A screen of cells, drawn by difference

- **A `Screen`** has a size, a row-major List of cells, and
  `cursor: Option[Position]`. A `Position` is `column` and `row`, zero-based,
  matching `TerminalSize`'s names.
- **A cell is a union:** a glyph with its style, or `Continuation`, the right
  half of a wide glyph. Writing over either half clears both.
- **Building one:** `blank(size)`, `put_text(screen, position, text,
  style)` (clipped by display width), `fill`, and `place_cursor`.
- **Drawing:** `terminal.show(shown, next)` writes the difference and
  returns `next`, the screen the terminal now shows.
  - Taking the `Terminal` means it runs only inside a scope.
  - The pure `difference(shown, next) -> Bytes` underneath is what the tests
    check.
  - **Never relying on the terminal:**
    - it moves the cursor absolutely after every wide or emoji cell, so a
      terminal whose width table differs cannot shift a run;
    - it never relies on line wrap: the screen scope turns auto-wrap off
      (DECAWM, `?7l`) and the restore turns it back on;
    - a redraw starts with an SGR reset and an absolute move, because a
      signal handler's restore can land mid-frame.
- **After `Resumed` or `Resized`,** the program draws over `unseen(size)`,
  which matches nothing.
- **What a glyph holds is TU3.**

### 5. Modes, and their restore

`with_alternate_screen(body, on_error)` keeps landing B's signature.
`with_screen_modes(modes, body, on_error)` takes a `ScreenModes` record:
- mouse reporting: `Off`, `Clicks` (1000), `Drags` (1002) or `Motion`
  (1003), always as SGR (1006);
- bracketed paste;
- focus reports.

Both enter the one full-screen scope, so G26's one scope at a time holds.
Mouse reporting is off unless asked for, since it takes over the terminal's
text selection.

**The runtime's part.**
- **An Int across the boundary.** The native boundary takes no Bool and no
  record, so `ScreenModes` crosses as an Int built from named bit
  constants.
- **What it keeps.** Landing B's `screen` flag becomes that mask, and its
  enter and leave strings become two static buffers built at entry, under
  the claim.
- **Give-back** writes the leave buffer: modes off, auto-wrap on, then the
  alternate screen's exit.
- **A take after a continue** writes the enter buffer.
- **Reports already in flight.** A mouse or focus report the terminal sent
  before it handled the disable can still reach the shell.
  - **On a normal scope exit with mouse or focus reporting on,** the leave
    makes three steps, outside the claim and still in raw mode:
    - it writes the disable;
    - it `poll`s standard input until 50 ms pass with nothing new;
    - it drains, then restores the settings.

    No other user of the terminal exists then, since the body has returned.
  - **A signal handler cannot wait,** so the README documents the stray
    bytes.
- **What it cannot restore:** SIGKILL, SIGSTOP and SIGSEGV still leave the
  terminal changed, as today.

**`Resized`** (TU7).
- **One pending flag per kind.** The wake pipe stays a doorbell, and the
  runtime keeps an atomic flag for "resumed" and another for "resized".
  - The SIGWINCH handler sets "resized" and rings the bell.
  - A take sets "resumed" and rings it.
- **Order.** A handler sets its flag before it rings.
- **Reading the flags.** After draining the pipe, `read_input` reads and
  clears the flags, each with an atomic exchange.
  - A drained bell with no flag set keeps waiting. Today any wake byte
    means `Resumed` (`runtime/console.brp:371`), so TU-E changes that.
  - "Resumed" comes first and also clears "resized", since both mean
    "redraw everything and read the size again".
  - Otherwise "resized" is returned.
  - Entry clears both.
- **A discarded result.** Where landing 5 discards a cancelled task's
  completed result, it sets the flag back and rings the bell, for
  `Resized` as for `Resumed`.

So no resize is lost, none is reported twice, and none hides a resume.

### The event loop, before and after concurrency

- **Before landing 5:** one loop calls `read_events` with a frame-length
  timeout.
- **After 5k:** a `first:` branch holds `read_events` on the lent terminal,
  beside a deadline.
- **After landing 6:** also beside a channel of results.

## Code

These are sketches; their names are decided under TU1 to TU7.

```blorp
fixed union Color:
    Default
    Indexed(UInt8)                  -- the 256-colour palette; 0 to 15 are the terminal's own
    Rgb(UInt8, UInt8, UInt8)

fixed record Style {
    foreground: Color,
    background: Color,
    bold: Bool,
    dim: Bool,
    italic: Bool,
    underline: Bool,
    strikethrough: Bool,
    reverse: Bool
}

RED: Color = Indexed(1)

pure func colored(text: String, color: Color) -> String:
    styled(text, { PLAIN_STYLE | foreground = color })
```

A whole program, the plan's acceptance example: bold red "hello" at
column 5, row 2, until `q`, Escape or the window closes.

```blorp
pure func hello(size: TerminalSize) -> Screen:
    blank(size).put_text({ column = 5, row = 2 }, "hello", { PLAIN_STYLE | foreground = RED, bold = True })


func current_size() -> TerminalSize:
    terminal_size().get_or({ columns = 80, rows = 24 })


func run(terminal: Terminal) -> Result[Void, String]:
    var shown = terminal.show(unseen(current_size()), hello(current_size()))
    var decoder = new_decoder()
    var open = True
    while open:
        read = terminal.read_events(decoder, seconds(60))
        decoder = read.decoder
        for event in read.events:
            match event:
                KeyPressed(Character("q"), _) | KeyPressed(Escape, _) | Closed: open = False
                -- The size may have changed: read it again and redraw everything.
                Resumed | Resized: shown = terminal.show(unseen(current_size()), hello(current_size()))
                _: void
    Ok(void)


func main() -> Int:
    match with_alternate_screen(run, pure func(error: TerminalError) -> String: "${error}"):
        Ok(_): 0
        Err(message):
            print_error(message)
            1
```

After 5k and landing 6, a loop waits for whichever comes first:

```blorp
func next_event(terminal: Terminal, decoder: KeyDecoder, reports: Channel[Report]) -> First[Event]:
    first:
        timeout(milliseconds(250))
        Input(terminal.read_events(decoder, seconds(60)))    -- one call on a lent resource (5k)
        Loaded(reports.receive())                            -- one channel operation
```

## Scope and non-goals

- **In this plan:** styles, width, keys and events, the screen with its
  cursor, the modes with their restore, `Resized`, and the README's loop
  examples.
- **Not in it:**
  - widgets, layout, tables and progress bars (LD6);
  - grapheme clusters;
  - window titles, which can't be restored portably;
  - a bell, which is one `print_inline("\u{7}")`;
  - terminfo, since every target speaks xterm's sequences, as the restore
    already assumes;
  - Windows consoles.
- **Owned elsewhere:**
  - landing B, the decoder's landing and `print_inline`: the games session;
  - step 5k: the concurrency session;
  - pixel graphics in a terminal: W9.

## Decisions for Keith

- **TU1. Styles as data.** `Style` and `Color`, `styled` and `colored`, and
  the sixteen colour constants. The legacy's one-colour functions are not
  ported. **Recommended:** yes.
- **TU2. Width tables generated from the Unicode Character Database.**
  - The generator is a Blorp script with pinned, hashed inputs, and its
    output is checked in with Unicode's licence notice.
  - The data is Unicode's, and no third-party code runs or links.
  - **Alternatives:** hand-written ranges, which are error-prone; or every
    code point one column, which breaks CJK and emoji.
  - **Recommended:** generate.
- **TU3. What a glyph holds.**
  - (a) One code point and a style: plain data, no allocation per cell.
    It drops combining marks, though, so decomposed text such as macOS
    file names (NFD) renders wrongly, and Blorp has no normaliser.
  - (b) A String and a style: combining marks and clusters fit, at an
    allocation per cell, 12,000 for a 200×60 screen.
  - **Recommended:** (b), unless a measurement of both on a 200×60
    difference shows (b) costs more than twice (a).
- **TU4. Reading keys.**
  - **(a)** The pure decoder threaded through one-read `read_events`, which
    `first:` can hold, with one `Key` vocabulary shared with W3.
  - **(b)** The runtime holds pending bytes: no decoder for users, but new
    runtime state, a way to put bytes back, and a timer in C for the lone
    ESC.
  - **Recommended:** (a).
- **TU5. A lone ESC** waits 25 ms, inside the one read, before it is
  `Escape`. With no wait, Alt+key and split arrows decode wrongly. The
  wait can misread an arrow on a very slow link as Escape and keys, and
  the README says so. **Recommended:** wait.
- **TU6. Modes through `with_screen_modes`.** It shares the one full-screen
  scope with `with_alternate_screen`, whose two-argument form stays.
  Auto-wrap is off in both. **Recommended:** yes.
- **TU7. `Resized` as a read outcome,** with a flag per kind, and "resumed"
  absorbing a "resized" pending with it. **Recommended:** yes.

## Landings

| Landing | What | Owner | Waits on |
| --- | --- | --- | --- |
| TU-A | styles, `styled`, `colored` and the colour constants | this lane | TU1 |
| TU-B | width tables, their generator, `truncate_to_width` and `pad_to_width` | this lane | TU2 |
| TU-C | the decoder and `read_events` | the games session (W6) | TU4, TU5 |
| TU-D | the screen, `difference` and `show`, after the cell measurement | this lane | TU3 |
| TU-E | the modes, auto-wrap, and `Resized` | this lane | landing B; TU6, TU7 |
| TU-F | the README's loop examples | landed with concurrency landing 6j (`STREAMS_AND_CHANNELS_PLAN.md`) | 5k, landing 6 |

**TU-E's place.**
- It lands right after landing B, before 5c and 5f.
- 5c turns `read_input` into a generated job, and 5f makes it cancellable;
  both change `runtime/terminal.brp`'s wake handling (`FIBERS_PLAN.md`,
  "Order").
- 5f then carries the discard rule for `Resized`.

TU-A, TU-B and TU-D are library-only, and run beside landing 5.

## Results

**TU-A, styles (2026-12-02).**
- **What landed:** `style.brp`, with `Color`, `Style`, `PLAIN_STYLE`, the
  sixteen colour constants, `styled`, `colored` and `style_sequence`, as
  section 1 sets out. The module is an explicit import, not in the prelude.
- **One refinement of the brief:** `style_sequence(PLAIN_STYLE)` is the
  plain reset `ESC[0m`, not `ESC[0;m`, since an empty parameter list joins
  to nothing after the reset.
- **Size:** production +193 lines, tests +180.
- **Tests:** 17 component tests check exact bytes at every colour boundary
  (indexes 7, 8, 15 and 16; RGB 0 and 255). Changing underline's parameter
  failed exactly the three tests that use it.
- **Gates:** `make -C blorp test` passed with no e2e ceiling exceeded, and
  the dispatched Seed workflow ran on the landing branch.

**TU-C, keys (2026-12-02).**
- **What landed:** `keys.brp`, with `Key`, `Modifiers`, `NO_MODIFIERS`,
  `MouseButton`, `MouseAction`, `MouseReport`, `TerminalEvent`, `KeyDecoder`,
  `DecodedEvents`, `ESCAPE_WAIT`, `SEQUENCE_LIMIT`, `PASTE_PIECE_LIMIT`,
  `new_decoder`, `read_deadline`, `decode` and `read_events`, as section 3
  sets out. The module is an explicit import, not in the prelude.
- **One refinement of the brief:** `decode(decoder, input, waited)` takes the
  read's wait duration alongside `read_deadline(decoder, timeout)`, so callers
  that drive `read_input` directly share the 25 ms lone-ESC accumulator without
  a second clock.
- **Size:** production (`standard_library/keys.brp`) +961 lines, tests
  (`test_keys.brp`) +907.
- **Tests:** 40 component tests covering CSI/SS3 cursor and editing keys, F1
  to F12, xterm modifiers, SGR (1006) and X10 mouse reports, control keys, Alt,
  focus reports, valid/invalid/split UTF-8, bounded sequences at
  `SEQUENCE_LIMIT`, bracketed paste pieces and flush splitting at
  `PASTE_PIECE_LIMIT`, resets on `Resumed`/`Closed`, and sub-25 ms expiry
  (all passing with 0 leaks). Review caught overlong paste flushes exceeding
  `PASTE_PIECE_LIMIT` and an off-by-one blind spot at `SEQUENCE_LIMIT`; both
  were fixed and covered by tests.
- **Cost (`self-compile-cost` vs `5624ebccd`, 3 rounds, host Darwin arm64,
  Apple clang 21.0.0, samples in `build/games/keys/self-compile-cost`):**
  fixed-input allocations `13,737,416` (`+0.0000%`), peak heap `203,653,250` B
  (`+0.0000%`), instructions `+0.0078%`, fixed-input C identical
  (`bd5041f3a254a3d2`); own-source allocations `+0.0103%`, instructions
  `+0.0559%` from embedding `keys.brp`.
- **Gates:** `make -C blorp test` passed (4,339 checks, 0 failures, no e2e
  ceiling exceeded; log `build/games/keys/make-test-final.log`), and the
  dispatched Blorp/Seed workflow ran on `games/keys-decoder`.

**TU-E, screen modes, auto-wrap and `Resized` (2026-12-02).**
- **What landed (in two parts around a seed rotation, since `blorp run` imports
  `terminal.brp`):**
  - **TU-E0 (compiler, runtime and pty suite):** `terminal.enter_screen_modes`
    taking a mode bitmask (`Int`); `struct blorp_terminal` replaces its
    `screen` flag with `modes`, static 64-byte `enter_escapes`/`leave_escapes`
    buffers (including DECAWM `?7l`/`?7h`, SGR mouse `?1000`/`?1002`/`?1003` +
    `?1006`, bracketed paste `?2004` and focus `?1004`), and atomic
    `resumed_pending`/`resized_pending` flags; `SIGWINCH` sets `resized_pending`
    and rings the wake pipe; `read_input` drains the pipe, checks `Resumed`
    first (clearing `Resized`), then `Resized` (`tag 4`), and keeps waiting on
    a bare bell; normal `leave` with mouse or focus reporting on writes the
    disable escapes outside the claim in raw mode and drains stdin until 50 ms
    pass with nothing new (`select` on macOS for `/dev/tty`, `poll` elsewhere).
  - **TU-E1 (library, tests and docs):** `MouseMode`, `ScreenModes`,
    `PLAIN_SCREEN_MODES`, `with_screen_modes` and `TerminalInput.Resized` in
    `standard_library/terminal.brp`; `TerminalInput.Resized ->
    TerminalEvent.Resized` (without resetting pending input) in `keys.brp`;
    README and library README updates.
- **Soundness review & mutations (TU-E0):** Pro soundness review found 0
  blockers and 1 should-fix (macOS `poll` returning `POLLNVAL` on `/dev/tty`,
  fixed with `#ifdef __APPLE__` `select`). Four targeted mutations (`?7l`
  removed, `Resumed` not absorbing `Resized`, 50 ms drain disabled, bare bell
  reporting `Resumed`) each failed their named pty case.
- **Cost (TU-E0 `self-compile-cost --stage2` vs `dc452703a`, 3 rounds, Darwin
  arm64, Apple clang 21.0.0, samples in `build/games/tui-e0/self-compile-cost`):**
  fixed-input and stage-2 allocations `+0.0000%`, peak heap `+0.0000%`,
  fixed-input instructions `-0.0679%`, stage-2 instructions `-0.0371%`,
  stage-2 fixed-input C identical (`d0700bdf17fa1264`).
- **Tests:** pty suite grew from 55 to 66 cases (both ASan/UBSan and `-O2`),
  plus library decoder/encoder/keys/e2e cases; full `make -C blorp test` and
  dispatched Blorp/Seed CI passed for both halves.

**TU-B, display width (2026-12-02).**
- **What landed:**
  - `display_width.brp`: `display_width`, `truncate_to_width`,
    `pad_to_width` and `codepoint_width`;
  - the generated, internal `_display_width_tables.brp`;
  - its generator, `blorp/scripts/generate_display_width_tables.brp`.
- **The tables** come from UCD 18.0.0 (`EastAsianWidth.txt`,
  `DerivedGeneralCategory.txt`, `emoji-data.txt`, and Unicode License V3
  verbatim in the header).
  - The inputs are pinned by `blorp/scripts/display_width_inputs.sha256`
    and checked with `shasum -a 256 -c` until Blorp has SHA-256.
  - The boundaries are packed as String constants, decoded by bisection.
  - The review decoded both tables against all 1,114,112 code points: 0
    mismatches.
- **The compile-cost ceiling:** corrected from +15% to +30% instructions,
  for a program that imports the module and calls `display_width` once.
  That's a coordinator's routine correction under the standing delegation.
  The 15% was set without a spike, and the reachable API alone measured
  +26%.

  | Variant | Instructions | vs. no import (73M) |
  | --- | ---: | ---: |
  | tables as a list constant | 132M | +81% |
  | tables packed as Strings (landed) | 94M | +27% to +29% |
  | tables as generated code | 523M | 7× |
  | the API alone, with a six-entry table | 92M | +26% |

- **Run time:** 7.3 ns a byte at `-O2` (1.4 MB of mixed ASCII, CJK, emoji
  and accents in 10.3 ms, a median of 3), so a 200×60 screen of text, about
  36 KB, takes about 0.26 ms. The list form wasn't kept, so this is an
  absolute figure, not a comparison.
- **Where the rule differs from common `wcwidth`,** as written, for a
  follow-up decision:
  - U+00AD, the soft hyphen, is 0;
  - U+1160 to U+11FF, Hangul jamo, are 1;
  - other visible format characters, such as U+0600 to U+0605, are 0;
  - unassigned code points in wide blocks are 2.
- **Size:** production 189 lines hand-written, plus the generator's 514;
  generated 76; tests +336.
- **Gates, on the original commit:** `make -C blorp test` passed with no e2e
  ceiling exceeded, and the dispatched Seed workflow ran on the landing branch.
- **Replayed onto `df4450270`:** the commit was rebased onto main after its
  lowercase generics, `---` doc blocks and permissions rules. The public
  functions have doc blocks, the generator's `main` runs its file and console
  calls in `allow` blocks, and the tables are now the internal
  `_display_width_tables.brp` with `--` comments (like `_sha_blocks`), so the
  licence no longer needs a `---` check; the data is unchanged. The compile
  cost measured again at +28% (86M to 110M instructions, median of 3).

## Risks and unknowns

- **Compile cost.** A constant of about a thousand ranges is evaluated by
  every compile that imports it (`CTFE_PLAN.md`), and every module adds to
  the embedded library. TU-B measures both, and falls back to ranges
  written as code.
- **Terminal variance.** Terminals differ on rarer sequences. Unknown ones
  come back whole, and nothing depends on wrap or on the terminal's width
  table.
- **A paste containing the end marker** ends early. Terminals are expected
  to strip it from pasted text, and the README says so.
- **The restore** is code with five rounds of soundness review behind it.
  TU-E adds a mask, two static buffers and two flags, not a second state
  word, and gets its own soundness review.

## Testing

- **Pure layers** get component suites under
  `blorp/test/test_standard_library/`:
  - exact SGR bytes;
  - widths checked against known code points from the UCD as an
    independent oracle, such as U+4E00 (2), U+0301 (0), U+1F600 (2) and
    U+00E9 (1), not against the generated tables;
  - every sequence, split at every byte boundary across two reads;
  - the resets on `Resumed` and `Closed`;
  - the caps: oversized parameters, an endless parameter list, and a paste
    longer than the cap;
  - expiry of a lone ESC, of ESC plus a byte, and of a partial UTF-8
    character, with timeouts shorter than 25 ms;
  - `difference`'s exact bytes, with wide glyphs at the right edge and the
    bottom-right cell.
- **TU-E** extends landing A's pty fixture:
  - each exit path writes the disable sequences of the modes it entered;
  - a resize during a stop reports `Resumed` once and no `Resized`;
  - two resizes report one `Resized`;
  - a bell with no flag set keeps the read waiting;
  - an exit with mouse reporting on leaves no report bytes in the shell's
    input.
- **Gates** per `blorp/AGENTS.md`, with stage-2 measurement for TU-E.

## Acceptance criteria

- [x] The soundness reviewer confirms the three blocker fixes (round 2).
- [x] Keith's answers to TU1 to TU7 are recorded below.
- [x] A NEXT.md entry exists, and the games session has the names for TU-C.
- [ ] The acceptance program above compiles and runs once TU-A to TU-D
      land; TU-E adds `Resumed` and `Resized` to it.

## Decisions

**Keith, 2026-12-02,** on revision 3: "Accept all seven". TU1 to TU7 are
decided as recommended:
- **TU1:** styles as data.
- **TU2:** width tables generated from the Unicode Character Database.
- **TU3:** a String per glyph, unless the measurement shows it costs more
  than twice a code point.
- **TU4:** the pure decoder, threaded through one-read `read_events`, with
  one `Key` vocabulary shared with W3.
- **TU5:** the 25 ms lone-ESC wait.
- **TU6:** `with_screen_modes` beside the two-argument
  `with_alternate_screen`, with auto-wrap off in both.
- **TU7:** `Resized` as a read outcome, with a flag per kind.
