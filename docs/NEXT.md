# What's next

An index of open work. Each entry says where the work
stands, its next step, any decision it waits on, and the document that owns
it. The owning document is the authority; this file only points to it.
Update the entry when a workstream moves, and delete it when the work is
done.

## Workstreams

- **Documentation:** [`DOCUMENTATION_PLAN.md`](DOCUMENTATION_PLAN.md).
  - **Status:** planned on 2026-12-17; Keith settled seven choices, among
    them `README.md` as a folder's page and LLM-written descriptions as
    ordinary documentation. Landing 1 (hover shows each declaration and its
    documentation) landed as `ff965b13f`. Landing 2 (`blorp doc`, types
    shown whole, library module text) landed on 2026-12-17 in 764 lines,
    against a ceiling Keith raised from 450 to 765. Landing 3 (`blorp doc
    --check` and `--undocumented`, and `--- text` as a lexer error) landed
    on 2026-12-18 in 189 lines, against a ceiling Keith raised from 150 to
    190. Landing 4 (`blorp doc --json`) landed on 2026-12-18 in 201 lines,
    against a ceiling Keith raised from 150 to 205.
    Landing 5 is split. 5a, checked links, landed on 2026-12-18 in 1,388
    lines against 1,400: a link finder that reads Markdown as CommonMark
    does, HTML included (Keith's choice), and `--check` of links in blocks
    and in each folder's README. 5b, folder pages (`blorp doc ./` shows a
    folder's README, then its modules and subfolders), landed on 2026-12-18
    in 233 lines, against a ceiling Keith raised from 220 to 233.
  - **Next:** none planned. Analysis facts in the JSON, checked examples
    and HTML wait for a need.

- **Generated C:** [`GENERATED_C_PLAN.md`](GENERATED_C_PLAN.md).
  - **Status:** planned and measured on 2026-12-22. Landing 1 (skip functions
    only constant initializers reach) was rejected on its cost. Landing 2a (no
    `(void)x;`; the function bodies sit in one warning pragma) is landed:
    -8.2% of the C, `-O0` compile -4.4%, self-compile -0.5%. Landing 4 (a
    String literal's bytes as a C string literal, a list beyond 4,095 bytes)
    removes a further 2.4% of the C and 4.2% of its `-O0` compile. Landing 2c
    (a decision node that only enters an arm is not written) removes 3.6%
    more of the C, and Landing 2d (a loop falls into its labels) 0.3%.
    Landing 3 (a line for each operation) makes the C 0.9% bigger and 16 times
    as many lines, and GCC's `-O0` compile of it about three times faster.
    Landing 2b (no parameter copies) removes 1.8% of the C. `static` on every
    function is held for Keith: the `-O2` compile of the compiler's C is about
    10% dearer for a 7% smaller binary.
  - **Next:** exact helpers (Landing 5), if Keith wants them. Six design questions
    wait for Keith: names in the C, `#line`, `switch`, `Bool`'s encoding, the
    unused-variable pragma, which could also take `-Woverlength-strings` and
    save 8.5% more C, and `static`.

- **Concurrency:** [`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md).
  - **Status:** planned on 2026-11-24, after two rounds of review and Spike P.
    - The design: `concurrent:` and `first:` blocks on virtual threads, with
      pure tasks on a pool of OS threads.
    - Keith made 19 decisions.
    - Spike P's verdict was continue: 0.99 of linear on 4 threads for
      CPU-bound work, and about 0.7 for allocation-heavy work.
    - Spike K (2026-11-26) says continue, with the kernel's transitions in
      Blorp:
      - every race case held, on 1 to 4 carriers;
      - a switching round trip is 2.3 to 2.8× C;
      - a buffered one is 8.9 to 10.4× C. Its estimate once the removable
        work is gone is 3.1 to 3.6×, leaving general code generation;
      - each channel message allocates twice, until a uniquely owned record
        is updated in place.
  - **Landed:**
    - landing 1 (2026-11-24): literals are published once under a lock;
    - landing 1b (2026-11-25): a normal build never writes a literal's
      count, and the diagnostics allocator has a test-and-test-and-set lock;
    - landing 2 (2026-11-25): `concurrent:` blocks of pure tasks, checked
      and rewritten into calls of the concurrency module's `join` and `run`
      (since replaced by check-IR targets: the plan's "Block targets");
    - landing 2a, with landing 2b's work-stealing pool: `join` is a native
      whose trampolines call each task directly, so a block's tasks run at
      once (3.2× on 4 threads for four CPU-bound tasks);
    - landing 3: `parallel_map`, a native specialized per callback that
      splits its List adaptively on the pool (3.48× on 4 threads for
      CPU-bound elements, and one allocation for the result);
    - landing 3b: `values.parallel(pure func(items): items.map(f))` over an
      opaque `ParallelList`, in the prelude, with a native `filter` that
      also compacts on the pool, and `.parallel_map` removed
      (`PARALLEL_LIST_PLAN.md`);
    - landing 4a: the process and print natives are safe on several
      threads, with a fork lock, a counted SIGINT and SIGQUIT swap and
      whole lines;
    - landing 4b: the fiber primitives, a context switch, stacks behind a
      guard in a bounded cache, and the kernel's lock, in `FIBER_RUNTIME`
      with a direct-C suite; nothing emits it yet;
    - landing 4c: parking with permits, a wait that exactly one party ends,
      the carriers' idle wait, and a blocking pool whose cancels withdraw or
      signal a job, so no helper touches a job or its waiter after the
      wait ends; in `FIBER_RUNTIME` and a new `BLOCKING_RUNTIME`, with
      direct-C suites; nothing emits them yet;
    - landing 4d: standard input the runtime owns, behind a line lock,
      console reads that poll and that a cancel ends with the end of input,
      keeping any partial for the next reader, and a blocking job for each
      console native and both prints; nothing submits the jobs yet;
    - landing 4e-1: a readiness wait, `poll` on Linux and `select` on
      macOS, which console reads use, so a read of a FIFO on standard input
      sees its end on macOS and a cancel reaches a read of `/dev/tty`;
    - landing 4e-2: file reads that open without waiting and learn their
      kind, stream reads that wait beside a cancel, a FIFO's end made final
      in the console and the fs readers (Keith, 2026-11-28), and a pool kind
      for a read that learns it is unbounded;
    - landing 4h: one table, `system_job`, saying how each system operation
      runs as a blocking job, the four file reads' job bodies, and a
      cancelled file read that ends at the cut, dropping an incomplete
      UTF-8 character instead of reporting `InvalidUtf8` (Keith,
      2026-11-29); nothing emits the table or the bodies yet;
    - landing 4f: the kernel, a private section of `concurrency.brp` (first a
      module of its own, folded in after 4g), and its locked cell
      `Guarded[T]`, a counted record instance whose layout holds the kernel
      lock, made by `kernel.guard`;
    - landing 4g: `kernel.take`, `kernel.put` and `update`, each a call that
      names its cell, with guard's and put's values moved in; nothing called
      the kernel, and step 5r removed it (`FIBERS_PLAN.md`, "5r results"),
      keeping the lock the pool, the scheduler and the fiber cache use.
  - **Next:** landing 6. Keith redirected it toward "fearless concurrency"
    on 2026-12-18, and on 2026-12-22 weighed channels against streams: "It
    seems like channels may be worth the chance of deadlocks.... But having
    a stream capability could be a nice safe subset." Its design note,
    [`STREAMS_AND_CHANNELS_PLAN.md`](STREAMS_AND_CHANNELS_PLAN.md),
    proposes a `stream` block that cannot deadlock and a `channel` block
    that returns a deadlock as a value. Keith approved it on 2026-12-22
    ("B1, E1, land it"). Spike 6a met every ceiling once its review found
    the forward exit (2026-12-23); 6b, the import hint for a library type
    used without its import, 6c, the channel core in C, 6d, `Sendable`, and
    6e1, the channel ends, 6e2, stream blocks, and 6f, `for item in
    receiver:`, have landed, with 6g, commits in `first:`, 6h, ends in
    `concurrently`'s callbacks, 6j, the TUI loop run under a terminal, and
    6i, the deadlock detector in the C runtime (6i1) and the `channel`
    block through the compiler (6i2). Landing 6 is complete, and this plan
    lists nothing after it. The next consumer is a Postgres client (Keith,
    2026-12-23: "we want to get to a point where we build a strong
    postgres pkg/ in blorp"). A pool needs a handle many tasks may call:
    [`SERVICES_PLAN.md`](SERVICES_PLAN.md), a `Service` of worker tasks that
    each own their resources, which Keith approved on 2026-12-26. Its
    landing 1, the service core in the C runtime with its probe, has
    landed; no compiler path reaches it yet. Landing 2, the deadlock
    detector's service records, is next. The Postgres package's first
    steps, a `pgsql` template and one connection used by one task, do not
    wait for services (Keith, 2026-12-26).
  - **Landing 5,** which generates every job from the table, is complete.
    - Landing 5's design note, [`FIBERS_PLAN.md`](FIBERS_PLAN.md), proposed
      2026-12-01: the scheduler is runtime C (Keith), and Keith accepted its
      ten decisions. Sub-landings 5a (the scheduler core), 5r (the kernel's
      removal), 5b (impure tasks as fibers, "5b results"), 5c1 (natives as
      generated jobs, console admission and choice 5's overlap, "5c1 results"),
      5c2 (S3's exit rules, idle helper retirement and `jobs/child_mask`,
      "5c2 results"), 5d1 (timers, `sleep` parking its fiber, choice 6's
      seeded batches and `simulate`'s runtime, "5d1 results"), 5d2
      (`simulate` in the language, with decision 12's `scheduler` authority,
      "5d2 results"), 5d3 (the serial check only in programs that call
      `simulate`, "5d3 results"), 5e1 (the runtime's races, cancel walk and
      cancelled tasks, split from 5e, "5e1 results"), 5e2 (`first:` through
      every phase, `83a8a38e8`), 5f (cancellable natives, `Command.timeout`
      removal, and `first:` deadlines, `cda2fc96a`), 5g (`concurrently`
      bounded fan-out over `ConcurrentList` outside the prelude, `ac9cef185`),
      and 5k (`first:` branch on a lent `Terminal` via `terminal.read_input`
      or `keys.read_events`, `5f21337a4`) have landed. The 2026-12-07 refresh
      added decisions 11 to 14 (`First`'s home, the scheduler natives'
      authority, whether 5f still deletes `Command.timeout`, and a task's
      permission scope), and Keith accepted them as recommended. Fiber safety's
      stack probing (`3da12c99c`) and ThreadSanitizer gate (`7ff659573`) landed
      before 5b, and spikes S2, S3 and S4 ran on 2026-12-08 ("S2 results",
      "S3 results", "S4 results"). S3 found macOS's SIGPIPE killing pool
      programs that print to a closed pipe, fixed by `8f0299333`. S4 found that
      a nested `simulate` can run on its calling fiber with no refusal
      loosened, which 5d1 took. 5h (seed rotation to `blorp-seed-5f21337a4db2`,
      "5h results") is complete on `codex/5h-seed-rotation` /
      `land/concurrency-5h-final` (darwin `scripts/blorp-seed-qualify` +
      fixpoint 892/892 identical `541d5555177d80ef...`, bootstrap 44/44, macOS
      5,489/5,489, Linux Clang/GCC 4,680/4,680, TSan 97/97, `x86_64` seed
      verified in CI image). 5i (`concurrent_list: concurrently, ConcurrentList`
      prelude row, "5i results") is complete on `codex/5i-prelude-row` /
      `land/concurrency-5i-final` (production `+4`, tests `+68`, hello-world
      `+1.65%` allocs / `+1.07%` insns vs `+4%`, own-source `+0.0379%` allocs /
      `+0.0075%` peak / `+0.0651%` insns, byte-identical fixed-input & stage-2
      C; macOS 5,492/5,492, Linux Clang/GCC 4,683/4,683, TSan 97/97). 5s
      (builtin label `process.capture` -> `process.capture_command` switch and
      deletion of the old label and dead `timeout_ms` runtime code, "5s
      results") is complete on `codex/5s-capture-switch` /
      `land/concurrency-5s-final` (production `-111`, tests `+10`, fixed-input
      `+0.0000%` allocs / `-0.0004%` peak / `+0.0065%` insns, own-source
      `-0.0462%` allocs / `-0.0667%` insns, byte-identical stage-2 C
      `fb7da751cda8a533`; bite verified; macOS 5,490/5,490, Linux Clang/GCC
      4,681/4,681, TSan 97/97). Spike S1 ("S1 results", verdict: continue, 7
      scenarios across `BLORP_THREADS = 1, 2, 4, 8`, 0 ASan/TSan issues, exact
      134/134 alloc parity) and 5j (fibers park during pool work and
      mixed-block pure tasks offload via `blorp_scope_start_pool`, ending choice
      5, "5j results") are complete on `codex/5j-pool-park` /
      `land/concurrency-5j-final` (production `+230`, tests `+459`, docs `+10`;
      fixed-input `+0.0000%` allocs / `+0.0000%` peak / `+0.0209%` insns,
      stage-2 `-0.0287%` insns, byte-identical C `fb7da751cda8a533`; bite
      verified; macOS 5,496/5,496, Linux Clang/GCC 4,687/4,687, TSan 101/101).
      All landing 5 sub-landings are on main.
    - Keith accepted the buffered round trip's gap on 2026-12-18: "Accept
      the gap". Landing 6 keeps channel state in runtime C, so no Blorp
      transition is on a send's path.
    - Landing 5's `concurrently` replaces `concurrent_map` and carries all
      fan-out (Keith, 2026-11-30); per `FIBERS_PLAN.md` choice 8, the generic
      impure-callback help stays "use a for loop for impure work" while
      `parallel`'s docstring and the README direct impure `List` work to
      `concurrently`.
  - **Overlap:** `CTFE_PLAN.md`'s L1 replaced landing 1's lazy literal site
    with static literals, and the threaded literal test now reads them.
- **Compile-time evaluation:** [`CTFE_PLAN.md`](CTFE_PLAN.md).
  - **Status:** in progress, L1 to L4 and K5 landed; planned on 2026-11-23. Constants become computed values that
    the compiler evaluates once, by interpreting the lowered program with
    each primitive delegated to its own compiled runtime, and emits as static
    C data. Sizes in types (principle 14) follow, as a closed size language
    in `check`. Keith settled the direction, the delegation and the LSP gap
    on 2026-11-23, and accepted every recommendation for K2 to K6, K8, K9 and
    T1 to T6 on 2026-11-24, after both reviews' fixes.
  - **Done:** L1, static string literals: a literal is a writable static
    String at the literal base (1,530 fewer allocations in a self-compile
    built from L1's own C, peak heap -0.20%). L2, static constants: each
    reached constant is static C data, and a read borrows it (the decoder
    witness makes 1 allocation, from 8,193). L3, computed constants, landed
    on 2026-11-29 (b004d5e92): an initializer is any pure expression, and
    `evaluate` runs its verified ownership IR in one loop over shared slot
    stacks, within the limits Keith restated on 2026-11-28 (7,500,000
    operations, 1,000,000 elements, depth 10,000). Fixed-input self-compile:
    allocations +0.31%, instructions -0.13%. K5, on 2026-11-29 in three steps
    (K5a 1ecf1a469, the rotation 456f4520f, K5b 8f83834c6): `copysign` counts a
    NaN sign as positive, so no program reads a NaN's sign and `emit` writes
    every NaN as `NAN`. The seed now carries L3. L4, the consumers: the program
    names, the empty assembly, the token legend, the builtin label help and the
    two string runtime fragments are constants. Fixed-input instructions -0.17%;
    own source +1.26%, chiefly evaluating `PROGRAM_NAMES`, which every compile
    importing the compiler's syntax modules pays (about 1.27G instructions at
    `-O0`).
  - **Next:** a faster evaluator, which Keith chose on 2026-11-29 over keeping
    `PROGRAM_NAMES` a function: a Dict insertion takes about 3.6M instructions
    at `-O2`, and evaluating the names adds about 8.6% to the component suites.
    [`EVALUATOR_SPEED_PLAN.md`](EVALUATOR_SPEED_PLAN.md), approved on
    2026-11-29: E1 makes a primitive trait-method call its operation, and E2
    keeps the running block in the run loop's variables. E1 landed on
    2026-12-01 (evaluator steps -23% to -31%, fixed-input instructions
    -0.33%), and E2 after it (instructions per step -16% to -18%). The
    measurement after them (2026-12-18) chose E1b, a builtin function's
    direct call as its operation: −21% of a Dict constant's steps, and fewer
    wrapper instances in every program's C. It landed on 2026-12-18 (Dict
    steps −20.8%, fixed-input instructions −0.81%), and by D5 the evaluator
    pauses here.
    Keith decided on 2026-12-21 that the libm functions, whose last bit
    depends on the host, stay refused in constants. L5, which hosts the five
    Float operations that are exact on every platform (`square_root`, the
    roundings and the conversion to Int), landed on 2026-12-21.
    The sizes half moves to its own plan before T1 (T6); a compiled form for
    million-element tables is a later plan.
- **Process API:** [`PROCESS_DECISIONS.md`](PROCESS_DECISIONS.md).
  - **Status:** L0 is implemented and independently reviewed; final combined
    landing gates and four-platform CI pass; L0 is published. Shared
    errors/formatting belong to `io`,
    with one internal native-code decoder. Existing imports are migrated.
    L1 is implemented: the `process.capture`, `process.find_program` and
    `process.fault` natives, the C core and `process.brp`. A reply the C side
    never builds aborts through `process.fault`.
    L2 landed on 2026-11-11: every caller uses `capture` or `output`,
    `run_to_files` is deleted, and `Command.program` is a `Path`.
    L3 landed on 2026-11-13: `io/terminal` (`run`, `exit_interrupted`),
    `io/_launch`, and the `process.run` and `process.exit_interrupted`
    natives. L4 pinned a seed that knows both labels
    (`blorp-seed-d62b0aacb2f1`).
  - **Landed:** `blorp run` (`RUN_AND_TEST_PLAN.md`), at -O0 by default, and `--release` (eliding `debug.log` and linking at -O2) in `DEBUG_PLAN.md` D1.
  - **Landed:** `blorp test`, with first-class tests:
    [`TEST_RUNNER_PLAN.md`](TEST_RUNNER_PLAN.md). Keith settled its decisions on
    2026-12-14 to 2026-12-16. Landings 1, Ctrl-C while `blorp run` links, 2,
    `blorp test FILE...` for today's suites, 3, role checks through
    `is_user_code`, 4, test files with `test` and `assert`, 5, `assert` in nested
    statements, 6, refusing `?=` in a `test`, and 10, `test func` with `?=` for any
    `Result` or `Option`, and 7, finding the test files of a folder, with `--filter`,
    `--list` and `--exclude`, 8, totals, the test that crashed and the time limit, and 9,
    keeping each directory's linked program in `.blorp-cache`, 11, private access
    from test files, 12, the language server in test files, 13a, the driver running
    test files, 13b, converting Blorp's own suites to test files, 13c, letting
    only tests `mock`, and 13d, removing `TESTS` suites, are done. What remains is
    in the plan's Later list.
  - **In progress:** unit tests that do no IO, loading through the mock file
    system: [`IO_FREE_TESTS_PLAN.md`](IO_FREE_TESTS_PLAN.md). Keith chose the
    route on 2026-12-22; the `blorp.toml` target shape is still open.
  - **Later:** binary capture, which `Bytes` now allows, and `run` with
    streaming.
- **Language server (`blorp lsp`):** [`LSP_PLAN.md`](LSP_PLAN.md).
  - **Status:** the plan was written and revised on 2026-11-10 (name uses
    keyed by the compiler's identities; each analysis records the files it
    read). Keith settled its open decisions on 2026-11-11: CLion first, name
    uses always recorded, and broken files served from the last good
    analysis in a landing after the plugin. He then asked for, and approved, a
    byte console API. Its foundations have landed: the `json` codec and loader
    source snapshots (`load_program_with_sources`, in the README's Load phase).
  - **Landed:** landings 1 to 8: analysis without an entry point; comments as
    lexer output; the lexer's prefix on failure; fixed identities; name uses,
    one inline row per name used in source with its span and the identity it
    resolves to; the console labels with their runtime; a seed rotation to
    `blorp-seed-4fee244ad96f`; and the byte console library, one module per
    error type: `console/output` (`print`, `write`, `write_error`,
    `flush`; the byte writes are `print_bytes` and `print_error_bytes` since
    2026-12-02), `console/read_line` and `console/read_exact`. Then 9a,
    the `blorp lsp` server core: the command, transport, lifecycle, UTF-8
    and UTF-16 positions, open documents and diagnostics (`src/lsp/`). Then
    9b: semantic tokens, with staleness, analysis on demand and watched
    files. Then 9c: definition and references, with the library written to
    a temporary folder as a view.
  - **Landed after the plugin's first checklist run:** the server removes its
    library folder at `shutdown`, asks the client to refresh an importer's
    tokens, and answers definition with `LocationLink`s, which CLion's Cmd-click
    needs.
  - **Landed:** landing 11: while a file fails to check, it is served from
    its program's last analysis that checked, through a line diff.
  - **Landed:** landing 13: library files through
    `workspace/textDocumentContent`, with no folder in `/tmp`, and plain
    `Location`s.
  - **Landed:** landing 14, VS Code (Keith, 2026-11-22): `editor/vscode/`
    replaces the CLion plugin of landings 10 and 12, and the server
    implements the LSP specification only.
  - **Landed:** landing 15: an open or close that leaves a file's text as a
    program read it keeps that program's analysis; a close reads the saved
    text from the disk.
  - **Landed:** landing 16: definition on a built-in type such as `Int`
    answers its `type X = builtin` line in `_base.brp`. A follow-up made
    `render.brp`'s import notes reuse `referent_declaration`.
  - **Landed:** landing 17a: completion of names and qualifiers. At a
    name, the module's names and keywords; after `alias.`, what that module
    offers; after `Union.`, its variants.
  - **Landed:** landing 17b: a value's members after `.` and the locals at
    the cursor, through a completion hole that Keith chose on 2026-11-23.
    Its limits are in `LSP_PLAN.md`.
  - **Landed:** `PERMISSIONS_PLAN.md` C4 (2026-12-05): `PermissionReferent`
    semantic tokens, `PermissionSite` `allow`/`disallow` header completions,
    scope-aware completion filtering, and `textDocument/hover` for
    permissions and function permission summaries.
  - **Next:** one of the later candidates: formatting, richer hover (types and
    signatures), project-wide references, or a simplification audit of
    `src/lsp/`.
- **String code points:** [`STRING_PLAN.md`](STRING_PLAN.md).
  - **Status:** done. `length` counts code points, from a count stored in
    each String, and byte work uses `byte_*` functions. L1 and L2 landed on
    2026-11-12. L3, the breaking switch, landed on 2026-12-08: `slice`
    clamps and counts code points, the `string.length` and `string.slice`
    labels are gone, and json and toml error offsets count code points.
  - **Next:** nothing planned. L4 (an `Ascii` type, a code point index) and a
    shared byte-offset-to-index helper wait for a consumer.
- **Filesystem:** [`FILESYSTEM_DECISIONS.md`](FILESYSTEM_DECISIONS.md).
  - **Status:** Part 1 has landed through `fold_lines`. Part 2, lent
    resources, has a consumer: bounded-memory binary copy and streaming writes.
    S1 implements resource/scoped checking using Check-local completed-body
    admission. Source review, full tests, fixpoint, bootstrap and matched cost
    qualification pass; S3 below exposes the public streaming scopes.
  - **S2:** native chunk reads, shared atomic writer lifecycle and library-only
    raw-handle builtins pass source review, full tests, fixpoint and matched
    cost qualification, with no cost exception.
  - **S3:** qualified S2 seed published and pinned; public Reader/Writer
    scopes and six normal-main byte-streaming families pass focused and full
    ordinary and self-built tests. The user chose `io/files`; that rename
    passes fresh build, full proof, bootstrap and matched cost checks.
    Own-source costs are +0.56% allocations/+0.65% instructions, within limits.
  - **Native error protocol:** fixed typed kinds and shared conversions are
    implemented with precise operation errors preserved and 76 fewer
    production lines. All 2,902 selected checks, fixpoint and bootstrap pass.
    Matched own-source costs are +0.024% allocations/+0.068% instructions,
    within the +1% ceilings; positive-error lookup debt is recorded.
  - **Next:** S4 text decoding/adapters as a separate reviewed increment.
  - **Built:** D40, a pure `String.lines()` with `fold_lines`'s line rules, so
    `read_text(path).lines()` collects lines.
  - **Later:** the plan's "Later" list.
- **Library cost:** [`LIBRARY_COST_PLAN.md`](LIBRARY_COST_PLAN.md).
  - **Status:** option (a) landed: bounded generic functions no longer cost
    time quadratic in their number. Keith approved option (b) on 2026-11-16:
    checking elaborates a library body only when the program reaches it, and
    `make test` checks the whole library. It landed as `14d5d8053`.
  - **Landed:** method-family admission probes only the imports that can
    offer a family (`2c5c39450`, 2026-12-01): hello −7.3% and a 64-module chain
    −22.5% instructions, C identical.
  - **Next:** a faster lexer and parser, which then carry most of a small
    compile's cost (the plan's "Adjacent problems"). Two candidates follow
    admission, in the plan's "Method-family admission": inheriting the
    prelude's families once, and the same fix for `receiver_functions`.
- **Library revisions:** [`LIBRARY_REVISIONS_PLAN.md`](LIBRARY_REVISIONS_PLAN.md).
  - **Status:** Keith approved the plan on 2026-12-07 (D1 to D9), and both
    parts landed that day. Part A: `non_empty_list` keeps what non-emptiness
    makes total or preserves, gains `maximum` and `minimum`, and loses
    `singleton` and ten List twins. Part B: `argument_parser` replaces
    `argparse`, read through typed handles and checked once by `build()`.
  - **Next:** pydead's migrated `cli.brp`, which passes its CLI suite, waits
    on its lambdas getting return types. Follow-ups are in the plan.
- **Ready for games:** [`GAMES_PLAN.md`](GAMES_PLAN.md).
  - **Status:** planned on 2026-11-27, and reframed in revision 7 to be
    game-agnostic.
    - It covers the capabilities games need:
      - math, randomness, time and terminal input;
      - a window through a minimal FFI;
      - drawing in Blorp;
      - parallel work at small sizes;
      - library, language and tooling friction.
    - Keith accepted its decisions, G1 to G23 and G25 to G33. G24, a
      shipped C writer for the FFI's CBOR results, is recommended.
  - **Next:**
    - W0's core library landings: landing 1, `math`, landed as `db6f29133`,
      landing 2, `bits`, as `30d898f1a`, landing 3, randomness, as
      `d1048b452`, and landing 4, time, as `23ffd8030`. Terminal input's
      landing A, raw mode with every restore, landed as `468cff47d`, and
      landing B, the alternate screen, followed on Keith's go of 2026-12-02
      (`TERMINAL_INPUT_PLAN.md`);
    - W5, Int32 and Float32:
      `INT32_FLOAT32_PLAN.md`, **complete** on
      2026-12-05: L0 (`b686a1d5e`), L1a (`3d2fb0d41`), L1b + L1c (`5f58c6a59`),
      L2 seed rotation (`b13f4f0e5`, pinning `blorp-seed-5f58c6a59213`), and
      L3 + L4 (standard library `Int32`/`Float32`, `UInt8` native `Bitwise`
      and clamped/wrapped narrowings, `parse_int32`, W6/B6 `to_bits`/
      `float_from_bits`/`float32_from_bits`, and hosted `Int32`/`Float32`
      constant evaluation). Float's conversions to Int32 and UInt8 compose a
      named rounding with `clamped_to_int32`/`clamped_to_uint8` (Keith,
      2026-12-01);
    - W6's `print_inline` and `print_error_inline`, in `console/output` and
      the prelude, one copy per call, landed;
    - G1, the math functions' move into `float.brp` and `int.brp`, with
      `sqrt` renamed `square_root`, landed as `5cb9f14a5`;
    - the `^` power operator, with an `Exponentiable` trait and `E ^ x` in
      place of `exp`, landed as `72f7edbe6` on 2026-12-01;
    - Spike W, a window in plain C, ran on 2026-12-02 on macOS and X11
      ("W1 results"): IOSurface presents on macOS, a live resize that holds
      `poll`, and five foreign functions both adapters define. The FFI plan
      is next.

    The plan's "Handing this plan to an implementer" lists which landings
    are ready to brief.

- **Permissions:** [`PERMISSIONS_PLAN.md`](PERMISSIONS_PLAN.md).
  - **Status:** **landed (C0–C4 complete, 2026-12-05)** after parser,
    soundness, and ergonomics reviews plus Keith's design decisions C1 to C5:
    - C0 (`82c1bb937`): 10-permission `fixed record PermissionSet`,
      `OperationAuthority`/`RuntimeEffect`, and exhaustive `system_authority`
      (`terminal_size` in `Terminal`, `process.find_program` in `Process`);
    - C1 (`a0d6d292d`): `allow`/`disallow` keywords and blocks, top-level
      `?=` inside `allow`/`disallow` (C4), `builtin` authority syntax,
      formatter, `grammar.ebnf`, concrete impure `var` ban, and
      `test.run_suite_with`;
    - C2 (`581b5a82f`): seed rotation pinning C1 syntax;
    - C3 (`db6b3d22e`): Model A static permission checking (`permissions.brp`,
      `render_permissions.brp`) with iterative `-O0`-safe expression walkers,
      impure user `builtin(...)` ban, `_`-module import guard, Policy 1 lent
      resources, whole-library audit across all 47 stdlib modules, and full
      codebase/docs migration;
    - C4 (2026-12-05): `blorp lsp` `PermissionReferent` semantic tokens,
      `PermissionSite` header completions, scope-aware `analyze_completion`
      filtering, and `textDocument/hover`.
  - **Later (separate plans):** manifests/packages, finer-grained gateway
    permissions, and test-only `mock` (now planned in
    [`MANIFEST_PERMISSIONS_PLAN.md`](MANIFEST_PERMISSIONS_PLAN.md)), core device
    builtin libraries (C5, amending LD8/LD9 and `FFI_PLAN.md`), and scoped
    path/host resources.

- **First-party packages (`blorp/packages/`) and audio:**
  [`PACKAGES_AUDIO_PLAN.md`](PACKAGES_AUDIO_PLAN.md).
  - **Status:** W0, P0, P1, P2a, and P2b landed (revision 2, approved
    2026-12-05):
    - W0: pure `standard_library/wav.brp` (PCM 8/16/24/32, IEEE float32, and
      `WAVE_FORMAT_EXTENSIBLE` decode/encode with unified `WavError`);
    - P0 (`fc10e8fbe`): compiler `blorp/packages/` mechanism (`ModuleKind`,
      one-way isolation from `standard_library/`, bare namespace imports,
      domain-isolated builtins, `--packages-root`, `embed_library --packages`,
      and LSP `blorp-package:///` virtual documents);
    - P1 (`f77c1758c`): separate `AudioOutput`/`AudioInput` permissions, 15
      `audio.*` output builtins, thin 3-platform C11/CoreAudio/ALSA ring-buffer
      runtime, and conditional `-framework AudioToolbox` / `-ldl` linking;
    - P2a (`ce6291b31`): seed rotation pinning `blorp-seed-f77c1758cadd`;
    - P2b: `blorp/packages/README.md`, `blorp/packages/audio` (`src/audio.brp`,
      `src/_protocol.brp`, `README.md`, `examples/{tone,streaming_arpeggio,play_wav}.brp`),
      `blorp/Makefile` package embedding and formatting, whole-package check +
      permission audit, silent native e2e tests, and compile-only demo checks.
  - **Next:** P3 (`audio/input` microphone capture: `audio.*` input builtins,
    `AudioQueueNewInput` / ALSA capture runtime, seed rotation,
    `blorp/packages/audio/src/input.brp`, and `examples/record_playback.brp`).

- **Library domains: web services, games, TUIs and audio:**
  [`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md).
  - **Status:** approved by Keith on 2026-12-02: LD1 to LD7 as
    recommended, LD8 adopted, and LD9 in his own words (LD8 and LD9 amended
    on 2026-12-03 by C5):
    - TUIs first, then networking, with audio after the FFI on the games
      track (LD1);
    - blocking and cancellable operations, such as sockets, are runtime
      natives, and prompt platform interfaces were `foreign func` adapters
      (LD2; first-party devices amended to core Blorp builtins by C5);
    - no TLS for now (LD3), since amended for the HTTP client, which speaks
      TLS 1.3 (`HTTP_CLIENT_PLAN.md`'s HC1, `TLS_PLAN.md`);
    - a `first:` branch may be one call on a lent resource, and accepted
      connections fan out through a library function (LD4);
    - audio is pushed into a ring buffer that a C-owned device thread
      drains (LD5);
    - the legacy library's modules for these domains are ported to
      today's rules, from `01af568c7` (LD6, LD7);
    - devices (windows, audio, gamepads, the GPU) originally went through
      first-party FFI adapters outside the standard library (LD8), then
      amended on 2026-12-03 (`PERMISSIONS_PLAN.md`, C5) to be core Blorp
      builtin libraries with narrow permissions and zero copy latency;
      `GAMES_PLAN.md`'s W3 follows;
    - `foreign func` is application-only (amended from "a program or its
      dependencies" by C5 on 2026-12-03), and `builtin(...)` bodies are
      allowed only in the standard library, which `check` must enforce
      (LD9, G35).

    Keith added two rules: no third-party code, as `pkg/` once linked, and
    no dimensions (sizes in types) in this effort.
  - **Next:**
    - LD9's check, in two landings recorded in "LD9's check (2026-12-25)",
      both done: landing 1 moved every test's primitives into a library module
      beside the test program; landing 2 added `BuiltinOutsideStandardLibrary`,
      moved `evaluate`'s eight builtin bodies to library functions (D1 (a)
      published the six Float roundings) and dropped `BUILTIN_LABEL_HELP`;
    - the pure ports and foundations of the plan's step 2, each a small
      landing with its own brief: the web foundations, in
      `WEB_FOUNDATIONS_PLAN.md`, five landings
      (base64 and hex, then SHA-1, SHA-256 and HMAC-SHA256, landed on
      2026-12-02; URLs and media types landed on 2026-12-08, then the
      HTTP request reader (landing 5a), and the response writer (landing 5b,
      2026-12-09, the calendar having landed in `time`); revised
      on 2026-12-08 to name the RFCs each follows, with Keith's decisions:
      RFC 3986 strictly, strict query parsing, and URL resolution in the
      URL landing); the
      Bytes and `binary` design, proposed in `BYTES_PLAN.md` (below);
      Spike W, done (`GAMES_PLAN.md` W1); and the FFI plan;
    - TUIs, by [`TUI_PLAN.md`](TUI_PLAN.md), below.
    - networking, by [`NETWORKING_PLAN.md`](NETWORKING_PLAN.md), below.

- **Terminal UIs:** [`TUI_PLAN.md`](TUI_PLAN.md).
  - **Status:** approved by Keith on 2026-12-02 ("Accept all seven"):
    - styles as data;
    - width from generated Unicode tables;
    - a String per glyph, measured first;
    - a pure decoder threaded through one-read `read_events`;
    - a 25 ms lone-ESC wait;
    - `with_screen_modes`;
    - `Resized` as a read outcome.
  - **Landed:**
    - TU-A, `style.brp`: styles as data, with `styled` and `colored`;
    - TU-B, `display_width.brp`: display width from UCD 18.0.0 tables
      packed as Strings, +28% compile cost for an importing program, and
      7.3 ns a byte;
    - TU-C, `keys.brp`: the key decoder and `read_events`;
    - TU-E, screen modes (`with_screen_modes`), auto-wrap and `Resized`;
    - TU-F, the README's loop with background work, run under a terminal
      (concurrency landing 6j).

    Details are in `TUI_PLAN.md`, "Results".
  - **Next:**
    - TU-D (the screen) after the cell measurement.

- **Networking: sockets, `serve` and an HTTP server:**
  [`NETWORKING_PLAN.md`](NETWORKING_PLAN.md), the domains plan's step 5.
  - **Status:** approved by Keith on 2026-12-09, NW1 to NW7 as
    recommended (revision 3, after two soundness rounds and one
    ergonomics review). It covers:
    - `ip_address` and `tcp`;
    - `serve` and `serve_at`, over a scheduler native that runs a fiber
      per connection under a bound and a process-wide ceiling;
    - `wait_for_termination` (SIGTERM and SIGINT) raced in `first:`;
    - `http_handler`'s whole-body exchanges.
  - **Spike SN1 ran on 2026-12-10** ("SN1 results", revision 4).
    - **The helper model holds** 8,191 idle connections on macOS and
      79,526 on Linux.
    - **Memory:** up to 35 KiB resident per connection on macOS. On
      Linux it is 78 to 111 KiB from 1,000 connections up, and 979 KiB
      on average at 100, from a fixed 94 MiB of malloc arenas.
    - **It set §6's ceiling formula,** with
      `BLORP_CONNECTION_RESERVE` at 128.
  - **NW7 settled:** Keith read its 128 KiB threshold as a cost per
    connection (2026-12-10), so landing 8 does not come before N5.
  - **Layout:** network code lives under `standard_library/network/`
    (Keith, 2026-12-10); `http` moved there as `network/http`.
  - **N1 done:** `network/ip_address`, addresses as values (2026-12-10).
  - **N2 done:** `network/tcp`, the TCP natives and scopes, and `Network`
    made live (2026-12-10).
  - **Before N3, done** (2026-12-10): an audit's fixes to N2's runtime.
    Fallible job kinds carry their codes, a cancel never withdraws a job
    that runs to its end, TCP's reads wait with `poll`, `receive` hands its
    bytes over without a copy, and `IpAddress` is `Hashable`. The audit's
    remaining items have owners: FIBERS_PLAN's "Before 5e2", and the plan's
    "Before N3" for N5's.
  - **N3a done:** `serve` and `serve_at`, on 5g's `FiberEach` path
    ("Serve TCP connections with serve and serve_at", 2026-12-14).
  - **N5 done,** but for the response's `date`: `network/http_server`
    ("Add network/http_server: the HTTP/1.1 connection handler",
    2026-12-14). The compiler no longer copies a loop-carried buffer that
    nothing reads after the loop: 500 parts went from 504 allocations to 5.
    Its `read_body` now leaves its loop by `break` and drops what it has read
    (HTTP client landing 4), so a body in many small parts costs neither CPU nor
    memory out of proportion. It is still not for untrusted clients: that waits
    for N3b's ceiling and a review that attacks the server (the plan's N5 record).
  - **N4 done:** `termination`'s `wait_for_termination`, one handler for
    SIGTERM and SIGINT that composes with the terminal's ("Add termination:
    wait_for_termination for SIGTERM and SIGINT", 2026-12-14). The HTTP e2e
    server now drains on SIGTERM (the plan's N4 record).
  - **Revision 6** (2026-12-17) brings N3b and the date up to date. 5k
    designated only the terminal's reads, so N3b designates `serve` itself,
    with an addendum to 5k's proof. The reserve counts the client's name
    lookups and certificate checks, and the date uses the private wall clock
    that certificate checking added (N5b). Keith chose NW8 (a) on 2026-12-17:
    two serves on one listener in one `first:` are allowed.
  - **N5b done:** every final response carries the wall clock's `date`, through
    `network/_clock.brp`, which certificate checking shares. The README says the
    server is not yet for untrusted clients (the plan's N5b record).
  - **N3b done:** `serve` races in `first:` on a lent listener, under a
    process-wide `connection_ceiling()`, and a handler fiber that cannot be
    made closes its connection instead of aborting (the plan's N3b record).
  - **N5c done:** a review attacked the server, and N5c fixed what it found:
    pipelining that copied per request, memory per connection, a first request
    that waited `idle_timeout`, and a copy of each response's body. The README
    now says how to serve clients the server does not trust (the plan's "The
    server's attack review").
  - **Landing 8 & Landing 7 done**
    ([`POLLER_AND_CARRIERS_PLAN.md`](POLLER_AND_CARRIERS_PLAN.md), 2026-12-21):
    shared `kqueue`/`epoll` readiness poller for all 5 TCP waits (L8a–L8b,
    simplifying `connection_ceiling.brp`), `BLORP_NOINLINE` TLS/`errno` audit
    and migratable fibers (L7a), thread-safe scheduler core under a static
    acyclic lock hierarchy (L7b), and a dedicated `BLORP_THREADS` carrier pool
    with work stealing and per-carrier stack caches (L7c). `http-load` at 1,000
    conns reaches 113.8k req/s (101% of C, -43% instructions, -41% peak heap),
    and CPU-bound HTTP handlers scale 2.01x at 2 threads, 3.93x at 4 threads,
    and 5.21x at 8 threads.
  - **Next:** nothing in this plan is due.

- **An HTTP client:** [`HTTP_CLIENT_PLAN.md`](HTTP_CLIENT_PLAN.md).
  - **Status:** approved by Keith on 2026-12-14, HC1 to HC6 as recommended. It
    covers `network/dns`, the client half of `network/http`, and
    `network/http_client`'s `send`, `get` and `send_following`.
  - **Done** (all 2026-12-16): landing 1, the HTTP reply reader and request writer ("Add the client
    half of network/http"); landing 2, `network/dns` and its native ("Add
    network/dns: names to addresses through the system resolver"); landing 3, the
    compiler's copy of a `var` that a loop carries ("Hand out of a loop only the
    variables read after it"); and landing 4, `network/_reading` and `network/http_client`:
    `send`, `get`, `send_following` and `redirected`, with the README's section
    and an e2e fixture (`fixtures/network/http_client.brp`). Its loops leave by
    `break`: 15 MiB then 2,000 one-byte chunks cost 0.05 s of CPU. Then `https`:
    stage 1 of [`TLS_PLAN.md`](TLS_PLAN.md), TLS 1.3 in Blorp, with macOS as the judge
    of certificates; and stage 2, [`CERTIFICATES_PLAN.md`](CERTIFICATES_PLAN.md), with
    Blorp as the judge on Linux.
    Landing 6 (2026-12-18): a head or trailers past the client's limits is
    `ResponseHeadersTooLarge`, not an `InvalidResponse` that asked for a larger limit.
    Stage 3, AES-128-GCM and P-256 (`AES_AND_P256_PLAN.md`), is
    done: AES-128-GCM and P-256 key exchange landed on 2026-12-18, and the protocol on
    2026-12-21, so the client offers both suites and both groups, answers a retry for
    P-256, and fetches Microsoft's sites, which accept nothing else.
  - **Next:** none. `MANIFEST_PERMISSIONS_PLAN.md`'s L4 made the four
    corrections landing 4 left (2026-12-21).

- **Bytes and `binary`:** [`BYTES_PLAN.md`](BYTES_PLAN.md), the library
  plan's foundation 2.
  - **Status:** approved by Keith on 2026-12-02, B1 to B6 as recommended:
    slices copy and readers take offsets; Bytes is its own builder; readers
    return Option; names give the encoding and byte order; a writer for
    every reader; Float32's bits as natives, in W5's L1c.
  - **Landed:** T, the toolkit: `append_byte`, `index_of_byte`, `index_of`,
    `occurs_at` and `split`; and B1, `binary`'s integer readers and writers
    in both byte orders.
  - **Next:** B2, `binary`'s floats, unblocked now that W5's L1c, L2
    and L3 have landed.

- **Validation:** no plan; settled with Keith on 2026-12-07 after a design
  study, kept in the main checkout's ignored
  `build/validation-study-2026-12-07/`.
  - **Decision:** the library ships no validation framework and no notion of
    fields or paths. A program writes its own validation module: its error
    type, its rules as functions returning their errors, and, when it wants
    proof, its own `Validated` built with `private_create` (README, "Private
    variants"). The `validate` module is removed. The helpers programs kept
    rebuilding live in their types' modules: `string.is_blank` and `count`,
    `int.is_between`, `result.errors`, and getters that return one variant's
    payload without converting, such as `json.get_text` and
    `toml.get_integer`. Keith rejected `as_` names because they suggest
    coercion. Character limits wait for `STRING_PLAN.md`'s code-point
    `length`.
  - **Cost:** the prelude helpers add 551 compile allocations to every program
    (`concurrency/filter_callbacks` 71,462 -> 72,013 against main's library),
    so that program's ceiling and `filter_nested`'s rise by exactly that:
    71,878 -> 72,429 and 72,103 -> 72,654; every other ceiling still has room.
    A prelude function also reserves its name for user trait methods, so a
    resource fixture's `Counted.count` became `tally`, and a format test's
    `String` helper `count` became `count_label`.
  - **Open, each its own proposal when taken up:** a form of `?=` that
    collects every error instead of stopping at the first; keyword Boolean
    operators (AGENTS.md principle 11 against the README); type aliases;
    passing a bare constructor where a generic parameter expects one; and
    `GAMES_PLAN.md`'s planned `cbor.as_int`, whose name the getter decision
    now argues against.

- **Template literals, `sql"..."` and `html"..."`:** [`TEMPLATE_LITERALS_PLAN.md`](TEMPLATE_LITERALS_PLAN.md).
  - **Status:** planned on 2026-12-22, after a soundness and an ergonomics
    review; Keith decided its six open questions. Landing 1, the one-line
    form and the `template` declaration, landed on 2026-12-23 at +1,199
    production lines, under a ceiling Keith raised to 1,200. Landing 2, the
    multi-line form, followed at +183 against an estimate of 250.
    Landing 3 followed at +52: `raw` takes the template shape, and its
    `PipeString` token records that `raw` opened it. Landing 4 followed at
    +103: definition, references and hover for templates, the `macro` token
    type, the outline, completion and `blorp doc`'s `template` kind.
    Landing 5's spike chose flat pieces: a value holds one piece inline or a
    List of them, so a one-piece value allocates nothing and an 8-hole row
    makes 5 allocations rather than 21. It set the html and sql modules'
    ceilings. `own` then learned that a parameter whose matched field an arm
    updates in place is owned, so the html module's `add` needs no helper.
    Landing 6, the html module, landed on 2026-12-25 at 1,156 lines, under a
    ceiling Keith raised from 910 to 1,160. `render` follows the HTML
    standard's tokenizer, and it blocks a URL's holes where it cannot read
    the scheme. Every allocation, instruction and heap ceiling holds.
    Landing 7, the sql module without a driver, landed on 2026-12-25 at 819
    lines. `statement` scans each run of code between holes and refuses a hole
    inside quotes or a comment, a Postgres parameter that would join a name or
    `$`, and a digit after one; it names its database (`Postgres` or
    `Sqlite`), which fixes the placeholder, the quoting of a name and the
    scanner; a list hole takes a `NonEmptyList`; `Row` has its readers. The
    instruction and heap ceilings hold (W3: 773 and 838 instructions per
    customer against 800 and 860, 27.26 MB). The scan costs 22 per byte on
    long runs against 30, and 32 on W3's two-byte runs. W3 makes 0
    allocations per customer and 12 at any N, a ceiling the coordinator
    corrected from 10 because the workload converts its List to a
    `NonEmptyList`. The line count, 819, is under a ceiling Keith raised from
    730 to 820.
  - **Next:** the Postgres client, which consumes the sql module's `Statement`
    and builds its `Row`s, and defines `DatabaseError`. The formatter writes a
    raw block after `=` once a seed lexes that form. The html follow-ups are
    in "Landing 6 results": foreign content,
    script-data-escaped states, a hole that supplies a scheme's letters
    before a literal `:`, tab, LF and CR blocking where the browser skips
    them, query parameters after the scheme settles, meta refresh, and the
    cost of comparing with a literal name.

- **`private_create record` follow-ups:** [`PRIVATE_CREATE_RECORDS_PLAN.md`](PRIVATE_CREATE_RECORDS_PLAN.md).
  - **Open:** a census of standard library records whose functions guard their
    own fields, each a candidate for the
    mark; and the language server, which still completes field names inside a
    foreign literal that checking rejects.

- **The FFI:** [`FFI_PLAN.md`](FFI_PLAN.md), `GAMES_PLAN.md` W2's own plan.
  - **Status:** proposed on 2026-12-02, after a parser, a soundness and an
    ergonomics review; amended on 2026-12-03 (`PERMISSIONS_PLAN.md`, C5) to
    restrict `foreign func` to application code (forbidden in dependencies)
    and move first-party device libraries to core Blorp builtins. It puts
    G35's guarantee first, settles the spelling (`private foreign func ... =
    "symbol"` and a `foreign:` stanza), adds no `blocking` mark, adds an
    adapter-owned thread and the full no-unwinding rule to the contract, and
    lays out F0, F1a, F1b, F2 and F3 with ceilings.
  - **Next:** Keith's decisions FX1 to FX6. FX6 revises G11: sources compile
    where they sit, so headers beside them are found.

- **Faster gates:** [`TEST_SPEED_PLAN.md`](TEST_SPEED_PLAN.md).
  - **Status:** approved by Keith on 2026-12-01, every decision as
    recommended:
    - T1, the test compiler and `make compiler` at `-O2`;
    - T2, a binary cache that relinks an e2e program only when its C changed;
    - T4, parallel cases through `concurrently`.

    He declined T3 (one binary per program) and the Developer Tools
    exemption.
  - **Landed:** T1, the test compiler at `-O2`, with the 721 e2e
    instruction ceilings measured again there. Component compiles dropped
    from 85.5 to 14.8 s, and a local `make test` from 954 to 811 s. Under
    memory pressure, a cold compile can now exceed its ceiling; Keith kept
    the rule and recorded the limit (the plan's "T1 results").
  - **Landed:** T2, the e2e binary cache (the plan's "T2 results").
  - **Landed:** T4a, shards (Keith, 2026-12-09, "Measure, then shards"):
    Make runs four drivers on the components and on each e2e group at once
    (the plan's "T4a").
  - **Landed:** T7, the CI test compiler cache: the test lanes and `tsan`
    reuse a test compiler or driver built from the same C (the plan's
    "T7 design").
  - **Next:** T4b, `concurrently` in the driver in place of the shards;
    concurrency landing 5 brought `concurrently` (`35c2f4f6f`), so it is
    unblocked. Keith skipped T1b, the
    Seed workflow's diagnostic compiler at `-O2`, on T1's CI numbers
    (2026-12-01). S2 found two blocking-pool race tests that take 44 s of a
    warm 243 s e2e phase, with 4 × 100,000 rounds each. Their round count is
    the concurrency plan's to decide.
  - **Approved (Keith, 2026-12-10):** the plan's "Candidates after T4a":
    T5, parallel pure tests, and T6, the compiler's C as several files,
    each from its spike, and T7, a test compiler cache. He declined T8,
    native amd64 jobs, and deferred moving CI to GitLab. T5's and T6's
    spikes ran, and he approved D10 and D11 from them.
  - **Landed:** D10, the GCC lanes' test compiler linked with
    `-flto=auto` (the plan's "T6"); D11b, `parallel` maps that start
    with eight splits per thread; and D11a, per-thread allocation counts in
    diagnostics builds; and T5a, the formatter's corpus tests as `parallel`
    maps, 26.8 s to 7.6 s (the plan's "D11b", "D11a" and "T5a results").
  - **Approved:** D12 to D16 as recommended (Keith, 2026-12-10). **Done:**
    D14, the checker's helps for a callback in a constructor, and the T5c
    spike.
  - **Waits on Keith:** D17 to D19, from T5c's design (the plan's "T5c
    design"): the loader as one pure core whose disk facts its caller
    supplies, so the tests that load programs can be pure. Then three
    landings: the core, proven unchanged; T5b with the checker's program;
    the LSP's and ownership's.

- **CI in Docker, without GitHub:** [`CI_PLAN.md`](CI_PLAN.md).
  - **Status:** approved by Keith on 2026-12-09, every decision as
    recommended. GitHub suspended the account that day; landings merge to
    `main` here and push to mac-studio and `origin`. One Ubuntu
    26.04 image runs every Linux job, here or on mac-studio; `scripts/land`
    runs the short jobs before landing and starts the trimmed after-landing
    suite (`scripts/ci --after`) on mac-studio after it, while Seed
    qualification and releases run on demand via `scripts/land release`
    (`scripts/ci --release`).
  - **Landed:** the TOML stack fix the containers found (`7b2ca33b2`).
  - **Landed:** L1, the image (`scripts/ci-image/Dockerfile`) and the two
    Linux seeds linked in it, re-pinned in `bootstrap.env`.
  - **Landed:** L2, `scripts/ci`, which runs the Linux jobs in Docker here
    or on mac-studio (`--host mac-studio`) and records each run under
    `build/ci/`.
  - **Landed:** L3, the Seed job's steps as `scripts/blorp-seed-qualify`,
    run by the `seed-arm64` and `seed-amd64` jobs of `scripts/ci`.
  - **Landed:** L4, the e2e groups `test-e2e-platform` and
    `test-e2e-language`, and `scripts/ci`'s before-landing run (its
    default, 10.5 minutes) and after-landing run (`--after`, every
    job).
  - **Landed:** L5, `scripts/land`: the before-landing jobs, both
    pushes, and the after-landing run detached on mac-studio, whose
    last job publishes the release.
  - **Gates:** `make -C blorp test` is no longer a required gate
    (2026-12-09). A change runs its owning suites before review, and
    `scripts/land` runs the before-landing jobs.
  - **Landed:** L6a, the after-landing jobs on GitHub
    (`.github/workflows/after-landing.yml`), chosen by Keith on 2026-12-24
    while mac-studio is unreachable; landings run the before-landing jobs
    here and push to `origin` by hand.
  - **Landed:** L6b, seed releases on GitHub: the same workflow builds
    every target's seed (`scripts/blorp-seed-build`: A emits the C once,
    each target's B must reproduce it) and publishes `blorp-seed-<commit12>`
    when every job passes. `.github/workflows/blorp-seed.yml` is gone.
    **Decision for Keith:** whether `scripts/land release` (mac-studio's
    releases, with the suites under B) is retired once mac-studio is back;
    CI_PLAN's L6b recommends retiring it.
  - **Next:** [`CI_SPEED_PLAN.md`](CI_SPEED_PLAN.md) owns the speed of the
    GitHub jobs against Keith's cap (8 minutes a job, 5 the goal). Every job
    has a measured time bound (landing 1); amd64's `make test`, 15.1
    minutes (median), is the one GitHub job over the cap. D1 to D5, the
    ranked speedups, await Keith. The before-landing lanes, run on this Mac
    for now, took 11 to 15 minutes each in CI_PLAN L6a's GitHub trial.

- **Third-party dependencies, manifests, and finer-grained permissions:**
  [`MANIFEST_PERMISSIONS_PLAN.md`](MANIFEST_PERMISSIONS_PLAN.md).
  - **Status:** revision 10 (2026-12-22, on `main` `91356b31d`).
    **L1** (`blorp.toml` manifests, SHA-256 verification, `DependencyModule`
    trust tier, `blorp compile/run --program`, `blorp test [--target]` with
    `[tests.*]` `paths = [...]`, constant and Pass-2 dependency ceiling checks,
    synthesized `_test_runner` reporter exemption, and mock-/callable-flow-aware
    `verify_with_policy`), **L2** (`6808ddd3e`: 16 B `CapabilitySet` + 24 B
    `ScopeBound`, narrowing nested `allow`, standalone/idempotent coarse-only
    `disallow`, parenthesized headers, flat `check_permission`/`builtin(...,
    deny = ...)` gateways erased in `check`, manifest `"Domain(mod/path.func)"`
    ceilings, generic/trait `ActiveMock` integration, formatter/LSP/docs, and
    `PermissionDenied` variants on `ConnectError`/`FindProgramError`/
    `LookupError`/`HttpError`), **L3** (`5431a3946`: seed rotation pinning
    `blorp-seed-e8fad17d6300`), and **L4** (internal `network/_dns` and
    `network/_tcp` split, all 23 target-bearing stdlib gateways across `files/*`,
    `network/*`, `process`, and `terminal.run` with 5 inheriting thin wrappers,
    and updated `permissions_audit.test.brp`), and **L5** (runtime
    `pure (...) -> Bool` predicates on gateways in `allow`, targets recorded in
    the signature, one frame scope and one runtime frame stack for mocks and
    guards, two-set elision and the guarded `deny =` exemption) are complete; a
    later change (2026-12-25) names a gateway in an `allow` item by its module
    path (`allow Network(network/http_client.send):`), so that the
    missing-permission helps print items to paste.
  - **Gateway clause (2026-12-25):** a gateway is declared by
    `guarded by Domain(params) else denial` on the first line of its body.
    The seed is `blorp-seed-d631432e7e86`, the library's 23 gateways use the
    clause, and the two older forms named above, the `check_permission`
    statement and `builtin(..., deny = ...)`, are gone (the plan's "Gateway
    clause" section).
  - **Next:** none planned. L5's +0.2% instructions
    stay: Keith dropped the compiler layout work that would have removed them
    on 2026-12-23. Follow-ups, with their options in the plan's "Help for a
    missing permission" and "Gateways in `allow` are named by module path":
    naming the gateway a thin wrapper reaches in the
    predicate help (needs Keith's decision), and `mock` targets, which still
    use the import name where `allow` now uses the module path.
  - **Prior notes (2026-12-02):** one flat third-party layer with no solver,
    layer zero below them (`standard_library/` + `blorp/packages/`),
    source-only content-addressed packages with no build scripts, major-version
    API and permission stability at publish, and components over frameworks
    (`git show 01af568c7:docs/PACKAGES.md`).

- **Cleanup:** [`CLEANUP_PLAN.md`](CLEANUP_PLAN.md).
  - **Status:** audit finished on 2026-12-22:
    - ten area audits and two cross-area checks;
    - every claim the plan relies on verified at `99d082d62`;
    - eleven ranked landings, about 1,100 production lines, plus eight
      decisions;
    - L1 to L4 landed on 2026-12-22, L5 without its percent-coding, which
      waits for a faster constant evaluator, and L6.
    - the one-pass UTF-8 runtime change and two of L7's six items landed
      on 2026-12-23; L7's other four were already done or dropped.
    - on 2026-12-23 Keith asked for three audits: 34 plain-data unions
      are now marked `fixed`, five quadratic scans use a hash, and no
      plain function can be `pure`; specialize's instance buckets now
      split by argument, and appending a module no longer compares name
      tables.
    - the `restrict_to` ceiling walk moved from `verify.brp` to
      `verify/policy.brp` on 2026-12-23.
    - the seven Option-returning primitives became one family,
      `OptionalOperation`, on 2026-12-23.
    - the parser's 38 two-field result records became `ParsedItem` and
      `ParsedList` on 2026-12-23.
    - specialize looks mocked instances up from the checker's targets
      instead of walking every body, on 2026-12-23.
    - 28 pure value primitives became one family, `PlainOperation`, on
      2026-12-23.
    - a body's calls and creations come from one walk, for 1.12% fewer
      self-compile instructions, on 2026-12-24.
    - 47 plain-data records and the 4 unions they unblocked are now marked
      `fixed` (2026-12-23).
  - **Next:** Keith picks among L8 to L11 and the eight decisions.
- **Benchmarks:** [`BENCHMARKS_PLAN.md`](BENCHMARKS_PLAN.md).
  - **Status:** Keith started batch one on 2026-12-24. `word_count` and the
    harness's generated inputs, `nbody`, `rbtree` and `rbtree_ck`, and `json`
    landed on 2026-12-24. Batch two, `mandelbrot`, `base64`, `sha256`,
    `knucleotide`, `csv` and `bf`, landed on 2026-12-25.
  - **Next:** the sweep and the `rbtree` and `word_count` diagnosis are done
    (`BENCHMARKS_PLAN.md`, "Batch one sweep" and "Why rbtree and word_count
    are slow"), and tuple literal scrutinees are no longer built: the second
    sweep (2026-12-25) measured `rbtree` 44% down, below Go in instructions,
    and `word_count` 3.0% up, partly host state, cause not yet found, before
    `Dict.update` took it 8.5% down. Keith picks which of the remaining
    options to build, and whether batch three follows.

## Smaller follow-ups

None of these is planned yet. Each wants its own short design or brief.

- **From finished plans** (deleted on 2026-12-01; read them with
  `git show 0f7c79c9c:blorp/<NAME>.md`):
  - **Private variants** (`PRIVATE_VARIANTS_PLAN.md`): memoized erasure,
    about +60 to +90 lines, publishing each erased key's concrete type and
    classifying storage by cycles in the declaration graph. Its cost
    follow-ups, each needing its own measurement: cache translated types per
    type and substitution in specialize; memoize check's resource walk per
    type; inline the fast path of List drops; and a callgrind mode for
    `self-compile-cost`.
  - **Union destructuring removal** (`UNION_DESTRUCTURING_REMOVAL_PLAN.md`):
    flattening one-variant selections of unions that are not erased, and
    lending an arm input whose root is a borrowed parameter (the borrowed
    arm inputs plan).
  - **Release in constant C stack** (`RELEASE_PLAN.md`): lifting the
    one-self-payload rule, which no longer protects release.
  - **Records by value** (`RECORDS_PLAN.md`): raising the copy-cost bound
    of one counted pointer. The pilot measured a bound of two (allocations
    -32.8%, cycles -7.8%, `-O0` frames half as large again) and of eight
    (cycles +36%). First make copies rarer or cheaper, each measured alone
    at stage 2: field moves in own, borrowed records by address, and
    `static` emitted functions (1.0% of the compiler's instructions in the
    pilot). Also from that plan: `prepare_union` costs each payload twice;
    a union slot's copy cost repeats its storage tag; nested generic
    instances cost the sum of their type sizes; and an inline union as wide
    as a large record would want a boxing rule, as Rust's
    `large_enum_variant` lint suggests.

- **From plans deleted on 2026-12-23** (read them with
  `git show 8b8b97631:blorp/<NAME>.md`):
  - **UInt8 and Bytes** (`UINT8_BYTES_PLAN.md`, L0 to L4b landed): a
    `to_text` and `to_bytes` that do not copy; a streaming decode that
    returns the longest prefix of whole characters and the bytes it carries.
  - **Int32 and Float32** (`INT32_FLOAT32_PLAN.md`, complete on 2026-12-05):
    Float32 and Float mixing errors that name the operator; `parse_float32`
    as a native `strtof` once a program needs it; and a constant-evaluation
    diagnostic of its own for the float-bit functions.
  - **Cost quirks** (`COST_QUIRKS_PLAN.md`, L1 to L3 and Q2 landed on
    2026-11-13): a loop iteration could drop the owners it inherits and
    never reads on entry (a `while` condition's `bag.items.append` still
    copies); `loop_uses` carries only held headers, and lowering never
    makes one; a `while` condition's owners last until each arm's exit; and
    two of emit's loops still keep a failure flag.
  - **AES-128-GCM and P-256** (`AES_AND_P256_PLAN.md`): `Direction` in
    `network/_tls_records.brp` is a plain record, so a key and an iv from
    different secrets can be paired; and `_p256.brp` doubles its way to
    `R_SQUARED` and `ONE` at compile time (82,076 allocations), which
    literal limbs would save.
  - **Web foundations** (`WEB_FOUNDATIONS_PLAN.md`): `sha1` and `sha256`
    narrow with `to_uint8` and a dead `None` arm; the language server's own
    `percent_encoded` could use `url`'s; a `Field` made from a literal is an
    `Option`, which costs a `match`; and reading an HTTP date.
  - **Stack frames** (`STACK_FRAMES_PLAN.md`, step 1 landed as
    `c119244f5`): join forwarding, sharing slots across sibling arms and
    records by pointer were measured and not proposed.
  - **Record and union reuse** (`RECORD_REUSE_PLAN.md`,
    `UNION_REUSE_PLAN.md`) and **for-loop elements**
    (`FOR_LOOP_ELEMENTS_PLAN.md`): their follow-ups are below.
  - No follow-ups: `DEBUG_PLAN.md`, `INTEGER_LITERALS_PLAN.md`,
    `LOWERCASE_GENERICS_PLAN.md`, `IMPLEMENTATION_BOUNDS_PLAN.md`,
    `IMPURE_TRAIT_METHODS_PLAN.md`, `LIBRARY_METHODS_PROPOSAL.md`,
    `JOIN_YIELD_MOVES_PLAN.md`, `E2E_TEST_MIGRATION_PLAN.md`,
    `MOCKING_PLAN.md`, `MOCKING_D2_PLAN.md` and `FIRST_LANGUAGE_HANDOFF.md`.

- **Patterns.**
  - Guards, such as `Exited(status) if status != 0`.
  - Whole-value binding while destructuring.
  - Record patterns by field name.
  - The parser's "expected a match pattern" message still suggests "an ASCII
    identifier" for every other token it cannot read.
- **`Char`.** The grammar already reserves Char literals and patterns. A
  `Char` type with ASCII predicates (`is_ascii_digit()` and the like) covers
  most ASCII-only text code without a second string type.
- **Binary patterns.** Erlang-style matching and construction on `Bytes`, with
  sized, endian segments and storage-sharing slices. It waits for a
  binary-format consumer.
- **Checking cost follows the library, not the program:** see
  [`LIBRARY_COST_PLAN.md`](LIBRARY_COST_PLAN.md). Next structurally: skip
  lexing and parsing a library body until something reaches it, about two
  thirds of what `bytes`' toolkit costs every printing program
  (`BYTES_PLAN.md`, "T results"). The calendar adds about 19,000 compile
  allocations to every program that imports `time`, the compiler included,
  with identical C (`LIBRARY_DOMAINS_PLAN.md`, "The calendar port").
- **Run-time instruction ceilings for e2e programs.** The harness holds a
  compile's instructions, not a run's, so `bytes/building` proves in-place
  appends by its allocation count alone (`BYTES_PLAN.md`, "T results"). A
  run ceiling is a new harness mechanism, which needs Keith's approval.
- **Names and errors:**
  - **A nested inline receiver bound gets a function's help.**
    `implements Describe for Box[List[t: Describe]]:`, or a bound inside a
    tuple argument, reports "declare the bound on the function header, such
    as func name[t: Bound](values: List[t])", because `consume_types`
    (`parse.brp:3656`) rejects it before the receiver's own check sees it
    (`IMPLEMENTATION_BOUNDS_PLAN.md`, "Scope and non-goals").
  - **The clash message for a prelude String method's name.** A user function
    `lines(text: String)` reports "two functions named lines can accept the
    same receiver" with the help "rename one of them" and the notes "String
    and String". It should say, as the `max` clash does, that the name is
    provided by the prelude, and its help should name only the user's function.
  - **A test-visible form of `private`.** Operation decoders and the native
    protocol helpers in `_native_errors` are public for tests that pass literal
    codes; they are internal APIs by convention.
  - **An opaque `DeclaredName`,** so a declaring site cannot skip its naming
    check even by calling the token reader directly. It needs the syntax
    tree's declaration fields (about 12 in `syntax.brp`, read in 22 files) to
    hold the checked type: measured at +120 to +170 production lines and not
    done. Revisit with the LSP plan's name identities.
  - **Embedded-library size.** A trivial compile costs about 9% more
    instructions since `Path` and the `files/` modules, because it follows
    the size of the embedded library text. `Path` stays an explicit import
    for the same reason (about +31,000 allocations and +26% instructions to
    compile an empty program as a prelude name). Option (b) of
    [`LIBRARY_COST_PLAN.md`](LIBRARY_COST_PLAN.md) roughly halves that cost;
    Keith kept `Path` out of the prelude on 2026-11-16 all the same.
  - **Temporary-directory cleanup and `ENOSPC`.** One native serves
    `RemoveTreeError`, which has no `NoSpace`, and a temporary directory's
    cleanup, so `ENOSPC` during cleanup arrives as `OtherOs(28)`.
  - **`entry_kind` has no injected-errno test,** because its C fixture has
    no `lstat` hook.
- **A human-facing `Displayable`** with `display`, beside `Stringable`, which
  promises only a conversion to String. Wait for a use that needs the
  distinction.
- **The natives' path NUL guards are unreachable,** now that no `Path` holds
  NUL, though they send `PATH_CONTAINS_NUL`, which most error unions lack.
- **`import: dict` alone gives no qualified access,** so tests alias it as
  `dict_ops`.
- **`alias.Union.Variant` is deliberately unsupported** (Keith, 2026-11-10): a
  pattern head has two parts, and importing the union serves.
- **Compiler costs found while landing work:**
  - **A named lambda costs one allocation per call.** Binding a lambda to a
    local before passing it costs an allocation that an inline lambda does
    not. Keith, 2026-11-12: not worth a change while it has one site
    (`COST_QUIRKS_PLAN.md`, decision 3).
  - **Concatenating onto a list read out of a record that stays live copies
    it.** `LSP_PLAN.md`'s landing 5 measured 12,523 copies (8.0 MB) per
    self-compile for this and for concatenating onto an empty list; the second
    kind is gone, since a join with an empty operand is now the other operand,
    shared.
  - **Namespace `ResolvedName` rows are heap records,** about 8.6k allocations
    per self-compile, because `Entity.Alias` holds an `AliasedModule` with a
    path, so they cannot be `fixed`.
- **Record reuse follow-ups** (`RECORD_REUSE_PLAN.md`, "Not in this plan"):
  union cells, on the same cell identity (its Q1), are done in
  `UNION_REUSE_PLAN.md`: U1 refills a boxed union's node in a function that
  owns it, and U2 owns a parameter whose node or cell its function rebuilds,
  update bases included. Left from both plans: moving fields or payloads out
  of a unique cell or node instead of acquiring and releasing them; pairing a
  drop with a construction across lists or functions; and reusing kernel
  cells (`LockedValue`) and inline unions. A tree insert under `if` or
  `match` stays a known limit, since Keith declined drop sinking (Q3). U2
  adds 0.92% of allocations and about 0.8% of instructions to a
  self-compile, two thirds of it the extra insertions label solving makes
  (S1). Label solving's cost is measured in
  [`LABEL_SOLVING_PLAN.md`](LABEL_SOLVING_PLAN.md): visiting callees first
  saves 2% to 2.5% of instructions and 3.16% of allocations, and a pre-check
  before each analysis waits on Keith (its Q1).
- **For-loop element follow-ups** (`FOR_LOOP_ELEMENTS_PLAN.md`, "Scope and
  non-goals"):
  - An explicit `.get` match still pays four count operations per read:
    12.8% of a self-compile's 433 M. That is scope (c) of the unlanded
    `BORROWED_ARM_INPUTS_PLAN`, which awaits Keith's decisions.
  - An owned iterable whose loop body ends in a terminal `if` or `match`
    still acquires its element, because a `MatchLoop` prefix has no
    extents. The compiler's own source has no such loop.
- **SIMD, measured 2026-12-01; no plan yet.** Clang vectorizes from `-O2`,
  which every build uses.
  - **`for x in xs` vectorizes** since `FOR_LOOP_ELEMENTS_PLAN.md`
    (`01c8de157`): the loop counts
    to the length and reads each element in place, and clang vectorizes an
    Int sum (2 lanes, interleaved 4).
  - **It gained nothing measurable** on this Mac: 1 million Ints, 192–231 µs
    against 226–382 µs; 10,000 in cache, 1.5–2.0 µs either way. 64-bit Int
    loops are bandwidth- or load-bound, and the scalar loop already runs at
    about half a cycle per element.
  - **The wins need larger changes:**
    - element-wise writes, where each `set` checks for sharing atomically, so
      the check must leave the loop;
    - Float32 (`INT32_FLOAT32_PLAN.md`), for twice
      the lanes;
    - a Float `sum` and `dot` with a defined lane order, the opt-in for
      vectorized Float reductions. That is an API decision for Keith: a
      hand-written loop keeps left-to-right order.
  - Probes and timings are in the main checkout's ignored
    `build/simd-2026-12-01/`.
- **Peak heap is in the pinned seed** (`blorp-seed-d62b0aacb2f1`, rotated
  2026-11-13 with the process plan's L4). A diagnostic build's strict run
  ends with `blorp: peak heap: N bytes`, and `scripts/self-compile-cost` now
  reports the compiler's peak. The e2e driver requires the line from every
  compile (`positive_allocations`). Plans can set peak heap ceilings from the
  script's table.
- **`scripts/self-compile-cost` leaves its worktrees behind when killed,** in
  `build/self-compile-cost/<label>/run-*`. Later runs are unaffected, but
  nothing removes them.
- **No never-returning type.** `_native_errors.brp`'s `fault` calls the
  `process.fault` native, which aborts, and then a second function that is
  never reached, to give the call every type. A never-returning builtin result,
  or a bottom type, would replace the pair; do not copy it as a pattern.
- **Native tables repeat `process_helpers = False`** in 14 entries of
  `src/common/codegen/runtime/system.brp`. A default, or one grouped constructor,
  could remove them.
- **The e2e driver prints a ceiling failure mid-line,** interleaved with the
  next PASS line, so a gate log hides it; search the raw log for "exceed the
  ceiling".
- **`test/test_common/test_codegen/test_runtime/fixtures/argv_test.c` is run by no
  suite,** like the two String probes that L1 brought back under `string_suite.brp`.
- **An unchanged compile cost 20% to 29% more on 2026-12-07 than at
  `cce795b37`** (2026-12-01), on three fixtures, by an attribution at each
  landing between them. Most came from `877c5f8d4` (`Int32` and `Float32`
  in the library, +9% to +11%), `6955249ff` (the string `Orderable`
  helpers, +4% to +5.5%) and `9fbdb6424` (+2%). The e2e instruction
  ceilings that showed it were removed by `ee9be4449`, so only
  `self-compile-cost` now measures such growth. The table is in the main
  checkout's ignored `build/ceilings-2026-12-07/attribution/table.md`.

## Working notes for agents

- **A subagent's commands move to the background after about 180 s.** Start
  long scripts in the background and wait for their exit notification rather
  than polling.
- **Landing.** Run the gates `blorp/AGENTS.md` ("Which gates a change runs")
  names for the change, then land the reviewed, squashed commit with
  `scripts/land` from its worktree (root `AGENTS.md`, "Commands, Validation
  And Repository Boundaries"; `scripts/land --help`).
