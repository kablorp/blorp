# Making Blorp ready for games

Status: revision 16, 2026-12-02.
- **Revisions 1 to 6:** two rounds of soundness and ergonomics review, then
  focused soundness reviews of each FFI change.
- **Revision 7** reframes the plan, at Keith's word:
  - It makes Blorp ready for games in general. It builds no particular game,
    and favours no type of game.
  - The prototype that found these needs is evidence, not a goal.
  - Its code is reference, not a deliverable.
- **Revision 8,** at Keith's word: a structured result from C comes back as
  CBOR, which Blorp decodes, instead of a fixed byte layout (G23, G24).
- **Revision 9,** at Keith's word: after W5's seed rotation, the math
  functions move into `float.brp` and `int.brp`, and `math` is deleted
  (G1).
- **Revision 10:** terminal input's design, `TERMINAL_INPUT_PLAN.md`, is
  approved (G25 to G33).
- **Revision 11:** G1 landed before W5 (`5cb9f14a5`), because the pinned
  seed already hosts the math labels. `sqrt` is renamed `square_root`
  (Keith, 2026-11-29).
- **Revision 12,** at Keith's word: the window library is generic, with one
  Blorp API over our own small C adapter per platform and no third-party
  library (G34). The plan recommends that Spike W and W3 cover macOS and
  Linux's X11 together.
- **Revision 13,** at Keith's word (2026-12-02, `LIBRARY_DOMAINS_PLAN.md`
  LD8): W3's window library is a first-party reference adapter outside the
  standard library, kept in this repository as modules a program copies
  in. W9's frame type, drawing and image formats stay in the library.
- **Revision 14,** at Keith's word (2026-12-02, `LIBRARY_DOMAINS_PLAN.md`
  LD9): the FFI is the only way out of Blorp that a program controls, and
  `builtin(...)` bodies are allowed only in the standard library (G35).
- **Revision 15,** 2026-12-02: Spike W ran on macOS and X11 ("W1 results").
- **Revision 16,** 2026-12-02: W2's own plan, `FFI_PLAN.md`, is proposed;
  the sketches here follow its spelling and symbol rule.

Keith decides the items marked **G**. The rest are recommendations.

## Goal

Blorp should be a good language for writing games of any kind: real-time or
turn-based, in a terminal or a window, simple or simulation-heavy. This plan
lists the capabilities that takes, as general language, library and tooling
work. Each one is useful outside games too.

**What "ready for games" means here:**
1. **Numbers and math:** Float functions, conversions, bit operations, and
   32-bit numbers.
2. **Randomness:** a pure, seeded, reproducible generator, and a way to get
   a seed.
3. **Time:** durations, a monotonic clock, and sleeping to a deadline.
4. **The terminal:** raw input with a timeout, the window size, and a
   full-screen mode that restores the terminal on every exit the runtime
   controls.
5. **A window:** open one, present a frame, read keyboard and mouse events.
6. **Drawing in Blorp:** frames, shapes, text and images, as libraries.
7. **Parallel work** that pays off at the sizes games use.
8. **C libraries,** called safely, through an FFI.
9. **Everyday ergonomics:** library conveniences, and the language and
   tooling friction that slows writing such programs.

**The principle** (Keith, 2026-11-27): as much as possible in Blorp. The OS
appears only behind small C adapters.

**Not in scope yet:**
- audio;
- networking;
- GPU rendering;
- asset pipelines;
- engines;
- gamepads and touch input;
- any particular game;
- recommended, not decided: Microsoft Windows, until Blorp's runtime runs
  there. It is POSIX today (pthreads, termios, `select`), and CI covers
  macOS arm64 and Linux x64 and arm64;
- recommended, not decided: a native Wayland window. X11 serves Wayland
  desktops through XWayland.

Saving and loading is already covered by `files`. Images are decoded and
encoded in W9; asset pipelines are not.

Int32, Float32 and the FFI prepare the ground for audio and the GPU.

## Evidence

A prototype found these needs. It was a real-time 2D simulation played in a
terminal, written against an unmerged branch. It exercised capabilities 1 to
4 and 7, and logged every rough edge it met. This plan uses its findings,
not its code.

**What it measured,** on an Apple M4 with 4 performance and 6 efficiency
cores, at `-O2`:

| What | Figure |
| --- | --- |
| 1,024 bodies, 20 steps of direct gravity, 1 thread | 0.0192 s, 1.09× C with libm |
| The same on 4 threads | 0.0072 s |
| A per-frame update of about 250 bodies, 16 `parallel_map`s a frame | 0.13 ms on 1 thread, 0.29 ms on 4, 2.8 ms at the default 10; 8.1 s of system CPU in a 1.7 s run |
| One `parallel_map` of 4,096 elements of about 8 square roots each | 31 µs on 1 thread, 14.9 µs on 2, 27.7 µs on 4, 329 µs on 10 |
| `map` of the same | 61 µs, twice `parallel_map` on one thread |
| Its tests | 0.6 s on 1 thread, 14 s at the default thread count |
| One frame at 160×48 terminal cells | update 4.6 ms, drawing 0.43 ms, output 0.09 ms and 6.8 KB; 29.7 fps |
| Determinism | the same state hash at 1, 2, 4 and 10 threads |
| Compiling it | `blorp compile` 0.23 s; clang `-O2` 0.80 s for 984 KB of C |

**What worked, and should stay:**
- fixed records and unions held inline;
- determinism with no effort;
- `concurrent:` reading naturally;
- updates in place through a private-variant wrapper;
- help lines that were mostly right.

**Where the evidence lives:** only on Keith's machine, in ignored files:
- the friction log,
  `.claude/worktrees/gravity/scratch/gravity/game/FRICTION.md`;
- its review notes, `.claude/worktrees/gravity/scratch/gravity/REVIEW.md`;
- the measurements, in `build/gravity-evidence/`.

This plan quotes what an implementer needs.

**Reference code:**
- Branch `gravity/prototype` (13 commits on `94b463fda`, unpushed) has a
  reviewed implementation of most of W0: math, bits, random, a clock, and
  terminal input.
- A W0 landing may borrow from it, but nothing here depends on it.
- Main has moved since: union destructuring is gone, and a new seed is
  pinned.

## Decisions so far

**Keith, 2026-11-27:**
- **Randomness:** pure functions, given one seed from IO.
- **Graphics:** as much as possible in Blorp. A terminal view came first, as
  a proof of concept.
- **Math:** the math functions are wanted.
- **A window needs an FFI,** and the FFI goes in this plan.
- **Order:** this work comes first, in other sessions.
- **Int32 and Float32** land before the FFI (G13).
- **The FFI:** minimal and safe (G3 to G11).
- **Revision 7:** the plan is game-agnostic.

**Keith, 2026-11-30:** the window library is generic, over our own C
adapters, with no third-party dependencies (G34).

**Earlier decisions this plan must respect:**
- **2026-10-02, reconfirmed 2026-10-15** ("let's enforce it"): no
  shadowing. G15 asks whether to relax it.
- **2026-10-15:** "`?=` should not be valid in `if` expressions, `match`
  expressions, loops, or while conditions." This plan does not reopen it.
- **2026-11-02:** the legacy second standard library is gone, and only
  `blorp/standard_library` is maintained.
- **The compiler's source keeps to the bootstrap subset,** which has no FFI
  (`blorp/AGENTS.md`, "Scope").

## The workstreams

Each names its owning document, where one already exists.

| # | Workstream | Capability | Size | Depends on | Owner decisions |
| --- | --- | --- | --- | --- | --- |
| W0 | Core libraries: math, bits, randomness, time, terminal input | 1 to 4 | medium, several landings | none | G1, G2 |
| W1 | Spike W: a window in plain C, on macOS and X11 | 5 | small | none | G34 |
| W2 | The FFI, in its own plan | 8 | large | W1, W5; the `Bitwise` trait (W0's `bits`) and W6's `to_bits` and `float_from_bits` for its `cbor` decoder and `binary` encoders; F3 after `RUN_AND_TEST_PLAN.md`'s CLI landing | G3 to G11, G23, G24 |
| W3 | The window library | 5 | medium | W1, W2 | G34 |
| W4 | The pool on small maps, and `map`'s cost | 7 | medium | `CONCURRENCY_PLAN.md`; W0's clock for an in-process probe | none |
| W5 | Int32 and Float32, in their own plan, before W2 | 1 | medium, with a seed rotation | `UINT8_BYTES_PLAN.md`'s pattern | G12, G13 |
| W6 | Library gaps | 9 | small, several landings | W0, for rows that extend its modules | G14 |
| W7 | Language friction | 9 | one landing per item | the items | G15 to G21 |
| W8 | Tooling friction | 9 | small | none | G22 |
| W9 | Drawing in Blorp | 6 | medium | W0; W3 for windows | none |

**The order of the large pieces:**
1. W0;
2. W5 and W1, beside each other;
3. W2;
4. W3;
5. W9, whose terminal half can start after W0.

Int32 and Float32 come before the FFI, so that the FFI's first version
carries them (Keith, 2026-11-27).

**What can run beside what:**
- W7, W8, and W6's rows that need nothing from W0, beside everything.
- W4 once W0's clock has landed, or earlier if its probe times whole runs
  from outside.
- W5 and W1 beside each other.

## Handing this plan to an implementer

The decisions are settled (see "Decisions"). Do not reopen them. Do not add
a mechanism the plan does not name: root `AGENTS.md` requires Keith's
approval for that.

Every landing still gets a brief within `docs/HANDOFF_SPEC.md`, with its
tests, exact messages and cost ceilings. A coordinator writes the brief from
this plan. Landings then fall into two groups.

**Ready to brief and implement now.** Each has a settled design, and its
work is mostly mechanical:
- **W0,** one landing per area, against the requirements below. Terminal
  input follows `TERMINAL_INPUT_PLAN.md`, as landings A and B.
- **W6:** landed for `zip`, `enumerate`, `fold`, `sum_ints`/`sum_floats`/`sum_int32s`/`sum_float32s`,
  `Int.abs`, `Int32.abs`, `UInt8.to_float`, `to_bits`, `float_from_bits`,
  `print_inline`, and `print_error_inline` (see W6 below for remaining items).
- **G12, as it applies to UInt8:** `wrapped_to_uint8` and
  `clamped_to_uint8`.
- **The help lines:** G15 (a) and G17.
- **G16** (a) and (b).
- **G21,** `?=` on an Option.
- **W8:** `blorp check`, and the test-outcome migration.

**Needing a design or measurement step first:**
- **W1,** which is a spike.
- **W2,** the FFI. Its own plan settles the syntax's spelling with parser
  input.
- **W3,** after W2.
- **W4,** which is an investigation, in the concurrency plan.
- **W5,** in its own plan.
- **W9:** its module and type names need ergonomics input.
- **G18 and G19,** each a small design with parser or ergonomics input.
- **G22 (b):** operator-chain layout in the formatter.
- **W6's infallible system-call form for `fault`.**

W0's `with_alternate_screen` was in this group until its design step,
`TERMINAL_INPUT_PLAN.md`, approved on 2026-11-28.

## W0: core libraries

Capabilities 1 to 4, each a small landing with its own tests. This section
states what each must provide, not how. The requirements include what
review of a prototype implementation found.

**Placement.** The pinned seed reads every module the compiler imports,
including `float`, `int`, `bytes` and the prelude, and it rejects a builtin
label it does not know. So:
- new natives go in modules the compiler does not import;
- or they wait for a seed rotation.

**Math (landed in `math`; G1 moved it into `float` and `int`).**
- **Functions:** `PI`, `square_root` (first named `sqrt`), `floor`, `ceil`, `round` (half away from
  zero), `trunc`, `sin`, `cos`, `tan`, `atan2`, `exp`, `log` and `pow`.
- **`to_int(Float) -> Int`:** truncates, saturates at Int's limits, and
  gives 0 for NaN.
- **2026-11-30 (Keith):** `floor`, `ceiling`, `round` and `truncate` return
  Int with that saturation; `to_int`, `ceil`, `trunc` and the Float-valued
  roundings are gone.
- **`to_float(Int) -> Float`.**
- **Docs:** they state which functions are exact on every platform (`square_root`,
  the rounding functions, the conversions), and which come from libm and may
  differ in the last bit (G14).

**G1. The math functions' home** (revised by Keith, 2026-11-28; landed
`5cb9f14a5`, 2026-11-30).
- **At first, `math`.** The prelude imports `float`, so the seed read
  `float.brp`, and it rejected the new labels. A module the compiler does
  not import was the only place they could live before a rotation.
- **They moved once a seed knew the labels.** The plan expected W5's
  rotation, but the seed pinned from `1ecf1a469` already hosts them, since
  `db6f29133` is its ancestor. So G1 landed before W5, and:
  - moves the Float functions, `PI` and `to_int(Float)` into `float.brp`,
    and `to_float(Int)` into `int.brp`;
  - deletes `math`, with no shim (root `AGENTS.md`, rule 14);
  - updates its importers: `random.brp`, `time.brp`, `test_math.brp`, the
    math fixtures and the README.
- **Why:** Float's functions get one home, as Int's have in `int.brp`. The
  importers are few, so the move is cheap.
- **No import for methods.** The prelude already selects `float: Float
  methods` and `int: Int methods`. So in a user module, `x.square_root()` and
  `count.to_float()` need no import. A library module imports what it uses.
- **That landing checks the names it adds to every user module's Float
  methods.** Methods are told apart by receiver, so a user's `log(message:
  String)` is unaffected. A user's own `log(value: Float)` or `round(value:
  Float)` must get an exact message, with help that names the prelude's.

**Bits (`bits`, since 2026-11-30 the `Bitwise` trait on Int and UInt8).**
`bit_and`, `bit_or`, `bit_xor`, `bit_not`, `shift_left`
and `shift_right`. Shifts are logical, a count outside 0 to 63 gives 0, and
nothing reaches C's undefined behaviour. A sign-preserving shift waits for a
need.

**Randomness (`random`).**
- **The generator:** `Random`, a union with a private variant, so only its
  module builds or reads one. Every draw returns the value and the next
  generator:
  - `seeded(Int)`;
  - `next_int`;
  - `next_below(bound)`, unbiased, by rejection. A bound of 0 or less gives
    0 and the generator unchanged, so the function is total;
  - `next_float`, in [0, 1) from 53 random bits;
  - `split`, giving two separate streams for separate work, such as
    parallel tasks.
- **The algorithm:** a small, fast, published non-cryptographic generator,
  written in Blorp, so that a seed gives the same stream on every platform.
  - Tests check a published test vector.
  - `split` must give streams that do not overlap in practice. SplitMix64
    with a gamma derived per split, as Java's `SplittableRandom` does, meets
    that. A fixed gamma does not, since its streams are offsets on one
    cycle, and the prototype's implementation used one.
- **IO:** `random_seed() -> Int` from the OS, plus the conveniences
  `random_generator()`, `random_below(bound)` and `random_float()`. They are
  named like the pure forms, with `random_` for "uses the OS". After the
  seed, everything is pure.
- **Reading a draw:**

  ```blorp
  var generator = seeded(42)

  for turn in 0..3:
      (roll, advanced) = generator.next_below(6)
      generator = advanced
      print("rolled ${roll + 1}")
  ```

**Time (`time`, and a clock).**
- `Duration`: never negative, with saturating arithmetic, and the
  constructors `nanoseconds`, `milliseconds` and `seconds`.
- A monotonic clock reading, `elapsed() -> Duration`, counted from program
  start, as the concurrency plan's `elapsed()` is, so that replacing it
  later keeps behaviour.
- A `sleep`, and a `sleep_until(deadline: Duration)`, whose deadline is a
  `Duration` on that clock. A frame loop writes `deadline = deadline +
  frame`, then sleeps until it.

**G2. Where the clock lives.**
- **The concurrency plan defines `sleep` and `elapsed` in `concurrency`.**
  - There, `sleep` parks the fiber.
  - `elapsed()` is "the time since the runtime started", virtual under
    `simulate`.
- **A blocking `sleep` would stall a carrier** once fibers run, and real
  time inside `simulate` would break determinism.
- **Options:**
  - (a) Land `io/clock` now as the pre-fiber form, documented as such.
    Concurrency landing 5 replaces it with `concurrency.sleep` and
    `concurrency.elapsed`, and deletes `io/clock`.
  - (b) Wait for landing 5.
- **Recommended: (a).** Real-time programs need a clock before landing 5.
  Record the move in the concurrency plan.
- **Later (Keith, 2026-11-28):** the clock stays in `time`, which takes in
  `io/clock` (the library layout's D1, `8d9ebdca9`). Landing 5 changes how `sleep`
  blocks, not where it lives.

**Terminal input (`terminal`).**
- **The design:** `TERMINAL_INPUT_PLAN.md`, approved 2026-11-28 (G25 to
  G33). It is the specification for this area. Landing A landed as
  `468cff47d`, and landing B, the alternate screen, followed on Keith's go
  of 2026-12-02.
- **Where it departs from the requirements below:**
  - `read_input` takes the lent `Terminal`, and returns no `Result` (G25,
    G32);
  - `process.run` refuses inside a scope, instead of arming through its
    swap (G26);
  - the timeout has no cap (G28);
  - a background continue, or a background entry, stops the program until
    `fg` (G29).
- **The interface:**
  - `with_raw_mode[T, E](body, on_error)`, the scoped primitive, after
    `with_reader`;
  - `with_alternate_screen[T, E](body, on_error)`: raw mode, the alternate
    screen and a hidden cursor, all restored together;
  - the manual `enter_raw_mode` and `leave_raw_mode`, which the scopes are
    built on, are private;
  - `read_input(timeout)`, whose result is a union of four cases:
    - input;
    - nothing yet;
    - resumed: the program was stopped and continued, so the screen must be
      redrawn;
    - end of input.
  - `terminal_size() -> Option[TerminalSize]`, a record of `columns` and
    `rows`.
- **What review of the prototype's implementation found:**
  - **Restoring.** Raw mode is restored at exit, and on SIGINT, SIGQUIT,
    SIGTERM, SIGHUP and SIGABRT:
    - in async-signal-safe handlers;
    - installed only over a default disposition;
    - with an interrupted restore retried.
  - **Re-raising.** After restoring, a handler re-raises the signal, so the
    program still ends as that signal would end it, which the exit statuses
    of `RUN_AND_TEST_PLAN.md` R5 rely on.
  - **`exit_interrupted`** restores raw mode before it re-raises.
  - **Arming the handlers.** They are installed on every entry, not once.
    While a `process.run` holds its counted signal swap, the handler goes
    into the swap's saved dispositions, so the run cannot lose it.
  - **Ctrl-Z and Ctrl-S:**
    - SIGTSTP restores the terminal before stopping: raw mode, and in
      `with_alternate_screen` also the main screen and the cursor.
    - SIGCONT re-enters them all, and the next `read_input` reports
      "resumed". Re-entering the alternate screen clears it on common
      terminals, so whatever was drawn is gone;
    - IXON is turned off, so Ctrl-S does not pause output.
  - **Documenting the limits:**
    - the timeout's cap;
    - that leaving raw mode discards typed-ahead input;
    - that a `process.run` inside raw mode would hand its child the raw
      terminal, so the scope is left first.
  - **Tests:** every one of those paths has a pty test, and each test fails
    when its fix is reverted.

**Every W0 landing:**
- runs the full gate;
- dispatches Seed CI, since this adds natives;
- is reviewed;
- measures runtime-fragment changes with stage-2 compilers, since
  `self-compile-cost` runs the seed's runtime.

**Landed:**
- **Landing 1, `math`:** `db6f29133`, 2026-11-28.
  - **The change:** the Float functions, `PI`, a saturating `to_int` and
    `to_float`, as `FloatUnary`, `FloatBinary`, `FloatToInt` and
    `IntToFloat`. It was ported unchanged from the prototype branch's
    `33209039a`.
  - **Cost:** self-compile against `1b0ee4565`, fixed input, allocations
    +0.0000% and instructions -0.02%. The fixed-input C differs only by the
    10 lines of the two conversions in `FLOAT_RUNTIME`.
  - **Lines:** production +185 net, library +95, tests about +390.
  - **The `math/functions` fixture:** measured on main at 75,031 allocations
    and 507 M instructions, with ceilings of 75,040 and 583 M (+15%).
  - **Gates:**
    - the full gate passes;
    - Seed CI run 46124309012 is green on all targets;
    - code review: 0 blockers.
  - **Oracle:** removing `to_int`'s saturation passes `test_math` on arm64,
    whose conversion saturates in hardware. The `math/functions` fixture
    catches it on any clang host, under the e2e harness's UBSan: "inf is
    outside the range of representable values". On x86-64, `test_math`
    catches it too.
  - **Follow-up:** fold `FloatCopySign` into `FloatBinary`, which is
    reported, not done.
  - **Evidence:** `build/games/w0-math/` in the main checkout.
- **Landing 2, `bits`:** `30d898f1a`, 2026-11-28.
  - **The change:** `bit_and`, `bit_or`, `bit_xor`, `shift_left` and
    `shift_right` as one operation, `IntegerBitwise(BitwiseOperation)`, whose
    C fragment is emitted only for a program that calls one. `bit_not` is
    Blorp, a xor with -1. It was ported unchanged from the prototype
    branch's `e05937c9a`.
  - **Cost:** self-compile against `34bb4ee84`, fixed input, allocations
    +0.0000% and instructions -0.02%, with the fixed-input C identical. The
    same commit before its rebase, against `21422d6d2`, measured +0.07%.
  - **Lines:** production +72 net, library +36, tests +143.
  - **The `math/bits` fixture:** measured at 65,509 allocations and 467 M
    instructions, with ceilings of 65,510 and 537 M (+15%).
  - **Gates:**
    - the full gate passes on the rebased commit;
    - Seed CI run 46170087335 is green on all targets;
    - code review: 0 blockers, 0 should-fixes, and 3 nits that needed no
      change.
  - **Oracle:** each of five mutations fails `test_bits` or
    `test_runtime_requirements` on arm64, the two shift guards included,
    since arm64 masks a shift count to 0 to 63 and so gives nonzero results.
    Under each guard mutation, the sanitized fixture reports a "shift
    exponent" error, checked by hand.
  - **Evidence:** `build/games/w0-bits/` in the main checkout.
  - **2026-11-30, the `Bitwise` trait (Keith):** `_base` declares it, `int.brp`
    implements it on the natives and `uint8.brp` in Blorp over Int's, and
    `bits.brp` is deleted. The prelude brings it to every user module, so its
    six names cannot also name a user's free function, as for the other
    prelude traits.
    - **Cost** against `d1c0e9eba` on the Apple M4 host, compile allocations
      with `BLORP_LEAK_CHECK=strict`: hello world 42,820 to 44,318 (+3.5%),
      `random/draws` 68,911 to 70,306, `bits/operations` 48,596 to 49,760;
      every program now checks the trait's two implementations' signatures.
      `self-compile-cost --rounds 3`: fixed-input C identical
      (`d06df1cb4dd02865`), allocations +0.0000%, instructions +0.04%.
    - **Gates:** `make -C blorp test` and CI run 46495300775 green on
      `53cf4fa83`; review 0 blockers, 0 majors, its minors taken.
    - **Evidence:** `blorp/build/bitwise/` in `.claude/worktrees/library-layout`.
    - **Ceilings, corrected in `97cdc616b`:** that landing's gate ran without
      `INSTRUCTION_CHECK=on`. Bitwise adds about 30M compile instructions to
      every program, which put the 64-module chain over its ceiling and left
      three others about 5% headroom. The figures are in
      `INT32_FLOAT32_PLAN.md`, "L0 results".
- **Landing 3, randomness:** `d1048b452`, 2026-11-28.
  - **The change:** `random`, a pure SplitMix64 generator in Blorp that
    draws what `java.util.SplittableRandom` draws, call for call, with a
    derived gamma for each `split`. `random` also gives `random_seed` from
    `getentropy`, through a new `system.random_seed` native, and the
    conveniences. It was ported from the prototype branch's `030a21756` and
    `e3e190e26`, with four required changes:
    - `match` in place of union destructuring;
    - the derived-gamma `split`, where the prototype's used a fixed gamma;
    - `random_below` in place of `random_int`;
    - the JDK's power-of-two path in `next_below`, so every function has a
      JDK oracle.
  - **Oracle:** every function matches values computed by OpenJDK 17, with
    the programs kept beside the brief. The published `splitmix64.c` vector
    for seed 1234567 is among them. Eight mutations each fail a named test,
    the fixed-gamma `split` among them.
  - **Cost:** self-compile against `63dfb4a23`, fixed input, allocations
    +0.0000% and instructions -0.006%, with the fixed-input C identical.
  - **Lines:** production +29 net, against a ceiling of +35. Library +203.
  - **Ceiling correction** (the coordinator, under the standing delegation):
    library from +200 to +205. The review asked for the JDK mapping in the
    docs, and the earlier fit to +200 had come from trimming comments.
  - **The `random/draws` fixture:** 100,000 draws, measured at 105,844
    allocations and 733 M instructions to compile, with ceilings of 105,850
    and 843 M (+15%). Its run allocates 4 times, so a draw allocates
    nothing.
  - **Gates:**
    - the full gate passes on the final commit, rebased onto CTFE landing
      2;
    - Seed CI run 46186078791 is green on all targets;
    - code review: 0 blockers, and 1 should-fix, the JDK mapping, which was
      taken.
  - **Evidence:** `build/games/w0-random/` in the main checkout.
- **Landing 4, time:** `23ffd8030`, 2026-11-28.
  - **The change:**
    - `time`'s `Duration`, never negative, with saturating constructors and
      arithmetic, in the concurrency plan's shape;
    - `io/clock`'s `elapsed`, `sleep` and `sleep_until`, on two natives,
      `clock.elapsed` and `clock.sleep`;
    - `elapsed()` counts from program start. The emitted `main` calls
      `blorp_clock_start()` when a program reads the clock, through a
      `clock_origin` runtime requirement, so other programs get the same
      `main` as before.

    It was ported from the prototype branch's `1ab888b3f`, with `match`, the
    program-start origin, and `sleep_until`, which the prototype lacked.
  - **G2:** this is the pre-fiber form. `CONCURRENCY_PLAN.md`'s landing 5
    now says that it reuses `time.Duration`, and replaces and deletes
    `io/clock`.
  - **Oracle:**
    - eight mutations each fail a named test, among them a first-reading
      origin, a missing start call, and the saturation at INT64_MAX;
    - the `clock/frames` fixture sleeps 30 ms before its first reading, so a
      first-reading origin prints `False`.
  - **Not provable without fault injection:** a `sleep_until` that sleeps
    once without re-checking passes every test, since `nanosleep` never
    returns early on a supported host. The loop is covered by its contract
    tests only. Revisit when `simulate` gives a controllable clock.
  - **Cost:** self-compile against `f9278b0d4`, fixed input, allocations
    +0.0000% and instructions -0.06%, with the fixed-input C identical.
  - **Lines:** production +98 net, against a ceiling of +115. Library +144,
    against a ceiling of +180.
  - **The `clock/frames` fixture:** 100,634 compile allocations, against a
    ceiling of 100,640. Instruction samples of 633 M to 664 M, against a
    ceiling of 764 M (+15% of the highest). The run makes 0 allocations.
  - **Gates:**
    - the full gate passes on the final commit, rebased onto `f9278b0d4`;
    - Seed CI run 46206929925 is green on all targets;
    - code review: 0 blockers, and 1 should-fix, the untested saturation,
      which was taken.
  - **Tooling friction found:**
    - `make test-target-components` cannot run `clock_suite.brp` or the
      e2e suites, since they declare no `TESTS` constant;
    - `make test-e2e` does not rebuild the compiler, so a source mutation
      tested that way is half applied.
  - **Evidence:** `build/games/w0-time/` in the main checkout.
- **Terminal input, landing A, raw mode:** `468cff47d`, 2026-11-29.
  - **The change:** `terminal`'s `with_raw_mode`, `read_input` and
    `terminal_size`, as `TERMINAL_INPUT_PLAN.md`'s landing A specifies:
    - one claimed state word orders entry, leave, `read_input`'s wake and
      every handler;
    - the terminal is restored on every exit the runtime controls (normal
      exit, `exit(n)`, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGABRT and
      `abort()`) and on Ctrl-Z, and taken back on `fg` and `bg`;
    - `process.run` inside a scope refuses with `TerminalHeld` (G26);
    - `read_input` is a third reader on the console's standard input
      buffer and line lock;
    - the four operations join concurrency's `system_job` table:
      `read_input` is `Cancellable`, entry and leave are `Unbounded`, and
      `terminal_size` is `InPlace` (`CONCURRENCY_PLAN.md`, "Landing 4h
      results").
  - **Review:** five soundness rounds, and a check of the job kinds. Each
    of rounds 1 to 4 found a way for a second stop to leave the program
    stopped with the terminal raw:
    - round 1: a second Ctrl-Z during the first's give-back;
    - round 2: the same Ctrl-Z taken by another thread;
    - round 3: a late post-stop take;
    - round 4: a take landing between another stop's give-back and its
      raise, and a later stop's take while an earlier stop's raise was
      pending.

    Each was fixed test-first, with a forced pty case that fails on the
    old code. The plan's §6 now states the stop path's invariant, S1 to S7,
    and checks every transition against it. Round 5 checked the code
    against it and found nothing.
  - **Residuals,** recorded in the plan: a second stop, cooked; a second
    `Resumed`, which costs one redraw; a dropped Ctrl-Z. None stops the
    program raw. Landing 5's obligations gain one: two entries waiting for
    one stop can lose a wakeup. Nothing reaches that before impure tasks
    exist.
  - **Cost:** self-compile against `8e9b0ef45`, fixed input, allocations
    +0.0000% and instructions -0.05%; stage 2, allocations identical and
    instructions -0.001%. The fixed-input C differs outside the brief's two
    fragments in three places, accepted by the coordinator:
    - the 22-line clock helpers, since a readiness deadline reads the
      clock;
    - two corrected console-helper comments;
    - `FS_STREAM_RUNTIME`'s wait call, which gains `-1, NULL`.
  - **Lines,** against `655b5158a`:
    - production +692 net, against a growth-audit trigger of +550. The
      coordinator accepted it from the audit: about +480 is code, and the
      rest is comments. The review found only nits' worth of redundancy,
      which were fixed;
    - library +198, against a trigger of +250;
    - tests +2,692, most of it `terminal_test.c`, the pty fixture.
  - **Fixtures:**
    - **`terminal/input`:** compile allocations 133,658, against a ceiling
      of 133,660; instructions against 1,014,484,394 (+15%); run
      allocations exactly 1.
    - **Ceiling raise** (Keith, 2026-11-29: "Raise them"). Programs that
      import `terminal` now compile raw mode's library half too, about
      +12,000 allocations and +9% instructions, because the compiler
      checks every function of an imported library module. The allocation
      ceilings are unchanged. The instruction ceilings are each the
      highest reading +15%, re-derived after the seed rotation:
      - `process/run_terminal`: 960,519,388 to 1,115,969,931;
      - `process/run_exit_interrupted`: 969,632,584 to 1,128,998,478.
    - **Console cases:** the 14 `test_compile/console.brp` cases now hold
      exact strict run allocations, so the new case could too.
  - **Oracle:**
    - the pty suite: 45 cases;
    - the mutation table: 54 rows. 53 bite on macOS, where the exception
      is a Linux-only row. 52 bite on Linux arm64, where the exceptions
      are the IEXTEN keys and "no `tcflow`", both explained in the table;
    - 4,500 repeats of the cases on Linux x64 in Docker, with no failures.
  - **G33:** `blorp/AGENTS.md` now lets a test wrapper act once before
    passing a call through: a stall, or a flush of the input queue, to make
    one interleaving deterministic.
  - **Gates:**
    - the full gate passes on `468cff47d`;
    - Seed CI run 46318175075 is green on every target on `468cff47d`.
  - **Found, not done:**
    - `capture` likely has `run`'s GCC 13 `-O2` maybe-uninitialized
      `launch` warning. It did, under GCC 15 as well, and is fixed for both
      (`FIBERS_PLAN.md`, "5d1 results");
    - compile allocations vary by about 10 with the output path's length,
      so a ceiling rounded up to ten can be crossed by the path alone;
    - the compiler checks every function of an imported library module.
      An unused constant costs about 51 allocations, and `terminal`'s raw
      mode costs every `run` user about 9%. `LIBRARY_COST_PLAN.md`'s
      option (b) is the fix.
  - **Evidence:** `build/games/w0-terminal/` in the main checkout.
- **G1, the math functions' move:** `5cb9f14a5`, 2026-11-30.
  - **The change:** the Float functions, `PI` and `to_int(Float)` move into
    `float.brp`, and `to_float(Int)` into `int.brp`; `math` is deleted with
    no shim. `sqrt` becomes `square_root`; its builtin label stays
    `float.sqrt`, which names C's function. The prelude's
    `float: Float methods` and `int: Int methods` make them methods with no
    import. `random` and `time`, library modules without the prelude,
    import `int: Int methods, INT_MAX`.
  - **Prelude names:** every user module now has these names as Float and
    Int methods, and a trait method cannot share a name with a free
    function in scope ("trait method family conflicts with a free
    function"). `effects/trait_methods.brp`'s `Logger.log` became `write`
    (Keith: "Land G1, rename fixture"). Follow-up, not planned: let a trait
    method family and a free function share a name when they cannot accept
    the same receiver, as two free functions may. The clash's help names
    the prelude since 2026-11-30: "`log` is also a function in the prelude;
    rename the trait method".
  - **Cost:** self-compile against `7618bcbaa`, fixed input, allocations
    +0.0000% and instructions +0.08%, with the C identical. Hello world
    compiles with 59,444 to 60,877 allocations (+2.41%) and about +2.5%
    instructions, every program now reading 15 more prelude functions.
  - **Trigger correction** (the coordinator, under the standing
    delegation): hello world's allocation trigger from 2% to 2.5%. The cost
    is G1's design, as UInt8's +4.36% was.
  - **Ceiling:** `bits/operations` (once `math/bits`) allocations 65,885 to
    67,160. Its test keys stay `math_functions` and `math_bits`, since a
    rename changes the output path and so the counts.
  - **Lines:** production 0; library -8 net; tests +19.
  - **Gates:** the full gate passes on the landed commit, after rebases
    over `1fe75bbd0` and `046feb587`; Seed CI run 46320464769 is green on
    every target on the same change before those rebases; code review: 0
    blockers, 1 should-fix (the commit message's numbers, taken).
  - **Evidence:** `build/games/g1/` in the main checkout.
- **Terminal input, landing B, the alternate screen:** on Keith's go of
  2026-12-02. `with_alternate_screen`, `OutputNotATerminal`, and the
  escapes in every give-back and take, with a pty case for each restore
  path; its evidence is `build/games/terminal-b/` in the main checkout.

## W1: Spike W, a window in plain C

**Question:** what does the platform layer cost and need, before the FFI
plan is designed around it?

**The spike:** one C file per platform, each with its own `main`, outside
`blorp/`, and no third-party library (G34). Each one does the same four
things:
1. Open a window:
   - on macOS, through AppKit and the Objective-C runtime (`objc_msgSend`,
     with no Objective-C source);
   - on Linux, through Xlib.
2. Present an RGBA buffer each frame.
3. Poll keyboard and mouse events.
4. Close cleanly.

The X11 half runs in the Linux Docker images under Xvfb, whose timings are
not a real display's, and on a Linux desktop if one is at hand.

**Measurements:**
- the cost of a present at 640×360 and at 1280×720, both scaled to the
  window;
- frame pacing at 60 fps;
- which calls must run on the process's main thread;
- whether any call blocks;
- the exact link flags.

**Output:**
- the minimal set of calls and their C signatures, which is the window
  library's foreign surface. Both adapters implement exactly this set, so
  the Blorp side never names a platform;
- where the platforms differ, and how the surface hides it: AppKit's
  main-thread rule, X11's connection, the pixel order each expects, and
  scaling on high-density screens;
- what C must hand back to Blorp: events, sizes and errors.

### W1 results

Spike W ran on 2026-12-02. Two C files, one per platform, implement the same
five foreign functions and measure them. Neither uses a third-party library.

**Where and how:**
- **The code and raw output:** `build/spike-w-2026-12-02/` in the main
  checkout, which git ignores: `window_macos.c`, `window_x11.c`,
  `docker/Dockerfile` and one `.txt` per run.
- **macOS:** an Apple M4, macOS 26.7.1, Apple clang 21.0.0, on the built-in
  Retina display (scale 2).
- **Linux:** the cached `blorp-test-linux-arm64` image (Ubuntu 24.04, GCC
  13.3, libX11 1.8.7), plus `libx11-dev` and `xvfb` from Ubuntu's archive.
  It ran in Docker Desktop's VM on the same M4, under Xvfb 21.1.12, so its
  timings are neither a real display's nor steady: read them as orders of
  magnitude. `blorp-test-linux26-amd64` (Ubuntu 26.04, GCC 15.2) built it
  with `-Werror` and passed the colour check, under emulation, untimed.
- **Each measurement** is 600 frames: an RGBA frame made in C, a `memcpy`
  standing in for the FFI's copy, then `present` and `poll`. Times are
  medians unless marked.

```sh
cd build/spike-w-2026-12-02
clang -std=c11 -O2 -Wall -Wextra window_macos.c -o window_macos \
    -framework AppKit -framework QuartzCore -framework IOSurface
SPIKE_PRESENT=3 ./window_macos measure 1280 720    # also: colors, selftest, tracking, off-main
docker build -t blorp-spike-w-x11:arm64 docker
docker run --rm -v "$PWD":/spike -w /spike blorp-spike-w-x11:arm64 sh -c '
    cc -std=c11 -O2 -Wall -Wextra window_x11.c -o /tmp/window_x11 -lX11 &&
    (Xvfb :99 -screen 0 1920x1080x24 -nolisten tcp &) && sleep 1 &&
    DISPLAY=:99 /tmp/window_x11 measure 1280 720'   # also: colors, selftest, thread, backpressure
```

**A present,** each frame stretched to a window of 1280×720 points on macOS
(2560×1440 pixels) and 1280×720 pixels on X11:

| Frame | macOS, CGImage | macOS, IOSurface | X11, `XPutImage` | The FFI's copy |
| --- | --- | --- | --- | --- |
| 640×360 | 1.2 ms | 0.07 to 0.19 ms | 2.8 ms | 0.03 ms |
| 1280×720 | 4.4 ms | 0.30 to 0.61 ms | 2.7 ms | 0.16 to 0.32 ms |
| 1920×1080 | 9.7 ms | 0.58 to 1.04 ms | 3.1 ms | 0.5 to 1.1 ms |

- **macOS presents through an IOSurface.** The adapter copies the frame into
  one of three IOSurfaces in turn and sets it as the content view's layer's
  `contents`, which `CALayer.h` documents ("typically a CGImageRef or an
  IOSurfaceRef"). The layer stretches it with nearest-neighbour filtering. A
  CGImage costs 6 to 17 times as much, in colour matching and Core
  Animation's own copy, and shifted pure green to (3, 255, 0).
- **X11's cost follows the window, not the frame.** Core X11 neither scales
  nor takes RGBA, so the adapter scales by nearest neighbour into a
  window-sized image in the visual's format. That alone took 0.8 to 1.2 ms
  at 1280×720 and 2.1 to 3.6 ms at 1920×1080, and the transfer the rest.
  A 640×360 window took 0.6 to 1.1 ms a present, and a 1920×1080 window 6.6
  to 8.3 ms. MIT-SHM (`libXext`) took 1.2 to 2.6 ms at 1280×720 and 4.0 to
  6.9 ms at 1920×1080, waiting for the server each time.
- **The FFI's copy** is what W2 estimated: under 0.35 ms at 1280×720, and
  0.5 to 1.1 ms at 1920×1080.

**Pacing at 60 fps,** by sleeping to each frame's deadline, with a
1280×720 frame:
- macOS: 59.99 to 60.00 fps; intervals 16.67 ms, p99 17.6 ms, max 17.7 ms.
  Each wake came about 1 ms late, which the timer's coalescing explains.
- X11 under Xvfb in the VM: 59.98 fps; p99 22.8 ms, max 58 ms. Each wake came
  2.6 ms late, with a p99 of 39 ms. That is the VM, not X11.
- No vertical sync on either: Core Animation shows a layer's contents at
  its next frame, and core X11 has no sync to offer.

**What blocks:**
- **macOS:**
  - `poll` drains with `nextEventMatchingMask:` and a `distantPast` date,
    which never waits: median 0.02 to 0.05 ms, max 7 to 12 ms. The first
    poll after open took 45 to 125 ms, while the app activates.
  - **A live resize holds `poll`.** A mouse down on the window's edge or
    corner makes `sendEvent:` run AppKit's own tracking loop until the mouse
    comes up: 403 to 407 ms, with the release posted at 400 ms. A drag of the
    title bar does not hold it; the window server moves the window.
  - `present`, `size` and `close` wait for no input: `present`'s worst was
    7 ms and `close`'s 21 ms. `open` took 150 to 530 ms, once.
- **X11:**
  - `poll` reads only what `XPending` says has arrived, so `XNextEvent`
    never waits: at most 0.04 to 0.13 ms.
  - **`present` waits while the server reads the frame.** `XPutImage`
    writes to the server's socket. Back to back, 600 presents of a 1280×720
    window ran at the server's pace, 2.7 ms each, and an `XSync` afterwards
    waited 0.1 ms. A stalled server would stall the carrier.
  - `XOpenDisplay` with no server listening returned NULL at once, and
    `open` an error code. A remote display's connect timeout was not tried.

**Threads:**
- **macOS requires the main thread.** An `NSWindow` made on a second thread
  aborts the process (exit 134): "NSWindow should only be instantiated on the
  main thread!". C cannot catch an Objective-C exception, so the adapter
  checks `pthread_main_np()` first and returns an error code.
- **X11 has no main-thread rule.** A second thread opened, presented,
  polled and closed with no `XInitThreads`, since one thread used the
  connection.

**Link flags:**
- macOS: `-framework AppKit -framework QuartzCore -framework IOSurface`.
  CoreGraphics, CoreFoundation and the Objective-C runtime come through
  AppKit, checked with `-fno-modules -fno-autolink`.
- Linux: `-lX11`. Building needs `libx11-dev`, and CI needs `xvfb`.

**The foreign surface.** Both adapters define exactly these, in W2's type
forms, so the Blorp side never names a platform:

```c
/* open(width, height, title: List[UInt8]) -> Int: a handle, or a negative error code */
int64_t window_open(int64_t width, int64_t height, uint8_t *title, int64_t title_length);
/* present(window, pixels: List[UInt8], width, height) -> Int: RGBA, top row first */
int64_t window_present(int64_t window, uint8_t *pixels, int64_t length, int64_t width, int64_t height);
/* poll(window) -> List[UInt8]: the events since the last poll, as CBOR (G23) */
int64_t window_poll(int64_t window, uint8_t **data);
/* size(window) -> List[Int]: width and height in points, then in pixels */
int64_t window_size(int64_t window, int64_t **data);
/* close(window) -> Int */
int64_t window_close(int64_t window);
```

**Where the platforms differ, and how the surface hides it:**

| Difference | macOS | X11 | The surface |
| --- | --- | --- | --- |
| Thread | main thread only, or abort | any one thread per connection | `open` returns an error code off the main thread (G10 keeps foreign calls on `main`'s carrier) |
| Connection | implicit | `XOpenDisplay(NULL)`, from `DISPLAY` | `open` returns an error code with no display |
| Pixel order | IOSurface `'BGRA'`, a swizzle in C (`'RGBA'` also displayed correctly on 26.7) | the visual's masks, here `ff0000`, `00ff00`, `0000ff`, least significant byte first | always RGBA in; `open` refuses a visual that is not 24- or 32-bit TrueColor |
| Scaling | the layer stretches, in points; scale 2 handled by Core Animation | none: the adapter scales while converting | a frame of any size stretches to the window |
| Size | points and a backing scale | pixels only | `size` returns points, then pixels; on X11 they are equal |
| Coordinates | points from the bottom left | pixels from the top left | events carry positions in the frame's pixels from the top left |
| Key codes | virtual key codes (`a` is 0) | evdev codes plus 8 (`a` is 38) | each adapter maps to one shared table of key codes |
| Close | the delegate's `windowShouldClose:` | `WM_DELETE_WINDOW` | a close-requested event; the program decides |

**What C hands back:** events from `poll` as CBOR (key down and up, mouse
moved and buttons, resized, close requested), a size, and negative error
codes: not the main thread, already open, a bad size or length, no window,
no display, and an unsupported visual. Self-tests posted a key down and up,
a move and a click, a resize and a close on each platform, and `poll`
reported each.

**Not checked:** a real Linux display; whether GitHub's macOS-15 runner can
open a window (W3's brief runs it there); text input and key repeat; full
screen; more than one window; and whether App Nap slows a hidden window's
sleeps.

**For W2:** the window layer never waits for I/O. It holds its carrier in
two bounded cases: a live resize, for as long as the user holds the mouse,
and an X server reading a frame. The FFI plan decides G10's `blocking` mark
from these.

**For W3:**
- **A resizable window** stalls the program during a drag on macOS. W3
  decides between a window the user cannot resize, which games usually are,
  and documenting the stall.
- **X11's present at 1920×1080** costs 6.6 to 8.3 ms under Xvfb. A faster
  path needs MIT-SHM, from `libXext`, which G34's "libX11" did not name. W3
  measures on a real display before asking Keith.
- **macOS's `'RGBA'` IOSurface** saves the swizzle, up to 0.17 ms, but
  `'BGRA'` is Core Animation's documented format. W3 keeps `'BGRA'` unless
  `'RGBA'` is checked on macOS 15.

## W2: the FFI

W2 gets its own plan, reviewed for soundness and ergonomics, before F1:
[`FFI_PLAN.md`](FFI_PLAN.md), proposed on 2026-12-02. This section sets that
plan's direction and decisions. Its syntax takes parser and
ergonomics input before implementation (root `AGENTS.md`).

### The design

**The guarantee** (Keith, 2026-12-02, G35): the runtime's natives are the
standard library's way out of Blorp, and `foreign func` is the only way out
a program or its dependencies control. Blorp values change only through
Blorp code, data crosses only as validated copies of the types below, and
Blorp code stays memory-safe while foreign code keeps within its own
memory. `check` enforces the first half by rejecting a `builtin(...)` body
outside the standard library (`LIBRARY_DOMAINS_PLAN.md`, LD9). The
compiler's own builtin bodies move to public library functions first
(Keith, 2026-12-02: "Use library functions").

**Keith, 2026-11-27: minimize complexity and maximize safety.** Revision 5
cut every mechanism that existed only to make copies optional or results
cheaper. The FFI is eight rules:
1. **Declarations.**
   - A module declares its foreign functions with `private foreign func`,
     each naming its C symbol.
   - One module stanza holds the C sources and link flags, keyed by
     platform (G3, G8).
2. **Every foreign function is impure** (G5).
   - None runs on a pool thread. While impure code runs on one carrier
     thread, as it will until the concurrency plan's M:N landing (landing
     7), foreign calls are serialized, so C need not be thread-safe.
   - Purity cannot be faked.
   - CTFE never reaches one, since constant initializers are pure
     (`CTFE_PLAN.md` L3).
3. **One type set, the same in both directions** (G6):
   - Int, Float, Int32, Float32, Bool and UInt8;
   - Lists of Int, Float, Int32, Float32 and UInt8.

   W5 lands Int32 and Float32 first.
4. **Every List is copied, in both directions, always** (G4).
   - C never sees Blorp's memory, and Blorp never keeps C's.
   - There is no opt-out.
5. **One way to bind.**
   - Every foreign function is defined in a C source the module declares.
   - Anything else (a C library, C++ through `extern "C"`, Rust) is linked,
     and called from those adapters.
6. **Handles** are an `Int` that only the declaring module sees, wrapped in
   a `resource union` and lent through a `with_` function (G7).
7. **Everything else crosses as bytes:** String, Bytes, unions and records
   (G23).
   - **A structured result** comes back as CBOR, which a `cbor` module
     decodes in Blorp.
   - **A record or union argument** goes out in a fixed layout, which
     `binary` writes in Blorp and C reads with `memcpy`. A part whose length
     varies goes as a List argument of its own.
   - **C never parses.**
8. **A short contract** for the C side, listed below.

**What revision 5 removed,** and why each removal is also safer:

| Removed | Why |
| --- | --- |
| `@no_copy`, `const` prototypes, and diagnostics hashing of arguments | Without an opt-out, nothing C does to its copy can reach a Blorp value |
| The ownership pass's per-argument moved-or-borrowed fact, the run-time uniqueness test, and their verifier rules | No behaviour depends on whether a copy happens |
| Result view structs, their header, and the rules on thread-local or long-lived result memory | C returns a buffer it got from `malloc`, and Blorp frees it. There is no shared result memory left to race on. A mistake, such as returning static memory, is undefined behaviour that `blorp test`'s sanitizer build reports |
| `unchecked pure` | Rule 2 |
| A separate C++ landing, and a check file for prebuilt libraries | Rule 5. The adapter's own compile checks its calls against the library's header |
| Diagnostics checks of the FP environment and signal state | They stay in the contract, and come back only if a real module needs them |

**The cost:**
- **One copy of each List,** each way.
- **A 640×360 frame** is about 0.9 MB, roughly 0.05 to 0.1 ms to copy, by
  estimate. A 1280×720 one is about 0.3 ms. Both are small against a 16 ms
  frame.
- **Skipping a copy later is not a language change.** It is safe exactly
  where no Blorp code could see C's writes: a unique List passed as its last
  use. That is an optimization the compiler may add later, with no syntax
  and nothing for a user to get wrong. It waits for a measured need.

**The legacy FFI** (`docs/GUIDE.md` section 15, in `e1cae3971^`) had:
- `foreign(include:, link:)` blocks;
- a copy by default, with `@no_copy`;
- `pure`;
- an opaque `Ptr`;
- automatic String and `char *` conversion;
- unions passed as raw tags.

This design keeps the restricted link flags and the default copy. It drops
the rest:
- `Ptr`, which is manual memory management against principle 12;
- the automatic String conversion, which is cut short at a NUL and never
  checks UTF-8 on the way back;
- raw union tags, which make an out-of-range value undefined behaviour,
  against principle 1;
- `pure` and `@no_copy`.

### Types and copies

| Blorp | C argument | C result |
| --- | --- | --- |
| `Int` | `int64_t` | `int64_t` |
| `Float` | `double` | `double` |
| `Bool` | `uint8_t`, 0 or 1 | `uint8_t`; nonzero is `True`, a total conversion. Inside a CBOR result, a Bool is its own item, `false` or `true` |
| `UInt8` | `uint8_t` | `uint8_t` |
| `List[Int]` | `int64_t *data, int64_t length`: a fresh copy | returns the length, and sets an `int64_t **data` out-parameter, the function's last parameter |
| `List[Float]` | `double *data, int64_t length` | the same, with `double **data` |
| `List[UInt8]` | `uint8_t *data, int64_t length` | the same, with `uint8_t **data` |
| `Int32` | `int32_t` | `int32_t` |
| `Float32` | `float` | `float` |
| `List[Int32]` | `int32_t *data, int64_t length` | the same, with `int32_t **data` |
| `List[Float32]` | `float *data, int64_t length` | the same, with `float **data` |
| `Void` | — | `void` |

**A List argument** is a fresh copy, which C may use as scratch during the
call. Blorp frees it when the call returns, so C must not keep a pointer to
it. With a length of 0, the pointer is unspecified, and C must not read it.

**A List result:**
- **Blorp sets `*data` to NULL before the call.**
- **C** allocates the elements with the C library's `malloc`, sets `*data`,
  and returns the count. With a count of 0 it may leave `*data` NULL.
  - A buffer from another allocator, such as a Rust `Vec` or C++ `new[]`, is
    copied into `malloc` memory by the adapter first.
- **Blorp** copies the elements into a fresh List with `memcpy`, then calls
  `free` on `*data`, then frees the argument copies. C keeps no pointer to
  the result.
- **Checks before the copy,** each aborting with a message naming the
  function:
  - a negative count;
  - a NULL with a count, which includes C never setting `*data`;
  - a result that points into one of the call's argument copies, such as a
    scratch copy sorted and handed back. Without this check, normal and
    diagnostics builds would fail in different ways, with a double free or
    an interior `free`. The check is a few pointer comparisons.
- **A count whose size in bytes would overflow** aborts in the List
  allocation's existing size guard.
- **What only a sanitizer build sees,** in `blorp test`:
  - memory that did not come from `malloc`, such as static or stack memory,
    whose `free` is undefined behaviour and may corrupt rather than crash;
  - a `malloc` buffer that C keeps and returns again on a later call, which
    is used after Blorp freed it.

**Float is sound.** NaN payloads cannot be observed today, and a signalling
NaN goes quiet with no trap, as long as C leaves the FP environment alone
(the contract).

**Bytes and String are not in the set.**
- `check` knows Bool, Option, Result, the numbers and List as facts
  (`namespace/builtins.brp`). `Bytes` and String are library types, and
  admitting them by name would be the spelling heuristic principle 4 rules
  out.
- So the module converts:
  - `Bytes` crosses as its `List[UInt8]`, through `from_list` and `to_list`,
    which do not copy (`bytes.brp`);
  - a String goes out as `text.to_bytes().to_list()`, and comes back through
    `from_list(...).to_text()`, which checks the UTF-8.

### Binding through adapters

- **The adapters.** Each foreign function is defined in a C source the module
  declares. The CLI compiles it:
  - with Blorp's generated prototypes forced in (`-include`);
  - with `-Werror=incompatible-pointer-types`.

  A definition whose signature differs from Blorp's declaration is then a
  "conflicting types" error, as probed with Apple clang 21 on 2026-11-27.
  Without the forced header it would compile and link silently, because a
  source file is its own translation unit.
- **Showing a C author the expected signature.** A List result's C form
  differs from its Blorp form: it adds an out-parameter, and returns a
  count. So:
  - the CLI writes the prototypes header beside the sources;
  - a "conflicting types" error is followed by a note naming Blorp's
    declaration and the expected C prototype.
- **The symbol check.** Before linking, the CLI checks that each declared
  symbol is defined by the declared sources' objects. So no foreign function
  can bind a library symbol unchecked.
- **Other libraries** are linked through the stanza's flags, and called from
  an adapter through their own header, so the C compiler checks those calls
  as ordinary C:
  - **A C library:** include its header.
  - **C++:** a library with an `extern "C"` header. Link it with the C++
    library (`-lc++` on macOS, `-lstdc++` with GNU). Its functions must not
    let an exception escape: they are `noexcept`, and catch everything.
  - **Rust:**
    - a `staticlib` crate built with cargo, whose `#[no_mangle] pub extern
      "C"` functions get a header from cbindgen;
    - its native dependencies, from `cargo rustc -- --print
      native-static-libs`, go in the link flags;
    - its profile must not set `panic = "abort"`, and each function catches
      panics with `std::panic::catch_unwind`, returning an error code;
    - the Blorp CLI does not run cargo.
- **Cost of the rule:** a library function needs a one-line adapter. In
  return there is one checking mechanism, the C compiler's, and no
  Blorp-specific header format.

### Declarations, platforms and threads

**G3. The declaration form.**
- **Principles 13 and 16 say "`foreign func` is one declaration".** Keep
  that, with one module stanza for sources and flags.
- **The FFI plan settles the spelling,** with parser and ergonomics input.
  The stanza is its own small grammar, not a call with named arguments.
  Platform names are a closed set, and the parser's error lists them.
- **`= "symbol"` is required,** so the Blorp name never depends on the C
  name.
- **Foreign declarations are `private`.** A public one is rejected, with
  help that shows the wrapper pattern. By convention they are named
  `native_…`, as `files/read.brp`'s natives are today.

The spelling `FFI_PLAN.md` proposes (FX1), with each symbol named for its
module (FX4):

```blorp
foreign:
    source macos "window_macos.c"
    source linux "window_x11.c"
    framework macos "AppKit"
    framework macos "QuartzCore"
    framework macos "IOSurface"
    library linux "X11"

private foreign func native_open(
    width: Int,
    height: Int,
    title: List[UInt8]
) -> Int = "window_open"
private foreign func native_present(
    window: Int,
    pixels: List[UInt8],
    width: Int,
    height: Int
) -> Int = "window_present"
private foreign func native_poll(window: Int) -> List[UInt8] = "window_poll"
private foreign func native_close(window: Int) -> Int = "window_close"
```

**G8. Platforms.**
- **Sources and flags are keyed by platform.**
- **A platform with no entry** is reported by `blorp run` before it calls
  the C compiler, naming the module and the platform.
- **It is reported only for a module whose foreign functions the program can
  reach.** Otherwise `RUN_AND_TEST_PLAN.md` R5 would map the C compiler's
  failure to exit 4, "a fault in blorp".

**G9. Who may declare foreign functions.**
- **User modules and the standard library may.** The compiler's own source
  may not: the bootstrap subset has no FFI (`blorp/AGENTS.md`).
- **The embedder** (`scripts/embed_library.brp`) embeds a library module's
  declared C sources beside its `.brp` files. With G24 (a), it also embeds
  `blorp_cbor_writer.h`, from `blorp/standard_library/_ffi/`.
- **`load`** publishes them in the source inventory, and the CLI writes them
  out to compile them.
- **Not in scope:** turning the compiler's built-in natives into foreign
  declarations.

**G10. Where a foreign call runs.**
- **Inline, on the calling carrier,** never on a helper or pool thread.
- **The carrier that runs `main` is the process's main thread,** which
  AppKit needs. Xlib has its own rule: one connection is used from one
  thread, unless `XInitThreads` runs first. Fibers stay on their first thread (`CONCURRENCY_PLAN.md`,
  landing 4b results).
- **Promptness:** a foreign call is expected to return promptly, since a
  blocking one stalls every fiber on its carrier. The FFI plan decides
  whether a `blocking` mark is needed, once Spike W says whether the window
  layer blocks.
- **More than one carrier.** The concurrency plan's landing 7 (M:N) would let
  fibers on different carriers call the same C function at once, and call it
  off the main thread, which AppKit forbids, or from two threads on one Xlib
  connection. Landing 7 must then do one of:
  - keep every foreign call on `main`'s carrier;
  - bring a `main_thread` mark, with foreign functions declared thread-safe
    or not.

  Record that in `CONCURRENCY_PLAN.md`.
- **Record this in `CONCURRENCY_PLAN.md`** before landing 4c.

**G11. Linking through the CLI.**
- **`RUN_AND_TEST_PLAN.md` puts foreign link flags out of scope** (R5), so
  F3 adds CLI scope:
  - `blorp run` and `blorp test` compile the declared sources and pass the
    declared flags;
  - `blorp compile` writes the C, the prototypes header, the sources and,
    with G24 (a), `blorp_cbor_writer.h`, and prints the arguments a user
    needs.
- **Sources and flags are published once,** for the CLI and the test driver
  both.

### Encoding and decoding

**G23. What crosses how** (Keith, 2026-11-28):

| Data | Going into C | Coming back from C |
| --- | --- | --- |
| Bulk: pixels, vertices, samples, numbers | a typed List | a typed List, ready to use |
| One String | its UTF-8, as a `List[UInt8]` | the same, checked by `to_text` |
| A record or union | `binary`'s fixed layout, which C reads with `memcpy` | CBOR (RFC 8949), which `cbor` decodes in Blorp |
| A shape that varies: optional parts, nesting, text inside | each varying part as a List argument of its own | CBOR |

**Why CBOR for structured results.** Blorp decodes a structured result
whatever its format, so the format decides only what decoding can catch, and
how much of the work falls to C:
- **Every item carries its type.** An Int where a Float belongs is an error.
  A fixed layout reads a `double`'s 8 bytes as an `int64_t` without
  complaint.
- **Items delimit themselves,** so a count that does not match what C wrote
  leaves the decode short or with bytes left over, and both are errors. An
  exact-length pattern catches an item missing or extra, as the example
  below does.
- **Shapes can vary with no offsets.** An event is an array as long as its
  kind needs, and text arrives with its UTF-8 checked.
- **C only writes.** Writing CBOR is a few lines per type. Reading it is the
  hard direction, and that happens once, in Blorp, where malformed input can
  only give an `Err`.
- **It is a standard.** Rust and C++ adapters can use existing encoders, and
  a result can be read in CBOR's diagnostic notation while debugging.

**Why not CBOR going in.** C would then need a CBOR parser, the riskiest
code an adapter could hold. C reads a fixed layout with `memcpy` at
constant offsets, after checking the length.

**Why not CBOR for bulk data.** A typed List crosses with one `memcpy` and
nothing to decode. A tree of items would cost an allocation or more per
value.

**The profile.** `decode` accepts exactly one CBOR data item that fills the
data:
- integers, major types 0 and 1, within Int. Any other integer is an error,
  never wrapped;
- byte strings, and text strings that are valid UTF-8;
- arrays, and maps whose keys are text strings, each key once;
- `false`, `true` and `null`, in their one-byte forms `f4`, `f5` and `f6`;
- floats in half, single and double precision (`f9`, `fa` and `fb`), each
  widened to Float exactly, NaN and -0.0 included. The widening builds the
  double's bits with `Bitwise` and `float_from_bits`, never through libm.

An integer or length argument need not be in its shortest form: Blorp only
decodes, so it has no canonical form to protect.

It rejects, each as a `DecodeErrorKind`:
- tags, major type 6;
- indefinite lengths, and the break code, additional information 31;
- the reserved additional information 28 to 30;
- every other simple value: `e0` to `f3`, `undefined` (`f7`), and every
  two-byte form `f8 xx`. RFC 8949 section 3.3 makes `f8` followed by a byte
  below 32 not well-formed, so `f8 14` is never `false`;
- nesting deeper than `MAX_NESTING_DEPTH`, measured and set as `json`'s is;
- any byte after the item.

**Arguments are unsigned 64-bit, and Int is signed.** An argument with its
top bit set is `TooShort` as a length, since no data is that long, and
`IntegerOutOfRange` as an integer. Major type 1's -1-n then always fits Int.

**Lengths are checked before anything is allocated.** A length is compared
with the bytes left, `size - offset`, never as `offset + length`, which
could overflow. A declared length larger than the bytes left is `TooShort`,
since every item takes at least one byte. So a forged count of 2^40 costs
nothing. The data is Blorp's copy of C's result, which C can no longer
change.

**Which error, and where.** An item's header is checked in order: its major
type (6 is `Tagged`), then its additional information (28 to 30 are
`ReservedArgument`, 31 is `IndefiniteLength`), then its argument. Every
error's offset is the initial byte of the item it concerns. For `TooShort`,
that is the item whose bytes run out.

**The `cbor` module.** A value model like `json`'s, one reader for each type
the FFI carries, and errors that say where:

```blorp
-- One CBOR data item, as Blorp's profile decodes it. The names follow
-- RFC 8949's data model, and `json`'s where it has the same case.
union Cbor:
    Null
    Boolean(Bool)
    Integer(Int)
    -- Half, single and double precision, each widened exactly.
    FloatingPoint(Float)
    ByteString(Bytes)
    Text(String)
    Array(List[Cbor])
    -- RFC 8949's map, which JSON calls an object: text keys only, each once,
    -- in their encoded order.
    Map(Dict[String, Cbor])


-- Why decoding stopped. `offset` is the zero-based offset of the initial
-- byte of the item concerned.
union DecodeErrorKind:
    TooShort
    Tagged
    IndefiniteLength
    ReservedArgument
    UnsupportedSimpleValue
    IntegerOutOfRange
    InvalidText
    KeyNotText
    DuplicateKey
    TooDeep
    TrailingData


record DecodeError {
    offset: Int,
    kind: DecodeErrorKind
}


-- The type a reader asked for.
fixed union ExpectedType:
    IntValue
    Int32Value
    UInt8Value
    FloatValue
    Float32Value
    BoolValue
    TextValue
    BytesValue
    ArrayValue
    MapValue


-- One step from a result's top item toward the item an error concerns.
union PathStep:
    Index(Int)
    Key(String)


union CborErrorKind:
    Malformed(DecodeError)
    -- An index past the end of an Array.
    MissingItem(Int)
    MissingField(String)
    -- Not a value of the type asked for: another kind of item, or a number
    -- outside the type, such as 300 for a UInt8.
    Mismatched(ExpectedType, Cbor)
    -- An item that the module's own decoder does not accept, such as an
    -- event of a kind it does not know.
    UnknownValue(Cbor)


-- Why a module could not read its result, and where. A decoding error has
-- an empty path and a byte offset. It is one type, so that `decode` and a
-- module's own readers compose with `?=` and `and_then`.
record CborError {
    path: List[PathStep],
    kind: CborErrorKind
}


pure func decode(data: Bytes) -> Result[Cbor, CborError]

-- The item at an index of an Array, or a field of a Map, read with `read`.
-- An error from `read` gets this step put first in its path. Items past the
-- index, and fields not asked for, are ignored: to reject them, match an
-- exact Array pattern, as the example below does.
pure func item[T](
    value: Cbor,
    index: Int,
    read: pure (Cbor) -> Result[T, CborError]
) -> Result[T, CborError]
pure func field[T](
    value: Cbor,
    name: String,
    read: pure (Cbor) -> Result[T, CborError]
) -> Result[T, CborError]

-- Every item of an Array, read with `read`, stopping at the first error,
-- whose path starts with that item's index. `?=` cannot run inside a loop,
-- so a module needs this for a list.
pure func as_list[T](
    value: Cbor,
    read: pure (Cbor) -> Result[T, CborError]
) -> Result[List[T], CborError]

-- One reader for each type the FFI carries, and for text and bytes, which
-- CBOR carries. Each gives Mismatched for any other item.
pure func as_int(value: Cbor) -> Result[Int, CborError]
-- An Integer from INT32_MIN to INT32_MAX.
pure func as_int32(value: Cbor) -> Result[Int32, CborError]
-- An Integer from 0 to 255.
pure func as_uint8(value: Cbor) -> Result[UInt8, CborError]
-- A FloatingPoint, never an Integer: C chose the type it wrote.
pure func as_float(value: Cbor) -> Result[Float, CborError]
-- A FloatingPoint that a Float32 holds exactly: any NaN, or a value that
-- narrows and widens back to the same bits, so -0.0 stays -0.0. Half and
-- single items always qualify.
pure func as_float32(value: Cbor) -> Result[Float32, CborError]
pure func as_bool(value: Cbor) -> Result[Bool, CborError]
pure func as_text(value: Cbor) -> Result[String, CborError]
pure func as_bytes(value: Cbor) -> Result[Bytes, CborError]

-- For a module's own decoder: an item it does not accept, with an empty
-- path, which `item`, `field` and `as_list` extend as the error returns.
pure func unknown_value(value: Cbor) -> CborError
```

**Its rules:**
- **Total.** Every function returns a `Result`, so a bad result from C is an
  error value, never a fault. The format is therefore not part of C's
  contract: an adapter that writes bad CBOR has a bug, not undefined
  behaviour.
- **Messages.** `DecodeError` and `CborError` implement `Stringable`, as
  `json`'s `ParseError` does, and their `to_string` owns the wording. Each
  message says where and what to do:
  - "byte 12 of the CBOR result holds a tag, which Blorp's profile does not
    accept: write the value without its tag";
  - "at [1]["width"]: expected an Int32, found the Integer 3000000000";
  - "at [3]: expected a Float, found the Integer 3: the adapter must write a
    float for this item";
  - "at [3]: an Array of 2 items that this decoder does not accept".

  A message shows an item as its kind, plus a number's value or a
  container's length, never the whole subtree, so its size is bounded.
- **No generic record or union decoding.** A module matches `Cbor` items
  into its own types, as the examples below do. Revision 5's rule holds:
  readers only for the types the FFI carries, plus text and bytes, which
  CBOR itself carries.
- **The names** are settled in W2's own plan, with ergonomics input.
- **Needs** the `Bitwise` trait (W0's `bits`, now on Int and UInt8), W6's
  `float_from_bits`, and W5 for `as_int32` and
  `as_float32`. The module has no foreign code, so it lands before F1, and
  reads CBOR from files or any other bytes as well.

**G24. A C writer.**
- **(a) Blorp ships `blorp_cbor_writer.h`,** a write-only header.
  - It lives in `blorp/standard_library/_ffi/`, and is embedded in the
    compiler with the standard library (G9). The CLI writes it beside the
    prototypes header, and puts that directory on each
    adapter's include path (`-I`), which `blorp compile` prints with the
    other flags (G11).
  - Its functions are `static inline`, so an adapter that does not include
    it pays nothing.
  - It grows a `malloc` buffer. `finish` hands that buffer to Blorp by the
    List-result rules and leaves the writer empty, so a reused writer never
    returns the same buffer twice.
  - It writes every Float as a double. The decoder accepts every width.
  - It checks nothing that the decoder must check: a wrong count gives a
    `Malformed` result, and text that is not UTF-8 gives `InvalidText`. A
    mistake in it is a decode error, never a fault.
  - It aborts if memory runs out, as Blorp's own allocations do.
  - About 120 lines of C, tested by the FFI fixture.
- **(b) No shipped writer.** Each adapter brings an encoder.
- **Recommended: (a).** One tested writer replaces each adapter's own byte
  offsets.
- **The contract is the profile, not the writer.** A Rust or C++ adapter can
  use an existing encoder that writes definite lengths, text keys, integers
  within Int and no tags. Check how a crate writes 128-bit integers, and
  whether it writes a byte vector as a byte string.

```c
/* blorp_cbor_writer.h: writes CBOR in Blorp's profile. The header defines
 * each function below as static inline. Each aborts if memory runs out, as
 * Blorp's own allocations do. */
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t *bytes; int64_t length; int64_t capacity; } blorp_cbor_writer;

static inline blorp_cbor_writer blorp_cbor_writer_new(void);
/* Then `count` items. A wrong count makes the whole result Malformed. */
static inline void blorp_cbor_array(blorp_cbor_writer *out, int64_t count);
/* Then `count` pairs: a key written with blorp_cbor_text, then its value. */
static inline void blorp_cbor_map(blorp_cbor_writer *out, int64_t count);
static inline void blorp_cbor_int(blorp_cbor_writer *out, int64_t value);
static inline void blorp_cbor_float(blorp_cbor_writer *out, double value);
static inline void blorp_cbor_bool(blorp_cbor_writer *out, bool value);
static inline void blorp_cbor_null(blorp_cbor_writer *out);
/* Text that is not UTF-8 decodes as InvalidText, not a fault. */
static inline void blorp_cbor_text(blorp_cbor_writer *out, const char *utf8, int64_t length);
static inline void blorp_cbor_bytes(blorp_cbor_writer *out, const uint8_t *data, int64_t length);
/* Hands the buffer over as a List[UInt8] result: sets *data, returns the
 * length, and leaves the writer empty. A writer never finished leaks. */
static inline int64_t blorp_cbor_finish(blorp_cbor_writer *out, uint8_t **data);
```

**The C side of a structured result,** in each adapter, here
`window_macos.c`, written with G24 (a)'s writer. The forced prototypes make
its signature match `native_poll(window: Int) -> List[UInt8]`:

```c
#include "blorp_cbor_writer.h"

/* Each event is an array whose first item is its kind: [1] closed,
 * [2, code] key down, [3, code] key up, [4, x, y] mouse moved. */
enum { EVENT_CLOSED = 1, EVENT_KEY_DOWN = 2, EVENT_KEY_UP = 3, EVENT_MOUSE_MOVED = 4 };

int64_t window_poll(int64_t window, uint8_t **data) {
    struct pending events = drained_events(window); /* the platform code */
    blorp_cbor_writer out = blorp_cbor_writer_new();
    blorp_cbor_array(&out, events.count);
    for (int64_t index = 0; index < events.count; index++) {
        struct event event = events.items[index];
        switch (event.kind) {
        case EVENT_CLOSED:
            blorp_cbor_array(&out, 1);
            blorp_cbor_int(&out, EVENT_CLOSED);
            break;
        case EVENT_KEY_DOWN:
        case EVENT_KEY_UP:
            blorp_cbor_array(&out, 2);
            blorp_cbor_int(&out, event.kind);
            blorp_cbor_int(&out, event.code);
            break;
        case EVENT_MOUSE_MOVED:
            blorp_cbor_array(&out, 3);
            blorp_cbor_int(&out, EVENT_MOUSE_MOVED);
            blorp_cbor_float(&out, event.x);
            blorp_cbor_float(&out, event.y);
            break;
        }
    }
    return blorp_cbor_finish(&out, data); /* Blorp copies it, then frees it */
}
```

With no events, this writes an empty array, one byte, so a result is never
empty.

**The Blorp side,** an excerpt of `window.brp`. A library module gets no
prelude, only Option's, Result's and Bool's methods, so its import block
names the rest; this shows the lines the excerpt needs:

```blorp
import:
    _base: List, Result(Ok, Err)
    bytes: from_list
    cbor: Cbor(Array, Integer, FloatingPoint), CborError, decode, as_list, unknown_value


-- The kinds are the adapters' shared table. Each pattern checks an event's
-- exact shape, so an item missing, extra or of another type is an unknown
-- value.
-- key_of is total: a code it does not know is Key.Other(code).
private pure func decoded_event(event: Cbor) -> Result[WindowEvent, CborError]:
    match event:
        Array([Integer(1)]): Ok(CloseRequested)
        Array([Integer(2), Integer(code)]): Ok(KeyDown(key_of(code)))
        Array([Integer(3), Integer(code)]): Ok(KeyUp(key_of(code)))
        Array([Integer(4), FloatingPoint(x), FloatingPoint(y)]): Ok(MouseMoved(x, y))
        _: Err(unknown_value(event))


private pure func decoded_events(events: Cbor) -> Result[List[WindowEvent], CborError]:
    events.as_list(decoded_event)


-- A named function, because a variant constructor is not a function value
-- (W7 lists it as friction).
private pure func malformed_events(error: CborError) -> WindowError:
    MalformedEvents(error)


func poll_events(window: Window) -> Result[List[WindowEvent], WindowError]:
    match window:
        Underlying(handle):
            from_list(native_poll(handle))
                .decode()
                .and_then(decoded_events)
                .map_err(malformed_events)
```

**A result of named fields** is a map, read with `field` and the typed
readers:

```blorp
record Monitor {
    name: String,
    width: Int32,
    height: Int32,
    scale: Float
}


-- Each monitor is {"name": text, "width": int, "height": int, "scale": float}.
private pure func decoded_monitor(monitor: Cbor) -> Result[Monitor, CborError]:
    name ?= monitor.field("name", as_text)
    width ?= monitor.field("width", as_int32)
    height ?= monitor.field("height", as_int32)
    scale ?= monitor.field("scale", as_float)
    Ok({ name = name, width = width, height = height, scale = scale })
```

**What a mistake in C becomes:**

| C writes | A fixed layout gave | `cbor` gives |
| --- | --- | --- |
| `x` as an `int64_t`, where a Float belongs | a nonsense Float | `UnknownValue` for that event, at its index |
| a mouse event as `[4, x]` | the next event's bytes, read as `y` | `UnknownValue` for that event, at its index |
| a monitor's `width` past Int32 | a wrapped or cut-off number | `Mismatched(Int32Value, ...)`, at the monitor's index and `"width"` |
| one event fewer than the count it declared | an uneven length, or the wrong events | `Malformed`, `TooShort` at the end of the data |

**What `check` tells a first-time user** who declares a type outside G6's
set. Each help line names the encoding for its type and direction:

| Declared | Help |
| --- | --- |
| a `String` parameter | "pass its UTF-8: `text.to_bytes().to_list()`, a `List[UInt8]`" |
| a `String` result | "return its UTF-8 as a `List[UInt8]`, and read it with `from_list(...).to_text()`" |
| a `Bytes` parameter or result | "pass `data.to_list()`, or return a `List[UInt8]` and wrap it with `from_list`" |
| a record, union or tuple parameter, or a List of them | "write it with `binary`'s `append_` encoders and pass the `List[UInt8]`, which C reads with `memcpy`" |
| a List of Strings, or of other items whose length varies, as a parameter | "pass the items' bytes joined as one `List[UInt8]`, and their lengths as a `List[Int]`, which C checks add up to the bytes' length" |
| a record, union, `Option`, `Dict`, tuple or other List result | "return CBOR as a `List[UInt8]`, and decode it with `cbor`" |
| any other type, such as a function, a resource or a `Dict` parameter | "a foreign function takes and returns only Int, Float, Int32, Float32, Bool, UInt8 and Lists of them: call it from a Blorp function that converts" |

**`binary`, for structured arguments.**
- **Why not `bytes.brp`:** the compiler imports `bytes`
  (`src/lsp/lsp_command.brp`), so the seed reads `bytes.brp`, and it would
  reject the `bits` and `to_bits` labels the encoders need. That is G1's
  `float.brp` problem again.
- **What it has:** one encoder per type the FFI carries.
- **The layout is C's native one,** little-endian on every supported target,
  x86-64 and arm64. A big-endian target would be its own decision.
- **C reads each field with `memcpy`** at an explicit offset, after checking
  the length, never by casting a struct, so padding never matters.
  - **A Bool** is read into a `uint8_t`, and anything but 0 or 1 is the
    adapter's error code. Copying the byte into a C `bool` is undefined
    behaviour for any other value.
  - **A union** is a tag that C checks, then a fixed payload for that tag.
  - **A part whose length varies,** such as a name, goes as a List argument
    of its own. So C never parses: every record C reads has a fixed size,
    and a List of records has a length C checks is a multiple of it.
- **Its readers** (`int_at` and the rest) are not part of W2. They land with
  their first consumer, such as W9's image formats, whose layouts someone
  else fixed.

```blorp
-- Each appends one value: an Int or a Float as 8 bytes, an Int32 or a
-- Float32 as 4, a UInt8 as one, and a Bool as one byte, 0 or 1.
pure func append_int(data: Bytes, value: Int) -> Bytes
pure func append_float(data: Bytes, value: Float) -> Bytes
pure func append_int32(data: Bytes, value: Int32) -> Bytes
pure func append_float32(data: Bytes, value: Float32) -> Bytes
pure func append_uint8(data: Bytes, value: UInt8) -> Bytes
pure func append_bool(data: Bytes, value: Bool) -> Bytes
```

**The other directions:**

```blorp
-- A typed List needs no decoding: every value C can return is valid.
private foreign func native_histogram(
    data: List[Float],
    buckets: Int
) -> List[Float] = "stats_histogram"

-- One String comes back as bytes, and String's own constructor checks the
-- UTF-8.
private foreign func native_clipboard(window: Int) -> List[UInt8] = "window_clipboard"

func clipboard_text(window: Window) -> Option[String]:
    match window:
        Underlying(handle): from_list(native_clipboard(handle)).to_text()


-- A record going out is written in the fixed layout.
private pure func encoded_rectangle(data: Bytes, area: Rectangle) -> Bytes:
    data
        .append_float(area.x)
        .append_float(area.y)
        .append_float(area.width)
        .append_float(area.height)
```

```c
/* Reads encoded_rectangle's four doubles. A wrong length is an error code,
 * which the module decodes. */
enum { RECTANGLE_SIZE = 32 };

int64_t window_fill(int64_t window, uint8_t *data, int64_t length) {
    if (length != RECTANGLE_SIZE) return -1;
    double x, y, width, height;
    memcpy(&x, data, 8);
    memcpy(&y, data + 8, 8);
    memcpy(&width, data + 16, 8);
    memcpy(&height, data + 24, 8);
    return fill_rectangle(window, x, y, width, height); /* the platform code */
}
```

**Not planned:**
- records or unions crossing directly;
- generated decoders;
- `pure` foreign functions;
- `@no_copy`;
- CBOR going into C, which would need a parser in C;
- a streaming CBOR reader that builds no tree. A frame's events are tens to
  hundreds of small items, so it waits for a measured need;
- typed shorthands such as `int_item(1)`. `item(1, as_int)` keeps the module
  to about a dozen functions; revisit after its second consumer.

The first four would bring back the machinery revision 5 removed. Revisit
any of them only with a measured need.

### The contract for C

A foreign function, and anything it calls:
- **Keeps no pointer to an argument,** frees none, and writes or reads none
  past its length.
- **Returns a List result in fresh memory from the C library's `malloc`.**
  - It keeps no pointer to it, and never returns the same buffer twice.
  - It never returns an argument copy, or a pointer into one.
- **Leaves the process as it found it:**
  - the FP environment's control state: rounding, traps, flush-to-zero;
  - the signal mask and handlers;
  - file descriptors it was not given.

  It never calls `exit` or `fork`. It may `abort` when memory runs out, as
  Blorp's own allocations do.
- **Lets nothing unwind or jump across the boundary:** no exception, no
  panic, and no `longjmp`.
- **Returns promptly** (G10).

### Risks the FFI leaves

These are the risks of any FFI, and none can be removed by design.
- **Memory errors inside C,** such as writing past a length or using memory
  after it is freed.
  - **Limited by:**
    - `blorp test` builds the declared adapters with AddressSanitizer and
      UndefinedBehaviorSanitizer on macOS and Linux, and with LeakSanitizer
      where the platform has it;
    - the copies, which keep every such error away from Blorp's values.
  - **What it misses:** linked libraries are not instrumented.
- **Crashes, hangs and blocking.** One bad function can stop the process,
  since nothing isolates it.
- **Process-wide state, leaks inside C, and escaping control flow:** the
  contract.
- **Trust in a linked library and its header:** the user's choice, limited by
  the restricted link flags.

**What contains them:**
- Only modules with a `foreign` stanza can do any of this.
- Their declarations are private.
- `foreign` is greppable.

### Phases

| Phase | Work |
| --- | --- |
| `lex`, `parse` | The stanza and `foreign func`. `foreign` is reserved already. Teaching messages: `extern "C"`; a nested `foreign func` ("foreign declarations go at the top of a module"; today it reports "expected a return expression"); `Ptr` or `void*`, naming the Int handle and `resource union` pattern; `pure foreign func`, which says foreign functions are impure and their results are decoded by pure functions. |
| `load` | Resolve sources beside the declaring module. Publish them in the source inventory. |
| `check` | The one type set (G6). Any other parameter or result type gets the help line for its type and direction, from the table in "Encoding and decoding". `private` and `= "symbol"` are required. |
| `lower` | A foreign call target, beside `RuntimeFunction` in `own.brp`'s call targets. |
| `own`, `verify` | Arguments are borrowed, as runtime calls' are. The result is owned. No new fact: the copies are emit's. |
| `emit` | The prototypes header. The copy of each List argument. `*data` set to NULL. The call. The checks on a List result, its copy, and `free`. Then freeing the argument copies. |
| CLI | G11. |

### Tests and costs

**Tests:**
- **Unit tests at each phase boundary,** as `blorp/AGENTS.md` requires.
- **An e2e fixture with a small C adapter,** covering:
  - every type, in both directions;
  - a C function that writes into its argument copy, with the caller's
    value unchanged;
  - a List result, copied and freed, with leak checks clean;
  - a negative count, a NULL with a count, a result pointing into an
    argument copy, and a `*data` never set with a count, each aborting with
    the function's name;
  - a `*data` never set with a count of 0, which is an empty List;
  - a definition whose signature differs, rejected by the forced
    prototypes;
  - a symbol not defined in a declared source, rejected before linking;
  - a handle lent through `with_`;
  - each row of the `check` help table, and a `pure foreign func`, each
    rejected with exact message, help and span;
  - an adapter calling a small C library through its header;
  - a structured result holding every kind of item, written with
    `blorp_cbor_writer.h` if G24 (a) is taken, and decoded by `cbor`;
  - a structured argument written by `binary` and read back by C, with a
    Bool byte other than 0 or 1 rejected by the adapter.
- **`binary` tests:** each encoder's byte order and width, a Bool as 0 or 1,
  and the bits of -0.0 and of NaN.
- **`cbor` tests,** in F0:
  - RFC 8949 Appendix A's examples. Each inside the profile decodes to its
    listed value. Each outside it (a tag, an indefinite length, `undefined`,
    another simple value, an integer past Int) gives its error kind at its
    offset. A NaN example is checked with `is_nan`, since a Float NaN never
    equals itself;
  - every proper prefix of every valid example is `TooShort`, and every
    example with a byte appended is `TrailingData`;
  - forged lengths of 2^40, 2^63 and 2^64-1 are `TooShort`, with an
    allocation count that does not grow with the length;
  - `MAX_NESTING_DEPTH` levels decode, and one more is `TooDeep`;
  - Int's limits, on both sides, in major types 0 and 1, and 2^63 in each,
    which is `IntegerOutOfRange`;
  - `f8 14`, which is `UnsupportedSimpleValue`, not `false`;
  - a header with two faults, such as a tag with additional information 31,
    gives the first in the stated order, at the item's initial byte;
  - half and single floats widened exactly: subnormals, the largest finite
    values, the infinities, NaN and -0.0;
  - a repeated key, and a key that is not text;
  - each reader on each kind of item, including `as_int32` and `as_uint8`
    at their limits, and `as_float32` on NaN, on -0.0 and on a double it
    cannot hold;
  - the path of an error from inside `as_list` and `field`, and each kind's
    exact message.

**Costs:**
- **A program without foreign calls pays nothing.** The self-compile
  fixed-input row keeps the same allocations, and instructions within
  +0.05%.
- **Each copy** costs one allocation and one `memcpy`, counted by the
  fixture's ceilings.
- **Decoding** costs a few allocations per item. F0 sets its own ceilings
  from measurement, and the FFI fixture's ceilings count it.

### Landings

- **F0:** the `cbor` module. It has no foreign code, so it lands before F1,
  once W2's own plan has settled its names, and W5 and W6's
  `float_from_bits` have landed. W0's `bits` is on main (`30d898f1a`), as the
  `Bitwise` trait since 2026-11-30.
- **F1:** the stanza, `foreign func`, the checks and the teaching messages,
  with no emission.
- **F2:**
  - lowering, emission, the prototypes header and the copies;
  - `binary`'s encoders, and `blorp_cbor_writer.h` if G24 (a) is taken;
  - the e2e fixture, built through the one publication.
- **F3:** the CLI (G11), after `RUN_AND_TEST_PLAN.md`'s CLI landing brings
  `blorp run` and `blorp test`. Neither exists yet.
- **README and grammar updates** in each landing, per root `AGENTS.md` rule
  13.

**Not planned:** exporting Blorp functions to Rust or C++ programs. It needs
exported functions, a way to start Blorp's runtime from a host's `main`, and
usually callbacks, so it is its own later decision.

## W3: the window library

**Where it lives** (LD8 of `LIBRARY_DOMAINS_PLAN.md`, Keith, 2026-12-02):
outside `standard_library/`, as a reference adapter a program copies in,
until Blorp has packages. Its `present` keeps taking raw pixels, as below,
so W3 still does not depend on W9; W9's frame-level wrapper presents the
library's frame type. Its modules declare foreign functions as user modules
do (G9), so nothing below changes but their home; W3's brief names the
folder.

**Its foreign surface** comes from Spike W: open, present, poll, close and
size. Two adapters implement it, `window_macos.c` and `window_x11.c`, and
each calls only the platform's own system libraries: AppKit and
CoreGraphics, or libX11 (G34). Recommended: they land together, so no
platform comes first.

**In Blorp:**
- `with_window[T, E](title, width, height, body, on_error)`, following
  `with_reader` and `with_atomic_writer`: a `scoped (Window) ->
  Result[T, E]` body and an `on_error` mapper from `WindowError`;
- a `Window` resource;
- a `WindowEvent` union, decoded from `native_poll`'s bytes as W2's
  example shows;
- a `Key` union, whose `key_of` is total, with `Other(Int)` for a code it
  does not know;
- `present(window, pixels: List[UInt8], width, height) ->
  Result[Void, WindowError]`, as `native_present` takes it, with the pixels
  copied like any List. W9 adds a frame-level wrapper, so W3 does not
  depend on W9.
- **Design questions for W3's landing,** not settled by the example below:
  - whether `with_window` also gets a one-type form, so that a program whose
    errors are all `WindowError` needs no identity mapper;
  - whether a lost window should arrive as an event, so that `present` can
    return `Void` and the loop loses its error plumbing.

**How `with_window` works.** The same way `with_reader` works in
`files/read.brp`:
1. The library opens the window through a private foreign function.
2. It wraps the handle in the resource.
3. It lends the resource to the caller's body.
4. It closes the window whatever the body returned.

Blorp has no `return` or exceptions, and the body cannot run this
function's `?=`, so nothing can leave between the open and the close. The
caller never sees the `Int`.

```blorp
-- In window.brp. Only this module builds or reads a Window.
resource union Window:
    private Underlying(Int)


private foreign func native_open(
    width: Int,
    height: Int,
    title: List[UInt8]
) -> Int = "window_open"
private foreign func native_close(window: Int) -> Int = "window_close"


-- A negative Int is an error code; decoding it is ordinary Blorp.
private pure func opened(code: Int) -> Result[Int, WindowError]:
    if code < 0:
        Err(decode_window_error(code))
    else:
        Ok(code)


func with_window[T, E](
    title: String,
    width: Int,
    height: Int,
    body: scoped (Window) -> Result[T, E],
    on_error: pure (WindowError) -> E
) -> Result[T, E]:
    handle ?= native_open(width, height, title.to_bytes().to_list())
        .opened()
        .map_err(on_error)

    outcome = body(Window.Underlying(handle))
    -- Bound because only a Void call can stand alone as a statement.
    closed = native_close(handle)
    outcome
```

Each public function, such as W2's `poll_events`, reads the handle with
`match`, since union destructuring is gone from main.

A program's side: any real-time loop, here with the program's own `State`,
`handled`, `advanced` and `drawn`. `unchanged` is a one-line identity
mapper, `pure func unchanged(error: WindowError) -> WindowError: error`:

```blorp
import:
    console/output: print_error
    window: Window, WindowError, WindowEvent(CloseRequested), with_window, present, poll_events

-- `?=` may not appear inside a loop (Keith, 2026-10-15), so a failure
-- ends the loop and becomes the result.
func run(window: Window) -> Result[Void, WindowError]:
    var state = initial_state()
    var running: Bool = True
    var outcome: Result[Void, WindowError] = Ok(void)

    while running:
        match window.poll_events():
            Ok(events):
                for event in events:
                    match event:
                        CloseRequested: running = False
                        _: state = state.handled(event)
            Err(error):
                outcome = Err(error)
                running = False

        state = state.advanced()

        match window.present(state.drawn(), WIDTH, HEIGHT):
            Ok(_): void
            Err(error):
                outcome = Err(error)
                running = False

    outcome


func main() -> Int:
    match with_window("example", 1280, 720, run, unchanged):
        Ok(_): 0
        Err(error):
            print_error(error.to_string())
            1
```

**Both platforms in CI:**
- **CI runs on GitHub's runners** (the `blorp.yml` and `blorp-seed.yml`
  matrices), not in the local Docker images. So X11 and Xvfb need packages
  on the Linux runners, and in the local images used to reproduce CI.
- **Linux CI opens its window under Xvfb.** The macOS-15 runner may not be
  able to open one; Spike W checks. If it can't, the macOS half runs only
  its stubbed tests in CI, and the plan records that.
- **The C layer** gets tests that stub the OS calls, as the terminal's do.

Drawing what is presented is W9's.

## W4: the pool on small maps, and `map`'s cost

**Owning document:** `CONCURRENCY_PLAN.md`. These findings go there as
evidence. Its Spike P results already note two things:
- "Waking idle workers. A tiny map pays this on every call; it was not
  isolated."
- The serial `map` "retires 2.25× the instructions of a loop into a List
  sized up front".

**The prototype shows both costs in a real program:**
- **The pool on small maps.**
  - A `parallel_map` of 4,096 elements is ten times slower on the default
    ten threads than on one, with 13.7 s of system CPU in a 3.1 s run.
  - No list size in its per-frame update gains from more than two threads.
  - Even 2,000 light elements take 1.0 ms on 1 thread and 5.1 ms on 10.
- **`map` itself:** it is half the speed of `parallel_map` on one thread.

**Recommended:**
1. **Measure where the system time goes:** idle workers spinning, waking,
   or sleeping in the kernel. Use a probe that times one `parallel_map`
   against `map` per list size and thread count. The prototype's version is
   `.claude/worktrees/gravity/build/gravity/measure/parallel_map_cost.brp`,
   for reference only.
2. **Split on demand, not by a fixed minimum.**
   - Spike P found that a nested map needs pieces of one element, so a fixed
     minimum piece size is wrong.
   - Rayon's `with_min_len` is a setting per call, which Blorp would rather
     not expose.
   - Instead: split only when another worker is idle to steal the piece,
     and otherwise run in place.
   - Measure it on a small-map, per-frame workload like the prototype's,
     and on Spike P's nested map.
3. **Choose a default thread count that suits mixed cores,** such as the
   performance cores from `hw.perflevel0.physicalcpu` on macOS, until the
   pool handles mixed cores well.
4. **Build `map`'s result at its known size,** as `parallel_map` does.

## W5: Int32 and Float32

W5 gets its own plan, following `UINT8_BYTES_PLAN.md`, which established:
- literals typed by context;
- no implicit conversion;
- the arithmetic and comparison traits;
- a declaration in `_base`, with a seed rotation.

**Cost precedent:** UInt8 L1 cost +0.100% instructions on the binding
fixed-input row. Its production lines, +850 net, overran their ceiling of
+700, which Keith raised to about +870.

**What they give:**
- **The GPU and audio:** a `List[Float32]` is a C `float` array, so vertex
  and sample buffers cross with no conversion.
- **C APIs** that take `int32_t` and `float` need only one-line adapters,
  with no conversion loops.
- **Large arrays** take half the memory bandwidth, and fit twice the SIMD
  lanes (principle 13).

**G12. One conversion family for every fixed-width number.** UInt8 got a gap
by naming only the conversion that was needed first.

| Form | Example | Meaning |
| --- | --- | --- |
| Checked | `to_int32()` | an `Option` |
| Wrapping | `wrapped_to_int32()` | modulo 2^32 |
| Saturating | `clamped_to_int32()` | to the nearest end |
| Widening | `to_int()`, `to_float()` | total |
| Narrowing a Float | `to_float32()` | total, rounding to nearest; an overflow gives infinity |

- **UInt8 gets the same family:** add `wrapped_to_uint8` and
  `clamped_to_uint8`.
- **On a Float, every conversion to an integer width is total.**
  `x.to_int32()` and `x.to_uint8()` truncate and saturate, with NaN giving
  0, as `to_int` does. That fits principle 1.
- **The checked and wrapping forms exist only on integer receivers,** where
  a value can be out of range without being a rounding question.
- **Recommended.**

**G13. Literals and order.**
- **Literals:**
  - `x: Float32 = 0.1` is accepted, and rounds.
  - A literal that would overflow to infinity is rejected, as `300` is for
    UInt8.
  - An unconstrained literal takes its type from context, as UInt8's do, so
    `a32 * 0.5` is Float32.
- **The math functions** compute in Float and round back, until a need is
  measured.
- **`UInt32`** waits. Four `UInt8`s in a List cover pixels.
- **Order: before the FFI** (Keith, 2026-11-27).
  - The FFI's first version then carries `Int32`, `Float32` and their
    Lists, both ways.
  - `binary`'s encoders write them, and `cbor`'s `as_int32` and
    `as_float32` read them.
  - W2 waits for W5's seed rotation, since W5 declares the types in
    `_base`.
  - G1 did not need the rotation. It landed first (`5cb9f14a5`), because
    the pinned seed already hosts the math labels.

## W6: library gaps

Each is a small landing, in Blorp unless noted. A row that extends a W0
module waits for W0.

| Gap | Evidence | Proposal |
| --- | --- | --- |
| `zip`, `enumerate`, `fold`, `sum` | the prototype counts indexes by hand 5 times and sums by hand 7 times | `zip` stops at the shorter list, as in Rust and Python. `fold(values, initial, step)` puts the initial value first, like `fold_lines`. `sum` takes `List[Int]` or `List[Float]`, and after W5 `List[Int32]` and `List[Float32]`. It adds left to right, so a Float sum is deterministic, and an integer sum wraps. Measure the List of pairs that `zip` and `enumerate` build; if `for (index, value) in values.enumerate():` is hot, give that loop a form that builds nothing. |
| `Int.abs` | the prototype writes `difference.max(-difference)` | add it, wrapping at INT_MIN as negation does |
| `UInt8.to_float` | `channel.to_int().to_float()` | add it |
| Float bits | a state hash spells every Float as text, about 40 KB per hash | `to_bits(Float) -> Int` and `float_from_bits(Int) -> Float`, natives. A name of its own avoids a clash with a later `float32_from_bits`, since both take an Int. A negative Float gives a negative Int. NaN's sign differs between x86-64 and arm64 (`CTFE_PLAN.md`), so the bits are exact but not the same everywhere for NaN. |
| Text to stdout without a newline | a frame goes through `write(to_bytes(text))`, a copy | `print_inline(text)` and `print_error_inline(text)` in `console/output`, which pair with `print` and `print_error` and do not read like `files`' `write_text(path, text)` |
| An alternate-screen scope's restore | Ctrl-C leaves a full-screen program's alternate screen and hidden cursor behind, and the prototype needed a shell wrapper | Done in `TERMINAL_INPUT_PLAN.md`'s landing B: the handler that restores raw mode also leaves the alternate screen, and a pty test proves each path. |
| Key decoding | an arrow key is an escape sequence, which can arrive split across two `read_input` results | a decoder that returns the keys it finds and carries an unfinished sequence to the next result. It follows `TERMINAL_INPUT_PLAN.md`'s landing A; until then, its README gives the rule: keep leftover bytes and put them before the next result. |
| `fault` | lives in `_native_errors` and prints "process runtime defect"; on the alternate screen its message is written there and leaves with it (terminal landing B, `TERMINAL_INPUT_PLAN.md`'s adjacent problems) | an infallible system-call form, so `elapsed`, `sleep` and `random_seed` lose the error arms they can never take. Give the terminal back before a fault's message is written: a hook that `blorp_process_defect` and `blorp_memory_fail` call first, set by the terminal's setup, about 10 lines in three fragments. It is a new registration mechanism, so it needs Keith's approval (`blorp/AGENTS.md`) |
| Portable transcendental functions | libm's `sin`, `cos`, `exp`, `log` and `pow` may differ in the last bit between macOS and glibc | G14 |

**W6 status: `print_inline`, `print_error_inline`, `UInt8.to_float`, `to_bits`, `float_from_bits`, `Int.abs`, `Int32.abs`, `zip`, `enumerate`, `fold`, `sum_ints`, `sum_floats`, `sum_int32s`, and `sum_float32s` landed.**
- `print_inline` and `print_error_inline` are in `console/output` and the
  prelude, composing `native_write` and `native_write_error`, so no builtin and
  no seed rotation. Each call copies the text to a `List[UInt8]` (one
  allocation; a zero-copy native `string.print_inline` / `string.print_error_inline`
  needs a seed rotation and can be proposed if a frame loop measures the copy).
  When they landed, hello world's compile allocations rose from 41,763 to 41,938
  (+0.42%).
- `UInt8.to_float`, `Float.to_bits`, and `float: float_from_bits` landed with
  W5 L3 (`INT32_FLOAT32_PLAN.md`).
- `Int.abs`, `Int32.abs`, `List.zip`, `List.enumerate`, `List.fold`,
  `List.sum_ints`, `List.sum_floats`, `List.sum_int32s`, and `List.sum_float32s`
  landed in `int.brp`, `int32.brp`, and `list.brp`. The sums use typed names
  (`sum_ints`, `sum_floats`, `sum_int32s`, `sum_float32s`) rather than one
  overloaded `sum`, avoiding prelude receiver-overlap clashes with generic
  user functions and keeping unannotated `.map(...).sum_*()` and `[].sum_*()`
  working without extra prelude rows. On `return/zero.brp` with `blorp-test`,
  compile allocations rose from 47,775 to 49,028 (+1,253, +2.62%).

**Dropped from revision 1: `cycled(values, index)`.**
- It has no answer for an empty list. An `Option` saves nothing over
  `get_or`, and anything else breaks principle 1.
- Blorp's `%` follows the dividend's sign, so it would also need a
  Euclidean modulo.
- Range types (principle 14), or a non-empty list type, are the real
  answer. Until then, `get_or` with its default states the assumption
  honestly.

**G14. Cross-platform determinism.**
- (a) Keep libm, and document the caveat. This is today's choice.
- (b) Ship portable implementations in Blorp, so a replay matches on every
  platform.

**Recommended: (a) now.** A program that needs replays to match across
platforms can keep its simulation to exact operations meanwhile:
arithmetic, `square_root` and the conversions.

## W7: language friction

Each item is its own design and landing. An item that adds syntax gets
parser and ergonomics input first, and documenter review after.

**G15. Shadowing.**
- **The evidence:** in the prototype, seven names a program wanted for a
  value collided with a function it also defined or imported. One was
  `length`.
- **What is already possible:** the `length` collision can be avoided
  today. Selecting `vector: Vector methods` gives UFCS access without
  importing the name `length` (README, "`module: Shape methods`").
- **Keith decided no shadowing on 2026-10-02, and reconfirmed it on
  2026-10-15.** The options:
  - (a) Keep the rule. Document the `methods` selection in the help for a
    collision with an import.
  - (b) A local or parameter may shadow a module function or an import
    within its scope. It is an error to call the shadowed function later in
    that scope, which is where the confusion arises.
  - (c) Shadowing of functions and imports is allowed outright.
- **In every option:**
  - constructors, constants and module aliases stay unshadowable, which G18
    needs;
  - a pattern capture never shadows a constructor;
  - UFCS never resolves a method call to a local, so after `length = 3`,
    `v.length()` still calls the function.
- **Recommended: (a) now,** with the better help. Revisit (b) with evidence
  from more programs.

**G16. Bare constructors and `==`.** Revision 1 bundled three changes. Split:
- (a) The prelude's `True`, `False`, `Some`, `None`, `Ok` and `Err` need no
  expected type.
  - They are unambiguous today, and this is the largest win: the prototype needed
    17 annotations, most of them here.
  - `x = None` still cannot infer its `T`. Its help says to annotate the
    binding.
- (b) `==` and `!=` check the untyped side against the typed side's type,
  whichever side that is. So `pending == [27]` and `[27] == pending` both
  work.
- (c) Revision 1's "any variant unique in scope" is dropped. An unrelated
  import could then turn working code into an error.
- **`fault[T]` in a match arm** needs its own inference rule. That is a
  separate item.
- **Recommended:** (a) and (b).
- **Landed (2026-12-06):** Fixed-input self-compile (`c84a3d245` vs G16, macOS arm64, `-O2`, 3 warm rounds, `blorp compile main.brp --library-root standard_library`): 15,739,694,311 -> 15,744,609,314 retired instructions (+0.03%), 15,661,523 -> 15,663,349 allocs (+0.012%), 227,037,502 -> 227,037,485 peak heap bytes (-17 bytes), byte-identical C (`a6372cbb4b7c`). E2E fixtures (`static_empty`, `literal_int`, `import_take`): -0.12% to -0.24% instructions, 0 extra allocations.

**G17. `and`, `or` and `not`.** Revision 1's "operators at boolean
precedence" was not decidable. Operators need:
- **Short-circuiting.** Today's functions "evaluate every argument"
  (README). Python, Rust and Go programmers read `and` as short-circuiting.
  - That cannot be an ordinary trait-member operator ("every operator calls
    a trait member").
  - It needs a special form in `check` and `lower`, as Rust's `&&` has.
  - Changing when an impure operand runs is a safety matter.
- **A precedence table.** Python's: `not` below comparisons and above
  `and`, and `and` above `or`. And whether `a and b or c` is accepted
  without parentheses.
- **Line breaks.** Whether a line may end or begin with `and`, since today a
  line break after an operator outside brackets ends the expression.
- **Keywords.**
  - The words become reserved. `bool.brp` declares functions of those
    names, and `.and(` appears throughout programs, the library and the
    compiler.
  - So either a method name after `.` may be a keyword, or the functions
    are renamed.
- **The compiler's source.** It calls the `bool` functions (`blorp/AGENTS.md`,
  "Scope"). Using the operators there needs a seed that knows them.

**Decided, Keith 2026-11-27: no operators.**
- The language stays smaller.
- Lazy evaluation is already available by nesting `if`.
- What operators would have cost:
  - every point above;
  - a seed rotation;
  - migrating about 2,545 call sites on main (474 in `src/`, 31 in the
    library, 2,040 in tests), or keeping two ways to write the same thing.
- **What lands:** a help line when `and`, `or` or `not` fails on a non-Bool
  receiver that is a comparison's right operand: "a method call binds
  tighter than `<=`; write `(gap <= tolerance).and(...)`".
- **The five-line `.not()` layout** is G22's to fix.

**G18. Constant patterns.**
- **Constants stay `UPPER_SNAKE_CASE`.** The naming rule does not change,
  and `[ESCAPE, ...rest]` reads as a user expects.
- **What changes is how the compiler tells a constant from a variant.**
  - It decides by what the name resolves to, not by its spelling.
  - The spelling cannot decide, because the README's naming rule lets
    consecutive capitals name a type or variant: "A single capital word such
    as `MAX` or `T` fits both the first two forms".
  - So `MAX` in a pattern could be a variant named `MAX` or a constant named
    `MAX`.
  - Root `AGENTS.md` principle 4 ("never in spellings") also rules out
    reading meaning from case.
- **Resolution decides:**
  - A pattern name that resolves to a module constant, or to
    `alias.CONSTANT`, is a constant pattern. Today that is an error, because
    constants cannot be shadowed.
  - `check` types the arm: the constant's type must be the scrutinee's,
    and `Equatable`. It is limited to the scalar and String types that
    literal patterns accept.
  - `lower` turns it into an equality test on a read of the constant.
  - It does not rely on the constant's value at `check`, which CTFE L3
    removes: computed constants are evaluated after `check`
    (`CTFE_PLAN.md`).
  - A constant arm never makes a match exhaustive, and no duplicate-arm
    check is made for it.
  - This depends on constants staying unshadowable (G15).
- **Byte literals are dropped.** ESC and most key codes are not printable,
  so `b'a'` does not solve the problem, and a Python reader takes it for a
  bytes string. Constant patterns do solve it: `ESCAPE: UInt8 = 27`, then
  `[ESCAPE, ...rest]`.
- **Recommended.**

**G19. UTF-8 in comments.**
- **Allow valid UTF-8 in comments.**
- **Still reject:** bidirectional controls, other format characters such as
  zero-width joiners, U+2028, U+2029, U+0085, and C1 controls.
- **Columns:** say what unit formatter width, error columns and LSP
  positions count. Code points match the formatter's width; today errors
  count bytes.
- **The grammar's `comment_byte` changes.**
- **Recommended.**
- **Landed (2026-12-06):** Unified `--` comments and `---` doc blocks on valid UTF-8 excluding Unicode 16.0 non-ASCII `Cc` (`U+0080..U+009F`, including `U+0085`), `Zl`/`Zp` (`U+2028`, `U+2029`), and `Cf` (bidi controls, ZWJ/ZWNJ/ZWSP, BOM, soft hyphen, tags); diagnostic columns in `report.brp` and readonly-module LSP diagnostic locations now count 1-based Unicode scalar values.

**G20. One-line `if`.** Rejected and removed (Keith, 2026-12-06: "I don't want one-line if, so we can remove it from plans").

**G21. `?=` on an Option.**
- **The change:** in a function returning `Option`, `?=` on an `Option`
  propagates `None`.
- **Help for a mismatch,** in both directions:
  - a Result function given an Option;
  - an Option function given a Result.
- **The help cannot suggest a conversion yet,** since there is no `ok_or`.
- **`?=` inside `if`, `match` and loops stays rejected,** as Keith decided
  on 2026-10-15.
- **Recommended.**
- **Landed (2026-12-06):** `Option` propagation via `?=` desugars to a 2-arm `CheckedMatch` (`Some(x)` / `None`), with bidirectional mismatch diagnostics for `Option`-in-`Result` and `Result`-in-`Option`.

**Other items:**

| Friction | Proposal |
| --- | --- |
| Constants cannot be computed from constants (`HALF_STEP: Float = TIME_STEP * 0.5`) | already planned: `CTFE_PLAN.md` L3, computed constants |
| A tuple destructuring cannot be annotated | `(kind, events): (Kind, List[Event]) = …`, or less need once G16 lands |
| `from: Vector = …` reports "expected a return expression" | the typed binding's parse path reports the reserved word, as `from = 3` already does; consider unreserving `from` |
| Positional arguments only: a call that takes two Floats in a row lets a caller swap them silently | later; named arguments are a larger design |
| A variant constructor is not a function value: `result.map_err(Wrapped)` reports "variant does not belong to the expected type", which does not say why | allow a constructor as a function value, or at least say so in the help |

## W8: tooling friction

**G22. The formatter's chain rule.**
- **Today a chain of two or more method calls always breaks** (README,
  "always breaks").
- **Two results follow:**
  - `while xs.is_empty().not():` becomes five lines;
  - in arithmetic, each operand's chain breaks into one column, so
    `a.to_int().to_float() * share.max(0.0).min(1.0)` reads as if it clamped
    the product.
- **Options:**
  - (a) Break a chain only when it does not fit the width, or has three or
    more calls. This reformats much of the corpus, so measure the diff
    first.
  - (b) Keep the rule. When an operand's chain must break, break at the
    operators first, and indent the chain under its operand.
- **Exempting `.not()` would be a special case.** With no operators (G17),
  the chain rule is the fix.
- **Decided, Keith 2026-12-06: (b).** Keep 2-call chains breaking across lines
  and keep parenthesized block headers; break operator chains at the operator
  and indent each operand's chain under its operand.
- **Landed (2026-12-06):** `holds_broken_chain` walks operator operands
  iteratively down the left spine, `emit_enclosed_head` breaks parenthesized
  operator chains at their operators, and `emit_unbroken_chain` breaks nested
  operator chains inside brackets when an operand holds a broken method chain
  (corpus diff: 4 of 1,665 files reformatted; all 1,665 pass meaning &
  idempotence checks).

**Test failures:**
- **Today a failing test prints only its name.** A callback is a pure
  `() -> Bool`, so it cannot print anything.
- **The fix changes the callback's result type,** to `Result[Void, String]`
  or to a named `TestOutcome` union (`Passed` or `Failed(String)`), with an
  `expect_equal(actual, expected)` that builds one.
- **Every suite migrates in the same change.** There is no parallel Bool
  path.

**`blorp check FILE`:** it type-checks a module that has no `main`, with
`blorp compile`'s exit codes. The language server's analysis does this
already.

## W9: drawing in Blorp

Capability 6. Everything here is Blorp, with no foreign code, and serves
any program that draws: a window through W3, or a terminal.

- **A frame:**
  - an RGBA image held as a `List[UInt8]`, with its width and height;
  - plotting, filling and blending:
    - fading darkens every pixel by a share, which leaves trails;
    - additive blending adds colours, saturating, which makes glows;
  - all updating in place when the frame is uniquely owned.
- **Shapes:** lines, rectangles, circles and discs, clipped silently at the
  frame's edges.
- **Text:** a bitmap font, and drawing a String in it. A first-time user
  needs no font files.
  - The font is constant data. Until CTFE L2, each read of an aggregate
    constant rebuilds it, so read it once per frame.
- **Images:** decoders and encoders for simple formats, such as BMP, which
  is uncompressed, and QOI, which is small and simple. Their fixed layouts
  bring `binary`'s readers (`int_at` and the rest), which W2 does not need.
- **Terminal presentation:**
  - encode a frame as half-block cells, two pixels to a character, in
    24-bit colour;
  - send only the cells that differ, within a tolerance, from what the
    terminal shows. Comparing with the previous frame instead would let a
    slow fade that stays within the tolerance never appear;
  - resend every cell after a "resumed" input or a change of
    `terminal_size()`, which a program reads each frame. Either one leaves
    the screen no longer matching what the encoder believes it shows.

  The prototype measured this at about 0.4 ms and 7 KB a frame for 160×48
  cells.
- **Window presentation:** a wrapper that passes the frame's pixels, width
  and height to W3's `present`.

**Its first landing** needs ergonomics input first. It brings a 10-line
sketch of a reading such as `frame.fill(BLACK).disc(x, y, radius, color)`,
settling:
- the module and type names;
- the coordinate origin and direction;
- the colour type, a fixed record of four `UInt8`s or the raw bytes;
- whether a frame is a record or a union with a private variant.

On the last question: today, updating a field of a record rebuilds the
record, which takes every other field (records by value). So a record-based
frame would copy its whole pixel List on each plot until `own`'s field moves
land. The prototype's in-place updates used a union read by destructuring,
which main has since removed.

**Measuring,** on current main, against a bare `List[UInt8]`:
- the per-frame cost of a fade and a few thousand plots at 640×360;
- encoding at 160×48 cells.

**References only:** the prototype's view module and its tests are one way
to do the terminal half, under the ignored
`.claude/worktrees/gravity/scratch/gravity/game/`.

## Process

**Briefs and plans:**
- **Briefs:** every landing gets a brief within `docs/HANDOFF_SPEC.md`.
- **Own plans:** W2 and W5 each get one, reviewed for soundness and
  ergonomics.
- **Syntax:** every W7 item that adds syntax takes parser and ergonomics
  input first, and documenter review after.

**Costs** follow root `AGENTS.md`:
- **Ceilings** are set before implementation, from a spike where one
  exists.
- **W2's self-compile row** is set above.
- **Runtime-fragment changes** are measured with stage-2 compilers.

**Tracking:** `NEXT.md` gets one entry pointing here. Each workstream records
its landings in this file, or in its own plan once it has one.

**Review:**
- **Revisions 1 to 3:** two rounds, as root `AGENTS.md` allows.
- **Revision 4's FFI changes:** one focused soundness review. It found 1
  blocker (a view shared between threads) and 5 should-fixes. All were
  taken, and checked by the coordinator.
- **Revision 5:** a quick soundness check of the minimal FFI found 0
  blockers and 5 should-fixes. All were taken, and checked by the
  coordinator.
- **Revision 7:** the game-agnostic reframing, signed off by a soundness
  reviewer and an ergonomics reviewer.
- **Revision 8:** CBOR results.
  - A soundness review found 0 blockers and 8 should-fixes: unsigned
    arguments, two-byte simple values, NaN in `as_float32`, extra items,
    union and Bool arguments, the `check` help, shipping the header, and
    messages.
  - An ergonomics review found 0 blockers and 6 should-fixes, overlapping
    on messages and help, and adding error paths, a split of `Unexpected`
    and the name `as_list`.
  - All were taken. The soundness reviewer confirmed its eight and signed
    off, with three nits, also taken. The coordinator checked the
    ergonomics fixes.
  - The example's nested exact-length patterns, such as
    `Array([Integer(2), Integer(code)])`, were probed with main's compiler.
    They compile, and an item missing or extra falls to the catch-all.

## Decisions

**Keith, 2026-11-27:**
- "Otherwise sounds good": the recommendations below are accepted.
- G17 is decided as no operators.
- G18 is clarified: constants keep `UPPER_SNAKE_CASE`.
- After revision 3: one type set both ways, copies, and everything else as
  bytes. Rust and C++ are to be covered.
- After revision 4: "minimize complexity and maximize safety". Revision 5's
  W2 follows:
  - G4: always copy, with C returning List results from `malloc`;
  - G5: no pure foreign functions;
  - Rust and C++ only through C adapters;
  - decoders only for the supported types.
- After revision 5: Int32 and Float32 move before the FFI (G13), so the
  FFI's first version carries them.
- After revision 6: the plan makes Blorp ready for games in general. It
  builds no particular game, and the prototype's branch is reference only
  (revision 7).

**Keith, 2026-11-28:** a structured result from C is decoded either way, so
it comes back as CBOR, which Blorp decodes and C only writes (revision 8,
G23). Bulk data stays in typed Lists, and structured arguments keep the
fixed layout.

**Keith, 2026-11-28, later:** the math functions belong in `float.brp`. G1
is revised: they move there, and `to_float(Int)` into `int.brp`, in the
landing after W5's seed rotation, and `math` is deleted (revision 9).

**Keith, 2026-11-28, on terminal input:** "Accept all". G25 to G33, in
`TERMINAL_INPUT_PLAN.md`, are accepted as recommended (revision 10).

**Keith, 2026-11-29, on G1:** "let's change sqrt to square_root", and, when
the prelude's new names clashed with a test's trait method `Logger.log`,
"Land G1, rename fixture" (revision 11).

**Keith, 2026-11-30, on the window library:** "It should be generic if
possible". Asked whether to write our own small adapter per OS or build on
one portable C library such as SDL3: "Ok, the current approach sounds good.
I don't want third party dependencies" (revision 12, G34).

**Keith, 2026-12-02, on where device libraries live**
(`LIBRARY_DOMAINS_PLAN.md`, LD8): "Yes, adopt it". The window library is
a first-party reference adapter outside the standard library (revision
13).

**Keith, 2026-12-02, on the way out of Blorp** (`LIBRARY_DOMAINS_PLAN.md`,
LD9): "FFI is the way out that users can control. Yes, builtin can only be
used in the standard library. That needs to be checked" (G35, revision
14). On the compiler's own builtin bodies: "Use library functions".

**Keith, 2026-12-02, on the console's byte output** (W6's neighbours in
`console/output`): "Maybe write should be write_bytes. It seems arbitrary for
'write' to mean print for bytes only." A console `write_bytes` would clash on
import with `files/write`'s `write_bytes`, so asked for the name, he chose
"print_bytes". `write` and `write_error` become `print_bytes` and
`print_error_bytes`: every name that writes to the console starts with
`print`, and the `files/` modules' start with `write`.


| # | Decision | Accepted |
| --- | --- | --- |
| G1 | The math functions move into `float.brp` and `int.brp`, and `math` is deleted, once a seed knows their labels; `sqrt` becomes `square_root` | revised (Keith, 2026-11-28 and 2026-11-29); landed `5cb9f14a5` |
| G2 | A clock lands as `io/clock`, the pre-fiber form; concurrency landing 5 replaces it | (a) yes; revised (Keith, 2026-11-28): the clock moves into `time` and stays there (the library layout's D1, `8d9ebdca9`) |
| G3 | `foreign func`, one declaration each, plus one module stanza for sources and flags; `= "symbol"` and `private` required | yes; spelling in the FFI plan |
| G4 | Every List copied in both directions, with no opt-out; C returns List results in memory from `malloc`, which Blorp copies and frees | decided |
| G5 | Every foreign function is impure | decided |
| G6 | One type set in both directions: Int, Float, Int32, Float32, Bool, UInt8, and Lists of Int, Float, Int32, Float32 and UInt8; everything else as bytes or an Int | decided |
| G7 | Handles as an `Int` in a `resource union`, behind private declarations; no `Ptr` | yes |
| G8 | Sources and flags keyed by platform; a missing platform reported before cc | yes |
| G9 | User modules and the standard library may declare foreign functions; the compiler may not; declared C is embedded and published by `load` | yes |
| G10 | Foreign calls run inline on their carrier, never on a pool or helper thread; `main`'s carrier is the main thread; a blocking mark decided in the FFI plan | yes |
| G11 | `blorp run` and `blorp test` build declared sources; `blorp compile` writes them, and with G24 (a) the writer header, and prints the flags | yes |
| G12 | One conversion family (checked, `wrapped_to_`, `clamped_to_`) for every fixed-width number, UInt8 included | yes |
| G13 | Float32 literals round, overflow rejected, context typing; Int32 and Float32 before the FFI | decided: before |
| G14 | libm now, portable functions later | (a) yes |
| G15 | Shadowing: keep the rule with better help, or relax it for functions and imports | (a) keep, for now |
| G16 | Prelude constructors need no expected type; `==` types its untyped side | landed (2026-12-06) |
| G17 | No `and`/`or`/`not` operators; a help line for the precedence trap | decided |
| G18 | Constant patterns by resolution; no byte literals | yes |
| G19 | UTF-8 in comments, with the listed exclusions | landed (2026-12-06) |
| G20 | One-line `if`, as an expression and as a statement | rejected, removed (Keith, 2026-12-06) |
| G21 | `?=` on an Option; still not inside `if`, `match` or loops | landed (2026-12-06) |
| G22 | The chain rule: keep 2-call chains breaking; break operator chains at the operator and indent each operand's chain under it | (b) landed (2026-12-06) |
| G23 | Structured results from C come back as CBOR in Blorp's profile, decoded by a `cbor` module; structured arguments keep `binary`'s fixed layout; bulk data stays in typed Lists; C never parses | decided |
| G24 | A write-only C writer, `blorp_cbor_writer.h`, on every adapter's include path | recommended (a) |
| G25 | The terminal scopes lend a `Terminal`, which `read_input` takes | yes |
| G26 | One user of the terminal at a time: `process.run` inside a scope refuses with `TerminalHeld` | (b) yes |
| G27 | Raw mode also clears IEXTEN and ICRNL, so Enter is 13 | yes |
| G28 | `read_input`'s timeout has no cap; long waits sleep in steps of a day | yes |
| G29 | A background continue or entry stops the program until `fg` | yes |
| G30 | One `TerminalError` for both scopes | yes |
| G31 | Terminal input lands as A, raw mode with every restore, then B, the alternate screen | yes |
| G32 | `read_input` returns `TerminalInput` directly: EIO is `EndOfInput`, and any other errno faults | yes |
| G33 | A direct-C test wrapper may stall a call, or flush the input queue, once before passing it through; landing A amends `blorp/AGENTS.md`'s wording | approved |
| G34 | The window library is generic: one Blorp API over our own small C adapter per platform, with no third-party library | yes (Keith, 2026-11-30) |
| G35 | The FFI is the only way out of Blorp a program controls; `builtin(...)` bodies only in the standard library, checked | yes (Keith, 2026-12-02) |
