# Fibers: concurrency landing 5

**Status: approved, 2026-12-01.** Keith accepted all ten decisions as
recommended ("Accept all ten"), after the soundness and ergonomics reviews
and a second soundness round. On 2026-12-07 he accepted the refresh's
decisions 11 to 14 as recommended ("Accept 11–14"). This is the design note
for landing 5 of [`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md) ("the plan"),
the concurrency MVP. It records Keith's decision that the scheduler is
runtime C and his fourteen decisions on the design, and splits the landing
into thirteen sub-landings (5k, LD4's `first:` rule, was added on
2026-12-02, and 5s, the capture switch, on 2026-12-07). It is named for
the fiber, the unit every part of the landing starts and waits for.
Probes were in the main checkout's ignored `build/concurrency/landing5/probes/`,
and the 2026-12-07 refresh's in `refresh-probes/` beside it; a cleanup
removed `build/concurrency/` on 2026-12-23, so the paths below name where
each piece was.

**Revision, 2026-12-07,** against main at `df4450270`, on Keith's go. It
keeps the ten decisions and "A: runtime C", adds decisions 11 to 14, and
changes only what main forced, each change marked where it is made:
- `concurrency.brp` and `ConcurrencyModule` are gone (`744bca53e`,
  `21d38006e`): decision 11.
- Permissions landed (`82c1bb937`, `a0d6d292d`, `db6b3d22e`): "Permissions",
  decisions 12 and 14.
- `Command.timeout` is an `Option[Duration]` (`16bb5c5a8`): decision 13.
- Lowercase type parameters (`ed281fb41`, `65b8354a0`) in every example.
- `blorp run` (`67dd91df9`) makes the seed read `process.brp`, so 5f
  changes `process.capture` by a new label.
- Terminal, print, audio and `debug` work adds to 5c, 5f, 5k and the
  spikes.

## Problem

The plan's landing 5 entry lists the MVP, and the 4a to 4h results each add
obligations. No document says what landing 5 delivers, what is open, or how
it splits into reviewable landings. On 2026-12-01 two constraints also
undercut the plan's Blorp kernel:
- no compiler-only library code;
- no import of the scheduler from the prelude's `concurrent_list.brp`.

## Decided: the scheduler is runtime C

Keith, 2026-12-01: **"A: runtime C."** The scheduler is runtime C, emitted
only when a program needs it, as the thread pool is.
- **C:** fibers, scopes, the cancellation tree, timers, the run queue,
  deadlock detection, and `simulate`'s virtual clock and seeded choice.
- **Blocks and `first:`:** check-IR call targets that emit C calls.
- **`concurrently`:** reaches the scheduler through natives.
- **Blorp:** the user-facing API.

**Why the plan's Blorp scheduler could not stand.** It followed Keith's
earlier direction, "the fiber implementation written in Blorp".
- **Loading comes before check.** Blorp code reaches a program only if its
  module is loaded, and loading precedes check. Only check knows whether a
  program needs fibers.
- **The prelude cannot load it.** `concurrently` is in the prelude and may
  not import the scheduler (constraint 3).
- **Neither can a block.** Loading on a block would restore the read that
  "Block targets" removed, and make pure-only blocks pay.
- **Compiled blocks need a designation.** They could reach Blorp scheduler
  functions only through something like Rust's lang items. Those functions
  would exist only for the compiler (constraint 2).

**Loading it for every program would cost too much.** The probe
`probes/prelude-cost/` compiled hello world with the production compiler and
the library at `3eda5f031`. Adding `json: Json` (729 lines) to the prelude
took it from 72.2M to 88.7M retired instructions (+23%, median of three,
identical C). A loaded module's declarations are always checked, so the
plan's 1,500 to 2,500 lines of kernel and API would add about 45 to 80% to
every small compile.

**What changes in the plan.**
- The scheduler half of "Blorp, everything with logic in it" becomes C.
- No `concurrency_transitions` module: direct-C suites test the scheduler,
  as they tested 4b to 4h.
- The kernel loses its planned caller (decision 1).

## Scope

**Delivered**, from the MVP list and every 4x obligation, all mapped at the
end:
- impure tasks in `concurrent:`, as fibers;
- `first:`, `First[a]`, `cancelled()` and the cancellation tree;
- `sleep` parking a fiber, and `simulate` with virtual `elapsed()`;
- `concurrently` over a `ConcurrentList`, in the prelude;
- every system operation's job generated from `system_job`;
- cancellable reads, `capture`, `output` and `run`, with `Command.timeout`
  deleted (an `Option[Duration]` since `16bb5c5a8`);
- each of them checked under permissions (2026-12-07, "Permissions");
- Spike K's changes 1, 2, 3, 5 and 6.

**Left to later landings:**
- **6:** channels, `Message`, channel branches, Spike K's changes 7 and 8,
  and deadlocks users can cause;
- **7:** several carriers;
- **8:** readiness I/O;
- **unscheduled:** a repeatable TSan gate and retiring idle helpers (4b and
  4c).

## Decisions for Keith

**Accepted, 2026-12-07.** Main removed decision 3's home, reshaped
`Command.timeout` and added permissions, so the refresh asked four more.
Keith accepted all four as recommended ("Accept 11–14"):

11. **`First`'s home, now that `concurrency.brp` is gone:** `first.brp`, a
    new type module holding `First`, `cancelled` and `simulate`, which each
    module that writes `first:` imports, as decision 3 had it. The loader
    designates it by its exact path, as it does `test.brp`, and it stays a
    `LibraryModule`: that path replaces the `ConcurrencyModule` role Keith
    removed (5d, 5e). Options in "`First`'s home", code in "The library".
12. **The authority of the scheduler's natives** (`simulate`, `cancelled`,
    `fiber_map`, `fiber_each`), which are impure but need no permission, a
    case none of the three authorities covers: a fourth, `RuntimeScheduler`,
    written `builtin("concurrency.cancelled", scheduler)` (5d). Options in
    "Permissions", code in "The library".
13. **Does 5f still delete `Command.timeout`?** Keith reshaped it to
    `Option[Duration]` on 2026-12-03 (`16bb5c5a8`), two days after approving
    its deletion. Yes, as approved, so that `first:` with `timeout(...)` is
    the one way to write a timeout; the cost is a four-line block where a
    field was. See "`process.brp`".
14. **A task's permission scope:** its block's scope, so a task's
    `disallow` narrows it and a nested `allow` in it is refused, as
    `README.md` teaches for any block. The alternative, the lambda rule,
    reverses both. See "Permissions".

**Accepted, 2026-12-01.** Keith accepted all ten as recommended. They are
ordered by the first sub-landing each one blocks. Each line gives the
question, the decision and where its options and code are.

1. **The kernel: remove it now (5r) and let landing 6 restore it only for
   Blorp channel state?** Yes. See "The kernel".
2. **`simulate`'s result before channels:** `t` now, and `Result[t,
   Deadlock]` with landing 6. No MVP deadlock is possible, since admission
   passes over suspended schedulers, and an admitted holder whose
   scheduler is suspended gives way to `simulate`'s users (blocks 5d).
   See "The library". **Withdrawn 2026-12-22** (Keith: "B1, E1, land it"):
   `simulate` keeps `-> t`, since a channel block gives its own deadlock as
   a value ([`STREAMS_AND_CHANNELS_PLAN.md`](STREAMS_AND_CHANNELS_PLAN.md),
   decision E).
3. **`First`'s home:** `concurrency.brp`, which each module that writes
   `first:` imports itself, with no automatic load (5e). See "`first:`".
   Main removed this home on 2026-12-04 (`744bca53e`, `21d38006e`);
   decision 11 replaces the module and keeps the rest.
4. **The `timeout` clause beside a user's callable `timeout`:** refuse the
   clause there with a diagnostic, rather than reserve the word (5e). See
   "`first:`".
5. **`first:` as a statement:** refuse it, with the help `bind it: done =
   first:`, rather than let a `First[Void]` stand (5e). See "`first:`".
6. **A read in a task already cancelled:** deliver data already buffered
   when admission is free, rather than return the end at once (5e1, moved
   from 5f on 2026-12-10). See "Natives in a cancelled task".
7. **`concurrently`'s shape:** the chain `urls.concurrently(8).map(fetch)`,
   rather than Keith's pipeline lambda (5g). See "`concurrent_list.brp`".
8. **The bound:** a required Int, which acts as 1 below 1 (5g). Same
   section.
9. **The effect-only operation:** `each` returning Void. Under the pipeline
   shape, the pipeline returns what `concurrently` returns (5g). Same
   section.
10. **The name:** `concurrently`, not `concurrent`, which is the block's
    word (5g). Same section.

## Choices this note makes

Keith may overturn any of these.
1. **The carrier is the thread that waits on an outermost scope;** `main`
   is not the first fiber (the plan, "The concurrency MVP").
   - **The invariant:** off a fiber, impure code runs only when no fiber is
     live. Pool threads run only pure code, and the main thread runs user
     code only outside a scope's wait. 5a asserts it.
   - A program pays nothing until its first scope.
   - Carriers outlive their fibers (4b).
2. **`concurrently` runs `limit` worker fibers** that take elements in
   order. The results and their order are the same as a fiber per element,
   with at most `limit` stacks.
3. **`print` and `print_error` are unbounded jobs on a fiber,** as 4d wrote
   them. Each costs 0.36 to 2.3 µs (4c's round trip), and nothing off a
   fiber.
4. **A terminal `run` is a console user, admitted with reads** (4a's "two
   runs share the terminal"), and `RunExit` gains `Cancelled`, as `Exit`
   does.
5. **Until 5j, a block of both kinds of task** lets its fibers reach their
   first wait, then runs its pure tasks on the carrier.
6. **"Several ready at once"** is one carrier pass's batch of expired
   timers, job completions and branch finishes, queued in random order,
   seeded under `simulate`.
7. **A cancelled `concurrently` still runs every element,** each starting
   cancelled, so its results may be cut short.
8. **The library-callee help stays `use a for loop for impure work`.** Naming
   `concurrently` would mislead inside a `concurrently` call, so
   `parallel`'s docstring and the README name it instead.
9. **"no method X for T" lists T's methods in scope** (5g), which is 3b's
   deferred general fix. `items.filter(f)` on a ConcurrentList then gets
   `ConcurrentList has map and each; call List methods on their result`.
10. **`detach` is refused at parse:** `Blorp has no detach: every task
    belongs to a block that waits for it` / `start the work inside a
    concurrent: block` (5e).

## The design, by phase

| New fact | Producer | Consumers |
| --- | --- | --- |
| A task lambda's `purity` | check, from what the task calls | the block rewrite |
| `StartFibers`, `RaceTasks` (check IR) | the block and `first:` rewrites | specialize |
| `Option[DesignatedRace[VariantId]]`: `First` and `Duration` | foundation checking after namespace construction, from `First`'s home (decision 11) | `first:` typing; per-call designation to specialize |
| `ConcurrencyFiberMap`, `FiberEach`, `Simulate`, `Cancelled` | builtin labels, with decision 12's authority | check's contracts and permissions; specialize |
| A task's and a deadline's permissions | check's `permissions.brp` | the block's site ("Permissions") |
| `StartFibers`, `RaceTasks`, `FiberMap`, `FiberEach`, `SimulateBody` | specialize | own, verify, emit; evaluate refuses them |
| `SystemJob`'s `Timer` and `Launch`, and `FileReadBody` | `runtime/system.brp` | emit's jobs; `system_job_suite` |
| `RuntimeRequirements.fibers` | emit's inventory | fragment selection |
| `blorp_scheduler`, `blorp_scope`, `blorp_task` | `SCHEDULER_RUNTIME` | emitted calls; `blorp_kernel_queue` |

### Impure tasks

**Purity is published once, from what a task calls.** Today a task is always
checked as pure (`bodies.brp:2303`):

```blorp
caller = { body = LambdaBody(id), purity = Pure, concurrent_task = True },
```

After the change:
- in an impure function, a task takes that function's purity;
- its resolution records whether it accepted an impure call;
- `finished_lambda` writes that as the lambda's `purity`, where it now
  writes `Pure`.

A pure function's tasks stay pure, so an impure call there is rejected, with
new text:

| Before | After |
| --- | --- |
| `` `fetch` is impure, and concurrent tasks must be pure until the concurrency runtime lands `` | `` `fetch` is impure, so this concurrent block cannot be in a pure function `` / `remove pure from the function, or keep only pure tasks in the block` |

**The rewrite places tasks by purity.**
- All pure tasks keep `RunTask` or `JoinTasks`.
- A single impure task runs in place.
- Otherwise the block is one `StartFibers`, whose `beside` holds the pure
  tasks' call, run while the fibers run.

Only the rewrites make the new targets (`model.brp:1265-1275`):

```blorp
union CallTarget:
    ...
    JoinTasks(BlockTask, BlockTask)
    -- A block's impure tasks as fibers in one scope the call waits for.
    -- Its value is the tuple of the fibers' results, then beside's.
    StartFibers(BlockFibers)
    -- A first: block's work branches, raced; its operand, if any, is the
    -- deadline, evaluated first. Its value is First[a].
    RaceTasks(BlockRace)


record BlockFibers {
    fibers: List[BlockTask],
    beside: Option[PureTasks]
}


record BlockRace {
    first: BlockTask,
    more: List[BlockTask],
    designation: DesignatedRace[VariantId]
}


-- What RunTask and JoinTasks run, without the block.
union PureTasks:
    OnePureTask(BlockTask)
    JoinedPureTasks(BlockTask, BlockTask)
```

Specialization names instances as `TaskJoin` does
(`specialize.brp:345-372`). Each new target has its own record, so none
carries a fact it lacks:

```blorp
    StartFibers(FiberTasks)      -- tasks: List[FunctionInstanceId]; beside: Option[PureTaskCall]
    RaceTasks(TaskRace)
    FiberMap(MapCallback)        -- concurrently's map: a List of results, in order
    FiberEach(MapCallback)       -- its each: Void
    SimulateBody(BodyCallback)   -- a nullary body: no element type


fixed record RaceResult {
    owner: UnionInstanceId,
    finished: Int,
    timeout: Int
}


record TaskRace {
    first: FunctionInstanceId,
    more: List[FunctionInstanceId],
    -- Checking proved Duration; ordinary union erasure makes it Int64.
    has_deadline: Bool,
    result: RaceResult
}


union BodyCallback:
    DirectBody(FunctionInstanceId)
    ClosureBody(TypeRef) -- the body's result
```

**The later phases.**
- **Own.** A fiber task borrows its environment from the frame that opened
  its scope, which is `JoinTasks`' ABI. Results move out of their slots.
- **Verify.** It checks each task against its slot, an optional final Int64
  deadline against the operands, and that the result is the designated `First`.
- **Evaluate.** It refuses every new target, all impure, as a compiler
  fault.
- **Emit.** It writes a job struct for each target: environments, result
  slots and a `struct blorp_task` per fiber. It also writes an entry
  trampoline per task, then the scope calls. A race branch's trampoline
  claims the race when its instance returns, and stores its result if it
  won or drops it if it lost.

A two-task block emits:

```c
struct blorp_fibers_41{struct blorp_r_3 *environment_0;struct blorp_r_3 *environment_1;
struct blorp_u_9 result_0;struct blorp_u_9 result_1;struct blorp_task task_0;struct blorp_task task_1;};
static void blorp_fibers_41_0(void *job){struct blorp_fibers_41 *const slots=job;slots->result_0=blorp_f_42(slots->environment_0);}
static void blorp_fibers_41_1(void *job){struct blorp_fibers_41 *const slots=job;slots->result_1=blorp_f_43(slots->environment_1);}
...
struct blorp_fibers_41 blorp_job_7={.environment_0=blorp_local_2,.environment_1=blorp_local_2};
struct blorp_scope blorp_scope_7;
blorp_scope_open(&blorp_scope_7,BLORP_SCOPE_ALL);
blorp_scope_start(&blorp_scope_7,&blorp_job_7.task_0,blorp_fibers_41_0,&blorp_job_7);
blorp_scope_start(&blorp_scope_7,&blorp_job_7.task_1,blorp_fibers_41_1,&blorp_job_7);
(void)blorp_scope_wait(&blorp_scope_7);
```

**Fragment selection.** `RuntimeRequirements.fibers` holds when the
inventory has a fiber target. It selects:
- `THREAD_RUNTIME` once, for the pool, fibers and helpers (4b and 4c);
- `FIBER_RUNTIME`, `BLOCKING_RUNTIME` and `SCHEDULER_RUNTIME`;
- `blorp_blocking_start` in `main`, before any thread starts (4c);
- at each system call site, `if(blorp_task_current())` taking the job and
  otherwise the in-place call.

A program without fibers emits today's C, except as the sequence lists.

### `first:`

**Syntax.** `first` is a contextual word, as `concurrent` is, heading a block
only before `:` and a line end. `first: T = value` stays a binding, which
needs two tokens of lookahead. The parser must not build states per line:
that was landing 2's +0.35% allocation lesson. A direct line written
`timeout(...)` is the deadline clause, so `timeout` is contextual too.
`select` is released, which channel choice through `first:` replaces.

```ebnf
first_block     = "first" spaces ":" NEWLINE INDENT first_line { first_line } DEDENT ;
first_line      = deadline_clause | expression NEWLINE ;
deadline_clause = "timeout" spaces "(" spaces expression spaces ")" NEWLINE ;
```

**Typing.** A `first:` stands only as a binding's initializer or a body's
final expression. Branches are typed by the `if` and `match` rule, and every
task rule applies to each.

**`First`'s designation (decisions 3 and 11).** Foundation checking
publishes `race: Option[DesignatedRace[VariantId]]` in `CheckedFoundation`.
The primitive foundation is validated before namespace construction; race
designation follows namespace construction, before checking bodies, because
it resolves the home's imported `Duration`. It finds
`First` by its wired-in name in `First`'s designated home, as
`designate_unions` finds `Option` in `_base`. A wrong shape is
`MalformedDesignatedUnion(FirstUnion)`. A `first:` is accepted only in a
module that itself imports that home, so the file shows where `First` comes
from. Changed 2026-12-07: the home was `concurrency.brp`, by the
`ConcurrencyModule` role, until `744bca53e` and `21d38006e`, and the record
now carries `Duration` too ("`First`'s home"):

```blorp
record DesignatedFirst[variant] {
    finished: variant,
    timeout: variant
}


-- From First's designated home: None when no module imports it, which refuses
-- every first: block, and never one fact without the other.
record DesignatedRace[variant] {
    first: DesignatedFirst[variant],
    -- Duration's one variant, whose Int payload is the length in nanoseconds.
    duration: variant
}
```

**How the timer reads a `Duration`.** `Duration` is `fixed union Duration:
private Underlying(Int)`, so check designates its shape as it does
`Option`'s: a fixed union of one variant with one `Int` payload, or
`MalformedDesignatedUnion(DurationUnion)` at its declaration. Ordinary
specialization erases this union to Int64, consuming the checked nominal
guarantee. `TaskRace.has_deadline` records only whether its final argument
is present; verify requires that Int64 argument, and emit lends the scalar's
address to the timer until the race's wait returns. No concrete Duration
variant or layout is retained, and no library function stands between the
deadline and the scheduler. A home that does not declare or select
`Duration` is a defect of the library, reported at the home as a missing
designation, as `_base` without `Option` is; it never asks a user who
imported `First` to import `Duration`.

```blorp
import:
    first: First(Finished, Timeout)
    time: seconds


func fastest(path: Path) -> Result[Page, String]:
    answer: First[Result[Page, String]] = first:
        timeout(seconds(25))
        fetch(mirror_a, path)
        fetch(mirror_b, path)
    match answer:
        Finished(result): result
        Timeout: Err("no mirror answered within 25 seconds")
```

**Decision 3's alternatives** were `first.brp` and `_base`. Decision 11
weighs them again, with `time`, in "`First`'s home" (2026-12-07).

**Decision 4: the clause beside a user's callable `timeout`.**
- **Recommended: refuse it there.** Check refuses the clause where a
  callable named `timeout` is in scope: `` `timeout(...)` here is this
  first: block's deadline, but `timeout` is also your function `` /
  `rename the function; a line written timeout(...) directly inside first:
  is the deadline`.
- **The alternative: reserve the word.** That would forbid `timeout` as a
  name everywhere, though `timeout = seconds(5)` is a natural binding.

**Decision 5: a `first:` statement.**
- **Recommended: refuse it,** with `this first: block's value is unused` /
  `bind it: done = first:, and match done to see whether the deadline came
  first`. A discarded result hides a timeout.
- **The alternative: let a `First[Void]` stand alone.**

**Rejections,** each with an exact help and span. The plan's table ("The
rules, and their messages") holds, with these added:

| Input | Message / help |
| --- | --- |
| `timeout(30)` | `the deadline is a Duration, not an Int` / `use seconds(30) or milliseconds(30)` |
| `seconds(5).timeout()` | the unknown-method error / `timeout(...) is a first: block's deadline, written directly inside it` |
| two deadlines | `a first: block has one deadline` / `remove one` |
| a deadline and no branch | `first: needs a branch that gives its value` / `add the work to race against the deadline` |
| a binding branch | `a first: branch is one expression` / `move the steps into a function and call it` |
| `handle(first: ...)` | `first: stands only as a binding's value or a body's last expression` / `bind it first: answer = first:, then pass answer` |
| no import of `First`'s home | `first: needs First, from the first module` / `import it: first: First(Finished, Timeout)` |
| `cancelled()` unimported | the unknown-name error / `import it: first: cancelled`, from a diagnostic-only table of the task API's names |
| a deadline outside `allow Clock:` in `main` | `` `timeout(...)` requires permission `Clock`, which is not allowed here `` / `` wrap this first: block in `allow Clock:` `` |

The two import rows name decision 11's recommended home, and change with it
(2026-12-07: they named `concurrency`); under option B the first row goes.
The last row is new on 2026-12-07 ("Permissions"). `select` and `detach` are
covered by choice 10. `cancelled()` is the runtime operation
`ConcurrencyCancelled`, returning the designated Bool.

### `First`'s home (decision 11)

Keith deleted decision 3's `concurrency.brp` (`744bca53e`) and its
`ConcurrencyModule` role (`21d38006e`), so `First`, `cancelled` and
`simulate` need a home, and check a new way to find `First` and `Duration`,
never by a name in the user's scope.

Two facts from main constrain every option:
- **The seed reads `time`.** Since `blorp run` (`67dd91df9`), the compiler
  imports `process` and `terminal`, and through them `time`. A new builtin
  label in a module the compiler reads needs a seed rotation before the
  library may declare it, as landing B split around one
  (`TERMINAL_INPUT_PLAN.md`); a module the compiler does not import needs
  none.
- **`_base` declares no functions** (`FoundationFunctions`), so `cancelled`
  and `simulate` cannot join `First` there.

`cancelled` and `simulate` need no designation in any option. Each is a
`builtin(...)` body whose label is its identity. Each is impure, so only a
library module may declare it: check refuses an impure builtin in a user
module, and neither needs the `restricted_builtin` row of the pure
`parallel_map`.

**A. `first.brp`, a type module (recommended).** It holds `First`,
`cancelled` and `simulate` ("The library"), and a user writes:

```blorp
import:
    first: First(Finished, Timeout)
    time: seconds
```

- **How check finds them.** The loader knows `first.brp`'s exact path as
  it knows `test.brp`'s (`LibraryContents.test_path`, `load.brp:1306`), and
  publishes the module's id when an import loads it. The module stays a
  `LibraryModule`, so no `ModuleKind` role returns; 5e adds the path with
  its first consumer. Check finds `First` there by its wired-in name, as
  `designate_unions` finds `Option` in `_base`, and `Duration` through the
  module's own `time: Duration` import, as `dict_literal_functions` finds
  `Dict` through the prelude's binding (`check/traits.brp:980-1014`).
- **It keeps decision 3 but for the name:** each module that writes
  `first:` imports `First`, and nothing loads it automatically. It follows
  Keith's "orient modules around types where possible", and needs no
  rotation, since the compiler does not import it.
- **Its costs.** `first: First(...)` reads badly, as the approved plan
  said, and `simulate` sits in a module named for `First`. 5d creates the
  module with `simulate`; 5e adds `First` and `cancelled`.

**B. `First` in `_base`, selected by the prelude.**

```blorp
-- _base.brp
union First[a]:
    Finished(a)
    Timeout
```

- **How check finds it.** `designate_unions` gains `FirstUnion`, as
  `Option`, so `First` is designated in every program.
- **It reverses decision 3:** no import, so the file no longer shows where
  `First` comes from.
- **It reserves `First`, `Finished` and `Timeout` in every user module**
  ("Timeout is provided by the prelude"; `refresh-probes/names/`), and
  three test programs declare a `First`.
- **It saves no designation.** `cancelled` and `simulate` still need a
  library module, and check still needs a designated module for `Duration`.

**C. Beside `Duration` in `time.brp`.**

```blorp
import:
    time: First(Finished, Timeout), seconds
```

- **How check finds them.** The loader knows `time.brp`'s path, as in A,
  and check finds `First` and `Duration` there by their wired-in names.
- **One import line** for a deadline's user, and `simulate` beside the
  `sleep` and `elapsed` it makes virtual.
- **A rotation first.** The seed reads `time.brp`, so a seed must know the
  labels of `simulate` and `cancelled` before `time.brp` declares them: 5d
  splits around a rotation, as landing B did.
- **A race without a deadline** imports `time` for `First`, and a module
  built around `Duration` gains a second concern.

**Not offered:** restoring `concurrency.brp`, which Keith deleted.

### The library

**`first.brp`,** under decision 11's recommendation, holds `First`,
`cancelled` and `simulate`, with decision 2's form A. Changed 2026-12-07:
they were in `concurrency.brp`; the code is in today's syntax, with
decision 12's authority, and passes `blorp format --check` with each new
label replaced (`refresh-probes/library/`).

```blorp
-- The value of a `first:` block, the question its losing branches ask, and a
-- reproducible run for testing them (FIBERS_PLAN.md, decision 11). The loader
-- designates this module by path: check finds First here by its wired-in name,
-- and Duration through the import below.
import:
    _base: Bool, Int
    time: Duration


---
What a `first:` block gives.
---
union First[a]:
    -- A branch finished first, with this value.
    Finished(a)
    -- The deadline came first, or the block was cancelled.
    Timeout


---
True once a `first:` above this task has been decided without it; False off a fiber.
---
func cancelled() -> Bool:
    builtin("concurrency.cancelled", scheduler)


---
Runs `body` as the first fiber of its own scheduler, with a virtual clock and
every choice drawn from `seed`.
---
func simulate(seed: Int, body: () -> t) -> t: -- decision 2's B was withdrawn (STREAMS_AND_CHANNELS_PLAN.md, E1)
    native_simulate(seed, body)


private func native_simulate(seed: Int, body: () -> t) -> t:
    builtin("concurrency.simulate", scheduler)
```

Decision 2's option B publishes an `Err(Deadlock)` that nothing in the MVP
can produce, and every test would have to match it. Under A, landing 6
changes the signature and its callers (rule 14).

**`concurrent_list.brp`** follows `parallel_list.brp`. It reaches the
scheduler only through two private natives, as `parallel_map` reaches the
pool (constraint 3). Their labels are admitted in library modules only. The
impure callable needs `RuntimeType`'s
`CallableRuntimeType(Purity, ...)`, which `simulate` brings first, in 5d.
Changed 2026-12-07: today's syntax and decision 12's authority, probed as
`first.brp` is.

```blorp
-- Impure work over a List on fibers, the counterpart of parallel_list.brp.
-- Decision 7, A (recommended): a chain. Decisions 8 to 10 as recommended.
import:
    _base: Int, List, Void


---
A List whose `map` and `each` run each element's work on fibers.
---
union ConcurrentList[t]:
    private Underlying(List[t], Int)


---
Runs each item's work on fibers, at most `limit` at once; below 1, one.
---
pure func concurrently(values: List[t], limit: Int) -> ConcurrentList[t]:
    ConcurrentList.Underlying(values, limit)


---
The List of `transform`'s results, in the order of the items.
---
func map(items: ConcurrentList[a], transform: (a) -> b) -> List[b]:
    match items:
        ConcurrentList.Underlying(values, limit): fiber_map(values, limit, transform)


---
Runs `action` on every item, for its effect.
---
func each(items: ConcurrentList[a], action: (a) -> Void) -> Void:
    match items:
        ConcurrentList.Underlying(values, limit): fiber_each(values, limit, action)


private func fiber_map(values: List[a], limit: Int, transform: (a) -> b) -> List[b]:
    builtin("concurrency.fiber_map", scheduler)


private func fiber_each(values: List[a], limit: Int, action: (a) -> Void) -> Void:
    builtin("concurrency.fiber_each", scheduler)
```

```blorp
pages = urls.concurrently(8).map(fetch)                                   -- 7A
paths.concurrently(16).each(func(path): send_lines(path, lines))

pages = urls.concurrently(8, func(items): items.map(fetch))               -- 7B, Keith's
paths.concurrently(16, func(items): items.each(func(path): send_lines(path, lines)))
```

**Decision 7: the shape.** Recommended: 7A. It is shorter and needs no
generic `r`, though it departs from 3b's shape, which Keith suggested.
- **7B forces terminal steps anyway.** A statement must be Void
  (`probes/names/discard.brp`, rerun in `refresh-probes/names/`; `_ =` is no
  statement), so `each` cannot return `ConcurrentList[Void]`. The pipeline
  must return what `concurrently` returns, `(ConcurrentList[a]) -> r`, and
  then the lambda scopes nothing.
- **Escape is harmless here.** `parallel` keeps `ParallelList` from escaping
  so that its steps may fuse. A ConcurrentList's steps end in a List or Void,
  so nothing fuses, and an escaped one carries its limit.

**Decision 8: the bound** is required because waiting work has no natural
limit; Linux stops near 32,700 live fibers (4b). A typed `at_most(8)` adds a
type and a prelude name. An optional `.at_most(8)` with a default hides a
resource choice.

**Decision 10: the name.** `concurrent` would read as the block's word, and
an adverb is a name no program uses.

**The README** must tell `concurrent:` and `concurrently` apart (2026-12-07:
the `concurrency` module it also named is gone), and say that:
- a plain `for` is sequential;
- nested `concurrently` calls each have their own limit, so their fibers
  multiply;
- a cancelled call's results may be cut short (choice 7).

**`time.brp`** is unchanged in Blorp under decision 11's recommendation.
`sleep` parks on a fiber, and `elapsed()` reads virtual time under
`simulate`, keeping its program-start origin.

**`process.brp`** breaks its callers (rule 14; Keith approved the deletion,
and confirmed it in decision 13). Changed 2026-12-07: the field is
`timeout: Option[Duration]` since `16bb5c5a8`, encoded to the native's
milliseconds by `encode_timeout_ms`, and 5f and 5s delete it all:

```blorp
-- before (process.brp:40-67)
record Command { ..., stdin: Option[String], timeout: Option[Duration] }
fixed union Exit:
    Exited(Int)
    Signaled(Int)
    TimedOut

-- after: encode_timeout_ms and the time import go, and _launch.brp's
-- TIMED_OUT_KIND becomes CANCELLED_KIND (5f); native_capture moves to a new
-- label without timeout_ms, and NO_TIMEOUT goes (5s)
record Command { ..., stdin: Option[String] }
fixed union Exit:
    Exited(Int)
    Signaled(Int)
    Cancelled -- the task was cancelled, and the child's group was killed
```

### Permissions

New on 2026-12-07. Permissions landed after approval
([`PERMISSIONS_PLAN.md`](PERMISSIONS_PLAN.md): C0 `82c1bb937`, C1
`a0d6d292d`, C3 `db6b3d22e`). Check infers each callable's permissions
(Model A), refuses `allow` in pure bodies and pure `concurrent:` tasks, and
erases every scope before specialize, so nothing after check changes. Each
landing-5 surface sits under them as below, settled by that plan except
decision 12.

| Surface | Its own permission | Where its permissions are checked |
| --- | --- | --- |
| An impure task, as a fiber (5b) | none; a task needs what it calls | at the block, as a call of the task's lambda |
| `first:` with `timeout(...)` (5e) | `Clock`, as `PERMISSIONS_PLAN.md`'s table plans | at the block, beside its branches' |
| `first:` without a deadline (5e) | none | its branches, as tasks |
| `cancelled()` (5e) | none (decision 12) | |
| `simulate(seed, body)` (5d) | none (decision 12) | its body, where `simulate` is called |
| `concurrently` (5g) | none: it is a `pure func` | `map` and `each`: their callback, where they are called |

Under `simulate`, `sleep` and `elapsed` still need `Clock`: a permission
names the authority a call uses, not the clock behind it.

**A fiber inherits its caller's permissions by dataflow, not at run time.**
What a task calls is held to the scope at its block, as what a lambda calls
is held to the scope at its call (`refresh-probes/permissions/lambda_*.brp`).
So `allow Console:` around a block covers every task in it, and in a
function that is not an entrypoint the tasks' permissions join the
function's own. Today `allow_wraps_block.brp` shows only that a block of
pure tasks may stand inside an `allow`. A fiber carries no permission,
since none survives check.

**Decision 14: the scope a task's own `allow` and `disallow` see.** Rule 2
(`PERMISSIONS_PLAN.md`) refuses both in pure tasks, with "`allow` cannot be
used in a `concurrent:` task" (`allow_in_task.brp`). An impure task may
write them, and what they do depends on where its body starts:

| Inside `allow Console:` | A. The lambda rule: `Unscoped` | B. The block's scope (recommended) |
| --- | --- | --- |
| a task's `allow Console:` | accepted, and held to the block's scope (`lambda_allow_nested.brp`, `lambda_allow_escalates.brp`) | refused: "`allow` cannot be nested inside `allow`" (`statement_allow_nested.brp`) |
| a task's `disallow Console:` | refused: "`disallow` can only be used inside an `allow` block" (`lambda_disallow.brp`) | narrows the task |

- **B** checks a task as the lines of the block it reads as, since no
  `func` marks a new body, so `README.md`'s nesting rule (line 1810) holds
  as written, and an error points at the call inside the task. A task runs
  once, at its block, so check walks its body there, in the block's scope.
  Its cost is a second way to walk a lambda body, which needs two things:
  - **`run_lambda` skips `BlockTask` and `BlockRest`** (`permissions.brp:4662`)
    in both its modes, or it would still refuse a task's `disallow` from
    `Unscoped`, or report each error twice;
  - **each `ReadCapture` reads the block's capture summary.** In a lambda's
    walk a capture reads as a parameter position (`permissions.brp:3598`),
    which the call's flows resolve later; walked in place, it must read the
    summary of the value the block captured, or a captured impure callable
    invoked inside the task goes unchecked.

  The README's placement line becomes "inside pure `concurrent:` tasks".
- **A** keeps the one lambda walk, and needs a task's own message for
  `disallow`: `` `disallow` in a concurrent: task cannot narrow the block's
  `allow` `` / `` put `disallow` around the concurrent: block ``. An error
  points at the block, through a `PermissionCallee` that names the task.
  The README says that an impure task's `allow` and `disallow` start from no
  permissions, as a lambda's do.

**What check's dataflow learns** (`check/permissions.brp`):
- **5b.** `eval_block_task` (`permissions.brp:2843`) applies a task's
  captures and returned value today, but never its own `direct`,
  `internal_allows` or `direct_trait_calls`, which are empty while every
  task is pure: it seeds only `returned_trait_calls`, where
  `eval_lambda_creation` (`permissions.brp:2669`) merges both lists.
  Without `direct_trait_calls`, an impure task's `sink.write(...)` on a
  generic `sink` would escape the block's scope, which the lambda path
  catches (`lambda_trait_call.brp`). Under decision 14's A, 5b records all
  three at the block's scope bound under a `PermissionCallee` that names
  the task, since "callback requires" would mislead; under B, the walk in
  place checks them where they are written, with B's two changes above.
  `StartFibers` gets `JoinTasks`' arm over its fibers and `beside`.
  `run_lambda`'s `PureTaskScope` already keys on the purity 5b publishes.
- **5d.** `Simulate` gets an arm in `seed_builtin_permissions` and
  `eval_runtime_call`, as `ConcurrencyParallelMap` has, which invokes its
  body at the call.
- **5e.** `RaceTasks` gets `JoinTasks`' arm over its branches, and a
  deadline records `Clock` at the block through a new `PermissionCallee`
  for the clause, with the message in "`first:`".
- **5g.** `FiberMap` and `FiberEach` get arms that invoke the callback at
  the call.
- **Each step** that adds a library function adds it to the whole-library
  audit, `test_permissions_audit.brp`.

**Decision 12: the authority of the scheduler's natives.** C3 requires every
impure `builtin(...)` to declare a permission list, `resource` or `fault`
(`validate_builtin_body`). `simulate`, `fiber_map` and `fiber_each` are
impure only through their callbacks, and `cancelled()` reads only its
task's flag: none needs a permission, and none is a resource or a fault.
- **Recommended: a fourth authority,** `RuntimeScheduler`, written
  `scheduler` as `fault` is: it touches only this program's fibers, and a
  callback brings its own permissions by dataflow. 5d adds it.
- **An empty `Requires`,** written `none`, adds no variant, but makes
  `Requires` also mean "requires nothing".
- **`Clock` for `cancelled()`** names the wrong authority, since a finished
  branch cancels too, and leaves the other three unanswered.

**Unaffected:** the impure `var` ban (`a0d6d292d`). No landing-5 surface
keeps an impure callable in a `var`, and a task already cannot read an
outer `var`.

### The kernel

With the scheduler in C, `concurrency.brp`'s `Guarded`, `guard`, `take`,
`put` and `update` have no caller until landing 6, and perhaps none then:
- a channel's claim is an impure compare-and-swap between pure steps, so it
  cannot use `update` (Spike K, change 7);
- its waiters, wait words and `sellock` belong to the C scheduler;
- C channels need no erasure, since emit already makes a helper per element
  type for `List[T]`.

The options:
- **A. Keep the kernel.** It stays uncalled, which Keith has questioned, and
  its compile cost stays.
- **B. Remove it now (recommended).** Landing 6 restores it only if it
  chooses Blorp channel state.
- **C. Remove it and decide C channels now,** which settles landing 6 before
  its design.

**5r deletes:**
- `concurrency.brp`'s kernel declarations;
- the `KernelBuiltin` group, `KernelOperation`, `KernelCall`, `KernelNative`
  and `guarded_word`;
- `GuardedRole`, `GuardedBuiltin`, `GuardedOutsideConcurrency` and check's
  `Guarded*` cases, `GuardedRuntimeType` included;
- `GuardedCell`, `LockedValue(T)`, `CellCall` and `cell_owned_operands`;
- own's cell rows and its `LockedValue` exclusion from record reuse
  (`own.brp:3770`), verify's refusals, and emit's take, put and make
  helpers;
- the lock's init, `blorp_kernel_require_taken` and
  `blorp_kernel_cell_retire`;
- tests: `guarded_cell_suite`, `kernel_inputs`,
  `test/support/kernel_cells.brp`, the three `test_kernel_cells.brp` suites
  (check, specialize, verify), and the cell cases of `test_record_reuse`
  ("a kernel cell never pairs"), `test_record_storage`, `test_tuple_storage`
  and `test_inline_union_fields`.

**5r keeps** `struct blorp_kernel_lock` and `ConcurrencyModule`.

**It saves** about 800 production and 2,200 test lines of 4f's and 4g's
+914 and +2,488. Their unattributed +0.19% and +0.07% self-compile
instructions are not claimed until measured.

**Its timing.** Those own and test files belong to the record-reuse work in
progress (`RECORD_REUSE_PLAN.md`), so 5r lands between that work's
landings, never across one.

### The C runtime

`SCHEDULER_RUNTIME`, in `runtime/scheduler.brp`, follows `FIBER_RUNTIME` and
`BLOCKING_RUNTIME`.
- **The carrier's static state, one per process in the MVP:** the inbox of
  wakes from helpers, under its lock, and its `blorp_idle`.
- **`struct blorp_scheduler`,** the carrier's alone: the ready queue of
  turns, each a task or a race's deadline, linked through their records,
  the batch of turns woken since its last pass, which joins the ready queue
  in a drawn order (choice 6), a timer heap that records each turn's slot,
  its own counts of live tasks and of jobs in flight, the clock, a PRNG,
  and its carrier task: the task that called `simulate`, or none on a
  thread's own context (S4).
  The real one is static; a simulated one lives in `simulate`'s frame.
- **A process-wide count** of every scheduler's live tasks, which choice
  1's check reads on any thread. The outermost check reads its own
  scheduler's count, since a suspended scheduler's tasks stay live (S4).
- **`struct blorp_scope`,** in its opener's frame: its scheduler, parent
  task, its race if it is a `first:` block's, its parent's previous
  innermost open scope, its newest start (the rest through `sibling`), the
  cancel walk's worklist link, its count of children, its join and a
  cancelled flag.
- **`struct blorp_race`,** in its opener's frame: its deadline's turn, its
  scope, where the deadline is (armed, due or spent; it counts as a child
  until spent) and its winner (5e1).
- **`struct blorp_task`,** per fiber: its turn, which holds its timer
  node, its `blorp_fiber`, scope (whose scheduler is the task's), its
  previous sibling, its innermost open scope (the rest through `outer`),
  its wait's kind (join, timer, job or admission) and generation, its job
  while it waits for admission or on the job, and its cancelled flag.

**The carrier (choice 1).** On a fiber, `blorp_scope_wait` arms a join wait
and parks. With no current task, it runs the loop on its own stack until its
scope's count is zero. Each pass:
1. routes the inbox to each fiber's scheduler;
2. fires expired timers;
3. queues that batch in random order (choice 6);
4. runs the ready fibers;
5. idles until the next deadline when nothing is ready.

A simulated scheduler's loop runs on the context that called `simulate`:
the thread's own off a fiber, or the calling task's fiber (S4). So a fiber
carries fibers, and `blorp_fiber_run` takes its carrier's context.

If every fiber waits with no timer, job or pool work pending, it stops the
program: `scheduler invariant broken: every fiber waits and nothing can
wake one`. It counts only its own scheduler's jobs, and a console user of
its own waiting for admission while the holder's job is in flight, since
that job's end passes admission on (5d1). The scheduler's other
refusals:
- a task counted out of its scope anywhere but on its scheduler's carrier;
- a task that finishes without waiting for a scope it opened;
- an outermost scope's wait that returns with other fibers of its
  scheduler live;
- a task run under a scheduler other than its own.

The fiber layer adds one more: a fiber must stay under the carrier it
first ran under, as it stays on its thread.

**Lifetimes.**
- **Spike K's changes 1 to 3.** A child is counted down on the carrier after
  its last switch (1). A scope owns its children's records until its wait
  retires them (2). Only `blorp_wait_end`'s winner wakes a fiber (3).
- **Timer nodes,** the timer half of change 6, live in their task or race
  scope. A node leaves the heap before the wait it ends returns: removed by
  the carrier when it fires, or by the canceller that claims the wait
  first. A race removes its deadline before its wait returns. Timers are
  the carrier's alone.
- **Helpers touch only the static inbox and idle,** never a scheduler
  record. A simulated scheduler can therefore die with its frame, after its
  fibers finish, without a helper's late notify reaching it. The push is a
  helper's last touch of a fiber, which is parked until routed.
- **Jobs in flight** are counted down by the waiting fiber when its wait
  returns, on the carrier, or by the canceller that withdrew the job.

**Lock order.** The blocking pool's lock and a `run` call's kill lock are
never held together. No canceller holds a lock against the task it cancels:
the cancel walk runs on that task's carrier, which resumes it only after the
walk, so the task cannot leave its wait, and free its job, while the walk
reads it (choice 1). The leave lock planned for that is not needed (5e1,
"5e1 results").
- **The fork lock:** no kernel lock is taken under it. Under its write
  side, `run` and `exit_interrupted` take only the terminal's claim, and
  nothing takes the fork lock under the claim. Besides `exit_interrupted`'s
  stdio locks, only the fs readers' ended-pipe mutex and the terminal's
  set-up mutex may be held when it is taken, so a helper's cancel pipe is
  made after the pool's lock is released (corrected in 5c1, "5c1
  results", and in 5c2).
- **The stdio locks come first:** stdout's and stderr's, then the fork
  lock, then the terminal's claim. `exit_interrupted` holds both stdio
  locks from before its flush until the fork lock is released, so nothing
  may take a stdio lock under the fork lock or the claim, and a defect
  found under either is reported after its release (5c2, "5c2 results").
- **Leaves:** the inbox lock, the console line lock and the fiber cache
  lock. The ready queue, timers and admission queue are the carrier's
  alone and take no lock. A per-thread count of held kernel locks makes a
  fiber's switch away abort when it is not zero, whether it parks or
  finishes, as Go's "schedule: holding locks" does: constraint 6's C
  analogue.

**Cancellation.** A decided race, or a cancelled parent, calls
`blorp_scope_cancel` on the carrier. It:
- sets the scope's flag and each unfinished child's;
- ends a timer wait or a console read's admission wait itself, removing
  its node or queue entry, and queues the task in the pass's batch. A
  terminal `run` waiting for admission waits on, since its job cannot see
  a cancel until 5f;
- for a job wait, calls `blorp_blocking_signal`, which reaches a
  `Cancellable` or `FileRead` job through its helper's cancel pipe and
  never withdraws a job: a running one at once, and one still queued or
  handed when its helper takes it, which starts it with its cancel
  readable. Its wait ends with its helper (4c's realization of
  change 6). Only tcp's `_call` defines a withdrawn job's result, so a
  withdrawn print would lose its output and a withdrawn write would return
  its zeroed result as if it had run (the coordinator's decision for 5e1,
  2026-12-10). 5f adds withdrawal, with each native's cancelled result;
- never claims a join (change 5);
- never cancels the branch whose claim decided the race, which is the
  running task;
- decides a race not yet decided as `Timeout`, and takes its deadline out
  of the heap;
- walks the children's open scopes, innermost outward, through a worklist
  threaded through the scopes, never the C stack.

A task started in a cancelled scope starts cancelled. A job that a
cancelled task submits is signalled at its submit, and no later cancel
withdraws it. A console read in a cancelled task never waits for admission
another task holds (decision 6, "Natives in a cancelled task").
- **`simulate` from a fiber.** It opens its root scope as its caller's open
  scope, so a caller already cancelled starts the root cancelled. The
  calling fiber runs the nested loop, so the outer scheduler is suspended
  until `simulate` returns, and no outer cancel can arrive meanwhile.
  `simulate` behaves as a call: the caller continues as soon as the body's
  tasks have finished (S4).
- **The nested loop** also routes the outer scheduler's completions, each
  to its own scheduler's queue, where it waits until that scheduler
  resumes.
- **No kernel lock across `simulate`.** The calling fiber's switch to a
  nested fiber is a fiber's switch away, which the lock check refuses.

**Console admission.** One process-wide queue admits one console user at a
time: `read_line`, `read_exact`, `read_input` and a terminal `run` (choice
4). An exhaustive match beside `system_job` names them.
- **When it passes.** Admission passes on when the carrier routes the user's
  job completion, or when the user finds its wait already ended. It does not
  wait for the user to resume.
- **Who gets it.** It goes to the first waiting user whose scheduler is
  running. A user whose scheduler is suspended under a nested `simulate`
  keeps its place, and its scheduler offers free admission again when it
  resumes, which is when `simulate` returns, before its caller continues.
  A holder admitted but not yet resumed starts its job only when its
  scheduler runs it, so when `simulate` begins it gives way to the nested
  scheduler's users, and gets admission back, ahead of every waiter, when
  `simulate` returns, before it can resume (the coordinator's decision on
  5d1's review, 2026-12-09). So a simulated reader waits on an outer user
  only while that user's job is already in flight, and its end passes
  admission on; it never waits on a task that cannot run until
  `simulate` returns.
- **The line lock.** Admission passes only after the previous job's wait has
  ended, and choice 1 bars in-place reads while fibers live. So whenever
  admission is free, the line lock is free too, and a cancellable body's
  trylock (`console.brp:127`) never finds it held.
- **The flush.** The flush before a read stays in the cancellable bodies,
  so on a fiber it runs on the read's helper, before the read, in the same
  job. No cancel reaches it there, as none would reach a flush job of its
  own, which is `Unbounded`; a separate job would cost a second round trip
  (S2).

**Natives in a cancelled task.** The plan's rule (`CONCURRENCY_PLAN.md:554-555`)
is "returns that result at once, without starting anything". It is applied
per native, and the table's kinds carry it:

| Native | When the task is already cancelled |
| --- | --- |
| console reads (`Cancellable`) | if admission is free, the body runs with a readable cancel, so a buffered line is delivered (decision 6), and its trylock succeeds by the admission invariant above; otherwise the end of input, with the buffer kept and no wait for admission |
| file reads (`FileRead`) | the body runs with a readable cancel: a stream ends at the cut, so `next_lines` returns its carried line (4h), and a regular file reads as usual, bounded |
| `capture`, `run` (`Launch`) | start nothing: `Ok` with `Exit.Cancelled` and empty output, or `RunExit.Cancelled` |
| writes, flush, prints (`Unbounded`), `Bounded` | run as usual |
| `sleep` (`Timer`) | returns at once, after a yield |

Decision 6's alternative returns the end of input at once even when a line
is buffered. A read cancelled while waiting already lets a buffered line win
(4d), so delivery is consistent with it.

5e1 lands the reads' rows, with decision 6, and the `sleep` row, through
the signal a cancelled task's job gets at its submit; `capture` and `run`
stay 5f's (the coordinator's decision, 2026-12-10). A branch that started a
read after its race was decided would otherwise hold the race until input
came, which 5e2's `first:` would expose before 5f.

```blorp
union SystemJob:
    InPlace
    Bounded
    Unbounded
    Timer -- parks on the scheduler's clock
    ClockReading -- elapsed: the virtual clock under simulate, else in place
    Cancellable(String) -- its body, which its native's fragment defines
    FileRead(FileReadBody) -- was FileRead(String)
    Launch(String) -- capture, run: cancellable while waiting, and start nothing once cancelled


-- A file read's body, whose symbol and fragment both follow from it, so a
-- program emits only the bodies its jobs need (5c1's review replaced
-- JobBody's separate symbol and fragment).
fixed union FileReadBody:
    FileReadTextBody
    FileReadBytesBody
    FileNextLinesBody
    FileReadChunkBody
```

**Other natives.**
- **Generated jobs.** Each job is generated from `system_job` and
  `system_symbol` (Keith, 2026-11-29). It replaces 4d's hand-written console
  jobs and `.kind`, and splits `fs_jobs_runtime` per operation.
- **The descriptor limit** is raised to the hard limit when the pool starts
  (4c).
- **`capture`** waits beside its job's cancel, and on a cancel kills the
  group.
- **`run`** reaps through `blorp_process_reap`'s reservation (`waitid` with
  `WNOWAIT`). A canceller kills the child's own PID under the call's kill
  lock, before the reap.
- **A failed `mprotect`** names `vm.max_map_count` (4b).
- **Prints** (2026-12-07). `print` and `print_error` block SIGPIPE around
  their write (`5ef527f3e`), so a print job runs the guard on its helper.
  On Linux a pipe write's SIGPIPE goes to the writing thread, which the
  guard lets consume it. On macOS it goes to the process, so since
  `8f0299333` (S3) the first guarded write also installs a handler that
  does nothing, which catches it on whichever thread takes it.
  `print_inline` and `print_error_inline` (`69cafa80f`) use `console.write`
  and `console.write_error`, already console jobs.
- **`debug.log` stays in place** (2026-12-07). It is pure and shares
  `print_error`'s C (`5f88b74f6`), and pure tasks run it on the pool, or on
  the carrier under choice 5, while fibers live, where asking
  `blorp_task_current()` would trip choice 1's check. A log line may stall
  the carrier while stderr is full; `--release` removes it.
- **Audio** (2026-12-07). `system_job` does not reach `AudioOperation`
  (`f77c1758c`), so 5c classifies it beside it, as `audio_authority` sits
  beside `system_authority`: `open_output`, `close_output`, `wait_output`
  and `drain_output` wait, so they are jobs, and the ring's operations stay
  in place. The device's thread runs only C, so choice 1's invariant
  holds.

**Under `simulate`:**
- the clock jumps to the earliest timer only when nothing else is pending;
- jobs run with no virtual time passing;
- pool work runs serially.

## Constraints, and where each is honoured

| Constraint | Where |
| --- | --- |
| 1. `concurrent_list.brp` with its own prelude row | `concurrent_list.brp`; 5g, 5i |
| 2. No compiler-only library code; no lookup by name | targets made only by the rewrites; `timeout` a parsed clause; `First` and `Duration` by designation (decision 11) |
| 3. No scheduler import from `concurrent_list.brp` | two private natives |
| 4. Compiler and module, then rotation, then row | 5g, 5h, 5i |
| 5. `concurrently` replaces `concurrent_map` and `concurrent for` | decisions 7 to 10 |
| 6. 4g's kernel rules | no kernel step in the MVP; they leave with the kernel (5r) or bind landing 6; their C analogue in 5a |
| 7. Pooled-callback marking | deleted in 5g (choice 8) |

## The landing sequence

Each sub-landing runs `make -C blorp test`, a dispatched Seed job and
`self-compile-cost --rounds 3 --stage2`.
- **Line ceilings** are estimates from sketches, including the harness
  growth that 4b to 4h showed, so exceeding one triggers a growth audit.
- **Self-compile ceilings,** on the fixed-input row: allocations and peak
  heap +0.01%, and instructions ±0.15%, or ±0.3% where marked.
- **The compiler's C** stays identical unless the table says otherwise.
  It reads the library through `bool`, `bytes`, `console/output`,
  `console/read_exact`, `console/read_line`, `dict`, `environment`, five
  `files` modules, `float`, `int`, `json`, `_launch`, `list`, `order`,
  `path`, `process`, `string`, `terminal`, `time` and the prelude. Changed
  2026-12-07: `blorp run` (`67dd91df9`) added `process`, `terminal`,
  `files/temporary_directory` and, through the first two, `_launch` and
  `time`.
- **Fixture C.** Each fixture's C is unchanged unless the table lists its
  class. Changed and new fixtures take their measured cost plus the
  harness's 15%.

| Step | Contents | Production, tests (ceiling) | C that changes | Rotation |
| --- | --- | --- | --- | --- |
| 5r | Remove the kernel (decision 1) | −800, −2,200 (at most −600, −1,800) | kernel fixtures only | no |
| 5a | Scheduler core, direct-C suite | +450, +900 (+500, +1,000) | none | no |
| 5b | Impure tasks as fibers | +520, +950 (+860, +1,050; production corrected from +580, see "5b results"); ±0.3%, corrected to +0.35% | pool programs: the stack floor moves into `THREAD_RUNTIME` | no |
| 5c1 | Natives as generated jobs; admission; choice 5's overlap; the descriptor limit | +370, +1,050 (+540, +1,400, corrected from +460, +1,150, and +560, +1,430 for review growth, see "5c1 results"; split from 5c's +500, +950 on 2026-12-08, see below) | programs with fibers: each job operation's call site and its generated job (S2), `blorp_blocking_start()` in `main`, and a `beside`'s call of choice 5's entry. A program without fibers keeps its C, except the compiler's own and four console programs without fibers, by the renamed line-lock refusal (review) | no |
| 5c2 | S3's exits; idle helper retirement; `jobs/child_mask` | +60, +750 (+100, +930, tests corrected from +850 and +900, see "5c2 results"; split from 5c) | programs with fiber blocks, by the blocking pool's retirement; every program that calls `exit_interrupted` or `run`, the compiler's own included, by the stdio locks and `run`'s leave; programs that enter a terminal scope, by a comment (corrected in 5c2, see "5c2 results") | no |
| 5d1 | Timers, `sleep` parking, choice 6's seeded batches and `simulate`'s runtime | +342, +710 (+380, +810, tests corrected from +780 for review growth, see "5d1 results"; split from 5d's +560, +950 (+620, +1,050) on 2026-12-09, see below) | programs with fibers: the scheduler's timers, batches, admission and `simulate`, and the clock helpers where they had none; pool programs: the serial check in `blorp_join` and `blorp_join_range`; a `_call` for `sleep` and `elapsed` where a fiber program calls them. The compiler's fixed-input C is identical (measured, see "5d1 results") | no |
| 5d2 | `simulate` in the language: its callable body, decision 12's `scheduler` authority, `first.brp` and its permissions | +274, +440 (+350, +600, corrected from +300, +490 after a growth audit and tests from +560 for review growth, see "5d2 results"; split from 5d) | programs that call `simulate`, and the one fixture that compiles the compiler's syntax modules (see "5d2 results") | no |
| 5d3 | The serial check only in programs that call `simulate` | +50, +6 (+60, +20; split from 5d2 on 2026-12-09, see below) | pool programs that do not call `simulate`, back to their C before 5d1 | no |
| 5e1 | The cancellation tree in the runtime: races, the cancel walk and cancelled tasks; decision 6's reads | +350, +650 (+400, +790, tests corrected from +700, see below; split from 5e's +1,100, +1,600 (+1,200, +1,750) on 2026-12-10, see below) | programs with fibers, by the scheduler's text; fiber programs that call `read_line`, `read_exact` or `read_input`, by their `_call`'s entry and cancelled reply, and those that call `run`, by its entry (see "5e1 results") | no |
| 5e2 | `first:`, `First` and `cancelled()` through every phase | +1,757 production, +2,057 tests (owner-approved +1,600/+1,800 on 2026-12-12, final post-review +1,757/+2,057 approved by Keith on 2026-12-13); ±0.3% | fiber programs gain the scheduler invariant helper's `static _Noreturn` annotation; fixed-input compiler C remains byte-identical | no |
| 5f | Cancellable natives; `Command.timeout` deleted | +400, +850 (+440, +870, tests corrected from +940, see below) | `capture` and `run` programs; programs that enter a terminal scope (`with_raw_mode`, `with_alternate_screen`, `with_screen_modes`), by `ChildRunning` and the stop fix (`TERMINAL_INPUT_PLAN.md`, "Landing 5's obligations"); the compiler's own, which reads `process` and `terminal` | a new capture label (see 5f) |
| 5g | `concurrently`, outside the prelude | +470, +1,000 (+520, +1,200, tests corrected from +1,100 for review blocker/permission regressions, see "5g results"); ±0.3% | none | no |
| 5h | Pin the seed built from 5g | 0, 0 | none | yes |
| 5i | The prelude row | +10, +180 (+20, +200) | none | after 5h |
| 5s | `capture` switched to 5f's label, the old one deleted (2026-12-07) | −50, 0 (at most −20, +50) | the compiler's own, and `capture` programs' native call | after 5h |
| 5j | Fibers park during pool work (S1) | +180, +350 (+240, +470; production corrected from +200 for 5k's post-`read_input` serial precondition and zero-cost `JOIN_NO_ROOTS`/`SCHEDULER_POOL_RUNTIME` isolation, tests corrected from +400 for review-requested deterministic edge-case coverage, see "5j results") | programs with fibers (by `SCHEDULER_RUNTIME` updates and `blorp_scope_run_started` removal), non-fiber pool programs (by zero-cost `JOIN_NO_ROOTS` stubs), and fiber+pool / mixed-block programs including `OnePureCall` (root queue, `SCHEDULER_POOL_RUNTIME`, and `blorp_scope_start_pool`); fixed-input compiler C stays byte-identical | no |
| 5k | A `first:` branch on a lent resource (LD4 (a)) | +120, +250 (+150, +300) | none | no |

- **Order.** 5r lands between record-reuse landings. 5j needs 5b and 5d.
  5k needs 5e. 5c, 5f and 5k were to follow `TERMINAL_INPUT_PLAN.md`'s
  landing B, which also changes `runtime/terminal.brp`; landing B is done
  (B0 `6eb2acaf8`, B1 `4aab3f35e`), as are the screen-mode landings TU-E0
  (`e4d3b98d9`) and TU-E1 (`72e69277c`), so that wait is met (2026-12-07).
  5s follows 5h, before or after 5i. The rest follow in order.
- **Rotation.** 5i and 5s bring new labels into what the seed reads:
  `concurrency.fiber_map` and `fiber_each` through the prelude row (5i),
  and, since 2026-12-07, 5f's capture label through `process.brp` (5s).
  5h's seed, built from 5g, hosts all three.
- **5e's estimate** follows landing 2, whose `concurrent:` front end was
  +1,076.
- **5c's split** (a coordinator correction, 2026-12-08). 5c's line
  estimate came to about +430 production and +1,800 tests against ceilings
  of +500 and +950 (`build/concurrency/landing5/5c/estimate.md`): the test
  sets added on 2026-12-08, S2's run table and S3's exit cases, are about
  +1,200 of it. So 5c became 5c1, the brief's §1 to §3 and the descriptor
  limit (+460, +1,150), and 5c2, S3's exits, retirement and
  `jobs/child_mask` (+100, +850). 5c2 follows 5c1, since S3's cases call
  the generated `fault` and `exit_interrupted` jobs. A cheaper run table,
  as e2e fixtures, was rejected: it would no longer compare allocations
  per operation, which is its point.
- **5d's split** (a coordinator correction, 2026-12-09). 5d's line
  estimate came to +616 production and +1,150 tests summed, +710 and
  +1,320 calibrated, against ceilings of +620 and +1,050
  (`build/concurrency/landing5/5d/estimate.md`). Most of the test growth is
  S4's measured C cases, about +385, and the direct-C timer and admission
  cases. So 5d became 5d1, the brief's §1 to §3, the runtime (+380, +780),
  and 5d2, its §4 to §6, the surface (+300, +490): together +680 and
  +1,270, from +620 and +1,050. 5d2 follows 5d1, since its `simulate`
  calls 5d1's `blorp_simulate`. Every runtime rule has a direct-C case in
  5d1, so each of 5d's runtime bites fails there, and 5d2's programs under
  `simulate` prove them again end to end.
- **The serial check's move to 5d3** (a coordinator correction,
  2026-12-09). 5d1 found the serial check costing every pool program
  (+4.5% instructions on `concurrency/fibonacci` at `BLORP_THREADS=1`),
  and the coordinator added its removal to 5d2. 5d2's estimate then came
  to about +324 production against +300
  (`build/concurrency/landing5/5d2/estimate.md`), since a pool program
  without `simulate` must keep its C exactly, so the runtime text splits
  at both joins' entries. The removal has its own purpose and measurement,
  so it became 5d3 (+60, +20), after 5d2, whose inventory of `simulate`
  calls it reads. 5d2 kept its +300 and +490 then; after its growth
  audit they were corrected to +350 and +560, and tests to +600 for
  review growth (see "5d2 results").
- **5e's split** (a coordinator correction, 2026-12-10). 5e's estimate,
  +1,100 production and +1,600 tests against ceilings of +1,200 and
  +1,750, is larger than 5d's, which needed three parts. So 5e became 5e1,
  the runtime and its direct-C cases (+350, +650; ceilings +400, +700), and
  5e2, `first:`, `First` and `cancelled()` through every phase, their Blorp
  tests and the README (+750, +950; ceilings +800, +1,050). 5e2 starts from
  the API 5e1 lands ("5e1 results").
- **5e1's and 5f's test ceilings** (a coordinator correction under the
  standing delegation, 2026-12-10). 5e1's goes from +700 to +790, and 5f's
  from +940 to +870. Decision 6's reads moved from 5f to 5e1 with their
  cases, +70, since the review's `late_loser` probe showed a branch that
  started a read after its race was decided holding the race until input
  came. The review's other cases add +20. Production stays at +400.
- **5c1's compiler C** is held to allocations +0, peak heap +0.01% and
  instructions ±0.15%, with stage 2 reported, and 5c2's, 5f's and 5s's the
  same way, since the compiler reads `process` and `terminal` (2026-12-07).
  S2 found that a program without fibers keeps its C, so 5c1's should not
  change.
- **5c1's read-path ceilings** (S2), per call, on S2's bench (`bench.sh` on
  `spike/s2-job-shapes`): allocations +0 for every job operation; in a
  program with fibers, off a fiber, instructions +0.15% for a write or
  `entry_kind` and +1.0% for a console read; and a console read on a fiber
  one round trip, at most 40,000 instructions without spinning.

**5r. Remove the kernel,** as "The kernel" lists. It rewrites the stale
`ConcurrencyModule` comment (`src/common/syntax/source.brp:23`).
- **Tests:** the other suites pass, and `kernel.take` in a user module gets
  the unknown-label error.

**5a. Scheduler core.** It adds `SCHEDULER_RUNTIME`, proven by
`test_runtime/scheduler_suite.brp` and `fixtures/scheduler_test.c`. Nothing
emits it yet.
- **Comments, unless 5r landed first:** `source.brp:23` says the concurrency
  module is loaded only for a program with a block, which "Block targets"
  made false. It becomes: the module that declares `First`, read only when
  imported. `blocking.brp`'s claim that the run queues are Blorp is
  corrected too.
- **Tests:** `spawn_join` (1,000 fibers), `nested_scopes`,
  `finish_on_carrier`, `helper_wake`, `lazy_carrier`, `stuck_invariant`,
  `map_limit_message`, `park_holding_lock`, and `impure_off_fiber`, which
  covers choice 1's assertion.
- **Bites:** a count-down on the child's stack (the strict leak check); a
  premature retire (ASan); a push without its notify (the watchdog); no stuck
  check (the timeout); the old mprotect text.

**5b. Impure tasks as fibers.** Check's purity publication, message and
rewrite; `StartFibers` through every phase; the requirement and
`THREAD_RUNTIME` follow-ups; choice 5. Natives still run in place, which is
correct but serial. README: impure tasks, one carrier, and choice 1.
- **Permissions** (2026-12-07): a task's own permissions and trait calls
  recorded at the block, `StartFibers`' arm, and decision 14's scope
  ("Permissions"), with the README text it gives.
- **Tests:** check's placement, its pure-function rejection and every task
  rule on impure tasks, `Terminal` refused included (4d); specialize's shape;
  verify's wrong slot and owned environment; e2e `concurrency/impure_tasks`,
  `mixed_tasks`, `nested_impure` and `impure_generic`, whose allocations
  equal the serial work's; pure-block identity. Permissions, each with
  exact message, help and span: a fiber's `print` in `main` outside `allow`
  refused, at the block with its call chain under decision 14's A, or at
  the `print` under B; `allow Console:` around a block admitting it; an
  impure task's own `allow` and `disallow` as decision 14 settles them; a
  pure task's `allow` keeping today's message; an impure task calling
  `write` on a generic `sink` whose implementation prints, refused outside
  `allow Console:`; and a task invoking a captured impure callable, refused
  outside the `allow` its callable needs.
- **Bites:** every task made a fiber; every task published `Pure`; an owned
  environment; `THREAD_RUNTIME` emitted twice, which fails `-Werror`; a
  task's permissions not recorded at the block, which admits the refused
  `print`; its `direct_trait_calls` dropped, which admits the generic
  `sink`; under B, a capture read as a parameter position in place, which
  admits the captured callable, and `run_lambda` walking tasks too, which
  refuses the narrowing `disallow`.

**5c1. Natives as jobs, admission and choice 5.**
- **Contents:** generated jobs, `FileReadBody` (first `JobBody`), the
  `fs_jobs_runtime` split and print jobs; admission; job lifetimes; the
  descriptor limit. Publication after submit and the leave lock wait for
  5e, since nothing cancels a job until then. From 2026-12-07 ("Other natives"): the
  print jobs' SIGPIPE guard on the helper; `debug.log` kept in place;
  audio's waits as jobs. `Launch` moves to 5f ("5c1 results").
- **Choice 5's overlap (from 5b).** 5b runs a mixed block's `beside` between
  the fibers' starts and the scope's wait, so before any fiber has run, which
  changes only timing while natives run in place. Once natives are jobs, a
  fiber's first wait is real, so 5c1 lets each started fiber run to its
  first wait before `beside`: a short scheduler entry with its own direct-C
  case.
- **Tests:**
  - `jobs/overlap`: task A's `capture` waits for a file that task B creates,
    a readiness handshake;
  - `jobs/console_readers`: each line arrives once and whole;
  - `jobs/many_captures`: 128 at once on macOS's default limit;
  - `system_job_suite`, with `-Werror` on Apple Clang, Clang 18 and GCC 15,
    and each job that can run harmlessly run once on a fiber, its result
    and allocations equal to its in-place call's (S2's run table);
  - `jobs/print_closed_pipe`: a fiber's `print` to a closed pipe returns,
    and the program ends with its own status;
  - `jobs/debug_log_beside_fibers`: a pure task's `debug.log` while fibers
    are live;
  - direct C: choice 5's entry, off a fiber and on one; admission's order
    and its hand-on, including a holder whose park finds its wait ended.
- **Bites:**
  - jobs in place, so `overlap` times out;
  - no admission, so lines tear;
  - no raised limit, so EMFILE;
  - the SIGPIPE handler never installed, so a print job's SIGPIPE ends the
    program on macOS;
  - `debug.log` given a job, so choice 1's check stops the program;
  - choice 5's `beside` running first;
  - the generator dropping an argument.

**5c2. Exits and retirement.**
- **Contents:** S3's exits. `ProcessFault` and `ProcessExitInterrupted`
  stay unbounded jobs. `fault` never flushes, and takes no stdio lock but
  stderr's, for its own line (corrected in 5c2). `exit_interrupted` holds
  stdout's and stderr's stdio locks from before its flush until the fork
  lock is released. Its lock order is the stdio locks, then the fork lock,
  then the terminal's claim, and `run` reports its leave's defect after the
  fork lock is released (added in 5c2). Helpers need no quiescing at exit,
  and the runtime calls `exit()` only before the first fiber. Idle helper
  retirement ("Before 5b: fiber safety, and a 5c addition"). The helpers'
  mask, with a reset only if `jobs/child_mask` finds it differs; it did
  not. The child's descriptor limit moved to 5f (2026-12-09).
- **Tests:**
  - `jobs/child_mask`: a child forked by a helper reports the signals it
    holds back, and a reset is added only if they differ;
  - S3's exit cases, in a direct-C suite with `alarm()` as the inner bound
    ("S3 results", "Tests for 5c2");
  - direct C: retirement after idle; submit racing retirement and notify
    racing retirement (TSan).
- **Bites:**
  - `fault` flushing first, so it hangs beside a blocked print;
  - `exit_interrupted` without its stdio locks, so a racing print's long
    line is cut;
  - helpers that record a mask other than `main`'s, so SIGINT's end
    changes;
  - retiring a helper that a submit already took;
  - freeing a retired helper's record, which a late notify still touches.

**5d1. Timers, `sleep` parking, choice 6 and `simulate`'s runtime** (the
brief's §1 to §3; split from 5d, see "5d's split").
- **Contents:** the timer heap; `Timer`, and `ClockReading` for
  `elapsed`; the nested scheduler's runtime, `blorp_simulate(seed, body,
  argument)`, with its virtual clock, seeded PRNG, serial pool work and
  admission; choice 6's shuffled batches; `sleep`'s and `elapsed`'s
  scheduler calls. README: `sleep` on fibers. From S4, the runtime's
  carrier on a fiber:
  - a fiber's context records its carrier, and `blorp_fiber_run(carrier,
    fiber)` takes it, in place of the thread's context, at every call;
  - a carrier's `resumer` is put back after each run;
  - park checks the carrier, not the thread;
  - the scope names its scheduler, and a scheduler holds its carrier task
    and its own counts, with a process-wide live count for choice 1;
  - the loop routes each completion to its own scheduler and refuses
    another's.
- **Tests:**
  - `time/sleep_yields`: a task started after one that sleeps reads the
    clock before the sleeper wakes (it compares clock readings, since two
    print jobs' order is a race); that holds whatever the timing only at one
    carrier, so the test runs at `BLORP_THREADS=1` (2026-12-25);
  - direct C on `blorp_simulate`: the virtual clock (exactly 5 s, equal
    deadlines in one batch), the nested clock, and one seed's order (50
    seeds, each run twice, at least two orders); the real clock's timers,
    in deadline order, none early, a zero sleep only yielding; a thousand
    sleeps on fibers start no helper, and `elapsed` reads simulate's clock,
    through the generated calls; pool work serial under simulate;
  - S4's direct-C cases ("S4 results"):
    - in `scheduler_test.c`, `simulate_off_fiber`, `simulate_on_fiber`,
      `simulate_nested_twice`, `outer_job_during_simulate` and
      `nested_job`, and the refusals `nested_stuck`,
      `outer_run_while_suspended`, `simulated_two_roots`,
      `simulate_holding_lock`, `simulate_off_fiber_live` and
      `impure_off_fiber_under_simulate`;
    - in `fiber_test.c`, `nested_carried`, also under TSan, and the
      refusals `nested_parked_by_outer`, `nested_run_by_outer` and
      `run_on_fiber`;
  - `nested_console_admission`, in direct C:
    - outer user A's job is in flight, and outer user B waits behind it;
    - a fiber then calls `simulate`, whose fiber C waits for admission;
    - C is admitted when A's job ends, and B once `simulate` returns, with
      no stop;
  - the give-way (review), in direct C: an outer holder admitted but not
    yet resumed, by `simulate`'s return or by the outer loop, gives way to
    the next `simulate`'s user and holds admission again when it returns.
- **Bites:**
  - a `sleep` that blocks the carrier; a clock that never jumps; an
    ignored seed; a shared clock; the shuffle drawn from the real
    scheduler's PRNG; the clock not reset by a nested `simulate`;
  - admission handed to a suspended user;
  - from S4: park without the carrier check; an outer completion routed
    onto the nested queue; a carrier's `resumer` not put back; the nested
    stuck check reading the outer jobs; the outermost check on the
    process-wide count; choice 1 on the real scheduler's count alone.

**5d2. `simulate` in the language** (the brief's §4 to §6; split from 5d).
- **Contents:** `CallableRuntimeType` and `SimulateBody`; `simulate` in
  decision 11's home, which under its recommendation 5d2 creates,
  forwarding to a private `native_simulate`, and its permissions arm; no
  `restricted_builtin` row, since `signatures.brp` already refuses an
  impure builtin in a user module. Decision 12's authority, with what rule
  13 asks of new syntax: `scheduler` added to `builtin_authority`
  (`grammar.ebnf:911`); a contextual word seeded in `names.brp` beside
  `fault`, never reserved, since `emit.brp:5061` binds `scheduler`; the
  parser's authority list and its teaching errors; the formatter's round
  trip; and `RuntimeScheduler` in `OperationAuthority`. README:
  `simulate`.
- **Tests:**
  - under `simulate`: `virtual_sleep` (exactly `seconds(5)`),
    `same_seed_same_order`, `seeds_differ` (50 seeds, at least two orders),
    `nested_clock`, `pure_tasks_serial`, and a call from a fiber;
  - `nested_console_admission` as a program: outer reader A's job in
    flight, outer task B queued behind it, and a fiber's `simulate` whose
    fiber C reads the console; C gets a line, and B the next once
    `simulate` returns, with no stop;
  - permissions: a `sleep` inside `simulate` in `main`, outside
    `allow Clock:`, refused at the `simulate` call; `simulate` itself needs
    no `allow`; the existing refusal of `builtin` in a user module.
- **Bites:** the end-to-end forms of 5d1's, where a program can reach
  them: an ignored seed, a shared clock and admission handed to a
  suspended user, each through `simulate`; and the permissions arm.

**5d3. The serial check only where `simulate` is called** (split from
5d2, see "The serial check's move to 5d3").
- **Contents:** `RuntimeRequirements` gains whether a program calls
  `simulate`, from the inventory, as the range splitter's need is. The join
  runtime's text splits at the entries of `blorp_join` and
  `blorp_join_range`, so the depth test sits between the halves only in
  such a program. `blorp_thread_simulation_depth` becomes a fragment of its
  own, which every fiber program takes, since the scheduler's
  `blorp_root_wait`, through which `blorp_simulate` runs, raises it.
- **Tests:** the fixture comparison: a pool program that does not call
  `simulate` emits its C before 5d1 (`f6ef9960b`), and one that does keeps
  the check; the direct-C suites that build the check take the depth
  fragment; `concurrency/fibonacci` at `BLORP_THREADS=1`, measured as 5d1
  did (`-O2`, no diagnostics, 11 runs a side, alternating), returns to the
  base's instructions.
- **Bites:** the check emitted in no program, so 5d2's `pure_tasks_serial`
  fails.

**5e. `first:` and the cancellation tree.**
- **Contents:** the syntax, grammar, formatter and LSP tokens; check's
  rules, `First`'s designation from decision 11's home with
  `DesignatedRace`, `cancelled()` and the `detach` and `select` messages;
  `RaceTasks`' permissions arm and the deadline's `Clock` (2026-12-07);
  `RaceTasks` through every phase; the race scope, cancel walk and ties;
  4c's publication of a job to cancellers only after its submit (5e1,
  which found the leave lock unneeded). 5e1 is the runtime and 5e2 the
  rest ("5e's split"). 5e1 signals cancellable natives, a cancelled task's
  too (decision 6), and withdraws none, so a loser blocked in another
  native delays the block, as the plan allows. README: `first:`,
  `cancelled` and the cancellation idioms.
- **Tests,** under `simulate`:
  - `first/deadline_wins` gives `(Timeout, seconds(1))`;
  - `branch_wins` and `winner_kept_when_cancelled`;
  - `cancelled_without_deadline` gives `Timeout`;
  - `nested_cancel`, `started_cancelled`, `admission_wait_cancelled`, and
    the plan's ticker;
  - check: every rejection row, the deadline's `Clock` row included, and
    `cancelled()` needing no `allow`;
  - parse: `first: Int = 5` stays a binding;
  - formatter round trips.
- **Bites:** a cancel that claims joins (ASan); a walk without recursion;
  started-cancelled skipped; unshuffled ties (the deadline wins all 50
  seeds).
- **Before 5e2,** each its own change, found by the audit before N3
  (`NETWORKING_PLAN.md`, "Before N3", 2026-12-10):
  - `blorp_idle_wait_for`'s deadline is on CLOCK_REALTIME
    (`fiber.brp`), so a wall clock stepped back delays every fiber sleep,
    and `first:`'s timeouts, by the step. Use
    `pthread_cond_timedwait_relative_np` on macOS and a CLOCK_MONOTONIC
    condition on Linux. Treat any error but ETIMEDOUT as a broken
    invariant rather than retrying, and clamp `blorp_thread_stack_bytes`
    to between PTHREAD_STACK_MIN and a real ceiling. Today a huge stack
    limit gives every fiber that stack, and one near 2^64 wraps the size;
  - Scheduler permission flows are implemented on
    `codex/scheduler-closure-permissions` (not yet landed; results below).
    `permissions.brp` states each operation's flows exhaustively instead of
    taking every scheduler call's closure from argument 1. Its rejection
    message identifies "a pure `concurrent:` task".

**Scheduler closure prerequisite results (2026-12-11).** The bounded
change on `codex/scheduler-closure-permissions` starts from `96fef89c3`.
The existing `seed_builtin_permissions` now matches every runtime operation
exhaustively. `BUILTIN_SIMULATE.param_flows` is the sole declaration of its
callback invocation and returned-value provenance, consumed through the
existing `apply_param_flows` engine. Scheduler authority activates operand
summaries, without another `simulate` whitelist. There is no new record,
operation table or parallel list of closure positions. This does not add
`first:` or change runtime clocks or stacks.

The shortest feedback loop is the checker permissions TestSuite, including
exact pure-task diagnostics and named, forwarded and returned callbacks.
Deleting `simulate` from the authoritative operation match must fail
exhaustiveness checking. Before implementation, the fixed-input self-compile
ceilings are set at +0.10% allocations and peak heap and +0.30% retired
instructions, using three matched rounds against `96fef89c3`. The estimated
production growth ceiling is +60 lines, with necessary test growth reported
separately (initial target +180). Exceeding the production estimate triggers
a growth audit; code must not be compressed to fit it. Raw evidence stays in
`build/scheduler-closure-permissions/`.

- **Functional evidence.** The valid callback fixtures pass against both the
  base and candidate; only the expected pure-task diagnostic case fails in
  the baseline red run (1/25). The candidate checker suite passes 25/25 under
  ASan/UBSan with strict accounting. Named and forwarded callbacks require
  their permissions at invocation; returned callables, including one stored
  in a record, retain their permissions without invoking them early. Removing
  the `ConcurrencySimulate` arm from the exhaustive lookup makes compilation
  fail with `non-exhaustive match` and help naming `ConcurrencySimulate(_)`.
  The source was restored byte for byte after that bite.
- **Fresh owning gates.** `make -C blorp compiler` succeeds. The ordinary
  `test-target-components` gate passes 31/31 tests: checker permissions 25,
  runtime effects 5 and whole-library permission audit 1; all three directory
  groups have balanced strict accounting and no leaks. `make -C blorp
  format-check` and `git diff --check` pass. The diagnostic compiler SHA256
  and tested-source hashes are in `test-provenance.json`; full logs are in
  `compiler-build.log`, `owning-suites.log` and `format-check.log` beside it.
- **Size and review.** Production grows by 59 lines: 45 constructor imports
  needed by the exhaustive match and 14 lines of dispatch, flow and comments.
  Tests grow by 79 lines, reported separately from documentation. These stay
  within the original estimates without a correction. Independent code and
  diagnostic review reports no findings.

**Matched self-compile cost.** Measured base
`96fef89c36d445314cc39e59b7fd9b3ffe3165e0`, candidate
`a1019cd41a3eb409b6acc902e93982d37848f580`, using the unmodified
`blorp/scripts/self-compile-cost` tool. Both sides were built from the same
pinned seed `43e2a3e1f6f4`, at `-O2`, on Apple M4 / arm64 macOS 26.7.1 with
Apple Clang 21.0.0. Each row uses three normal runs per side for the instruction
median and one strict diagnostic run per side for allocations and peak heap.
The fixed input is the base's compiler source and library. Own-source growth
also includes parsing and checking the additional source above; its rows are
reported separately from the fixed-input ceilings. No runtime or C-emission
logic changes, so stage-2 rows are not required.

| Workload / metric | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 16,415,248 | 16,415,248 | 0.0000% |
| Fixed-input peak heap (bytes) | 232,712,478 | 232,712,478 | 0.0000% |
| Fixed-input instructions (median of 3) | 17,929,229,326 | 17,914,646,393 | -0.0813% |
| Own-source allocations | 16,415,248 | 16,430,970 | +0.0958% |
| Own-source peak heap (bytes) | 232,712,477 | 232,759,530 | +0.0202% |
| Own-source instructions (median of 3) | 17,914,035,212 | 17,931,368,852 | +0.0968% |

All fixed-input ceilings pass. The small instruction difference is not a
speedup claim. Fixed-input C is byte-identical, SHA256 prefix
`19f93fc7c6ee4b9f` on both sides. The final amendment after measurement changes
only this plan's results, with production and test sources unchanged.

```sh
blorp/scripts/self-compile-cost \
  96fef89c36d445314cc39e59b7fd9b3ffe3165e0 \
  a1019cd41a3eb409b6acc902e93982d37848f580 \
  --rounds 3 --output build/scheduler-closure-permissions/cost
```

The raw samples, emitted C and `report.txt` are under that output directory;
`cost-run.log` records the build identities and summary. Landing runs the
broader gates through `scripts/land`, per `blorp/AGENTS.md`.

**Monotonic waits and stack bounds prerequisite (2026-12-11; validated 2026-12-12).**
The bounded change on `codex/monotonic-fiber-waits` starts from `a773c6b60`,
keeping the permission prerequisite as its parent. Every idle condition is
initialized before publication; the scheduler's shared inbox uses its own
one-time startup before any fiber can run or submit a helper job. Linux
conditions use `CLOCK_MONOTONIC`; macOS uses the relative condition wait,
recomputing time left against one monotonic deadline after spurious wakes.
Unexpected clock/wait errors are runtime invariant failures. The shared
8 MiB stack cap becomes a real ceiling for finite stack limits too, with the
platform's minimum rounded up and selected sizes rounded down to whole pages.

The regression loop is the ordinary fiber/scheduler runtime TestSuites,
using approved syscall wrappers to inject wall-clock steps, spurious wakes,
errors and resource-limit extremes. macOS and Linux runs, sanitized and
optimized, precede review. Resource hypotheses are wall-clock-independent
duration waits and bounded stack reservations, with no speedup claim.
Before implementation, fixed-input self-compile ceilings are +0.10% for
allocations/peak heap and +0.30% retired instructions, three matched rounds
against `a773c6b60`, with stage-2 rows reported for the runtime change. The
estimated production ceiling is +130 lines; tests initially target +260,
with necessary growth reported separately. Growth beyond the production
estimate triggers an audit rather than compressed formatting. Raw evidence
stays in `build/monotonic-fiber-waits/`.

**Implementation and integration evidence.** The scheduler inbox is initialized
by both scope constructors (`blorp_scope_open` and `blorp_root_open`), before
any fiber can submit a job. Review found that carrier-loop-only startup missed
the mixed block's `blorp_scope_run_started` entry. A fresh-process regression
observes a helper notification before the enclosing wait; restoring the old
startup placement makes it fail. Both README stack descriptions now state
the 8 MiB ceiling.

The focused macOS runtime suites pass 47 fiber and 57 scheduler cases, using
their ordinary runtime probes under ASan/UBSan and optimized C. The outer
strict run reports 7,067 allocations and releases with no leaks. Clock and
wait error injection, fractional and maximum deadlines, spurious wakes,
spin-budget consumption, zero and negative waits, and extreme stack limits
have separate oracles. Moving the deadline anchor back after spinning makes
the spin regression fail. The fresh compiler build succeeds on macOS and
Linux arm64 from the pinned seed.

The normal macOS platform gate passed 856 cases and found one fixture build
failure: the blocking probe still wrapped the absolute Darwin wait after
production switched to its relative API. Its wrapper now follows the same
platform choice, preserving the retirement interleavings. The owning suite
then passes 29/29, as does the exact base runtime and fixture with the same
host compiler. Linux's first platform run found one new stack-test assumption:
its aarch64 `PTHREAD_STACK_MIN` is 131,072, above the simulated 64 KiB page.
Production already respected that minimum. The corrected oracle combines
minimum and alignment bounds with an upper bound of minimum plus one page,
requiring the first valid page boundary. Final focused reruns are recorded
below when complete; neither initial platform failure is reported as green.

Production grows by 63 lines, below the +130 estimate; tests grow separately
by 336 lines versus the initial +260 target. The extra tests cover invariant
error paths, startup ordering, platform-specific wrappers and the minimum's
page rounding. This is necessary correctness coverage, without a production
budget correction or compressed formatting. Independent review approved the
production change, startup correction and two platform fixture corrections.
Raw logs and source/probe identities are under the evidence directory above.

**Final platform reruns.** The reviewed fixture corrections pass the ordinary
runtime suites: macOS Clang fiber 47/47; Linux arm64 Clang fiber 47/47; Linux
arm64 GCC fiber 47/47 and scheduler 57/57. Their strict outer wrappers report
3,115, 3,119 and 7,079 allocations/releases respectively, with no leaks.
The normal Linux arm64 ThreadSanitizer gate passes 91/91 (fiber 8, scheduler
22, blocking 24, exit 1, pool 36), without warnings or skips. This is an
aarch64 run, not the CI x86_64 job. The final fiber and blocking fixture
hashes match between host and container. The earlier platform failures are
resolved by these focused owning reruns; the complete platform gates were
not repeated.

The Linux run uses Ubuntu 26.04.1 / Linux 7.0.14-linuxkit aarch64, Clang
21.1.8 and GCC 15.2.0, with existing CI image
`sha256:f553a29af9694530e57799b18d267f339a89dc25889a8a55154832a09340fa18`.
Both native builds use seed `43e2a3e1f6f4` and the repository's normal
Makefile/compiler recipes. The platform driver ran with
`make -C blorp test-e2e-platform`; the final focused wrappers call the
existing public fiber and scheduler TestSuites and their unchanged probe
entrypoints. Linux's race check ran `make -C blorp test-runtime-tsan`.
Full commands, compiler/fixture hashes and logs are in
`linux-final-provenance.txt`, `final-fixture-hashes.txt`,
`mac-fiber-final.log`, `linux-clang-focused-final.log`,
`linux-gcc-focused-final.log` and `linux-arm64-tsan.log`.

**Matched self-compile cost (2026-12-12).** The unmodified
`blorp/scripts/self-compile-cost` measured base
`a773c6b60945c60fb63ca3d7705de38afd883ffc` and candidate
`6667881ac56870d87de213e37ffd5317f2ea7d0c`, serially on Apple M4 / arm64
macOS 26.7.1 (25G241), using Apple Clang 21.0.0 and `-O2`. Each side was
built from the same pinned seed `43e2a3e1f6f4` by the normal Makefile recipes;
the fixed input is the base's compiler source and standard library. Each
instruction row is the median of three normal runs per side, alternating
order, and each allocation/peak row is one strict diagnostic run per side.
Stage 2 links the fixed-input C emitted by each stage-1 compiler and measures
those binaries on the same input. No other task ran native builds or tests
during measurement.

| Workload / metric | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 16,430,970 | 16,430,970 | 0.0000% |
| Fixed-input peak heap (bytes) | 232,757,799 | 232,757,799 | 0.0000% |
| Fixed-input instructions (median of 3) | 17,934,743,889 | 17,935,507,388 | +0.0043% |
| Own-source allocations | 16,430,970 | 16,431,033 | +0.0004% |
| Own-source peak heap (bytes) | 232,757,798 | 232,762,489 | +0.0020% |
| Own-source instructions (median of 3) | 17,926,664,693 | 17,929,498,945 | +0.0158% |
| Stage-2 allocations | 16,430,970 | 16,430,970 | 0.0000% |
| Stage-2 peak heap (bytes) | 232,757,802 | 232,757,802 | 0.0000% |
| Stage-2 instructions (median of 3) | 17,961,718,898 | 17,969,639,728 | +0.0441% |

The fixed-input ceilings pass without a correction. Own-source and stage-2
rows are reported separately; these small instruction differences are not a
speed claim. Fixed-input C is byte-identical in both stages, SHA256
`27c95c7d9c5c27c571d554fb8d1da3032e8d213e3daf3abfda7fd02c5b1f9cdd`.

```sh
blorp/scripts/self-compile-cost \
  a773c6b60945c60fb63ca3d7705de38afd883ffc \
  6667881ac56870d87de213e37ffd5317f2ea7d0c \
  --rounds 3 --stage2 --output build/monotonic-fiber-waits/cost
```

The raw samples, emitted C and `report.txt` remain in that output directory;
`cost-run.log` records the build and measurement sequence. The amendment after
this measurement changes only this plan's results. Production and tests are
unchanged from the measured and validated candidate. The prerequisites are
committed on their branches; neither has landed or been pushed.

**5e2 implementation boundary (started 2026-12-11; checkpoint 2026-12-13).**
Work on `codex/first-language` originally started from runtime candidate
`68249a821`, after the permission prerequisite `a773c6b60`. The branch now
has finalized runtime prerequisite `39f7807de` as its parent, including its
two reviewed fixture corrections. 5e2 landed as `83a8a38e8`, and 5f as
`cda2fc96a`, on 2026-12-13.

The loader publishes the exact configured `first.brp` home's `ModuleId`;
assembly admits only its library-module identity. Foundation checking
validates `First` and the home's imported `Duration` together, once the
namespace exists. Each accepted checked `BlockRace` carries this designation
to specialization; no global checked-function or translation-context carrier
is added. Specialization maps the First declaration identities into concrete
variant instances owned by the call's `First[T]` result. The checked Duration
identity is consumed before ordinary erasure to Int64; retaining a concrete
Duration variant would be wrong because that layout does not exist. Branch
signatures remain the authority for `T`.

The executable spike is a captured String or List race, with and without a
deadline, through checking, specialization, lowering, ownership, verification
and emission. The deadline evaluates once before environment construction;
the ABI still places branch environments first and the optional deadline
last. Each adapter owns its result: a winner moves it to its result slot,
and a loser destroys it. The wait joins every branch before borrowed
environments are released. A timeout never reads a result slot.

Before implementation, the existing sketch estimates remain +800 production
and +1,050 test lines. They are growth-audit triggers until the compiled spike
provides a firmer estimate; exceeding them stops expansion for coordinator
review. Necessary tests are reported separately and never compressed to fit.
Matched fixed-input ceilings against the completed runtime prerequisite are
+0.01% allocations and peak heap, and +0.30% retired instructions, with three
rounds and stage-2 rows reported. Fixed-input compiler C must remain
byte-identical: the compiler does not use the new syntax or import `first`.
The pinned seed must still build the compiler; no seed rotation belongs to
this increment. Raw evidence stays in `build/first-language/`.

**5e2 growth audit (2026-12-12; approved).** The formatted,
compiled core is +1,285 production lines against the +800 sketch,
excluding documentation and tests. The earlier unformatted estimate
substantially understated ordinary signatures, record construction and typed
error paths. Both implementers audited the growth: plausible simplifications
remove tens of lines, not the roughly 500-line overrun. There is no global
race registry, parallel result-type authority or retained Duration layout.
Sharing a winner slot would change the C ownership proof and discard
existing frame reuse; introducing a shared task checking framework would
couple different binding and value rules. Neither is justified merely to fit
the old estimate.

The compiler builds from the pinned seed. The normal user CLI emits the
`first/results` fixture, whose strict C build (`-Wall -Wextra -Werror
-pedantic`, ASan/UBSan) exits 0, printing `outside: False` followed by
`2:kept:2:void`. Its strict report is 5 allocations, 5 releases, no leaks,
peak 130 bytes. It covers a captured List, a losing owned append, generic
task results and an erased Void result. Generated C inspection confirms
that losers destroy their returns, only the winner slot is read, and the
wait precedes environment cleanup. The scheduler invariant helper now
states its actual C11 `_Noreturn` contract, needed by strict C flow analysis
of the winner switch. Parser tests pass 9/9 under ASan/UBSan with balanced
strict accounting. These are spike results, not the final owning gates.

The spike also exposed a contextual-word ambiguity in the existing
`match second < first:` header. ParserState now carries an orthogonal
`in_header` Bool, preserving StatementContext's task, lambda and loop
restrictions. Header entry restores that Bool separately; nested function
and code bodies establish their own expression context. Regressions keep
both `if first:` and `match second < first:` as ordinary name uses.

At the growth audit, the bounded spike was complete; contextual LSP spans,
deadline/collision/import diagnostics, broader phase and permission coverage,
and native race cases were still required. These are implemented in the
checkpoint; final review and matched costs remain outstanding. The audit's
test growth included 194 parser and 335 verifier lines, before native fixtures;
complete coverage was forecast at roughly 1,400–1,700 test lines.
Keith approved new ceilings of +1,600 production and
+1,800 test lines on 2026-12-12: “Yes. finish it with those ceilings.” The
old ceilings were +800 and +1,050, respectively. Fixed-input cost and
C-identity requirements remain unchanged. The correction funds the
compiled phase contracts and their required coverage, without a new
framework, scope expansion or compressed formatting.

**Completed bounded spike.** Ordinary specialization exposed that Duration
already erases to Int64: the initial deadline attempt failed with `variant
occurrence has no concrete union type`, and all seven original verifier
callbacks failed while preparing their fixture. The correction above
removes 57 backend lines; it consumes the checked nominal proof rather than
forcing a concrete layout. The normal CLI deadline fixture now links under
strict C warnings and ASan/UBSan, then prints `deadline`, `branch` and
`timeout at 1000000`, with 2 allocations/releases, no leaks and peak 130
bytes. Its C evaluates the scalar once, before environments, and lends that
local's address until the wait returns. The result fixture remains green.
All eight verifier callbacks now pass, including foreign-owner constructors,
owning and two-parameter tasks, and missing, extra or nonscalar deadlines;
the strict wrapper balances 703,614 allocations/releases, with no leaks.
Logs are `compiler-erased-deadline-01.log`, `results-run-erased-01.log`,
`deadline-red.log`, `deadline-run-erased-01.log` and
`verifier-run-erased-02.log`. At that spike the diagnostic compiler still
needed relinking. Both compilers have since been rebuilt from the checkpoint's
production sources (`compiler-final-01.log`). The handoff records the later
owning gates and the failing preliminary fixed-input cost probe; no final
matched instruction or stage-2 measurement is claimed.

**5e2 continuation (2026-12-13, `codex/first-language-continue`).**
Attribution of the checkpoint's fixed-input regression (`attr/diff-depth1.txt`,
`attr/diff-depth2.txt`) found three exact causes, all resolved without
weakening nominal checking or changing the approved semantic model:

1. **Peak heap (`+0.441%`):** `TaskRace` grew to 56 bytes via
   `DesignatedFirst[VariantInstanceId]` (32 B), widening specialized
   `CallTarget` (`56 -> 64` B) and every lowered/owned definition (`120 -> 128` B).
   Storing the single `First` owner once in 24-byte
   `fixed record RaceResult { owner: UnionInstanceId, finished: Int, timeout: Int }`
   with `race_finished`/`race_timeout` accessors restores `TaskRace` to 48 B
   and `CallTarget` to 56 B, while removing the impossible two-owner variant
   pair from the type. `verify_two_variant_union` stays intact; `test_races.brp`
   now tests a structurally identical foreign `Option[String]` owner. Emitted
   race C for `deadline.brp` is byte-identical.
2. **Parser allocations (`+9,321`):** `parse.consume_header_value` called
   `.resume_context(...)`, copying `ParsedValue` per `if`/`while`/`for`/`match`
   header. Leaving `in_header = True` after header parsing and clearing
   `.with_header(False)` when opening each block (`while`, `for`, `allow`/`disallow`,
   matching existing resets in `if`/`else`/`match`) removes the copy.
   `test_loop_headers_reset_first_block_state` covers `while first:` and
   `for item in first:` with `first:` inside and after each loop; temporarily
   removing `.with_header(False)` in `consume_while` fails that exact case
   (`parse-header-bite.log`), and restoring it passes 11/11 (`parse-header-green.log`).
3. **Checker allocations (`+3,590`):** `bodies.resolve_functions` built a
   `(receivers.get, modules.get)` tuple per function. Reverting to base lookups
   and reading `modules.get` inside `race_in` only when a race designation
   exists eliminates all work when `first` is unimported.

Matched fixed-input probe (`attr/fixed-probe-after-fixes.txt`, strict
accounting against `39f7807de` `base-diag` on base source):
- **Allocations:** `16,431,033 -> 16,429,298` (`-1,735`, `-0.0106%`; `-1,737`
  from `lower.define_value` borrow/reuse under `lower_call`'s `call.target`
  match, `+2` from `LibraryContents.first_path`).
- **Peak heap:** `232,757,729 -> 232,757,724` bytes (`-5` B, `-0.0000%`).
- **Generated C:** byte-identical, SHA256
  `ca23e20e082fc84aef8151b12a79b6d1ffa12f2a9a15c2a99994b4ce4be1c6a0`; 0 leaks.

**Compile-allocation ceilings (`attr/simulate-attribution.txt`,
`platform-after-fixes.log`, `platform-final.log`).**
- `terminal/input` (`142,450` ceiling): drops from `142,909` to **`142,311`**
  (below base `142,339`); ceiling unchanged.
- `simulate/pure_tasks_serial` (`71,386 -> 95,591`, `jobs.brp`'s `measured + 15%`
  policy): base `62,257`, base + `time: Duration` control `82,854` (98.7% of
  delta), candidate harness measured `83,122` (`+268` for `First`/`cancelled()`
  and designation).
- `simulate/nested_console_admission` (`98,664 -> 124,450`, `measured + 15%`):
  base `86,003`, base + `time: Duration` control `107,941` (98.8% of delta),
  candidate harness measured `108,217` (`+276` beyond `time: Duration`).
  Both `simulate/*` increases are inherent to Decision 11 (`first.brp` holds
  `simulate` and imports `time: Duration` so checking designates `Duration`
  without requiring `first:` callers to import `Duration`); the other four
  `simulate/*` fixtures already imported `time`.

**Coordinator routine budget corrections (2026-12-13, under `AGENTS.md`
standing delegation).**
- **Production:** `+1,600 -> +1,625` net (`+1.56%`; reason: `fixed record
  RaceResult` `+20`, `parse.brp` `.with_header(False)` `+5`, and `verify.brp`
  formatting `+4` required to eliminate the fixed-input regression). Final net
  production over `39f7807de`: **`+1,617`**.
- **Tests:** `+1,800 -> +1,830` net (`+1.67%`; reason: canonical formatting of
  the four retained fixtures `+4`, `RaceResult` test adaptation `+2`, the
  `while`/`for` `in_header` regression test `+20`, and updating three stale
  `resolve_functions` callers `+6` plus one stale builtin-help string `+0`
  caught by the full suite). Final net tests over `39f7807de`: **`+1,830`**.

**Validation gates (macOS arm64, serialized, post-review candidate `6e07acfab`).**
- **Reviews:** Independent code & soundness review (Round 1: 2 blockers, 3 should-fixes, 4 nits) and ergonomics & documentation review (0 blockers, 9 should-fixes, 6 nits) completed on `46b605026`. All 2 blockers (`bodies.brp` checking `timeout(...)` via `check_value` to reject `allow`/`if`/`match`/`first:` without bypassing `erase_expr` or dropping reassignments; `scheduler.brp` reordering to ISO C11 `static _Noreturn void`), 12 should-fixes (parser header/enclosure soundness across lambdas, brackets, and `(first: ...)`, `FirstCannotInfer`/`FirstDeadlineType`/`FirstRaceBranchValue`/`FirstInPureBody` diagnostics, contextual `select:` rejection, `cancelled()` UFCS/typo priority, empty `first:` message, `first.brp`/`README.md`/`grammar.ebnf`), and 5 nits were applied in `abec5e079`. Round-2 soundness verification approved `abec5e079` with 0 findings.
- **Instruction-ceiling investigation & fix (`6e07acfab`):** The first official `self-compile-cost` run on `abec5e079` passed allocations (`-0.0106%`) and peak (`+0.0000%`) with identical C, but fixed-input instructions hit `+0.3481%` (over the `+0.30%` cap). Direct Stage-1 per-phase PMU profiling (`proc_pid_rusage` `ri_instructions`) isolated `+52M` retired instructions to `parse.parse_module`: `ParserState` grew from 24 to 32 bytes via a separate `in_header: Bool`, and hot statement/operand/enclosed-member checks copied 488-byte `NameTable` and 152-byte `ContextualWords` by value. Packing `in_header` into the existing 4-byte `Enclosure` enum (`Unbracketed`, `UnbracketedHeader`, `Bracketed`, `BracketedHeader`), caching `concurrent_word`/`first_word`/`select_word` once per module on heap-allocated `ParserInput`, and classifying block heads with leaf `block_head_word` restored 24-byte `ParserState` and brought fixed-input instructions down to **`+0.1400%`** (`load.load_program` faster than base).
- **Local macOS gates (`full-test-final-24b.log`):** `make -C blorp format-check` and `git diff --check 39f7807de..HEAD` pass. Full `make -C blorp test` on `6e07acfab` passes **5,429 `[PASS]`** (3,729 components, 891 platform e2e, 809 language e2e), **0 failures**, **43/43 leak checks with 0 leaked, 0 bytes**.

**Matched self-compile cost (2026-12-13, `6e07acfab`).** The unmodified
`blorp/scripts/self-compile-cost` measured base
`39f7807debb82b9e9b05687239af8bf4a85eef27` and candidate
`6e07acfabc06e882663bb89ecad9d2e0c2b9d761`, serially on Apple M4 / arm64
macOS 26.7.1 (25G241), using Apple Clang 21.0.0 (`clang-2100.3.34.2`) and `-O2`.
Both sides were built from pinned seed `43e2a3e1f6f4` by the normal Makefile
recipes; the fixed input is the base's compiler source and standard library.
Each instruction row is the median of three normal runs per side, alternating
order, and each allocation/peak row is one strict diagnostic run per side.
No other task ran native builds or tests during measurement.

| Workload / metric | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 16,431,033 | 16,429,298 | -0.0106% |
| Fixed-input peak heap (bytes) | 232,763,429 | 232,763,466 | +0.0000% |
| Fixed-input instructions (median of 3) | 16,410,683,661 | 16,433,660,420 | +0.1400% |
| Own-source allocations | 16,431,033 | 16,787,738 | +2.1709% |
| Own-source peak heap (bytes) | 232,763,428 | 237,571,600 | +2.0657% |
| Own-source instructions (median of 3) | 16,387,699,433 | 16,788,673,996 | +2.4468% |
| Stage-2 allocations | 16,431,033 | 16,431,033 | +0.0000% |
| Stage-2 peak heap (bytes) | 232,763,432 | 232,763,432 | +0.0000% |
| Stage-2 instructions (median of 3) | 16,435,399,712 | 16,431,106,829 | -0.0261% |

All fixed-input ceilings pass (`-0.0106% <= +0.01%` allocs, `+0.0000% <= +0.01%`
peak, `+0.1400% <= +0.30%` instructions — 0.16 percentage points below the cap,
so 5 rounds are not required). Fixed-input C is byte-identical in both Stage 1
and Stage 2, SHA256
`ca23e20e082fc84aef8151b12a79b6d1ffa12f2a9a15c2a99994b4ce4be1c6a0`. Individual
fixed-input instruction samples: base `16,409,805,672`, `16,410,683,661`,
`16,414,193,647`; candidate `16,432,183,801`, `16,433,660,420`,
`16,436,307,501`.

```sh
blorp/scripts/self-compile-cost \
  39f7807debb82b9e9b05687239af8bf4a85eef27 \
  6e07acfabc06e882663bb89ecad9d2e0c2b9d761 \
  --rounds 3 --stage2 --output build/first-language/cost-final-24b
```

Raw samples, emitted C, and `report.txt` remain under
`build/first-language/cost-final-24b/`; `build/first-language/cost-final-24b-run.log`
records the run output.

**Final line counts over `39f7807de` (at `6e07acfab`, reported separately; Keith approved on 2026-12-13).**
- **Production (`blorp/src/` + `blorp/standard_library/*.brp`):** **`+1,757`**
  net (`+157` / `+9.8%` over the earlier `+1,600` ceiling: `+17` at `46b605026`,
  `+88` from review blockers/should-fixes in `abec5e079`, `+52` in `parse.brp`
  from restoring 24-byte `ParserState` + `ParserInput` caching in `6e07acfab`).
- **Tests (`blorp/test/`):** **`+2,057`** net (`+257` over `+1,800`, covering
  all review blocker/header-soundness/diagnostic regressions; necessary
  correctness-test growth, uncompressed).
- **Docs (`README.md`, `grammar.ebnf`, `standard_library/README.md`, plan/handoff):**
  `+533` prior to recording these results.

**Linux CI validation (`build/ci/20261213-104456-34b9bd8105b8-before-dwdE`).**
`./scripts/ci 34b9bd810` (Ubuntu 26.04.1 arm64, seed `43e2a3e1f6f4`) passed all
three before-landing jobs on the first run:
- `linux-arm64-clang` (Ubuntu clang 21.1.8): **4,620 `[PASS]`**, 0 fail (format-check, all components, and `test-e2e-platform` including all 7 `first/` fixtures).
- `linux-arm64-gcc` (GCC 15.2.0): **4,620 `[PASS]`**, 0 fail (including `static _Noreturn` and all 7 `first/` fixtures).
- `tsan` (Ubuntu clang 21.1.8 ThreadSanitizer): **91 `[PASS]`**, 0 fail.

Final verification review approved `6e07acfab` (`parse.brp` 24-byte
`ParserState` + `ParserInput` caching) and the official `cost-final-24b`
evidence with 0 blockers and 0 should-fixes. **5e2 is complete and ready** on
`codex/first-language-continue` (no main merge or remote push yet); 5f branches
cleanly from it.

**5f. Cancellable natives.**
- **Contents:**
  - the cancel path's withdrawal and the per-native table's `capture` and
    `run` row; the reads' rows and decision 6 landed in 5e1;
  - `capture`, `output` and `run` made `Launch`;
  - `Command.timeout` (decision 13), `encode_timeout_ms`, `TIMED_OUT_KIND`
    and `TimedOut` deleted, and `RunExit.Cancelled`; the native's
    `timeout_ms` stays, always `NO_TIMEOUT`, until 5s ("The seed", below).
    Changed 2026-12-07: the field was `timeout_ms` until `16bb5c5a8`;
  - `run_command.brp`'s `run_status` matches `RunExit` exhaustively, so the
    compiler's source gains a `Cancelled` arm, reporting
    `SIGNAL_STATUS_BASE` plus SIGKILL, the canceller's signal, as for any
    other signal. `blorp run` starts no task, so the arm is unreachable
    there, and its comment says so;
  - the `ChildRunning` refusal, `read_input`'s discard, and the two entries
    waiting on one stop (`TERMINAL_INPUT_PLAN.md`). Since B0 (`6eb2acaf8`)
    and TU-E0 (`e4d3b98d9`) there are three entries through `run_held`:
    `with_raw_mode`, `with_alternate_screen` and `with_screen_modes`, and
    the refusal covers each;
  - migration to `first:` with `timeout(...)`, in which the e2e driver
    becomes the first user: `harness.brp` (`isolated`'s `timeout_ms` and
    `ending`'s timeout), `selection.brp`, `components.brp`,
    `test_selection.brp`, `cli.brp`, `test_compile/files.brp`, and the
    `process` (with its encoder test and `zero_timeout_case`), `fs`,
    `fiber`, `blocking`, `pool`, `scheduler` and `allocation_sites` suites;
  - README, `standard_library/README.md` and `PROCESS_DECISIONS.md`: the
    cancelling-natives table and the field's removal;
  - a child's descriptor limit: a program with fiber blocks raises its
    soft limit, and the children it starts inherit the raised limit. Each
    child gets back the soft limit the program started with, as Go
    restores it, in the child setup that 5f's launches change (moved from
    "5c1 results" on 2026-12-09);
  - mapping a withdrawn job's outcome to its native's result. The pool
    withdraws only a cancellable job or a file read, and every other job
    runs to its end (2026-12-10). Until 5f, a withdrawn one stops the
    program with "a cancel withdrew a job, which its call cannot answer
    before landing 5f" (`native_jobs.brp`).
- **The seed** (2026-12-07). `process.capture` cannot lose `timeout_ms` in
  place: a label has one contract (`validate_builtin_body`,
  `signatures.brp:818`), and since `blorp run` (`67dd91df9`) the seed reads
  `process.brp`, so a seed with the six-parameter contract would refuse a
  five-parameter `native_capture`. 5f follows `CTFE_PLAN.md`'s "Changing a
  primitive":
  1. **Add.** 5f adds a label beside `process.capture`, named in its brief,
     with the five-parameter contract and the same cancellable job. The old
     label keeps its contract and gains the cancel.
  2. **Rotate.** 5h's seed, built from 5g, hosts both labels.
  3. **Switch and delete,** in 5s, its own landing after 5h: it shares
     nothing with 5i's prelude row but the rotation, so each stays one
     change. `native_capture` declares the new label, and the old one, its
     `timeout_ms` and `NO_TIMEOUT` go. The declarations of the old contract
     move to the new: `test_process_natives.brp`,
     `test/support/process_capture_inputs.brp`,
     `test_emit/test_process_capture.brp`,
     `test_emit/test_console_operations.brp`, `process_child.c` and the two
     process fixtures (`native_inputs/library/natives.brp` and
     `native_inputs/process/natives_capture.brp`).

  The compiler's own C changes in 5f and in 5s ("The landing sequence").
- **Tests:** `first/capture_cancelled` (the group is gone, by a PID file and
  `kill -0`), `output_cancelled`, `run_cancelled`, `launch_when_cancelled`
  (no child started), `next_lines_cut_when_cancelled`,
  `console_line_delivered`, `admission_held_returns_end`, each terminal
  scope refused during a run, and the Linux images.
- **Bites:** a poll without the cancel; a group kill for `run`; a launch
  that starts a child once cancelled; an empty `next_lines` fast path; a
  cancelled read that runs its body while admission is held, which stops
  with the line lock's refusal.

#### 5f results (2026-12-13, branch `codex/5f-cancellable-natives`)

Implemented in two independently multi-reviewed code commits over 5e2
(`dae1327fe772a43941b9749680006405f00da96d`):
- `f3b90d9f761f6b92c7a66cb9170b3ece10240048`: blocking-pool withdrawal and
  cancellation replies across `capture`/`capture_command`/`run`, non-regular
  file reads (`read_text`, `read_bytes`, `next_lines`, `read_chunk`), and
  console/terminal reads; child soft `RLIMIT_NOFILE` restoration; seed-compatible
  5-parameter `process.capture_command` beside 6-parameter `process.capture`
  (kept until 5s); `RunExit.Cancelled` and `run_command.brp:run_status` handling;
  all three `TERMINAL_INPUT_PLAN.md` obligations (`TerminalError.ChildRunning`
  across `with_raw_mode`/`with_alternate_screen`/`with_screen_modes`, 10 ms
  stop-waiter recheck, and `read_input` discard holding console admission via
  `BLORP_TASK_WAIT_INPUT_JOB` -> `BLORP_TASK_WAIT_INPUT_FINISH` + nested
  `simulate` `deferred_holder`); 4 runtime/e2e bite checks verified and reverted;
  `TERMINAL_INPUT_CEILING` adjusted `142,450 -> 143,260` (+810 compile allocs
  from new `terminal.brp` variants/docs).
- `f14a50942cd82283180d554a3ef85be14c830180`: removed `Command.timeout`,
  `encode_timeout_ms`, `TIMED_OUT_KIND`, `BLORP_PROCESS_TIMED_OUT`, and
  `Exit.TimedOut` in favor of `Exit.Cancelled` and `first:` + `timeout(...)`;
  fixed `time.sleep_until` busy-spin/hang on cancellation (verified under
  `simulate` by `first/sleep_until_cancelled`); migrated the test driver
  (`Makefile` `$(STACK_PROBE_FLAG)`, `driver.brp` `Clock` permissions,
  `harness.brp` `capture_within`, `components.brp`, `selection.brp`,
  `test_bootstrap.sh`) and all test suites to `first:` deadlines while keeping
  every direct-C probe's inner `alarm()`; updated `blorp/README.md` (cancelling-
  natives table), `blorp/standard_library/README.md`, and
  `docs/PROCESS_DECISIONS.md`.

**Official self-compile cost (`dae1327fe` -> `f14a50942`, `--rounds 3 --stage2`).**
Measured on macOS arm64 (`Darwin 25.6.0`, Apple clang `21.0.0`, `-O2`, pinned seed
`43e2a3e1f6f4`), serialized with no competing builds:

| Metric | Base (`dae1327fe`) | Candidate (`f14a50942`) | Change | Ceiling |
| --- | ---: | ---: | ---: | --- |
| Fixed-input allocations | 16,787,738 | 16,787,739 | +0.0000% | <= +0.01% |
| Fixed-input peak heap (B) | 237,570,934 | 237,580,219 | +0.0039% | <= +0.01% |
| Fixed-input instructions (median of 3) | 16,790,636,368 | 16,799,269,438 | +0.0514% | ±0.15% |
| Own-source allocations | 16,787,738 | 16,806,653 | +0.1127% | reported |
| Own-source peak heap (B) | 237,570,933 | 237,901,422 | +0.1391% | reported |
| Own-source instructions (median of 3) | 16,788,289,001 | 16,811,610,657 | +0.1389% | reported |
| Stage-2 allocations | 16,787,738 | 16,787,738 | +0.0000% | reported |
| Stage-2 peak heap (B) | 237,570,937 | 237,570,937 | +0.0000% | reported |
| Stage-2 instructions (median of 3) | 16,842,981,513 | 16,846,098,305 | +0.0185% | reported |

- **Output identity:** fixed-input C differs (`e5bc3cb63dba8cde` vs
  `b5afdc4986c62564`) exclusively in the expected `process`, `terminal`, and
  `console` runtime fragments emitted for the compiler's own `run_command.brp`
  and `lsp_command.brp`; stage-2 fixed-input C is byte-identical
  (`e5bc3cb63dba8cde`).
- **Individual instruction samples:**
  - fixed-input base: `16,817,768,481`, `16,789,705,214`, `16,790,636,368`;
    candidate: `16,802,144,074`, `16,794,700,895`, `16,799,269,438`.
  - own-source base: `16,781,728,423`, `16,798,088,026`, `16,788,289,001`;
    candidate: `16,814,061,262`, `16,811,026,813`, `16,811,610,657`.
  - stage-2 base: `16,855,825,486`, `16,832,765,481`, `16,842,981,513`;
    candidate: `16,863,080,920`, `16,846,098,305`, `16,846,016,158`.

```sh
blorp/scripts/self-compile-cost \
  dae1327fe772a43941b9749680006405f00da96d \
  f14a50942cd82283180d554a3ef85be14c830180 \
  --rounds 3 --stage2 --output build/5f-cancellable-natives/cost
```

Raw samples, emitted C, and `report.txt` remain under
`build/5f-cancellable-natives/cost/`.

**Final line counts over `dae1327fe` (at `f14a50942`, reported separately):**
- **Production (`blorp/Makefile`, `blorp/grammar.ebnf`, `blorp/src/`, `blorp/standard_library/*.brp`):**
  `+574 / -218` (**net `+356`**, 17 files — within the `+400` estimate and
  `+440` ceiling).
- **Tests (`blorp/test/`):** `+2,735 / -862` (**net `+1,873`**, 72 files, vs
  the `+850` / `+870` sketch target in the table above; covers direct-C
  withdrawal/admission/discard-ordering tests, 10 new `first/` E2E fixtures,
  and full suite migration to `first:` deadlines; necessary correctness-test
  growth, uncompressed).
- **Docs (`README.md`, `standard_library/README.md`, `PROCESS_DECISIONS.md`):**
  `+147 / -87` (**net `+60`**, 3 files) prior to recording these results.

**Validation & Reviews:**
- **macOS (`f14a50942`):** `make -C blorp format-check` PASS; `make -C blorp test`
  **5,452 `[PASS]`**, 0 fail, 0 leaks (`build/5f-cancellable-natives/5f2-full-test-r2.log`);
  `make -C blorp test-runtime-tsan` **94 `[PASS]`**, 0 fail, 0 races
  (`build/5f-cancellable-natives/5f2-tsan-r2.log`);
  `bash blorp/test/test_bootstrap/test_bootstrap.sh` **44 `[PASS]`**, 0 fail.
- **Linux CI (`./scripts/ci f14a50942`, `build/ci/20261213-132319-f14a50942cd8-before-kEm9`):**
  Ubuntu 26.04.1 arm64, seed `43e2a3e1f6f4`, all three before-landing jobs
  passed on the first run:
  - `linux-arm64-clang` (Ubuntu clang 21.1.8): **4,643 `[PASS]`**, 0 fail (`293 s`).
  - `linux-arm64-gcc` (GCC 15.2.0): **4,643 `[PASS]`**, 0 fail (`313 s`).
  - `tsan` (Ubuntu clang 21.1.8 ThreadSanitizer): **94 `[PASS]`**, 0 fail (`210 s`).
- **Pre-commit reviews:** Both 5f-1 (`f3b90d9f7`) and 5f-2 (`f14a50942`) received
  two independent reviews (code/soundness + ergonomics/spec/docs) with Round-2
  blocker verification; all blockers and should-fixes resolved and approved.
  **5f is complete and ready** on `codex/5f-cancellable-natives` (no main merge
  or remote push yet); 5g (`concurrently`) follows.

**5g. `concurrently`.**
- **Contents:** `concurrent_list.brp`, which its fixtures import; the labels
  and their restriction; `FiberMap` and `FiberEach`; the C fan-out with one
  allocation for `map`'s results; constraint 7's deletions; choices 8 and 9.
  From 2026-12-07: their permissions arms, and decision 12's authority.
- **Tests:** `concurrent_list/order`, `limit_one_is_sequential`,
  `limit_below_one`, `each_allocates_nothing`, `nested_fan_out`,
  `cancelled_fan_out_runs_all`, a label refused in a user module, and
  `filter`'s methods note; `urls.concurrently(8).map(fetch)` in `main`
  refused outside `allow` for what `fetch` needs, and admitted inside it.
- **Bites:** completion order; the limit ignored; user modules admitted;
  `each` collecting results.

#### 5g results (2026-12-13, branch `codex/5g-concurrently`)

Implemented on commit `bdd827764c1467b12a1b9c4e1959b61c7bdf9044` over rebased
5f (`3a443a1326bbe6dc6231ec2c46927c4b80f88c96`, `land/concurrency-5f-final`):
- Added `blorp/standard_library/concurrent_list.brp` (`ConcurrentList[t]`,
  `concurrently`, `map`, `each`, kept outside `prelude.brp` until 5i) backed by
  library-private `scheduler`-authority natives `concurrency.fiber_map` and
  `concurrency.fiber_each`, with `CallableResult` in `builtins.brp` and
  `BUILTIN_FIBER_MAP` / `BUILTIN_FIBER_EACH` permission flows in
  `permissions.brp` (including element-callable invocation and unwrapped /
  double-wrapped returned-closure flows).
- Lowered through `FiberMap(MapCallback)` and `FiberEach(MapCallback)` in
  `specialize`, `own`, `verify`, `evaluate`, and `emit` (`FiberJob` driving
  `RuntimeRequirements.fibers` even when `concurrently` is a program's only
  concurrency; single-allocation `map`, zero-allocation `each`, `workers == 1`
  in-place sequential path, heap-allocated `struct blorp_task` array for
  `workers >= 2`, Choice 7 cancellation running all elements).
- Deleted Constraint 7 pooled-callback marking (`pools_callbacks`,
  `PooledCallee`, `callback_owner`, `ImpureParallelCallback`,
  `PARALLEL_CALLBACK_HELP`) and updated `parallel_list.brp` docstring (Choice 8).
- Implemented Choice 9 (`no method X for T is in scope` note listing up to 8
  in-scope methods on `T`, omitting unconstrained generics and trait methods,
  suppressed when an import/keyword suggestion applies, preserving candidate
  declaration notes via `NoteLines`).
- Updated `blorp/grammar.ebnf`, `blorp/README.md`, and
  `blorp/standard_library/README.md`.
- Verified all 4 bites (completion order, limit ignored, user modules admitted,
  `each` collecting results) failing and byte-identically restored
  (`build/5g-concurrently/bites.log`).

**Official self-compile cost (`3a443a132` -> `bdd827764`, `--rounds 3 --stage2`).**
Measured on macOS arm64 (`Darwin 25.6.0`, Apple clang `21.0.0`, `-O2`, pinned
seed `43e2a3e1f6f4`), serialized with no competing builds:

| Metric | Base (`3a443a132`) | Candidate (`bdd827764`) | Change | Ceiling |
| --- | ---: | ---: | ---: | --- |
| Fixed-input allocations | 16,814,761 | 16,814,761 | +0.0000% | <= +0.01% |
| Fixed-input peak heap (B) | 237,987,038 | 237,987,038 | +0.0000% | <= +0.01% |
| Fixed-input instructions (median of 3) | 16,827,061,078 | 16,848,709,238 | +0.1287% | ±0.3% |
| Own-source allocations | 16,814,761 | 16,906,145 | +0.5435% | reported |
| Own-source peak heap (B) | 237,987,037 | 238,988,378 | +0.4208% | reported |
| Own-source instructions (median of 3) | 16,833,706,083 | 16,930,291,117 | +0.5738% | reported |
| Stage-2 allocations | 16,814,761 | 16,814,761 | +0.0000% | reported |
| Stage-2 peak heap (B) | 237,987,041 | 237,987,041 | +0.0000% | reported |
| Stage-2 instructions (median of 3) | 16,873,869,383 | 16,875,041,451 | +0.0069% | reported |

- **Output identity:** both fixed-input C and stage-2 fixed-input C are
  byte-identical (`f60f065b51b09ec5`).
- **Individual instruction samples:**
  - fixed-input base: `16,860,854,512`, `16,825,931,432`, `16,827,061,078`;
    candidate: `16,865,018,549`, `16,834,175,884`, `16,848,709,238`.
  - own-source base: `16,828,946,329`, `16,833,706,083`, `16,834,865,985`;
    candidate: `16,926,280,288`, `16,930,291,117`, `16,938,237,206`.
  - stage-2 base: `16,872,501,758`, `16,873,869,383`, `16,874,490,190`;
    candidate: `16,879,882,489`, `16,864,164,562`, `16,875,041,451`.

```sh
blorp/scripts/self-compile-cost \
  3a443a1326bbe6dc6231ec2c46927c4b80f88c96 \
  bdd827764c1467b12a1b9c4e1959b61c7bdf9044 \
  --rounds 3 --stage2 --output build/5g-concurrently/cost-final
```

Raw samples, emitted C, and `report.txt` remain under
`build/5g-concurrently/cost-final/`.

**Final line counts over `3a443a132` (at `bdd827764`, reported separately):**
- **Production (`blorp/grammar.ebnf`, `blorp/src/`, `blorp/standard_library/*.brp`):**
  `+621 / -136` (**net `+485`**, 17 files — within the `+520` ceiling).
- **Tests (`blorp/test/`):** `+1,202 / -33` (**net `+1,169`**, 22 files;
  coordinator routine test-ceiling correction `+1,100` -> `+1,200` for `+78`
  lines of Round-2 review regression coverage closing the `BUILTIN_FIBER_MAP`
  unwrapped/double-wrapped closure escape, generic trait calls, `disallow` /
  internal-`allow` non-escalation, and non-vacuous Choice 9 suppression;
  uncompressed).
- **Docs (`README.md`, `standard_library/README.md`):** `+62 / -2` (**net
  `+60`**, 2 files) prior to recording these results.

**Validation & Reviews:**
- **macOS (`bdd827764`):** `make -C blorp format-check` PASS; `make -C blorp test`
  **5,477 `[PASS]`**, 0 fail, 0 leaks (`build/5g-concurrently/5g-full-test-r2.log`);
  `make -C blorp test-runtime-tsan` **94 `[PASS]`**, 0 fail, 0 races
  (`build/5g-concurrently/5g-tsan-r2.log`); direct `-fsanitize=thread` run of
  all 8 `concurrent_list/` E2E fixtures **8/8 PASS**, 0 races, 0 leaks.
- **Linux CI (`./scripts/ci bdd827764`, `build/ci/20261213-175647-bdd827764c14-before-Yl0j`):**
  Ubuntu 26.04.1 arm64, seed `43e2a3e1f6f4`, all three before-landing jobs
  passed on the first run:
  - `linux-arm64-clang` (Ubuntu clang 21.1.8): **4,668 `[PASS]`**, 0 fail (`310 s`).
  - `linux-arm64-gcc` (GCC 15.2.0): **4,668 `[PASS]`**, 0 fail (`336 s`).
  - `tsan` (Ubuntu clang 21.1.8 ThreadSanitizer): **94 `[PASS]`**, 0 fail (`204 s`).
- **Pre-commit reviews:** Two independent reviews (code/permissions/codegen
  soundness + ergonomics/diagnostics/docs) plus Round-2 soundness blocker
  verification approved `bdd827764` with 0 blockers and 0 should-fixes. **5g is
  complete and ready** on `codex/5g-concurrently` / `land/concurrency-5g-final`;
  5h (seed rotation after landing 5g), 5i (prelude row), 5s (capture switch),
  5j (S1 spike), and 5k (lent-resource `first:` branch) follow.
- **Out-of-scope ergonomic follow-up surfaced (Rule 17):** `methods_import`
  (`render.brp`) suggests `import <module>: <T> methods` even when `<T>` is not
  yet imported in the caller, which triggers `ReceiverNotVisible` if followed
  literally; suggesting `import <module>: <T>` when the provider declares `<T>`
  would remove that two-step trap across explicit-import modules.

**5h. Rotation:** the three gates in `blorp/AGENTS.md`, as 3b's step 2 ran
them.

#### 5h results (2026-12-13)

Rotated `blorp/bootstrap.env` from `blorp-seed-43e2a3e1f6f4` to
**`blorp-seed-5f21337a4db2`** (`5f21337a4db235255819f66ec8a825ad6670b6a1`,
which includes 5f's `process.capture_command`, 5g's `concurrency.fiber_map` /
`concurrency.fiber_each`, and 5k):

- **Seed digests & cross-platform compiler C identity:**
  - Compiler C (all three targets byte-identical): `541d5555177d80ef1312d6c661b06597918c2695e08623c3a5dfa010db019013`.
  - `aarch64-apple-darwin`: `392c55089ec6d7144dfca66d485912b85ebf513657a0cb68ddd66beb8b5199c3` (qualified natively via `scripts/blorp-seed-qualify` on archived `5f21337a4db2`, provenance kept in `~/blorp-seeds/kablorp/blorp/blorp-seed-5f21337a4db2/`: 892/892 identical fixtures, sanitized B strict accounting `17,004,712` allocs / `17,004,712` releases, 0 leaked, `239,901,748` B peak heap).
  - `aarch64-unknown-linux-gnu`: `5cf7379887af3baecc6db2657d224ca9475d394eb32e7e61bb3b5b29f4933305` (from `mac-studio:~/blorp-releases/blorp-seed-5f21337a4db2/`).
  - `x86_64-unknown-linux-gnu`: `4746495eaacb6a5c53a4cca7ef6741f3634f1540191e477643c62181c457efd4` (from `mac-studio:~/blorp-releases/blorp-seed-5f21337a4db2/`, verified resolving and executing inside `blorp-ci:b6543360bec1-amd64`).
- **All 5h rotation gates (`blorp/AGENTS.md`):**
  - `bash blorp/test/test_bootstrap/test_bootstrap.sh`: **44/44 PASS**.
  - `scripts/blorp-fixpoint --prove` (run with the rotated `bootstrap.env` active against identical `5f21337a4db2` source prior to committing `c823adfe4ee5`): **PASS** (`seed_c == a_c == b_c == c_c == 541d5555177d80ef...`, **892/892** identical fixtures; `build/5h-seed-rotation/fixpoint.log`).
  - `make -C blorp test`: **5,489 `[PASS]`**, 0 fail, 0 leaks (`build/5h-seed-rotation/macos-test.log`).
  - Linux CI (`./scripts/ci c823adfe4ee5`, seed `blorp-seed-5f21337a4db2 (cached)`):
    - `linux-arm64-clang` (`build/ci/20261214-045120-c823adfe4ee5-before-SoBK`): **4,680 `[PASS]`**, 0 fail (`396 s`).
    - `linux-arm64-gcc` (`build/ci/20261214-045856-c823adfe4ee5-before-3nN4`): **4,680 `[PASS]`**, 0 fail (`196 s`). *(Note, Rule 17: the initial parallel 4-container run in `20261214-045120-c823adfe4ee5-before-SoBK` failed solely on a pre-existing timing race in `simulate/nested_console_admission.brp` where reader A's helper finished `"A\n"` before A published its park (`fiber.brp:605`), returning `BLORP_FIBER_STOP_YIELDED` at `scheduler.brp:575` and releasing console admission at `:578` before B ran so B read `"C\n"` ahead of `simulate`'s C; clean re-run passed 4,680/4,680.)*
    - `tsan` (`build/ci/20261214-045120-c823adfe4ee5-before-SoBK`): **97 `[PASS]`**, 0 fail (`248 s`).
    - `bootstrap` (`build/ci/20261214-045120-c823adfe4ee5-before-SoBK`): **44/44 PASS** (`4 s`).
- **Status:** Ready to land on `codex/5h-seed-rotation` / `land/concurrency-5h-final`; unblocks **5i** and **5s**.

**5i. The prelude row,** `concurrent_list: concurrently, ConcurrentList`,
with the migration, README and grammar.
- **Ceilings:** own-source allocations +0.1%, peak heap +0.05% and
  instructions +0.3%; hello world +4%, from 3b's +2.8% for a 70-line module.
- **Tests:** the reservation message.
- **After it:** the driver may run its cases through `concurrently`
  (`NEXT.md`, T4).

#### 5i results (2026-12-13)

Implemented on `codex/5i-prelude-row` (`f05802848`, based on `land/concurrency-5h-final`
`23dcba756` pinning `blorp-seed-5f21337a4db2`):

- **What landed in `f05802848`:**
  - Added `concurrent_list: concurrently, ConcurrentList` to
    `blorp/standard_library/prelude.brp` (alphabetical right after `bool:`) and
    updated `concurrent_list.brp` / `parallel_list.brp` doc comments.
  - Removed all redundant explicit `concurrent_list:` imports across the 8
    `concurrent_list/` e2e fixtures, `test_concurrent_list.brp`,
    `test_first_resources.brp`, `test_constant_evaluation.brp`, and
    `test_fiber_lists.brp`; added zero-import prelude surface coverage
    (`test_prelude_provides_concurrently_and_concurrent_list` + `.length()`
    note) and preserved Choice 9's missing-type-import help test via
    `non_empty_list`.
  - Added local and parameter prelude-reservation tests for `concurrently` in
    `test_binding_diagnostics.brp` (TDD red→green verified before/after editing
    `prelude.brp`).
  - Updated `blorp/README.md` and `blorp/standard_library/README.md`
    (`grammar.ebnf` already described the prelude generically and listed
    `concurrency.fiber_map` / `concurrency.fiber_each`).
  - Reset 6 tight e2e compile-allocation ceilings exceeded by the ~906–919
    prelude allocations (all 6 byte-identical emitted C): `terminal/input`
    `142,905 -> 143,811` (ceiling `143,260 -> 143,820`), `filter_block_strings`
    `75,591 -> 76,497` (`76,312 -> 87,972`), `filter_in_task` `62,161 -> 63,067`
    (`62,531 -> 72,528`), `constant/decoder` `82,182 -> 83,092` (`82,626 -> 95,556`),
    `float32/bits` `62,730 -> 63,640` (`63,399 -> 73,186`), and
    `variants/validate_use` `68,975 -> 69,894` (`69,510 -> 80,379`).
- **Line counts (separate, vs `23dcba756`):**
  - **Production (`blorp/standard_library/*.brp`):** `+7 / -3` (**net `+4`**,
    ceiling `<= +20`).
  - **Tests (`blorp/test/`):** `+113 / -45` (**net `+68`**, ceiling `<= +200`).
  - **Docs (`blorp/README.md`, `blorp/standard_library/README.md`):** `+8 / -11`
    (**net `-3`**).
- **Hello-world & minimal compile cost (`23dcba756` stdlib vs `f05802848` stdlib, `blorp-test` strict + 5-round alternating `/usr/bin/time -l`):**
  - `effects/hello.brp`: allocs `55,338 -> 56,252` (**`+1.65%`**, ceiling `<= +4%`),
    peak `2,237,613 -> 2,275,003` B (`+1.67%`), instructions median of 5
    `97,397,226 -> 98,435,242` (**`+1.07%`**, ceiling `<= +4%`), byte-identical C
    (`ea45f3dde32d9019...`).
  - `return/zero.brp`: allocs `55,011 -> 55,925` (**`+1.66%`**), peak
    `2,234,040 -> 2,271,430` B (`+1.67%`), instructions `96,918,936 -> 97,947,580`
    (`+1.06%`), byte-identical C (`301d3d0f7dd30fcf...`).
- **Official self-compile cost (`blorp/scripts/self-compile-cost 23dcba756 f05802848 --rounds 3 --stage2 --output build/5i-prelude-row/cost`):**
  - Host: Apple Silicon `arm64`, macOS `26.7.1`, Apple clang `21.0.0 (clang-2100.3.34.2)`.
  - **Fixed input (`23dcba756` compiler source):** allocs `17,004,712 -> 17,004,712`
    (**`+0.0000%`**), peak `239,908,502 -> 239,908,502` B (**`+0.0000%`**),
    instructions median of 3 `17,010,639,415 -> 17,009,846,830` (**`-0.0047%`**;
    base `17,018,552,859`, `17,010,639,415`, `17,007,847,639`; candidate
    `17,012,848,705`, `17,009,846,830`, `17,008,525,245`), byte-identical C
    (`541d5555177d80ef`).
  - **Own source (5i ceilings `<= +0.1%` allocs, `<= +0.05%` peak, `<= +0.3%` insns):**
    - Allocations: `17,004,712 -> 17,011,151` (**`+0.0379%`**), 0 leaked.
    - Peak heap: `239,908,501 -> 239,926,507` B (**`+0.0075%`**).
    - Instructions (median of 3): `17,001,471,386 -> 17,012,532,651` (**`+0.0651%`**;
      base `16,996,742,432`, `17,003,539,704`, `17,001,471,386`; candidate
      `17,008,831,514`, `17,014,706,740`, `17,012,532,651`).
  - **Stage 2 (fixed input):** allocs `17,004,712 -> 17,004,712` (**`+0.0000%`**),
    peak `239,908,505 -> 239,908,505` B (**`+0.0000%`**), instructions median of 3
    `17,002,581,575 -> 17,006,387,004` (**`+0.0224%`**; base `17,014,930,359`,
    `16,999,435,988`, `17,002,581,575`; candidate `17,011,804,737`,
    `17,006,387,004`, `17,001,781,711`), byte-identical C (`541d5555177d80ef`).
- **Validation & Reviews:**
  - **macOS (`f05802848`):** `make -C blorp format-check` PASS; `git diff --check`
    PASS; `make -C blorp test` **5,492 `[PASS]`**, 0 fail, 0 leaks
    (`build/5i-prelude-row/macos-test-final.log`); `make -C blorp test-runtime-tsan`
    **97 `[PASS]`**, 0 fail, 0 races (`build/5i-prelude-row/macos-tsan-final.log`).
  - **Linux CI (`./scripts/ci f05802848`, seed `blorp-seed-5f21337a4db2`):**
    - `linux-arm64-clang` (`build/ci/20261214-054522-f05802848724-before-3DXV`): **4,683 `[PASS]`**, 0 fail (`444 s`).
    - `linux-arm64-gcc` (`build/ci/20261214-055335-f05802848724-before-s5MF`): **4,683 `[PASS]`**, 0 fail (`233 s`). *(Initial parallel 3-container run in `3DXV` hit the same pre-existing `simulate_nested_console_admission` timing race noted in 5h; clean re-run passed 4,683/4,683.)*
    - `tsan` (`build/ci/20261214-054522-f05802848724-before-3DXV`): **97 `[PASS]`**, 0 fail (`278 s`).
  - **Reviews:** Two independent pre-commit reviews (code/ceilings + ergonomics/docs)
    both Approved with 0 blockers and 0 should-fixes. **5i is complete and ready
    to land** on `codex/5i-prelude-row` / `land/concurrency-5i-final` (on top of
    `land/concurrency-5h-final`).

**5s. The capture switch** (2026-12-07): step 3 of 5f's "The seed".
- **Tests:** `process.capture` in a library module gets the unknown-label
  error; every `capture` and `output` case passes on the new label.
- **Bite:** the old label kept, which that test catches.

#### 5s results (2026-12-13)

Implemented on `codex/5s-capture-switch` (`c06016ad2`, based on
`land/concurrency-5i-final` `10d0e9944` over `land/concurrency-5h-final`
`23dcba756` pinning `blorp-seed-5f21337a4db2`):

- **What landed in `c06016ad2`:**
  - `blorp/standard_library/process.brp`: switched `native_capture` to 5-param
    `builtin("process.capture_command", Process)` (keeping public
    `process.capture(cmd)` intact), deleted `NO_TIMEOUT` and `timeout_ms`, and
    updated internal defect strings to `"process.capture_command replied..."`.
  - Compiler & runtime cleanup: deleted `ProcessCapture` / `"process.capture"`
    from `syntax.brp` (`SYSTEM_OPERATIONS`: `50 -> 49`), `builtins.brp`, and
    `runtime/system.brp`; collapsed `ProcessCaptureSupport` into
    `ProcessCaptureCommand` and removed the now-unused `lists` parameter from
    `shared_fragment_runtime` (`system.brp`, `emit.brp`, `system_job_suite.brp`);
    removed `blorp_process_capture`, 6-arg `blorp_process_capture_cancellable`,
    `#include <time.h>`, `BLORP_PROCESS_CLOCK`, `blorp_process_now`, and all
    dead `timeout_ms`/`deadline`/`timed_out` code from `runtime/process.brp`;
    cleaned stale comments in `scheduler.brp`, `sigpipe.brp`, and `clock.brp`;
    removed `"\"process.capture\""` from `blorp/grammar.ebnf`.
  - Tests: added `test_removed_capture_label_is_unknown_in_library_module` in
    `test_process_natives.brp` (checking exact message, help, span, and
    `LibraryModule` source); migrated all process native, parser label,
    `BUILTIN_LABEL_HELP`, specialize/lower/own/verify/emit, runtime
    (`process_suite.brp`, `process_child.c` with deterministic cancel-pipe
    probes replacing dead timeout tests), and e2e native-input tests to
    `"process.capture_command"`.
- **Line counts (separate, vs `10d0e9944`):**
  - **Production (`blorp/src/` + `blorp/standard_library/`):** `+33 / -144`
    (**net `-111`**, ceiling `<= -20`).
  - **Tests (`blorp/test/`):** `+229 / -219` (**net `+10`**, ceiling `<= +50`).
  - **Grammar (`blorp/grammar.ebnf`):** `+1 / -1` (**net `0`**).
- **Official self-compile cost (`blorp/scripts/self-compile-cost 10d0e9944 c06016ad2 --fixed-input candidate --rounds 3 --stage2 --output build/5s-capture-switch/cost`):**
  *(Uses `--fixed-input candidate` per `blorp/AGENTS.md` because candidate removes the retired `"process.capture"` label that base's `process.brp` used.)*
  - Host: Apple Silicon `arm64`, macOS `26.7.1`, Apple clang `21.0.0 (clang-2100.3.34.2)`.
  - **Fixed input (candidate source):**
    - Allocations: `17,003,290 -> 17,003,290` (**`+0.0000%`**, ceiling `<= +0.01%`), 0 leaked.
    - Peak heap: `239,809,584 -> 239,808,703` B (**`-0.0004%`**, ceiling `<= +0.01%`).
    - Instructions (median of 3): `17,055,597,201 -> 17,056,710,266` (**`+0.0065%`**, ceiling `±0.15%`; base `17,051,842,705`, `17,055,597,201`, `17,058,926,865`; candidate `17,072,516,548`, `17,054,366,601`, `17,056,710,266`).
    - Emitted C: expected DIFFERENT (`e678e969cf349a52` vs `fb7da751cda8a533` — dead timeout runtime C deleted).
  - **Own source:** allocs `17,011,151 -> 17,003,290` (**`-0.0462%`**), peak
    `239,925,840 -> 239,808,702` B (**`-0.0488%`**), instructions median of 3
    `17,048,615,877 -> 17,037,248,209` (**`-0.0667%`**; base `17,048,615,877`,
    `17,048,280,543`, `17,052,891,734`; candidate `17,031,824,832`,
    `17,037,248,209`, `17,053,072,144`).
  - **Stage 2 (fixed input):** allocs `17,003,290 -> 17,003,290` (**`+0.0000%`**),
    peak `239,808,706 -> 239,808,706` B (**`+0.0000%`**), instructions median of 3
    `17,048,118,706 -> 17,045,042,742` (**`-0.0180%`**; base `17,050,575,961`,
    `17,047,875,170`, `17,048,118,706`; candidate `17,056,873,208`,
    `17,043,659,216`, `17,045,042,742`), **byte-identical C** (`fb7da751cda8a533`).
- **Validation, bite & reviews:**
  - **macOS (`c06016ad2`):** `make -C blorp format-check` PASS; `git diff --check`
    PASS; `make -C blorp test` **5,490 `[PASS]`**, 0 fail, 0 leaks
    (`build/5s-capture-switch/macos-test-final.log`); `make -C blorp test-runtime-tsan`
    **97 `[PASS]`**, 0 fail, 0 races (`build/5s-capture-switch/macos-tsan-final.log`).
  - **Linux CI (`./scripts/ci c06016ad2`, `build/ci/20261214-064057-c06016ad2953-before-77BW`, seed `blorp-seed-5f21337a4db2`):**
    all three before-landing jobs passed on the first run:
    - `linux-arm64-clang`: **4,681 `[PASS]`**, 0 fail (`314 s`).
    - `linux-arm64-gcc`: **4,681 `[PASS]`**, 0 fail (`334 s`).
    - `tsan`: **97 `[PASS]`**, 0 fail (`209 s`).
  - **Bite check:** both pre-implementation TDD and post-implementation
    restoration of `"process.capture"` in `parse.brp` failed
    `test_removed_capture_label_is_unknown_in_library_module`, passing all 7/7
    cases in `test_process_natives.brp` once reverted cleanly.
  - **Reviews:** Two independent pre-commit reviews (code/runtime +
    ergonomics/docs: 0 blockers; 1 should-fix `shared_fragment_runtime` unused
    parameter + nits fixed and re-verified). **5s is complete and ready to
    land** on `codex/5s-capture-switch` / `land/concurrency-5s-final` (on top
    of `land/concurrency-5i-final`).

**5j. Fibers park during pool work,** if spike S1 says continue. Pool work
counts as pending, and choice 5 ends. It interacts with 5d's serial check.
- **Test:** a fiber's map overlaps another fiber's timer.
- **Bite:** the carrier running the work itself.

#### S1 results (2026-12-13)

- **Verdict:** **Continue to 5j.** A fiber can submit top-level pool roots to a
  mutex-protected FIFO root queue in `JOIN_RUNTIME` (`blorp_join_roots_*`),
  park while pool workers pop roots only at top level (empty stack and empty
  deque, preserving Chase-Lev + Wagner-Calder leapfrogging's serial stack
  bound), and wake through `group->finish(group)` on the last piece's
  `memory_order_acq_rel` decrement of `group->remaining`.
- **Prototype & evidence (`build/s1-pool-park/{run_s1.py,s1_probe.c}`, `python3 build/s1-pool-park/run_s1.py`):**
  - Host & provenance: `Darwin 25.6.0 arm64` (macOS 26.7.1), `Apple clang version 21.0.0 (clang-2100.3.34.2)` (macOS-only spike ahead of 5j's Linux CI), extracting the real `memory`, `thread`, `join`, `fiber`, `process`, `clock`, `blocking`, and `scheduler` runtime fragments from `land/concurrency-5s-final` (`bae2b82d1`).
  - Built with `-std=c11 -Wall -Wextra -Werror -pedantic` across ASan/UBSan+strict (`-DBLORP_IDLE_SPINS=0`, `detect_stack_use_after_return=1`), TSan (`-O1 -fsanitize=thread`), and `-O2` (**0 warnings**).
  - All 7 scenarios passed across `BLORP_THREADS = 1, 2, 4, 8` with **0 ASan /
    UBSan errors**, **0 TSan data races**, and **100% identical strict
    allocation counts** (`134 allocs, 134 releases, 0 leaked, 0 bytes`, peak
    `32,768` B at `T = 1, 2, 4, 8`, `build/s1-pool-park/strict-{1,2,4,8}.err`):
    `simulate_serial` (`threads_created = 0`), `timer_overlap` (10 ms timer
    fired in 11–13 ms during 232–1,197 ms `blorp_join_range` at `T = 2, 4, 8`;
    in place at `T = 1`), `concurrent_fiber_joins` (6 fibers running recursive
    `fib(20) = 6765`), `alloc_parity` (`map` + filter-flag pass),
    `mixed_block_pool` (`blorp_scope_start_pool`, ending Choice 5),
    `race_cancel_pool` (`first:` timeout while parked in `BLORP_TASK_WAIT_POOL`,
    safe wait until pool finishes), and `5k_precondition` (`in_place_pool = 1`
    runs pool work synchronously without yielding after uncancelled
    `read_input`).
  - Throughput (`-O2`, 8,192 items × 25,000 steps; off-fiber / on-fiber mean of
    5 rounds after 1 warmup, with on/off wall-time ratio): `T=1`
    `325.61 / 325.80 ms` (`1.00×`), `T=2` `163.17 / 325.87 ms` (`2.00×`), `T=4`
    `92.08 / 122.66 ms` (`1.33×`), `T=8` `54.62 / 60.94 ms` (`1.12×`) —
    `~T/(T-1)` scaling (`8/7 = 1.14×`) while the carrier stays free for fibers;
    off-fiber calls still use all `T` threads, and non-fiber pool programs emit
    zero fiber-root runtime.

#### 5j results (2026-12-14)

Branch `codex/5j-pool-park` (commit `577464bbe`, on top of
`land/concurrency-5s-final` `bae2b82d1`, pinned seed `blorp-seed-5f21337a4db2`).

- **What landed in `577464bbe`:**
  - `blorp/src/common/codegen/runtime/join.brp`: added top-level root hooks
    (`blorp_join_has_roots` / `blorp_join_run_root`, checked under
    `blorp_join_mutex` in `blorp_join_sleep` and at top level of
    `blorp_join_worker`), `JOIN_NO_ROOTS` zero-cost stubs for non-fiber pool
    programs, `JOIN_FIBER_ROOTS` (`blorp_join_group`, `blorp_join_root`,
    `blorp_join_can_offload`, `blorp_join_submit_roots`), `FIBER_JOIN_ENTRY`,
    `JOIN_RANGE_FIBER_HELPER`, `FIBER_RANGE_ENTRY` (1 root for `count < 2`,
    2 half-range roots otherwise), and `join_runtime` / `join_range_runtime`
    composition functions.
  - `blorp/src/common/codegen/runtime/scheduler.brp`: added
    `BLORP_TASK_WAIT_POOL` (ignored by `blorp_task_cancel_wait` so pure pool
    work runs safely to completion), `BLORP_TURN_POOL` (inline behind started
    fibers at `BLORP_THREADS=1` / `simulate` clearing `blorp_task_running`, or
    offloaded completion routed through `blorp_inbox` decrementing
    `scheduler->jobs`), `in_place_pool` set in
    `blorp_task_release_console_admission` when `self->scope->race != NULL &&
    !self->cancelled` (enforcing 5k's yield-free post-`read_input` precondition),
    shared `blorp_inbox_push`, and gated `SCHEDULER_POOL_RUNTIME`
    (`blorp_task_pool_mode`, `blorp_task_park_pool`, `blorp_scope_start_pool`);
    deleted Choice 5's `blorp_scope_run_started`.
  - `blorp/src/common/codegen/emit/emit.brp`: set `requirements.thread_pool`
    for `BlockFiberJob` whenever `block.beside.is_some()` (both `OnePureCall`
    and `JoinedPureCall`), added `struct blorp_pool_task pool_beside;` to
    mixed-block frames, replaced `blorp_scope_run_started` + direct beside calls
    with `blorp_scope_start_pool`, and gated `join_runtime`/`join_range_runtime`
    and `SCHEDULER_POOL_RUNTIME` on `requirements.fibers` and
    `requirements.thread_pool`.
  - `blorp/README.md`: updated fiber/pool/mixed-block/`first:`/Limits sections
    for 5j behavior and pool startup conditions.
  - Tests: updated `pool_suite.brp`, `exit_test.c`, `scheduler_suite.brp`, and
    `scheduler_test.c` (`started_first` at `BLORP_THREADS=1`,
    `inbox_before_beside` via `blorp_scope_start_pool`, `pool_fiber_overlap`
    covering `count=8`/`count=1` range, `blorp_join`, `OnePureCall` &
    `JoinedPureCall` mixed blocks, 2 concurrent fibers = 128 strict allocs, and
    outer `pool_beside` completing during nested `simulate`; `pool_fiber_simulate`
    and `pool_fiber_one_thread` verifying `blorp_join_threads == 1`, `OnePureCall`,
    ordered `JoinedPureCall`, and 64 strict allocs; deterministic
    `pool_fiber_cancel_and_5k` verifying cancel while parked in
    `BLORP_TASK_WAIT_POOL` and 5k `in_place_pool` on carrier for both
    `blorp_join_range` and `blorp_join`); added runtime-bridge selection test in
    `test_runtime_requirements.brp`; added self-calibrating e2e fixture
    `jobs/pool_map_overlaps_timer.brp` (`jobs.brp`, ceiling `123,550` from
    `107,434` measured allocs, testing `BLORP_THREADS=4` `True True True True`
    and `BLORP_THREADS=1` `False False True True`, 3/3 strict allocs each).
- **Line counts & routine coordinator ceiling corrections (`577464bbe` vs `bae2b82d1`):**
  - **Production:** `+230` net (`+314/-84`: `join.brp` `+163`, `scheduler.brp`
    `+73`, `emit.brp` `-6`). Routine coordinator ceiling correction from `+200`
    sketch estimate to **`+240`** (growth audit endorsed by both reviews:
    `+22` lines for 5k's post-`read_input` `BLORP_POOL_SERIAL` precondition
    added after the 5j sketch, zero-cost `JOIN_NO_ROOTS`/`SCHEDULER_POOL_RUNTIME`
    isolation, and review "Why" comments).
  - **Tests:** `+459` net (`+524/-65`: `+446/-65` across 6 edited test files +
    `78` lines in new `jobs/pool_map_overlaps_timer.brp`). Routine coordinator
    ceiling correction from `+400` to **`+470`** for review-requested
    deterministic handshakes and direct-C edge cases (`count == 1`, 2 concurrent
    fibers, nested `simulate` routing, ordered `OnePureCall`/`JoinedPureCall`
    serial checks, 5k `blorp_join` + `blorp_join_range` carrier check, and
    fibers-only emit bridge test).
  - **Docs:** `+10` net (`+24/-14` in `blorp/README.md`, excluding
    `FIBERS_PLAN.md` and `NEXT.md`).
- **Official self-compile cost (`blorp/scripts/self-compile-cost land/concurrency-5s-final 577464bbe --rounds 3 --stage2 --output build/5j-pool-park/cost`):**
  - Host: `Darwin 25.6.0 arm64` (macOS 26.7.1), `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
  - **Fixed input (`bae2b82d1` compiler source):**
    - Allocations: `17,003,290 -> 17,003,290` (**`+0.0000%`**, 0 leaked, ceiling `<= +0.01%`).
    - Peak heap: `239,808,028 -> 239,808,028` B (**`+0.0000%`**, ceiling `<= +0.01%`).
    - Instructions (median of 3): `17,042,977,017 -> 17,046,533,804` (**`+0.0209%`**, ceiling `±0.15%`; base `17,057,611,928`, `17,040,685,766`, `17,042,977,017`; candidate `17,046,533,804`, `17,048,220,606`, `17,044,608,298`).
    - Fixed-input C: **byte-identical** (`fb7da751cda8a533`).
  - **Own source:** allocs `17,003,290 -> 17,006,658` (`+0.0198%`), peak
    `239,808,027 -> 239,923,196` B (`+0.0480%`), instructions median of 3
    `17,033,962,397 -> 17,036,535,914` (`+0.0151%`; base `17,029,462,716`,
    `17,038,872,103`, `17,033,962,397`; candidate `17,032,641,672`,
    `17,036,535,914`, `17,044,320,426`).
  - **Stage 2 (fixed input):** allocs `17,003,290 -> 17,003,290` (**`+0.0000%`**),
    peak `239,808,031 -> 239,808,031` B (**`+0.0000%`**), instructions median
    of 3 `17,042,598,974 -> 17,037,710,385` (**`-0.0287%`**; base
    `17,058,610,850`, `17,037,490,347`, `17,042,598,974`; candidate
    `17,048,650,160`, `17,037,710,385`, `17,037,228,502`), **byte-identical C**
    (`fb7da751cda8a533`).
- **Validation, bite & reviews:**
  - **macOS (`577464bbe`):** `make -C blorp format-check` PASS; `git diff --check`
    PASS; `make -C blorp test` **5,496 `[PASS]`**, 0 fail, 0 leaks
    (`build/5j-pool-park/macos-test-final.log`); `make -C blorp test-runtime-tsan`
    **101 `[PASS]`**, 0 fail, 0 races (`build/5j-pool-park/macos-tsan-final.log`).
  - **Linux CI (`./scripts/ci 577464bbe`, `build/ci/20261214-083639-577464bbee51-before-dwlp`, seed `blorp-seed-5f21337a4db2`):**
    all three before-landing jobs passed on the first run:
    - `linux-arm64-clang`: **4,687 `[PASS]`**, 0 fail (`297 s`).
    - `linux-arm64-gcc`: **4,687 `[PASS]`**, 0 fail (`311 s`).
    - `tsan`: **101 `[PASS]`**, 0 fail (`207 s`).
  - **Bite check:** both pre-implementation TDD
    (`build/5j-pool-park/tdd_before.c`) and disabling pool parking + offload on
    `build/5j-pool-park/pool_map_v2.c` (`build/5j-pool-park/bite_v2.c`: forcing
    `blorp_task_pool_mode()` to return `BLORP_POOL_SERIAL` and forcing
    `blorp_scope_start_pool` onto its inline path via `if(0&&...)`, simulating
    the carrier running the work itself) flipped `jobs/pool_map_overlaps_timer`
    at `BLORP_THREADS=4` from `True True True True` to `False False True True`.
  - **Reviews:** Two independent pre-commit reviews (concurrency soundness/codegen
    + ergonomics/tests/docs: 0 blockers; all should-fixes & nits applied and
    re-verified across macOS and Linux CI). **5j is complete and ready to land**
    on `codex/5j-pool-park` / `land/concurrency-5j-final` (on top of
    `land/concurrency-5s-final`), completing all planned sub-landings of landing 5.

**5k. A `first:` branch on a lent resource,** from LD4 (a) of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md), which Keith accepted
on 2026-12-02. A branch may be one call on a lent resource, as a channel
branch is one operation. The concurrency plan's decision 6 ("no resources
in concurrent tasks") stays for every other task. Today the `Key` branch
below is refused with "terminal is a resource, so a concurrent task cannot
use it":

```blorp
import:
    first: First
    terminal: Terminal, TerminalInput, read_input
    time: milliseconds, seconds


func next_key(terminal: Terminal) -> First[TerminalInput]:
    first:
        timeout(milliseconds(250))
        terminal.read_input(seconds(60))    -- one call on a lent resource
```

Changed 2026-12-07: the import names decision 11's recommended home. Under
permissions the lent read needs none (Policy 1) and the deadline needs
`Clock`, so `next_key` carries `Clock`, and a caller in `main` writes
`allow Terminal, Clock:`, `Terminal` for the scope that lends the
terminal.

- **Review first.** Before code, a short addendum here, reviewed for
  soundness against what decision 6 protects. It must show that the lender
  outlives the call, since `first:` ends and joins its losing branches
  before it returns. It must show that two branches cannot use one
  resource at once, or that console admission orders them. And it must show
  that a losing call consumes and produces nothing: `read_input`'s losing
  wait already consumes nothing ("Cancelling natives" in the concurrency
  plan). Since TU-E0 (`e4d3b98d9`) that includes a pending `Resumed` or
  `Resized`, which atomic flags hold, so a losing wait must leave both set.
  A call whose loss would leave an effect, such as a write, stays refused,
  with a message that says why.
- **Tests:** a key beside a timeout, each winning; two branches on one
  terminal; a refused write branch, and a refused branch of two calls, each
  with exact message, help and span.
- **Bites:** the losing read consuming a key, or a pending `Resized`; the
  rule admitting a second call.
- **Not in landing 5:** LD4 (a)'s other half, a library fan-out that opens
  each accepted connection in its own fiber under a bound, waits for
  networking.

#### 5k Soundness Addendum (2026-12-13, Revision 2 — approved by soundness & ergonomics reviews)

This addendum specifies the static and runtime rules for 5k and proves them
against every guarantee that concurrency decision 6 ("no resources in concurrent
tasks") protects.

**1. Exact designation by path (no body inference, no user marker).**
Following Decision 11 (`first_home`) and `NETWORKING_PLAN.md` §4 (`:649-654`),
`load.brp` designates standard-library modules by exact normalized library-root
path into `ParsedAssembly` (`assemble.brp`) **only when `home.role == LibraryModule`**
(so compiling `terminal.brp` or `keys.brp` directly as a user root module is not
an error, and user lookalike `./terminal.brp` or `./keys.brp` modules never
qualify). `check` resolves the exact `FunctionId`s by filtering
`inventory_functions()` on `row.role == FreeFunctionBody`,
`row.declaration.module == home`, `row.declaration.visibility == Public`, and
exact `row.declaration.function_name.id`:
- `terminal.read_input` (`standard_library/terminal.brp`)
- `keys.read_events` (`standard_library/keys.brp`, designed as a single-read
  pure-decoder wrapper for 5k in `TUI_PLAN.md:130-144`)

Because direct calls (`read_input(t, d)`), UFCS calls (`t.read_input(d)`),
and module-aliased calls (`import: terminal as term` → `term.read_input(t, d)`)
all resolve to the same `UserFunction(id, _)` target in `check`, the rule is
invariant to call syntax. No syntax marker is exposed to users or library
authors, and `check` infers nothing from arbitrary function bodies. Every other
resource operation stays refused, including `files/write.write_all`,
`files/read.read_chunk`, `network/tcp.receive`, `send`, `finish_sending`,
`discard_input`, `local_port`, `packages/audio` operations, and all
user-defined functions taking a resource.
*(Extension bar for N3: `network/tcp.brp:serve` is not on `main` yet; when N3
adds it under NW4(a), N3 plugs `network/tcp.brp` into the same designation
table alongside mutual-exclusion enforcement for `Listener`, since `serve` is
not serialized by console admission.)*

**2. Static admission rule (in `check/resource_scopes.brp`, `RaceTasks` only).**
Decision 6 stays unchanged for every non-`first:` task (`concurrent:` blocks
and `concurrently` callbacks). Inside `admit_call`, `RaceTasks` uses a
dedicated `admit_race_task` helper (leaving `admit_closure` untouched for
`WrittenLambda`, so an outer `WrittenLambda` that wraps a `first:` using a
captured resource still returns `Ok(True)` and stays `scoped`). `admit_race_task`
walks **both `lambda.statements` and `lambda.body`** (because `bodies.brp`'s
`normalize_void_body` moves `Void`-returning branch expressions into
`lambda.statements` before `admit_resource_body` runs) and walks `If`/`Match`
arm statements and `PermissionScope`/`ScopedStatements` transparently.

Inside a `first:` branch (`RaceTasks`), conditions are checked in strict
precedence order:
1. **No `scoped` callable capture:** `captures.index_of(True)` is checked
   independently of resource captures and rejected with `TaskScopedCallable`
   (matching `concurrent:`).
   *(Fast path: if the branch captures no resource under `admission.viewed`,
   `admit_lambda` runs unchanged with zero overhead on non-resource races.)*
2. **Direct call-argument use only:** every captured resource (under
   `admission.viewed`) appears *only* as a direct
   `ValueOperand(ReadCapture(id))` of a call expression—never in a
   list/record/tuple construction, local binding (`t = terminal`), `match`
   scrutinee, bare return, nested `WrittenLambda` capture, or nested
   `concurrent:`/`first:` capture. Violations report `TaskResource` at the
   offending `ReadCapture`'s `value.span`.
3. **Designated callee on every resource call (checked before loop/count):**
   every call receiving a captured resource targets a designated race-safe
   `UserFunction` (`terminal.read_input` or `keys.read_events`).
4. **No loops around a resource call, and at most one resource call:**
   - *(4a, loop check)* No call receiving a captured resource may appear inside
     a `RunWhile` (condition or body) or `RunFor` body (a `RunFor` iterable
     evaluates once before the loop and is not inside the loop). Pure loops
     that do not touch a captured resource remain allowed.
   - *(4b, single-call check)* Counting all call sites across the entire branch
     AST (including across `if`/`match` arms and arm statements), at most one
     call may receive a resource argument.
5. **Pure surrounding evaluation:** every call or block in the branch outside
   that single designated call—all of its other arguments and every enclosing
   wrapper (e.g. `Key(terminal.read_input(seconds(60)))`, pure operators like
   `+`/`==`/`to_string`, record/tuple literals, pure helpers, pure `if`/`match`
   over the result, `allow` blocks)—must be **pure**, matching
   `check_debug_log_target` (`expressions.brp:5607-5671`):
   - `UserFunction(id, _)`: allowed iff `accepted.signature.purity == Pure`.
     *(Note: `debug.log` is `Pure`, cannot yield, and only writes stderr in
     debug builds.)*
   - `TraitMethod(method)`: allowed iff `method_id_contract(..., traits)` has
     `purity == Pure` (`trait_table` from `bodies.brp:4867` is threaded into
     `admit_resource_body`).
   - `CallableParameter(param)` / `ValueCall(callee)`: allowed iff the callable
     type is not `CallableType(Impure, _, _)` (with `callee` also walked).
   - `RuntimeFunction(op)`: allowed iff
     `op.runtime_effect().effect_purity() == Pure` and `op` is not a pool-work
     operation (`ConcurrencyParallelMap` / `ConcurrencyParallelFilter`).
   - `RunTask(_)` / `JoinTasks(_, _)` / `StartFibers(_)` / `RaceTasks(_)`:
     always refused in a lent-resource `first:` branch (no nested `concurrent:`
     or `first:` blocks).
6. **Standard lambda scope checks still hold:** `admit_lambda` continues to
   enforce `ResourceResult` (no returning a resource), `ResourceStorage`,
   `ResourceInferredType`, and no returning of `scoped` callables.

*Trait-default second walk (`admission.lent_self`):* `admit_race_task` applies
the exact same six conditions under `admission.lent_self = Some(lent)` using
`admission.viewed`. Thus a trait default whose `first:` captures only a concrete
`Terminal` (not `self`) passes Walk 1 and still passes Walk 2 when inherited by
another resource (`Reader`), avoiding an `UnlentRejection` compiler fault.
Whenever a branch that passed Walk 1 (`lent_self == None`) fails Conditions
2–5 in Walk 2 (`lent_self == Some(lent)`), `Self` (`lent.resource_type`) is
necessarily the newly lent resource causing the failure, so `admit_race_task`
returns `MisusedResource(lent.resource_type, ResourceTaskCapture)` at the
offending span, which `as_lent_default` cleanly wraps in `InheritedDefault`.

**3. Soundness proof against decision 6's three obligations (plus runtime fixes).**
- **Lender outlives every branch:** Every resource originates from a `with_*`
  scope (`with_raw_mode`, `with_alternate_screen`, `with_screen_modes`) that
  lends it to a `scoped` callback and tears down (`native_leave`) only after
  that callback returns. `resource_scopes.brp` prevents resources and `scoped`
  callables from escaping that callback. `first:` is synchronous: `blorp_race_wait`
  cancels all losing branches and joins every branch fiber before `first:`
  returns, and Blorp has no `detach` or unwinding. Therefore every branch
  finishes before its enclosing function/lambda can return to the lender.
- **No unsynchronized concurrent access to one resource (and `simulate` fix):**
  Both `terminal.read_input` and `keys.read_events` invoke `TerminalReadInput`
  (`ConsoleUser(TerminalRead)`), which is serialized by process-wide console
  admission (`blorp_admission`, `scheduler.brp`) and holds admission across
  `BLORP_TASK_WAIT_INPUT_FINISH` until `blorp_terminal_read_input_discard`
  finishes (`native_jobs.brp`, 5f). Two `first:` branches on the same
  `Terminal` (or a `first:` branch racing alongside another task's `read_line`,
  `read_exact`, or `terminal.run`) are strictly ordered one at a time and never
  race on `blorp_console_input` or the console line lock.
  - *Required runtime fix (nested `simulate` + `BLORP_TASK_WAIT_INPUT_FINISH`):*
    `blorp_root_wait` (`scheduler.brp:865`) and `blorp_admission_job_done`
    (`scheduler.brp:437-441`) must **not** defer a `BLORP_TASK_WAIT_INPUT_FINISH`
    holder into `deferred_holder` / clear `blorp_admission.holder`: uncommitted
    stdin bytes live on the outer fiber's stack until its discard check runs,
    so allowing a nested `simulate` to take console admission in between would
    read later bytes ahead of the outer discard and reorder stdin. Keeping
    `blorp_admission.holder = task` lets nested `simulate` without console I/O
    run normally, while nested `simulate` attempting real stdin I/O against
    uncommitted outer `read_input` bytes triggers the scheduler's deadlock
    diagnostic cleanly (`holder_in_flight == 0`) instead of reordering stdin.
- **A losing call consumes and produces nothing (and pre-cancelled `read_input` fix):**
  - *Required runtime fix (cancelled `read_input` must not submit a helper):*
    Unlike `read_line` (which delivers an already-buffered line on cancel by
    decision 6), `read_input` never delivers input when cancelled, and its
    helper calls `blorp_console_flush_stream(stdout)` (`console.brp:372`)
    before checking `cancel` (`console.brp:379`). Therefore:
    1. `blorp_task_run_console_input` (`scheduler.brp:794-798`) must match
       `blorp_task_run_console_launch`: when `self->cancelled`, unconditionally
       yield and return `BLORP_BLOCKING_CANCELLED` without taking admission or
       submitting a helper.
    2. `blorp_task_run_console_job` (`scheduler.brp:768`) must guard
       `(admission == BLORP_TASK_WAIT_LAUNCH_ADMISSION || wait_kind == BLORP_TASK_WAIT_INPUT_JOB) && self->cancelled`
       so a `read_input` handed admission in the same pass as cancellation
       passes admission on without submitting a helper.
  - *Cancelled before helper runs* (pre-cancelled, admission-cancelled, or
    withdrawn from the blocking pool): `blorp_task_run_console_input` returns
    `BLORP_BLOCKING_CANCELLED` -> `NothingYet` without flushing stdout, reading
    stdin, draining the wake pipe, or touching `resumed_pending` /
    `resized_pending`.
  - *Cancelled while waiting (`poll`):* `blorp_terminal_read_input_cancellable`
    (`runtime/console.brp:379-390`) checks `blorp_console_cancelled(cancel)` at
    the top of its loop before draining wake or exchanging `resumed_pending` /
    `resized_pending`, and breaks on `BLORP_READINESS_CANCELLED` before calling
    `blorp_console_fill`.
  - *Completed just before cancellation arrived:* `blorp_terminal_read_input_discard`
    (`runtime/console.brp:412-431`) runs on the carrier while console admission
    is still held: `Typed` bytes are prepended back into
    `blorp_console_input.pending` via `blorp_console_give_back` (`memmove`) plus
    `blorp_terminal_wake()`; `Resumed` calls `blorp_terminal_mark_resumed()`
    (`resumed_pending = 1` + wake); `Resized` calls `blorp_terminal_mark_resized()`
    (`resized_pending = 1` + wake); EOF persists on stdin; and `*reply` becomes
    `NothingYet`. Flushing already-buffered `stdout` (`console.brp:372`) on an
    active uncancelled `read_input` emits no new data and consumes no input. If
    both `Resumed` and `Resized` were pending together (`console.brp:381-383`),
    `Resumed` supersedes `Resized` and is restored on discard (and `Resumed`
    already requires full redraw and size refresh).
  - *`keys.read_events`:* evaluates pure `read_deadline`, makes one
    `terminal.read_input` call, and runs pure `decode` on immutable value
    `KeyDecoder`; on loss the caller retains its original `decoder` untouched.
  - *No post-return yield window (and 5j precondition):* Because surrounding
    expressions are pure (Condition 5) and `RunTask`/`JoinTasks`/pool-work ops
    are excluded, once the designated call returns uncancelled on the single
    cooperative carrier, zero yield points occur before `blorp_race_claim`
    claims the race. Thus a branch cannot receive real input uncancelled, yield,
    and subsequently lose the race without discarding. *(5j precondition: if 5j
    later lets pure `parallel.map` / `parallel.filter` park on a fiber, 5j must
    keep pure wrappers called inside a `first:` branch yield-free after a
    designated resource call—for example by running pool work in place once a
    race branch has completed a designated call, or disallowing pool parking on
    such calls.)*
  - *Known runtime boundaries (unchanged from 5f):* (a) an active uncancelled
    `read_input` under `with_raw_mode` whose `stdout` is a full pipe still
    blocks in `fflush(stdout)` (`console.brp:372`) until drained (fixed for
    cancelled branches above); (b) in `first: terminal.read_input(...); console.read_line()`,
    `read_line` itself still drops an already-buffered line on loss by
    pre-existing decision 6.
  - *Why other current resources stay refused:* `files/write.write_all`,
    `network/tcp.send`, `finish_sending`, `discard_input`, and `audio` mutators
    leave irreversible side effects on loss; `files/read.read_chunk` and
    `network/tcp.receive` lack a loss-free discard/pushback path (a losing
    branch can consume bytes from `read(2)`/`recv(2)` and drop them) and lack
    per-handle admission serialization; user resource functions have arbitrary
    bodies.

**4. Diagnostics for refused `first:` resource branches (matching `render.brp:2911-3022`).**
Non-call resource misuse in `first:` (e.g. `[writer].length()`, `t = terminal`,
or returning a resource from an impure branch) and all resource captures in
`concurrent:` keep the existing `TaskResource` message (`<name> is a resource,
so a concurrent task cannot use it`), with Condition 2 pointing at the
offending `ReadCapture`'s `value.span`. Call-shaped refusals in `first:` use
bare `first:`, bare `<name>`, backticked `` `<callee>` `` (via existing
`errors.ImpureCallee` / `callee_label`, producing `Trait.method` for trait
methods), and bare `terminal.read_input` / `keys.read_events` in help text,
each pointing at `call.span`:
- *Non-designated call on a resource* (e.g. `writer.write_all(bytes)`):
  - message (named): `` `<callee>` on resource <name> cannot run in a first: branch ``
  - message (indirect): `a call on resource <name> cannot run in a first: branch`
  - help: `only terminal.read_input and keys.read_events can be cancelled without losing input or leaving an effect; call one of them directly in first:, or use <name> before or after first:`
- *Resource call inside a loop in a `first:` branch* (`while` condition/body or `for` body):
  - message: `a call on a lent resource cannot run inside a loop in a first: branch`
  - help: `put the first: block inside the loop, or run the loop after first:`
- *Second resource call in one `first:` branch* (span at second call):
  - message: `a first: branch can contain at most one call on a lent resource`
  - help: `choose arguments or branch before first:, put an independent call in its own branch, or run the second call after first:`
- *Other impure call or block alongside a lent-resource call in `first:`* (span at extra impure call/block):
  - message (named `UserFunction` / `TraitMethod`): `` `<callee>` is impure, so it cannot run alongside a lent-resource call in first: ``
    - help: `mark it pure if it has no side effects, or run it after first: so losing the race cannot lose input or leave an effect`
  - message (indirect callable / impure runtime / nested `concurrent:` or `first:`): `a first: branch using a lent resource cannot run other impure work`
    - help: `keep expressions around the resource call pure so losing the race cannot lose input or leave an effect, or run the other work after first:`

**5. Compiler, codegen, and runtime scope + budgets.**
- **Frontend (`load` / `assemble` / `check`):** `load.brp`, `assemble.brp`,
  `check.brp`, `bodies.brp`, `errors.brp`, `resource_scopes.brp`, `render.brp`.
- **Codegen (`emit.brp:732-736`):** `resource union Terminal: private Held(Void)`
  (`standard_library/terminal.brp:246-247`) is `StoredAsPayload` and erases to
  `VoidType`. When a `first:` branch captures only `terminal` (like the
  flagship `next_key(terminal: Terminal)` example above), `prepare_capture_record`
  builds `CaptureEnvironment([VoidType])`, which `sealed_record_layout`
  (`specialize.brp:3369-3373`) seals as `ValueFields([VoidType])`. Today
  `append_record` (`emit.brp:732-736`) emits the dummy `uint8_t blorp_rf_N_unit;`
  only for `InlineFields` and skips `ValueFields`, emitting ISO C11 invalid
  `struct blorp_r_N{};` / `((struct blorp_r_N){0})` under `-Wpedantic -Werror`.
  Handling `InlineFields(fields) | ValueFields(fields):` identically in
  `append_record` fixes empty capture structs (matching `emit.brp:1548, 1582,
  2315, 6249`) without changing fixed-input compiler C.
- **Runtime (`runtime/scheduler.brp`):** the two targeted fixes from §3 above
  (`blorp_task_run_console_input` / `BLORP_TASK_WAIT_INPUT_JOB` cancellation
  and keeping `BLORP_TASK_WAIT_INPUT_FINISH` out of `deferred_holder`).
- `specialize`, `lower`, `own`, `verify`, and `evaluate` require zero changes.
  Fixed-input compiler C remains byte-identical (the compiler itself has no
  fibers and no all-`Void` `ValueFields` record).
- **Pre-implementation ceilings & coordinator budget correction (2026-12-13):**
  - Fixed-input self-compile cost (`ac9cef185..HEAD`): allocs/peak `<= +0.01%`,
    retired instructions `±0.15%`, byte-identical stage-1 & stage-2 C.
  - Production line count: sketch estimate `<= +400` -> corrected by
    coordinator after growth audit to `<= +650` net lines (actual `+621`:
    `resource_scopes.brp` `+397`, `assemble.brp` `+65`, `render.brp` `+54`,
    `check.brp` `+38`, `load.brp` `+29`, `expressions.brp` `+20`, `errors.brp`
    `+8`, `bodies.brp` `+5`, `names.brp` `+5`, `scheduler.brp` `+2`, `emit.brp`
    `-2`). Reason: the uncompiled sketch underestimated canonical
    `blorp format` multi-line wrapping of Revision 2's full 5-rank precedence
    walker across all statements/expressions/match bodies, `LentSelf` Walk-2
    handling, path-designation plumbing, shared `call_target_purity`, and 6
    diagnostic templates; independent code review confirmed the scope is
    clean and justified after extracting `checked_lambda_row` and
    `optional_library_module_id`.
  - Test line count: sketch estimate `<= +900` -> corrected by coordinator
    after review to `<= +1,700` net lines (actual `+1,627`: `test_first_resources.brp`
    `+965`, `pty_peer.c` `+232`, `terminal_first.brp` `+190`, `scheduler_test.c`
    `+112`, `jobs.brp` `+101`, `scheduler_suite.brp` `+23`, plus 3 arity lines
    and 1 `driver.brp` registration line).
    Reason: full exact message/help/span assertions across all §6 checker cases
    (including review-requested refused `First[Void]`, post-call impure work,
    and all adjacent precedence boundaries), direct-C scheduler tests, and the
    portable POSIX PTY harness with signal-safe cleanup.

**6. Test and documentation plan.**
- **Checker unit tests:**
  - Admitted shapes: `terminal.read_input` (direct, UFCS, module-aliased) and
    `keys.read_events` with `timeout(...)`; pure arithmetic/comparison
    `TraitMethod` args (`+`, `seconds`), pure helper & `match` wrapper around
    result, `Void`-returning branch (`normalize_void_body`), `allow` scope
    wrapping the call, pure `for` loop transforming decoded events, outer
    `WrittenLambda` capturing `terminal` around `first:` staying `scoped`, and
    trait default whose `first:` captures concrete `Terminal` (not `self`)
    inherited by `Reader`.
  - Refused shapes (exact message, help, and span): non-designated resource
    call (`writer.write_all`, `reader.read_chunk`, user function, trait method,
    indirect callable); resource call inside `while` condition/body and `for`
    body; second resource call (sequential and across `if`/`match` arms);
    extra impure `UserFunction`, impure `TraitMethod`, indirect impure
    callable, and nested `concurrent:`/`first:`; non-call resource use
    (`[writer].length()`, `t = terminal`, nested lambda capturing `terminal`);
    precedence (e.g. `(print("hi"), writer.write_all(bytes))` reports
    non-designated call first, and `pair(writer.write_all(a), writer.write_all(b))`
    reports non-designated call before second-call); `scoped` callable capture alongside `terminal`;
    lookalike `./terminal.brp` / `./keys.brp`; trait default capturing `self`
    alongside `terminal` inherited by `Reader` (`InheritedDefault`, never
    `UnlentRejection`); `concurrent:` / `concurrently` still refusing
    `terminal.read_input`.
- **Direct-C runtime tests (`scheduler_test.c`):**
  - Pre-cancelled `blorp_task_run_console_input` with free admission yields and
    returns `BLORP_BLOCKING_CANCELLED` without running helper.
  - `blorp_task_run_console_input` handed admission in the same pass as
    cancellation passes admission to a waiting user without running helper.
  - Outer `BLORP_TASK_WAIT_INPUT_FINISH` holder stays `blorp_admission.holder`
    across nested `simulate` without console I/O, and nested `simulate`
    attempting console I/O triggers the deadlock check cleanly.
- **PTY E2E tests (portable POSIX `posix_openpt` + `TIOCSWINSZ`):**
  - Flagship `next_key(terminal: Terminal)` compiles under `-std=c11 -Wpedantic -Werror`
    and runs: key wins before timeout, and timeout wins before key.
  - Two `first:` branches reading the same `Terminal` (serialized by console
    admission; losing branch leaves subsequent key intact).
  - Losing `terminal.read_input` preserves a typed key, a pending `Resized`
    (`SIGWINCH`), and a pending `Resumed` (`SIGCONT`), verified by a following
    read.
  - `keys.read_events` winning and losing a race (preserving input and
    `KeyDecoder` state on loss).
- **Bite verification (run & revert before commit):** losing read consuming a
  key or pending `Resized`; rule admitting a second resource call.
- **Documentation updates:** `blorp/README.md`, `blorp/grammar.ebnf`,
  `blorp/standard_library/terminal.brp`, `blorp/standard_library/keys.brp`, and
  `blorp/standard_library/README.md`.

#### 5k results (2026-12-13)

Implemented on `codex/5k-lent-resource-first` (`d21e5b279`, based on `main`
`ac9cef185`) following the approved Revision 2 addendum above:

- **What landed in `d21e5b279`:**
  - Exact library-root path designation for `standard_library/terminal.brp` and
    `standard_library/keys.brp` (`home.role == LibraryModule` only) in
    `load.brp` / `assemble.brp`, resolving public free `FunctionId`s
    (`terminal.read_input`, `keys.read_events`) in `check.brp`.
  - Dedicated `admit_race_task` and single-walk 5-rank precedence scanner in
    `resource_scopes.brp` (sharing `call_target_purity` with `debug.log` in
    `expressions.brp`, keeping `admit_closure` untouched for `WrittenLambda`
    and `concurrent:`, enforcing Conditions 1–6 across `lambda.statements` +
    `lambda.body` + `PermissionScope`/`ScopedStatements` + `RunWhile`/`RunFor`,
    and converting Walk-2 `LentSelf` violations to `InheritedDefault` without
    `UnlentRejection`), plus all four new `ConcurrencyError` diagnostics in
    `errors.brp` / `render.brp`.
  - Codegen C11 fix in `emit.brp` (`InlineFields(fields) | ValueFields(fields):`
    padding all-`VoidType` capture records with `uint8_t blorp_rf_N_unit;`).
  - Runtime scheduler fixes in `scheduler.brp` (cancelled `read_input` yields
    without flushing stdout or submitting a helper, passes admission on if
    handed in the same pass, and keeps `BLORP_TASK_WAIT_INPUT_FINISH` out of
    `deferred_holder` across nested `simulate`).
  - Docs updated across `blorp/README.md`, `blorp/grammar.ebnf`,
    `blorp/standard_library/README.md`, `blorp/standard_library/terminal.brp`,
    and `blorp/standard_library/keys.brp`.
- **Line counts (separate, vs `ac9cef185`):**
  - **Production (`blorp/src/`):** `+723 / -102` (**net `+621`** across 11
    files; within coordinator-corrected ceiling `<= +650` after growth audit).
  - **Tests (`blorp/test/`):** `+1,628 / -1` (**net `+1,627`** across 7
    modified + 3 new files: `test_first_resources.brp`, `terminal_first.brp`,
    `pty_peer.c`; within coordinator-corrected ceiling `<= +1,700`).
  - **Docs (excl. `FIBERS_PLAN.md`):** `+48 / -15` (**net `+33`**, 5 files).
- **Official self-compile cost (`blorp/scripts/self-compile-cost ac9cef185 d21e5b279 --rounds 3 --stage2 --output build/5k-lent-resource-first/cost`):**
  - Host: Apple Silicon `arm64`, macOS `26.7.1`, Apple clang `21.0.0 (clang-2100.3.34.2)`.
  - **Fixed input (`ac9cef185` compiler source):**
    - Allocations: `16,905,461 -> 16,906,115` (**`+0.0039%`**, ceiling `<= +0.01%`), 0 leaked.
    - Peak heap: `238,978,516 -> 238,978,548` B (**`+0.0000%`**, ceiling `<= +0.01%`).
    - Retired instructions (median of 3): `16,923,917,572 -> 16,920,529,316` (**`-0.0200%`**, ceiling `±0.15%`; base samples `16,923,917,572`, `16,923,412,431`, `16,933,105,123`; candidate samples `16,920,529,316`, `16,919,227,776`, `16,939,333,277`).
    - Emitted C: **byte-identical** (`d45c5b0dfdd8e471` == `d45c5b0dfdd8e471`).
  - **Own source:** allocations `16,905,461 -> 17,004,712` (`+0.5871%`), peak
    `238,978,515 -> 239,909,174` B (`+0.3894%`), instructions median of 3
    `16,918,596,168 -> 17,053,940,318` (`+0.8000%`; base `16,937,667,949`,
    `16,914,031,472`, `16,918,596,168`; candidate `17,053,940,318`,
    `17,040,366,696`, `17,063,245,470`).
  - **Stage 2 (fixed input):**
    - Allocations: `16,905,461 -> 16,905,461` (**`+0.0000%`**), 0 leaked.
    - Peak heap: `238,978,519 -> 238,978,519` B (**`+0.0000%`**).
    - Retired instructions (median of 3): `16,908,956,666 -> 16,905,836,281` (**`-0.0185%`**; base `16,910,700,408`, `16,904,504,749`, `16,908,956,666`; candidate `16,910,854,985`, `16,902,192,868`, `16,905,836,281`).
    - Emitted C: **byte-identical** (`d45c5b0dfdd8e471` == `d45c5b0dfdd8e471`).
- **Validation, bites & reviews:**
  - **macOS (`d21e5b279`):** `make -C blorp format-check` PASS; `git diff --check`
    PASS; `make -C blorp test` **5,489 `[PASS]`**, 0 fail, 0 leaks (including
    all 8 POSIX PTY modes via an `-O2` C11 PTY peer against both normal and
    strict-leak `-std=c11 -Wall -Wextra -Werror -pedantic -O0` ASan+UBSan
    builds); `make -C blorp test-runtime-tsan` **97 `[PASS]`**,
    0 fail, 0 races, 0 leaks.
  - **Linux CI (`./scripts/ci d21e5b279`, `build/ci/20261214-001827-d21e5b279088-before-9JFT`):**
    Ubuntu 26.04.1 arm64, seed `blorp-seed-43e2a3e1f6f4`, all three
    before-landing jobs passed on the first run:
    - `linux-arm64-clang` (Ubuntu clang 21.1.8): **4,680 `[PASS]`**, 0 fail (`416 s`).
    - `linux-arm64-gcc` (GCC 15.2.0): **4,680 `[PASS]`**, 0 fail (`443 s`).
    - `tsan` (Ubuntu clang 21.1.8 ThreadSanitizer): **97 `[PASS]`**, 0 fail (`261 s`).
  - **Bite verification (all 3 verified failing before clean revert):**
    1. Disabling `blorp_console_give_back` (`console.brp:418`): `lose_preserves key`
       and `keys_lose split_arrow` failed.
    2. Disabling `blorp_terminal_mark_resized` (`console.brp:424`): `lose_preserves resized`
       failed.
    3. Relaxing `scan.resource_calls > 1` (`resource_scopes.brp:1126`):
       `test_first_resources.brp` failed with 3 missed diagnostics.
  - **Reviews:** Two independent rounds on the soundness addendum (soundness +
    ergonomics: both Approved, 0 blockers / 0 should-fixes) and two independent
    pre-commit reviews on the implementation (code/soundness + ergonomics/docs:
    0 blockers; all should-fixes & nits applied and verified). **5k is complete
    and ready to land** on `codex/5k-lent-resource-first` / `land/concurrency-5k-final`.

## Spikes

| Spike | Question | Decides | Budget |
| --- | --- | --- | --- |
| S1. Pool work from a fiber | Can a fiber hand a join, map or filter to the pool and park, the last piece queueing it, keeping work stealing's invariants and allocation counts, and running in place at `BLORP_THREADS=1` and under `simulate`? | 5j, or choice 5 for good | 1 day |
| S2. Generated job shapes | Does every operation's job compile with `-Werror` on all three toolchains, audio's waits included (2026-12-07)? What does a job round trip cost against the in-place call? | 5c's shapes and read-path ceilings | half a day |
| S3. Exits with fibers live | Do `fault` and `exit_interrupted` on a fiber, with helpers mid-print, end as today? Are helpers idle at a normal exit by choice 1 (4a's exit handler)? Since 2026-12-07 the exit path also runs stdout's shared close (`5ef527f3e`) and the screen modes' 50 ms drain of reports (`e4d3b98d9`), both off a fiber by choice 1 | 5c's exit rules | half a day |
| S4. A carrier on a fiber | 4b's `blorp_fiber_run` switches from the thread's context. Can a nested `simulate` run from a fiber's context without loosening 4b's refusals? | 5d | two hours |

## Probes run for this note

- **`probes/prelude-cost/`:** the measurement above, with `run.sh`,
  `results.txt` and identical C.
- **`probes/names/`:**
  - `some_clash.brp` and `variant_clash.brp`: a prelude constructor's name
    is refused for a user constructor; `Timeout` compiles today;
  - `qualified.brp`: `Exit.Exited` with `Exit()` imported;
  - `discard.brp` and `discard_bound.brp`: a non-Void statement is refused,
    and `_ =` is not a statement.
- **`refresh-probes/`,** 2026-12-07, by the compiler built from
  `df4450270`, each beside its `.out`:
  - `names/`: the probes above, with the same answers, and `type_clash.brp`;
  - `permissions/`: the claims of "Permissions", decision 14's table and
    the generic trait call (`lambda_trait_call.brp`);
  - `syntax/`: `[A]` refused ("a type parameter is written in
    lower_snake_case"), an unbounded `[t]` on a free function refused, and
    `DesignatedRace`, `TaskRace` and the new `Exit` compiling;
  - `library/`: "The library"'s two modules, which pass `blorp format
    --check` with each new label replaced (`standin2/`), and stand-ins with
    plain bodies that compile under a `main` (`standin/`).

## Risks

- **One carrier.** A task that computes without waiting delays every timer
  and fiber; the README names pure tasks as the remedy.
- **Deep recursion through blocks** keeps every level's fibers live, and a
  default Linux stops near 32,700, with 5a's message.
- **The gate's own driver** uses `first:` from 5f, so a scheduler fault can
  break the gate, and the runtime suites' outer timeouts would depend on the
  scheduler they test. Each direct-C probe keeps its own `alarm()` as the
  inner bound, and 5f lands only after 5e passes on all three CI targets.
- **The prelude row** costs small programs about 3% (5i).
- **E2e instruction ceilings drift.** Measure on the landing commit.
- **CI compilers:** GCC's `-Wenum-compare` and LLVM Clang's `-Wnewline-eof`.
  A GCC build probes each C fix.

## Obligations, mapped

| Obligation | Source | Step |
| --- | --- | --- |
| Impure tasks; scopes; the cancellation tree and `first:`, `First`, `timeout`, `cancelled` | MVP | 5b; 5a; 5e |
| `sleep` parks; `simulate`; virtual `elapsed` with its origin; `Duration` reused | MVP | 5d |
| Cancellable `capture`, `output`, `run`; `Command.timeout` deleted; `run` reaping through the reservation; a cancelled native's child | MVP, 4a | 5f |
| `concurrently` | MVP | 5g to 5i |
| Every job generated, the bodies' wrappers too; 4d's console jobs and `.kind` replaced; the prints; fragment selection; the `fs_jobs_runtime` split | MVP, 4h | 5c1 |
| `next_lines`' cut when cancelled; `read_input`'s discard; a signalled read that returns a line | MVP, 4h, 4d | 5f (decision 6) |
| Impure-callback help; pooled-callback marking | MVP, 3b | 5g (choice 8) |
| Spike K's changes 1, 2, 3; 5; 6 | Spike K | 5a; 5e; 5c1 and 5e |
| No kernel step parks; named steps; the cycle rule | 4g | 5r, or landing 6; C analogue 5a |
| Impure tasks by call target, no lookup | MVP | 5b, 5e, 5g |
| A child's mask; `exit_interrupted`'s raise | 4a, 4c | 5c2 (the raise is settled by 4h's helper mask) |
| Two runs share the terminal; `ChildRunning`; two entries on one stop | 4a, 4d | 5f |
| Helpers idle at exit | 4a | 5c2, S3 |
| The map-count message; carriers outlive fibers | 4b | 5a |
| `THREAD_RUNTIME` once; the `PTHREAD_STACK_MIN` floor | 4b, 4c | 5b |
| A repeatable TSan gate | 4b, 4c | deferred; by hand per step |
| The pool started from main; the descriptor limit | 4c | 5c1 |
| Publish after submit; the leave lock (moot until a cancel exists) | 4c | 5e1 (no leave lock is needed, "5e1 results") |
| `blorp_kernel_queue`; park once per wait; no touch after destroy | 4c | 5a |
| One console user at a time, the next after the last job ends; console jobs from a fiber, kept alive; the flush; `read_input` among readers | 4d, 4e-1 | 5c1 |
| A cancel ending an admission wait | 4d | 5e1 |
| No in-place read while readers are admitted | 4d | 5a (choice 1) |
| `Terminal` refused in tasks | 4d | 5b |
| A fiber parks during pool work | the plan, "Pure tasks" | 5j |
| The kernel's first caller | 4f, 4g | decision 1 |
| The stale `ConcurrencyModule` comment | Block targets | 5a, or 5r if first |
| `First`'s designated home, and `Duration`'s | `744bca53e`, `21d38006e` | decision 11; 5d, 5e |
| Each surface under permissions; the scheduler natives' authority | `PERMISSIONS_PLAN.md` | 5b, 5d, 5e, 5g; decision 12 |
| `ChildRunning` for every terminal scope; a losing read keeps `Resized` | B0, TU-E0 | 5f; 5k |
| The print jobs' SIGPIPE guard; `debug.log` in place; audio's waits as jobs | `5ef527f3e`, `5f88b74f6`, `f77c1758c` | 5c1 |
| `process.capture`'s contract, which the seed reads | `67dd91df9` | 5f, 5h, 5s |

## 5a results

**What landed:** `SCHEDULER_RUNTIME`, in `runtime/scheduler.brp`, proven by
a direct-C suite, `test_runtime/scheduler_suite.brp` with
`fixtures/scheduler_test.c`. Nothing emits it yet; 5b is its first user.
- **The interface:**
  - `struct blorp_task`, one fiber of a block, and `struct blorp_scope`, a
    block's tasks, both in the opener's frame, where emit's job struct will
    hold them;
  - `blorp_scope_open(scope)`, `blorp_scope_start(scope, task, entry,
    argument)` and `blorp_scope_wait(scope)`;
  - `blorp_task_current()`, a native's call site's question: the running
    task, or NULL off a fiber;
  - `blorp_task_run_job(self, job)`, a fiber's wait on a blocking job;
  - `blorp_kernel_queue(fiber)`, which `BLOCKING_RUNTIME` declared for the
    scheduler to supply.
- **In `fiber.brp`:**
  - a per-thread count of held kernel locks, kept by `blorp_kernel_lock`
    and `blorp_kernel_unlock`. A fiber's switch away refuses it when it is
    not zero, whether the fiber parks or finishes: "a fiber switched away
    holding a kernel lock";
  - `BLORP_IDLE_INITIALIZER`, for the static inbox;
  - on Linux, the map-limit help after `mprotect`'s ENOMEM, through
    `blorp_fiber_fail`, which now takes an optional help.
- **The two comments:** `source.brp`'s `ConcurrencyModule`, now the module
  read only when imported, which will declare `First`; and `blocking.brp`'s
  claim that the run queues are Blorp.

**How it works.**
- **The carrier (choice 1).** `blorp_scope_wait` off a fiber runs the loop
  on the calling thread until its scope's children have finished. Each
  pass routes the inbox, then runs the tasks that were ready when it began.
  A parked task leaves the carrier's hands until its wait's winner queues
  it, a yielded one is queued again, and a finished one is finished. A task
  in a pass is not parked, so no other party queues it meanwhile, and its
  link is read before it runs.
- **Finishing (Spike K's changes 1 and 3).** After a fiber's last switch,
  the carrier destroys it, and only then counts its task out of its scope.
  The last child's finish ends the parent's join through the wait word's
  claim, and queues the parent when the claim finds it parked. A lost claim
  means the parent has not armed its join yet, and its wait will find no
  children.
- **Change 1 is checked.** The count-down is its own function,
  `blorp_scope_count_down`, whose first statement refuses to run on a
  fiber: "error: scheduler invariant broken: a task was counted out of its
  scope before its fiber's last switch". So any call of it from a fiber
  trips the check. One carrier finishes a fiber before it runs anything
  else, so a count-down moved onto the child's stack would change no order
  any party could observe until several carriers (landing 7) let the parent
  resume during the child's last switch; the check gives the rule an oracle
  now. It costs one thread-local load per finished task.
- **Scopes a task opened.** Each task counts the scopes it opened whose
  wait has not returned, and its finish refuses a count above zero: "a task
  finished without waiting for a scope it opened". Their records died with
  its frame, so their children would otherwise run on a cached, reused
  stack.
- **Outermost scopes.** Every live fiber descends from the outermost scope
  it runs under, so once that scope's wait is done no fiber is live, and
  none is ready, since a ready task is live. The carrier checks it: "an
  outermost scope's wait returned with other fibers live". Two outermost
  scopes opened before either started a task both pass choice 1's check at
  their opens, and this check refuses the first wait.
- **Records (change 2).** A task's record lives in its opener's frame,
  which the scope's wait keeps alive until every child has finished.
- **Wakes from helpers.** `blorp_kernel_queue` pushes the waiter's task into
  the static inbox under its kernel lock, then notifies the inbox's idle
  wait. The push is its last touch of the task. The carrier reads the
  epoch before it routes, so a notify that comes after its look is not
  lost.
- **The stuck check.** With nothing ready after routing and no job in
  flight, every live fiber waits on a join, or on a wait nothing can end:
  "error: scheduler invariant broken: every fiber waits and nothing can
  wake one". In 5a only jobs can be pending; 5d adds timers and 5j pool
  work.
- **Choice 1's check.** Off a fiber, `blorp_task_current` and
  `blorp_scope_open` stop the program while any fiber is live: "error:
  scheduler invariant broken: impure code ran off a fiber while fibers are
  live". The live count is atomic, so the check is defined on any thread.
- **A program pays nothing before its first scope.** The scheduler's state
  is static and statically initialized, and it starts no thread.

**Differences from the plan:**
- **A queue, not a ring.** The ready queue and the inbox link tasks
  through their records, oldest first, so queueing never allocates and
  never fills. 5d's shuffled batches (choice 6) can shuffle a pass's
  batch.
- **Only what 5a's waits use.** No scope kind, scheduler pointer, cancelled
  flags, wait kind, job pointer, timer node, clock or PRNG: 5d and 5e add
  each with its first consumer. So `blorp_scope_open` takes no kind until
  5e brings races.
- **The stuck message says "scheduler invariant broken",** as each fragment
  names its own invariants, where the plan wrote "runtime invariant
  broken".
- **The map-limit help follows the old first line,** for ENOMEM only, so
  the message still names the failed call, and on Linux only, since no
  other platform limits mappings that way: the probe says which platform it
  was built for, and the suite expects the help only on Linux. The fiber
  suite's `protect_fails` now injects EACCES, so it still tests the generic
  path, and `map_limit_message` tests ENOMEM.
- **The held-lock count is in `KERNEL_LOCK_RUNTIME`,** which kernel cells
  also emit, so a kernel-cell program's C changes. No user module can make
  a cell, since `guard` is private, no e2e fixture has one, and 5r removes
  cells.
- **Choice 1's check also guards a scope's open off a fiber,** which keeps
  the carrier's invariant that every live fiber descends from the scope it
  waits on.

**Tests,** in the plan's names. The sanitized probe runs every case under
the strict leak check, which must balance: 2,000 allocations in
`spawn_join`, 17 in `nested_scopes` and none elsewhere. The optimized probe,
built as a program is, runs every case that does not stop the program.

| Case | What it checks |
| --- | --- |
| `spawn_join` | 1,000 tasks in one scope, joined by the carrier and then by a fiber, each running to its end once with its own result; every other one yields once first |
| `nested_scopes` | a spine of 8 nested blocks, each of a leaf and the next block, each freeing its records once its wait returns; an empty scope's wait returns at once, on and off a fiber |
| `finish_on_carrier` | a child's work ends while its scope still counts it, and its parent's join returns only once every child's fiber is destroyed, its stack cached in finishing order |
| `helper_wake` | 8 fibers each wait on 2,000 jobs, jittered on their helpers and on the carrier: every completion wakes its fiber, through the inbox or a permit, under a watchdog |
| `lazy_carrier` | nothing is mapped before the first scope; the main thread, then another thread, each carries its own outermost scope, the second on the first's cached stacks; each is off a fiber again after its wait |
| `stuck_invariant` | a task whose wait nothing can end, under a fiber that joins it, stops the program with the stuck message |
| `map_limit_message` | the fourth start's guard fails with ENOMEM: the message, and on Linux its help |
| `park_holding_lock` | a fiber that waits on its scope holding a kernel lock, and in a second run one that finishes holding it, stops the program |
| `unwaited_scope` | a task that starts a task in a scope and finishes without waiting for it stops the program |
| `two_outermost` | two outermost scopes opened before either starts a task: the first one's wait, returning while the other's fibers live, stops the program |
| `impure_off_fiber` | in place with no fiber live, and its own task on a fiber; then a native's call site, and in a second run a scope's open, off a fiber while one is live, stop the program |

**The bites.** Each is one change to a fragment, run against every case
(`bites-macos-r3/`, `linux/r3-arm64-clang.log`), on macOS and in the arm64
image with Clang, with the same outcome but where a row says otherwise.

| Bite | Fails |
| --- | --- |
| A count-down on the child's stack: `blorp_scope_count_down` called after the task's work, before its last switch | every case that finishes a task, on both probes: "a task was counted out of its scope before its fiber's last switch" |
| A premature retire: every child's finish ends its parent's join | `nested_scopes`: ASan's heap-use-after-free in `blorp_task_finish`, reading the freed record of a block that still waits on its child (the optimized probe: SIGSEGV); `spawn_join`: its check that the join counts no children |
| A push without its notify | `helper_wake`, by the watchdog, on both probes |
| No stuck check | `stuck_invariant`, by its alarm: SIGALRM after 10 s |
| The old mprotect text | `map_limit_message` on Linux; on macOS the message has no help line, so nothing |
| Beyond the plan's five: each refusal's check removed | its case; without the open-scope count, `unwaited_scope` meets the outermost check instead |
| The held-lock check at the park only, as in the first round | `finish_holding_lock` |
| Both scope checks removed | `unwaited_scope` and `two_outermost`, each exiting 7: the orphaned task never runs, silently |
| A yielded fiber not queued again | `spawn_join`, with the stuck message, on both probes; `helper_wake`, by the watchdog, only in runs where a completion came before its fiber parked |
| The carrier never routes the inbox | `helper_wake`, by the watchdog |
| The epoch read after the look for work | nothing, in one run of each: its window is a few instructions, and 4c's idle race covers the protocol |

**The count-down bite before its check.** Without the check, the bite
failed nothing under the strict leak check or ASan: Spike K's leak needed
the parent to resume on another carrier during the child's last switch, so
the coordinator had the check added (above), and the review had it made the
first statement of its own function. The first round's bites, before the
check, are in `bites-macos/` and `linux/r1-arm64-bites.log`.

**Which paths `helper_wake` took,** counted by an evidence-only copy of the
fragments (`paths/`), on macOS:

| Probe | Woken before the park | Queued through the inbox | Carrier idles | Idle sleeps, helpers' included |
| --- | ---: | ---: | ---: | ---: |
| sanitized | 0 | 16,000 | 421 | 16,086 |
| optimized | 1 | 15,999 | 882 | 10,475 |

A permit before the park is rare here, so `spawn_join`'s yields cover the
carrier's queueing of a yielded fiber deterministically: 500 a join.

**Sanitizers.** Every case on macOS, and in the cached images, by
`5a-evidence/tools/sanitizers.sh`: the suite's two builds, ASan and UBSan at
memory diagnostics 0 (`-O0`, idle waits that never spin), and TSan at `-O1`
(diagnostics 1) and `-O2` (diagnostics 0), three rounds each, on the cases
that do not stop the program.

| Platform, compiler | Suite's builds | ASan and UBSan, diagnostics 0 | TSan, `-O1` and `-O2`, 3 rounds |
| --- | --- | --- | --- |
| macOS arm64, Apple Clang 21 | pass | pass | pass |
| Linux arm64, Clang 18.1 | pass | pass | pass |
| Linux arm64, GCC 13.3 | pass | pass | pass |
| Linux x86-64 (emulated), GCC 13.3 | pass | pass | cannot start: "unexpected memory mapping" |
| Linux x86-64 (emulated), Clang 18.1 | pass | pass | cannot start: its `personality` check fails |

TSan cannot start under the x86-64 image's emulation, as for 4b and 4c, so
its runs are arm64's. ASan and UBSan at diagnostics 1 are the suite's own
sanitized probe. CI's Linux x64 jobs are the native x86-64 run.

**GCC 15, CI's compiler.** CI's Linux x64 GCC job failed on the landing
branch: `ubuntu-latest` now installs GCC 15.2, where the cached images have
13.3. GCC 15 refused the `unwaited_scope` case at `-O2` with
`-Werror=dangling-pointer=`: the case's fiber put a local task on the ready
queue and returned, which is the misuse it tests, and GCC 13 warns only at
`-O3`. The case's abandoned task and scope are now static, since the case
leaves the scope open on purpose and the scheduler stops the program before
the record is used again; no other case's task outlives its function. The
Ubuntu 26.04 image (`blorp-test-linux26-amd64`, GCC 15.2) reproduced the
error with the suite's flags (`linux/r4-amd64-gcc15-before.log`), and after
the fix builds both probes, at `-O3` too, and passes every case
(`linux/r4-amd64-gcc15-after.log`). The scheduler and fiber probes then
pass with Clang 18 and GCC 13 on arm64, GCC 13 and 15 on x86-64, and the
suites on macOS (`linux/r4-*.log`).

**Obligations discharged,** from "Obligations, mapped":
- **4b's:** the map-count message; and carriers outlive their fibers, since
  a carrier's wait returns only once every fiber under its scope has
  finished.
- **4c's:** `blorp_kernel_queue` is supplied; each wait is armed once and
  parked on once; and no party touches a fiber after its destroy, since the
  carrier clears the task's fiber when it destroys it.
- **4d's:** no in-place read while readers are admitted, by choice 1's
  check.
- **The stale `ConcurrencyModule` comment.**

**Evidence** (in the main checkout's ignored
`build/concurrency/landing5/5a-evidence/`, with the scripts in `tools/`):
- **The gate,** `make -C blorp compiler && make -C blorp test
  INSTRUCTION_CHECK=on` on `bfca8a40b`, the landing's code after the
  review's fixes: exit 0, 4,178 passed and none failed (`logs/gate-r3.log`).
  The landing commit adds only this section's evidence to it. `git diff
  --check` is clean, and the changed `.brp` files are formatted.
- **Fixture C,** every e2e fixture compiled by the base's compiler and by
  `bfca8a40b`'s: all 822 give identical C, stdout, stderr and status; 687
  compile and 135 are rejected (`fixture-c/`).
- **The other runtime suites** that include the changed fiber fragment pass
  with it: fiber 31, blocking 17, system job 1, console 50, fs 143 and
  kernel cells 9.

**Cost,** `self-compile-cost f917b2709 ac3ac75a4 --rounds 3 --stage2`:

| Row | Allocations | Peak heap | Instructions, median of 3 |
| --- | ---: | ---: | ---: |
| Fixed input | 13,462,076, +0.0000% | 202,230,523, +0.0000% | 14,744,245,228 to 14,746,102,185, +0.0126% |
| Stage 2 | 13,462,076, +0.0000% | 202,230,526, +0.0000% | 14,700,369,854 to 14,705,680,851, +0.0361% |
| Own source | +16, +0.0001% | +0.0091% | −0.1383% |

The fixed-input and stage-2 C are identical (`3c64cec15b251e3b`). The own
source grew by `fiber.brp`'s longer kernel lock text, which emit imports.
Raw samples are in `5a-evidence/cost/`. The review's fixes came after this
measurement and change only runtime text that no compiled program's C
contains, so they were not measured again: `bfca8a40b`'s compiler gives the
base's source the same C, `3c64cec15b251e3b` (`fixed-input-*.c`). The
checks they add cost a thread-local load per finished task and per switch
away from a fiber, and a counter per scope opened on a fiber.

**Lines,** from `f917b2709`, against ceilings of +500 and +1,000:
- **production:** +229 and −8, so +221 net: `scheduler.brp` +200;
  `fiber.brp` +24 and −3; `blocking.brp` and `source.brp`, the comments;
- **test:** +659 and −4, so +655 net: `fixtures/scheduler_test.c` 400,
  `scheduler_suite.brp` 252, `driver.brp` +3, and the fiber suite's
  EACCES, +4 and −4.
- **Against the estimate** of +450 and +900: the plan's records carried 5d's
  and 5e's fields, which come with their consumers.

**Not covered:**
- cancellation, timers, `simulate` and admission, which 5c to 5e bring;
- several carriers, where the count-down's placement becomes observable;
- native x86-64 hardware, and TSan on x86-64;
- a repeatable TSan gate: its runs here were by hand.

## 5r results

**What landed:** the Blorp concurrency kernel is gone, as "The kernel"
listed: `Guarded[T]`, `guard`, `take`, `put` and `update`; `KernelBuiltin`,
`KernelOperation`, `KernelCall`, `KernelNative` and `guarded_word`;
`GuardedRole`, `GuardedOutsideConcurrency` and check's `Guarded*` cases;
`GuardedCell`, `LockedValue`, `CellCall` and `cell_owned_operands`; own's and
verify's cell rules, evaluate's two refusals and emit's make, take and put
helpers; `blorp_kernel_lock_init`, `blorp_kernel_require_taken` and
`blorp_kernel_cell_retire`; and the tests the plan named. `kernel.*` labels
are now ordinary unknown labels.

**What the deletions left unreachable, and went with them:**
- `BuiltinTypeRole` had one variant once `GuardedRole` went, so builtin types
  use `FoundationTypeRole` directly; `UnknownDeclaringModule` and the module
  lookup it served went with it;
- the builtin label help now ends "concurrency.parallel_map or
  concurrency.parallel_filter";
- `THREAD_PAUSE_RUNTIME` was a separate fragment only so a program with a
  cell and no pool could take it alone, so it is private to `thread.brp`;
- `projected_field_type` existed to refuse a cell's field, so its caller
  uses `record_field_type`;
- `append_counted_release`'s `retire` parameter was `""` for every counted
  record, and `translate_call` lost its kernel arm;
- the hash of `Int32`'s head, `-8`, is now `-7`, and `Int32`'s seeded word
  follows `concurrent`.

**The two decisions:**
- **`concurrency.brp` stays, empty, and the loader keeps designating it.** It
  holds a comment only. 5e declares `First` in it, `ConcurrencyModule` is a
  kept item, and two load tests exercise the designation: an import gives the
  module its role once, and a library without the file still loads. Removing
  the designation now would delete a `ModuleKind` variant that a dozen files match
  on, only for 5e to add it back. The cost is a designated path with nothing
  to designate until 5e, which the module's comment says.
- **5a's held-lock check still guards.** The lock outlives the cells: the
  blocking pool's lock, the scheduler's inbox lock and the fiber stack
  cache's lock are all static `struct blorp_kernel_lock`s taken through
  `blorp_kernel_lock` and `blorp_kernel_unlock`, and 5a's count of held locks
  is what refuses a fiber that switches away while one is held. Only the cells'
  locks, started by `blorp_kernel_lock_init`, are gone, so the initializer is
  now the lock's one start.

**The rejection:** `test_the_kernel_labels_are_unknown`
(`test_concurrent_blocks.brp`) declares `kernel.take` in a user module and in
a library module. Each gets "unknown builtin operation" with the help and the
span an unknown `kernel.never` label gets, at the label.

**Cost,** `self-compile-cost ae5657892 HEAD --rounds 3 --stage2`:

| Measure | Base | 5r | Change |
| --- | --- | --- | --- |
| Fixed-input allocations | 13,704,550 | 13,704,550 | +0.0000% |
| Fixed-input instructions | 14,955,363,506 | 14,944,337,468 | −0.0737% |
| Own-source allocations | 13,704,550 | 13,589,092 | −0.8425% |
| Own-source peak heap | 203,243,437 | 201,980,756 | −0.6213% |
| Own-source instructions | 14,897,780,212 | 14,734,780,025 | −1.0941% |
| Stage-2 instructions | 14,882,912,800 | 14,867,553,744 | −0.1032% |

The fixed-input and stage-2 C are identical (`c8d23a68f137444f`). Raw samples
are in `5r-evidence/cost/`.

**Fixture C:** 693 of the 694 fixtures give the same C, and all 694 the same
status, stdout and stderr once the worktree path is normalized
(`5r-evidence/fixture-diff/`). The one that differs,
`lookup_errors/append_modules`, compiles the compiler's own modules, which
this change edited: a union lost a variant, `seeded_program_names` changed and
union numbers shifted. Its status, stdout and stderr are identical and its
1,091-allocation pin passes.

**Lines,** from `ae5657892`, against ceilings of −600 and −1,800:
- **production:** +156 and −896, so −740 net (`src` and `standard_library`);
- **test:** +48 and −2,256, so −2,208 net;
- **against the estimate** of −800 and −2,200: production fell less because
  `concurrency.brp` keeps a comment and the formatter rewrapped some lines.

## Before 5b: fiber safety, and a 5c addition (2026-12-02)

An external review of the runtime, which Keith accepted ("Yes, fix it. And
make sure you get comprehensive review."), adds three changes that land
before 5b, since user code runs on fibers from 5b on:
- **A. Stack probing** in every C build of a program that may run fibers or
  threads. Make's `STACK_PROBE_FLAG` is `-fstack-check` on Darwin, where
  Apple clang skips its default probes under ASan, and
  `-fstack-clash-protection` elsewhere; `blorp run` picks the same by its
  host. It comes with a fiber case whose oversized frame must fault in the
  guard, after its call, with the next stack's canary intact. Landed as
  `3da12c99c`.
- **B. The race tests reject a stale outcome:** an outcome encodes its
  generation and party. Landed as `5624ebccd`.
- **C. A ThreadSanitizer gate in CI:** `make -C blorp test-runtime-tsan`,
  which derives each threaded suite's TSan runs from its racing cases.
  Landed as `7ff659573`, with CI's "Linux x64 Clang ThreadSanitizer" job.

**5c gains idle helper retirement** (5c2 since the split). Blocking helpers never exit and each
keeps two descriptors, so a burst raises the footprint for good, and macOS's
default limit of 256 descriptors caps them near 127.

## S2 results

S2 ran on 2026-12-08. Its generator, a Blorp program that reads
`system_job`, `system_symbol` and `system_signature`, is on the unlanded
branch `spike/s2-job-shapes` (`blorp/spike_s2/`), and its raw output is in
the main checkout's ignored `build/concurrency/landing5/s2/`.

**Every job compiles.**
- **What was compiled:** a job for each of the 38 system operations that is
  not `InPlace`, and for audio's four waits.
- **Where:** Apple Clang 21; Clang 18 and GCC 13.3 on Linux x64 and ARM64;
  and GCC 15.2, CI's GCC since 2026-12-02.
- **How:** with the suites' `-Werror` flags and the stack-probe flag, at
  `-O0` and `-O2`, with and without ASan and UBSan. Every compile was
  clean.
- **GCC 15's `-Wdangling-pointer`,** which stopped 5a's CI, stays silent
  even at `-O3`, with `-flto`, and with the pool's functions forced inline.
  The job's address goes into the pool, and then `blorp_task_run_job`
  parks the fiber, an opaque call. A record stored on a caller's frame with
  no such call after it does warn, so 5d's `Timer` and 5f's `Launch` must
  keep that order.

**Every job that can run harmlessly matches its in-place call.**
- **What ran:** 29 operations, each once in place and once on a fiber under
  5a's scheduler. They are the file system operations, the console
  operations with a file as standard input, `current_directory`,
  `find_program` and a sleep of 0.
- **Where:** four toolchains, in four configurations each.
- **What matched:** results, effects and allocation counts. The job and its
  fields live in the fiber's frame, so a job allocates nothing.
- **Compiled only:** `capture`, `run`, `fault`, `exit_interrupted`, the
  terminal operations and audio. S3 covers the exits.

**The shape: a struct per operation.**
- **What it is:** a struct that embeds `struct blorp_blocking_job` and holds
  the borrowed arguments and the caller's out-parameters, plus a run
  function, plus a `_call` function. The `_call` runs the native in place
  when `blorp_task_current()` is NULL, and otherwise through
  `blorp_task_run_job`.
- **What the run function calls:**
  - a `Cancellable` body, with `cancel`;
  - a `FileRead` body, with `job` and then `cancel`;
  - a `Bounded` or `Unbounded` native, which is its own body.
- **Size and cost:**
  - about 20 C lines per operation, from about 190 lines of generator;
  - no runtime C beyond 5a's;
  - 4d's 89 hand-written console job lines go.
- **The rejected shape: one wrapper over an untyped argument pack.** It
  needed 11 lines per operation and 18 lines of runtime, plus an indirect
  call per job. It caught no more breaks: each shape compiled one dropped
  argument silently. It is harder to read in a debugger.
- **No table change.** `SystemJob` needs no new variant for the shapes, and
  5c1's `FileReadBody` replaces a file read's body `String`.

**Arguments outlive the job.** No operation's caller releases an argument
before the call returns, and `blorp_task_run_job` returns only after the
job's completion. ASan's fake stacks reported nothing.

**What a job costs.**
- **How it was measured:** `-O2`, N = 200,000, the median of 7 interleaved
  rounds, on macOS (an M4) at a load of 3.7 to 4.9.
- **Instructions** are for the whole process without spinning, per
  operation, so a job's figure includes the idle threads' wakes.

| Operation | In place | Job, spinning | Job, never spinning |
| --- | ---: | ---: | ---: |
| No-op (4c: 356 and 2,340 ns) | | 343 ns | 2,646 ns, 30,274 instructions |
| `write` of a 13-byte line | 349 ns, 5,307 instructions | 732 ns | 3,656 ns |
| `entry_kind` | 722 ns, 13,030 instructions | 1,143 ns | 4,746 ns |
| `read_line`, the body's flush included | 406 ns, 5,877 instructions | 882 ns | 3,809 ns, 36,598 instructions |
| `read_line` after a flush job | | 1,272 ns | 6,709 ns, 66,915 instructions |

- **The branch:** asking `blorp_task_current()` first costs 4 to 6
  instructions per call off a fiber, and 35 on a `read_line`.
- **The flush:** a flush job of its own, as this plan first had it, doubles
  a fiber's read without buying a cancel, so the flush stays in the body
  ("Console admission", "The flush").
- **Programs without fibers** keep today's call sites and natives exactly:
  they never emit `blorp_task_current`, a job or a `_call`.

**Found, not done:**
- **The flush's cost.** A flush of an empty buffer costs 5,160
  instructions, 88% of an in-place `read_line`. By reading the code, that
  is the SIGPIPE guard's two `pthread_sigmask` calls. A guard taken only
  for a buffer that is not empty would make it nearly free.
- **A GCC 15 warning.** At `-O2 -finline-limit=100000`, GCC 15 finds
  `fs_jobs_runtime`'s `source` read before it is set. No CI flag reaches
  it, and initializing `source` clears it.

## S3 results

S3 ran on 2026-12-08.
- **What it built:** direct-C probes of every exit, built from the
  production fragments, with hand-written job wrappers under 5a's
  scheduler.
- **What each case compared:** a probe run as a child process, against
  today's program, which makes the same calls in sequence on `main`.
- **Where it ran:** macOS arm64; Linux arm64 under Clang 18; Linux x86-64
  under GCC 13.3 and 15.2, emulated. Each at `-O2`, under ASan and UBSan,
  and on the first two under TSan.
- **Where everything is:** the probes, the generator and the driver are on
  the unlanded branch `spike/s3-exits` (`blorp/spike_s3/`), and the raw
  output is in the main checkout's ignored `build/concurrency/landing5/s3/`.

| Case | Today | On fibers |
| --- | --- | --- |
| `fault` in place, and as a job, beside a print in mid-line | SIGABRT, the defect line | the same |
| `fault` beside a print blocked on a full pipe | hangs at the print | SIGABRT, the defect line |
| `exit_interrupted` in place, and as a job, mid-print | SIGINT, earlier output whole and in order | the same, but as a job a racing print's long line can be cut |
| `exit_interrupted` with SIGINT blocked, in place and as a job | returns; the program's own status | the same |
| `exit_interrupted` with a terminal scope held (pty) | SIGINT, the terminal cooked | the same, the give-back on the fiber or the helper |
| `exit_interrupted` beside a blocked print | hangs at the print | hangs in its flush, behind that print's lock |
| A normal exit, many print jobs | exit 0, every line | the same |
| A normal exit, stdout a closed pipe | exit 7 | exit 7 on Linux, SIGPIPE on macOS |
| A terminal leave with reports, and `exit()` in its scope (pty) | the drain and give-back on `main` | the same, with no fiber live |

**`fault`.**
- **On fibers it ends as today.**
- **Its one difference is macOS's stdout.** macOS's `abort()` flushes
  stdio but skips a stream whose lock another thread holds, so buffered
  output can be lost while a print job holds stdout. glibc's `abort()`
  flushes nothing, so stdout at a defect already differs between
  platforms.
- **`fault` must never flush.** A bite that flushes first hangs beside a
  blocked print.

**`exit_interrupted`.**
- **Its signal.** As a job, its raise reaches its helper. The helper's mask
  is the one `blorp_blocking_start` recorded on `main`, so it ends as today
  provided the pool starts on `main` outside any guard. Bites in both
  directions change the end.
- **Cut lines as a job.** The carrier runs other fibers during the call,
  and their print jobs can write between its flush and its raise. A line
  longer than stdio's buffer was then cut:
  - with 5,000-byte lines, in 57 to 297 of 300 runs, depending on the
    platform;
  - running it in place would not close that window, since a print job
    already handed to a helper can still start;
  - holding the stdio locks from the flush to the raise does close it:
    `print` writes its line and newline under one `flockfile`
    (`string.brp:337`), and the cut count fell to 0 of 300 on each
    platform.

**A normal exit.**
- **What the check found:** in 1,000 runs per platform, an exit handler
  registered last found nothing handed, running or queued, and every
  helper idle-listed. TSan found no race.
- **The tail:** a helper was still in `blorp_blocking_finish`'s tail
  after its unlock in 5 of the 1,000 Linux arm64 runs. The tail touches
  only the inbox, the pool's lock and the helper's own idle wait, none of
  which exit touches, and those runs exited 0 with every line. A stalled
  tail does not delay the exit.
- **Choice 1 keeps the close safe.** A bite that calls `exit()` on a fiber
  runs stdout's close with fibers live and prints after it.
- **Retirement.** A simulated retirement in flight at exit changed no
  result.
- **The 50 ms drain is the scope's leave's, not the exit path's.**
  `blorp_terminal_at_exit` gives the terminal back without one. Both run
  on `main`, since `Terminal` is refused in tasks.

**SIGPIPE on macOS.**
- **The bug.** XNU sends a pipe write's SIGPIPE to the process, not to the
  writer. So once any other thread leaves SIGPIPE unblocked, a guarded
  write to a closed pipe ends the program. The guard's thread-local block
  works only on Linux, or in a process with one thread.
- **It is on main through the pool.** A program that maps with `parallel`
  at `BLORP_THREADS=4` and then prints into a closed pipe dies of SIGPIPE
  in 5 of 5 runs. With one thread it exits 7, as it does on Linux
  (`pool-sigpipe/`).
- **The fix landed as `8f0299333`,** before 5c. The first guarded write
  installs a SIGPIPE handler that does nothing, over a default disposition
  only, as Go's runtime does.
  - **Why a handler:** `exec` resets a caught signal, so launched programs
    start as before. `SIG_IGN` would survive `exec`, so every launch would
    have to reset it.
  - **Why the first guarded write:** S3 proposed installing it when the
    first other thread starts. Threads that libraries start, such as audio
    devices' threads, would escape that rule.
  - **Its tests:** a print beside a second thread fails 20 of 20 runs
    without it.

**Not root-caused.** Under TSan alone, `fault` beside a blocked print hangs
until its alarm, where `-O2` and ASan end by SIGABRT.

**Tests for 5c2** (5c before the split). Each case below, with its bite, as
listed under 5c2:
- `fault_in_place_mid_print` and `fault_job_mid_print`;
- `fault_beside_blocked_print`;
- `exit_interrupted_job_mid_print`;
- `exit_interrupted_sigint_blocked_job`;
- `exit_interrupted_terminal_held_job`, under a pty;
- `exit_interrupted_whole_lines`. Its deterministic form is a print that,
  once the flush has released stdout, writes half its line and waits;
- `normal_exit_helpers_idle`. It checks the idle list, not that no helper
  is in its tail;
- `normal_exit_tail_stalled`;
- `normal_exit_closed_stdout`;
- `report_drain_leave` and `report_drain_at_exit`.

## S4 results

S4 ran on 2026-12-08.
- **What it built:** two sketches of a nested `simulate` from a fiber, in
  the runtime fragments, each run against the same direct-C cases.
- **Where it ran:** macOS arm64 under Apple Clang 21, Linux arm64 under
  Clang 18 and GCC 13, and Linux x86-64 under GCC 15, emulated. Every case
  ran under ASan with fake stacks and at `-O2`, and under TSan everywhere
  but emulated x86-64.
- **Where everything is:** the sketches and cases are on the unlanded
  branch `spike/s4-carrier`: the shared cases `f826aa230`, design A
  `1e97e2dc5`, and design B `65034e6ba`. The driver, logs and raw samples
  are in the main checkout's ignored `build/concurrency/landing5/s4/`.

**The answer: yes, and 5d takes design A.** A nested `simulate` runs from a
fiber in both designs, and no refusal loosens. Each of `fiber.brp`'s and
`scheduler.brp`'s refusals keeps its code, or changes only its subject from
the thread to the fiber's carrier or the loop's scheduler. For the real
scheduler, whose carrier is the thread's own context, each refuses exactly
as before.
- **Design A: the calling context carries.**
  - `simulate` runs the nested loop wherever it is called: on the thread
    off a fiber, or on the calling fiber F.
  - A fiber records the carrier it first ran under, and park checks that
    carrier where it checked the thread.
  - It adds the refusal "a fiber must stay under the carrier it first ran
    under".
- **Design B: the thread carries every loop.** On a fiber, F records a
  request and parks, and the outer loop runs the nested one on the
  thread's stack. `fiber.brp` is unchanged.
- **Both** add "a task ran under a scheduler other than its own".

**Why A.**
- **`simulate` behaves as a call.** In A, the caller continues as soon as
  the body's tasks finish. In B, on a fiber, it waits behind every outer
  task that became ready meanwhile, a scheduling point that `main` does
  not have.
- **One path.** B takes two: in place in `main`, and park-and-request on a
  fiber, with a request field set only between the park and the outer
  loop's pickup.
- **Refused twice.** A misrouted fiber is refused by the scheduler check
  and by the fiber's carrier. Without the scheduler check, B ran an outer
  task twice, which UBSan caught as a null access.
- **The thread's stack does not grow** with nesting.
- **What A costs.** `fiber.brp` grows by 15 net lines, a field and a
  refusal. A task costs about 8 instructions more than in B.

**The resumer.** A nested fiber's switch back to F makes it F's `resumer`,
so F would later park or finish onto a finished fiber. The run therefore
puts the carrier's `resumer` back after each switch. Without that, four
nested cases stop with "a switch must resume a new or suspended fiber".

**Both live counts are needed.**
- **Choice 1 counts every scheduler's tasks.** Read from the real
  scheduler alone, it lets impure code run off a fiber while simulated
  fibers live.
- **The outermost check counts its own.** On the process-wide count it
  stops every `simulate` called from a fiber.
- **One count with a baseline** taken at the root's open would rest on an
  argument, not a check, and several carriers (landing 7) would end it.
- **The per-scheduler count is plain,** since it is its carrier's alone.

**The nested cases.** All pass in both designs:
- `simulate_off_fiber`;
- `simulate_on_fiber`, with two outer tasks ready;
- `simulate_nested_twice`;
- `outer_job_during_simulate`, whose woken task waits on the outer queue
  until `simulate` returns;
- `nested_job`, for which the nested loop idles;
- `nested_stuck`, which stops at once with an outer job in flight.

Every existing fiber and scheduler case passes unchanged. Every bite fails
a case: those 5d lists, the count-down's old NULL check, and the request
ignored in B.

**Cost to a program without `simulate`,** in instructions retired at
`-O2`:
- **`spawn_join`'s five samples cannot show it:** mapping 2,000 stacks
  spreads the runs by 1.7 to 4.1 million, more than either difference.
- **A harness that reuses cached stacks** isolates the scheduler's path.
  A task costs 613 instructions on main, 632 in A (+19, +3.1%) and 624 in
  B. In `spawn_join` that is 0.02%.

The sketch's production delta is +101 and −37 lines, against 5d's +620
ceiling. Its tests are +381, against +1,050.

**Found on the way.**
- **`parked_by_fiber` does not isolate its rule.** Its fiber parks with no
  wait armed, so it stops on that rule first; 5d arms a wait in it.
- **"a switch must leave the running context" had no case;**
  `run_on_fiber` adds one.
- **The `linux26-amd64` image's Clang 21** has no sanitizer headers, so its
  ASan builds cannot compile.

## 5b results

**What landed:** impure `concurrent:` tasks run as fibers, the first use of
5a's scheduler. Natives still run in place on a fiber, which is correct,
since one carrier runs every fiber, but serial; 5c moves them onto jobs.
- **Check.** A task takes the purity of the body that holds its block. Its
  pending lambda row records whether it called an impure callee
  (`PendingLambdaRow.calls_impure`), and `finished_lambda` publishes that as
  the lambda's purity, where it wrote `Pure`. An impure task makes the task
  that holds its block impure in turn. A pure function's tasks stay pure, and
  an impure call there gets the new message.
- **The rewrite by purity.** Every task of a block is checked first, in the
  block's body, and then placed by the purity it published: all pure tasks
  keep `RunTask` or `JoinTasks`; one impure task alone runs in place, as
  `RunTask`; otherwise the block is one `StartFibers(BlockFibers)`, whose
  `first` and `more` are the impure tasks, so it has at least one, and whose
  `beside` is the pure tasks' `PureTasks`. Since a task's purity is known only once its
  body is checked, the pure tasks' rest lambdas are made after their tasks,
  and each adopts the captures of the tasks it runs. The block's value is the
  fibers' results, then beside's, and each task's names are bound again from
  their element.
- **Permissions, decision 14 B.** `eval_block_task` walks a task in place,
  at the block's scope: its statements and value in the block's permission
  scope, with its own bindings, and each `ReadCapture` reading the summary of
  the value the block captured (`CaptureReads.CapturedValues`). A pure task
  keeps `PureTaskScope`. `run_lambda` skips `BlockTask` and `BlockRest` in
  both modes, and `StartFibers` walks its fibers, then beside's tasks, as
  `JoinTasks` does. `CapturedValues` carries the task's lambda, and a read
  of another lambda's capture, or of one the block did not make, fails
  loudly (`InvalidBlockTask`). The `CallableParameter` arm is the base's,
  since no task walk reaches it ("Review fixes", below).
- **Specialize, own, verify and evaluate.** `FiberTasks` holds the fibers'
  instances, `first` and `more`, and `beside: Option[PureTaskCall]`. Own lends each fiber its
  environment from the frame that opened the scope, as a join's. Verify
  checks each fiber's slot, and that the call's tuple holds the fibers'
  results, then beside's: "a fiber block's result does not hold its tasks'
  results". Evaluate refuses `StartFibers` as a compiler fault.
- **Emit.** A job struct per block, `blorp_fibers_<first fiber's instance>`,
  with the environments, the result slots and a `struct blorp_task` per
  fiber; a trampoline per instance, beside's included; then the scope's
  open, a start per fiber, beside (its task in place, or `blorp_join`), the
  wait, and the tuple. The join's job and the fiber job share two helpers,
  the lent environments and the tuple from its slots, and an all-pure
  block's C is unchanged.
- **Fragments.** `THREAD_RUNTIME` is emitted once, for the pool, the fibers
  or both. A fiber program adds `KERNEL_LOCK_RUNTIME`, `FIBER_RUNTIME`,
  `BLOCKING_RUNTIME` and `SCHEDULER_RUNTIME`, after the process helpers.
  `BLOCKING_RUNTIME` is selected only because the scheduler needs it to
  compile: 5b submits no job, and emits no `blorp_blocking_start` and no
  `blorp_task_current()`.
- **The stack floor** moved from `fiber.brp` into `THREAD_RUNTIME`'s rule,
  so a pool thread's stack and a fiber's mapping share it.

**The open points,** from the brief:
1. **Choice 5's order:** the first option. Beside runs between the fibers'
   starts and the scope's wait, so before any fiber has started. With
   natives in place no fiber waits on a job, so the order changes timing,
   not results. The coordinator accepted it, and 5c's Contents now own the
   overlap: each started fiber runs to its first wait before beside.
2. **A block on a fiber,** confirmed in `nested_impure`'s C. The nested
   block's task, itself a fiber, opens its own scope, starts its fiber, runs
   beside in place and waits before it returns, so the scope's parent is the
   task, as 5a's rule needs. `gathered`, running on a fiber, opens its
   scope, starts two fibers and waits, then its pure block calls
   `blorp_join`, which joins through the pool from the fiber, as choice 5
   implies.
3. **Choice 1:** in the new fixtures' C, the only code between a scope's
   open and its wait, besides the starts, is beside's call, its task in
   place or a join, which choice 5 allows.

**Differences from the plan:**
- **The pure-function message names the callee in backticks,** "`fetch` is
  impure, so this concurrent block cannot be in a pure function", as check's
  other messages do, where the plan wrote the call's source, `fetch(url)`.
  Check's renderer has no source text, and carrying it there would be a new
  mechanism; the coordinator chose the name (2026-12-08). The plan's table
  in "Impure tasks" now has this text.
- **The production ceiling** was corrected from +580 (the plan's estimate
  +520) to +860, a coordinator correction (2026-12-08). The plan's sketch did not cost three mechanisms: the tasks
  are checked in the block's body before any is placed, since purity is
  known only after; the pure tasks are then chained, each rest adopting its
  tasks' captures; and the fibers' tuple is bound again by position. About
  100 lines are the formatter's layout of the new code. The test ceiling
  stays +1,050.
- **Allocations equal the serial work's,** plus the block's result tuple
  when it holds more than one heap value, which a pure block pays too:
  `four_tasks`, all pure, makes 7 against its serial twin's 6. So
  `mixed_tasks` (10) and `nested_impure` (7) equal their serial twins,
  `impure_tasks` makes 8 against 7, and `impure_generic` 10 against 8, one
  tuple per instance. The fiber machinery allocates nothing: job structs and
  scopes are in the opener's frame, and stacks are mapped. Serial twins and
  their counts are in `5b/serial/`.
- **5a's interface** as landed: `blorp_scope_open` takes no kind and the
  wait's result is not cast, where the plan's sketch had `BLORP_SCOPE_ALL`.

**Tests.** Each rejection checks its exact message, help and span.
- **Check** (`test_concurrent_blocks.brp`): "a block places its tasks by
  purity", over four blocks in `main`: two pure tasks join, one impure task
  runs in place, one impure task beside one pure, and two impure tasks
  beside three pure, whose rest is published `BlockRest`; "an impure call
  in a pure function's task is rejected", with the new text; and "every
  task rule holds in an impure task": another task's binding, an outer
  binding assigned, an outer `var` read, a resource, `Terminal` included
  (4d), a scoped callable, and an unused value, each in a task that also
  calls an impure function.
- **Permissions** (`test_permissions.brp`): "impure tasks hold to the
  block's scope, and their allow and disallow nest in it". A fiber's
  `print` in `main` outside `allow` is refused at the `print`; `allow
  Console:` around the block admits it; a task's own `allow` inside `allow`
  is refused with "`allow` cannot be nested inside `allow`" and its note;
  its `disallow Clock` narrows the task, and its `disallow Console` refuses
  the call under it; a task calling `write` on a generic `sink` whose
  implementation prints is refused at the generic function's call outside
  `allow Console:`; and a task invoking a captured impure lambda is refused
  at the invocation. A pure task's `allow` keeps today's message (the
  existing placement test). "A task's call of its function's callable
  parameter holds to the block's scope" is the reviewer's probe: a loop
  task's first binding, a pure callable, sits at the index of `f`, the
  impure callable parameter the task calls, and `apply` is refused at its
  call outside `allow Console:`.
- **Specialize** (`test_static_environments.brp`): "a block's fibers and
  beside are called directly", the `FiberTasks` shape.
- **Verify** (`test_task_joins.brp`): "each fiber borrows its environment
  when every other parameter owns", "a fiber in beside's slot is rejected",
  and "a fiber naming an instance that owns a parameter is rejected", with
  "pinned instance has an owned parameter", as the join's counterpart.
- **E2e** (`test_compile/concurrency.brp`), each at `BLORP_THREADS` unset, 1
  and 4: `impure_tasks`, three fibers sharing a captured List;
  `mixed_tasks`, one fiber beside one pure task and two fibers beside three
  joined on the pool; `nested_impure`, an impure task's own fiber block and
  pure block, and a nested block as an impure task; `impure_generic`, a
  generic function's fibers per instance. `impure_task.brp` is now the
  permissions rejection: "`print` requires permission `Console`, which is
  not allowed here".
- **Pure-block identity:** every pure fixture's C is unchanged (below).

**The bites,** each one replacement in its own build of `7e20fcda3`, run
against its suite (`5b/bites/`, with `patch.py` and `run.sh`):

| Bite | Fails |
| --- | --- |
| Every task made a fiber | "a block places its tasks by purity" and "a block calls its task lambdas" |
| Every task published `Pure` | "a block places its tasks by purity" |
| An owned environment: own lends the fibers nothing | "each fiber borrows its environment when every other parameter owns"; "a fiber in beside's slot is rejected" fails too, since verify refuses the block with another message before it reaches the slots |
| `THREAD_RUNTIME` emitted twice, once for the pool and once for the fibers | `mixed_tasks`, built with the e2e harness's flags: "redefinition of 'blorp_thread_stack_bytes'" under `-Werror` |
| A task's permissions not recorded at the block: its statements not walked | "impure tasks hold to the block's scope", whose unscoped `print` is accepted, and three older permissions tests with blocks |
| Its `direct_trait_calls` dropped after the walk | the same test: the generic `sink` is accepted |
| A capture read as a parameter position in place | the same test: the captured callable is accepted |
| `run_lambda` walking tasks too | the same test: the narrowing `disallow Clock` is refused with "`disallow` can only be used inside an `allow` block" |

Every block in the e2e fixtures has at most one task that prints, so their
output keeps its order when 5c makes `print` a job.

**Review fixes.** The review found no soundness defect. Its fixes, on
`f1b2eb244` (the branch rebased onto `f9b32e615`):
- **The fragment headers** of `scheduler.brp`, `fiber.brp` and
  `blocking.brp` say a program with a fiber block emits them.
- **A fiber block cannot be empty.** `BlockFibers` and `FiberTasks` hold
  `first` and `more`, so emit's `FiberBlockWithoutFibers` and the `Result`
  of `fiber_job_name` are gone. The change stayed mechanical: check's model
  and `bodies.brp`, specialize's translation and `fiber_count`, verify's and
  emit's counts, and three tests' patterns.
- **One impure task is no `PureTasks`.** Its block's target is
  `RunTask(task)` directly, and `BlockCall.in_place` holds only what the
  in-place call binds and its type (`InPlaceResults`).
- **Names.** `CheckedTask`, which was `JoinOperand`, holds every checked
  task, fibers included. `placed_operand`, `task_chain` and `rest_lambda`
  call the rest whose body holds the join `enclosing_rest`, and say that
  `None` is the block's own body.
- **A task's capture reads check their owner**, as above.
- **The `CallableParameter` arm keeps the base's lookup.** With the lookup
  put back to `binding_type_at(context, pos)`, the new permissions test
  still passed (`suite-old-lookup.log`). A second build made the arm fail
  with `InvalidBlockTask` whenever it runs in a task walk: the check suites
  passed, and all 850 e2e fixtures gave the same C, stdout, stderr and
  status as the head's compiler (`review-r3/`). No task walk reaches the
  arm, since a task calls its function's callable parameter through the
  value its block captured, so the signature lookup guarded nothing, and
  keeping it would have cost 15 lines. With the arm calling every callee
  pure, the task probes were still refused, through the captured value,
  while a direct call in `apply` was accepted (`probes/old-lookup/`). The new test
  protects the behaviour whichever path refuses it.

**Fixture C,** every e2e fixture compiled by the base's compiler and by
`bc42a7c7c`'s (`5b/fixture-c/`, `5b/compare-2.txt`, by `5b/tools/emit-all.sh`).
Of the base's 845 fixtures, 696 compile and 149 are rejected, each with the
same status as before:
- **663** give identical C, every pure block's included;
- **33,** exactly the pool programs, change by the stack floor alone;
- **one** rejection changes its text, `impure_task.brp`'s, as above;
- **4** are 5b's new fixtures.

Every stdout and every other stderr is unchanged. After the review's fixes,
on `f9b32e615`, every concurrency fixture's C is still `bc42a7c7c`'s; the
only other changes are main's: its new `integer/bases.brp`, and type
numbers moved by its library changes in `wav/round_trip.brp` and
`lookup_errors/append_modules.brp` (`review-r3/compare-to-round2.txt`).
The pool programs' diff, `four_tasks.brp`'s:

```
569a570
> #include <limits.h>
582,583c583,584
<    not on the main one: macOS gives secondary threads 512 KiB by default. A whole number of pages, as macOS
<    requires. */
---
>    not on the main one: macOS gives secondary threads 512 KiB by default. Never less than PTHREAD_STACK_MIN, a
>    thread's least, which pthread_attr_setstacksize would refuse, and a whole number of pages, as macOS requires. */
587a589
> if(bytes<(size_t)PTHREAD_STACK_MIN)bytes=(size_t)PTHREAD_STACK_MIN;
```

**Other compilers.** GCC 15.2, in `blorp-test-linux26-amd64`, builds the
four new fixtures' C with the harness's flags under `-Werror`, at `-O0`
sanitized in both diagnostic modes and at `-O2`, and every build prints the
expected output, the diagnostic builds with balanced counts
(`5b/gcc15/`), from C identical to `bc42a7c7c`'s. Apple Clang with
`-Wnewline-eof -Werror` accepts the same C. 5b adds no runtime fragment
file to a direct-C suite, and the two fragments it changes end as before.

**Evidence** (in the main checkout's ignored `build/concurrency/landing5/5b/`,
which the paths above name):
- **The gate,** `(make -C blorp compiler && make -C blorp test)` on
  `8bd559453`, the review's fixes on `f9b32e615`: exit 0, 5,031 passed and
  none failed (`gate-3.log`). Before the review, `bc42a7c7c` on `43e2a3e1f`
  gave exit 0 with 4,990 passed (`gate-1.log`). Later commits change only
  this plan. `git diff --check` is clean, and the changed `.brp` files are
  formatted.

**Cost,** `self-compile-cost f9b32e615 8bd559453 --rounds 5 --stage2`:

| Row | Allocations | Peak heap | Instructions, median of 5 |
| --- | ---: | ---: | ---: |
| Fixed input | 16,081,072, +0.0000% | 232,172,461, +0.0000% | 17,685,680,763 to 17,739,167,964, +0.3024% |
| Stage 2 | 16,081,072, +0.0000% | 232,172,464, +0.0000% | 17,752,158,232 to 17,744,312,954, −0.0442% |
| Own source | +180,300, +1.1212% | +1.0635% | +1.5648% |

The fixed-input and stage-2 C are identical (`97e76ae00ff981f0`), as the
bootstrap subset requires. **Fixed-input instructions are 0.0024 points
over the ±0.3% ceiling,** every candidate sample above every base sample,
with identical allocations, so it is work the candidate compiler does, not
memory. The review's fixes did not add it: `self-compile-cost f1b2eb244
8bd559453 --rounds 5`, the head before the review against the head after,
gives −0.0914%, with identical allocations and C (`cost-r3-review/`).
Before the rebase, on `43e2a3e1f`'s source, 5b measured +0.2638% (5
rounds, `cost-r5/`), so the same code costs a little more on the larger
input. Not measured further, a likely source is `BodyContext`'s
`captures`, a counted union where `capture_base` was an Int, which every
copy of the context now counts. Raw samples are in `5b/cost-r3/`.

**The instruction ceiling** was corrected from ±0.3% to +0.35% on the
fixed-input row, a coordinator correction (2026-12-08). The overrun is
0.0024 points. The same code measured +0.2638% against `43e2a3e1f`, and the
review's fixes measured −0.0914%, so the margin moved with the base's input,
not with 5b's code. Whether `captures` is the source is a cost follow-up:
measure it with the context's copies counted, and move the summary out of
`BodyContext` if it is.

**Lines,** from `f9b32e615`, against ceilings of +860 (corrected, above)
and +1,050:
- **production:** +1,135 and −278, so +857 net: `bodies.brp` +250,
  `emit.brp` +238, `specialize.brp` +99, `verify.brp` +70, `model.brp` +56,
  `permissions.brp` +56, `expressions.brp` +56, `own.brp` +14,
  `resource_scopes.brp` +10, and +8 across `errors.brp`, `recursion.brp`,
  `render.brp`, `evaluate.brp`, `thread.brp` and `fiber.brp`. The review's
  fixes added 19 (+838 before them): the non-empty fiber blocks and
  `InPlaceResults`, less the `CallableParameter` arm's 15 and the one-use
  `block_fibers` helper;
- **tests:** +857 and −21, so +836 net: `test_concurrent_blocks.brp` +234,
  `test_task_joins.brp` +179, `test_permissions.brp` +157,
  `test_static_environments.brp` +60, `concurrency.brp` +49, and the four
  fixtures, 157.

**Follow-ups:**
- **A callable parameter's flow position in a written lambda's walk.** The
  `CallableParameter` arm marks, and returns, the owning function's
  parameter position, and reads its callee's type at that position, but a
  written lambda's own walk numbers its flows by the lambda's parameters,
  then its captures. 5b leaves the arm as it was. No cheap reproduction: the probes in
  `5b/probes/callable-parameter/` give the determined answer in the base
  and in 5b alike, and the one that should be accepted, `lambda_param4`, is
  refused in both, as is `lambda_param5`, whose lambda calls nothing, so a
  callable passed to a local lambda is already refused conservatively,
  which hides the index. Whether check ever gives a written lambda a
  `CallableParameter` target, rather than a call of a captured value,
  settles whether the arm is reachable there.
- **A block's result tuple** is a heap object when it holds more than one
  heap value, for pure blocks and fiber blocks alike, though each task's
  names are bound again from it at once. Binding them from the call's
  slots would save one allocation per block run.
- **"callback requires permission"** names a captured local lambda, `say`,
  as "callback" (the existing renderer's word); naming the binding would
  read better.
- **A block in a `pure func` lambda** with an impure task is told to
  "remove pure from the function", though the pure body is the lambda;
  `render_task_rule` has no word for which body holds the block.


## 5c1 results

**What landed:** a fiber's blocking natives run as generated jobs on the
blocking pool, console users take admission one at a time, a block's
started fibers run to their first wait before its beside, and a program
with fiber blocks starts its pool from `main`, raising its limit on open
files.
- **The generator** (`runtime/native_jobs.brp`). `CalledNative` names
  what a call site calls: a system operation, an audio operation, `print`
  or `print_error`. `NativeJob` is `private_create`, and `native_job`, its
  only maker, derives its kind, its admission and its `CallShape` from the
  native alone, so none of them can disagree with it; a native that runs
  in place has none. The shape comes from `system_signature`, from
  `audio_wait_shape` or from the prints' row. Each job has S2's shape: a
  struct that embeds `struct blorp_blocking_job`, a run function and a
  `_call`. Audio's four waits (`open_output`, `wait_output`,
  `close_output`, `drain_output`) are unbounded jobs, its ring's
  operations stay in place, and `audio_wait_shape` lists every operation,
  so a new one is a compile error.
- **`FileReadBody` and the `fs_jobs_runtime` split.** `Cancellable`
  carries its body's symbol, which its native's fragment defines.
  `FileRead` carries a `FileReadBody`, from which both its symbol and its
  fragment follow, so they cannot disagree. A program emits only the
  bodies its jobs name, after `FS_READ_JOB_RUNTIME`, and
  `FS_READ_PATH_JOB_RUNTIME` only with a whole-path read's body. 4d's
  hand-written `console_jobs_runtime` is gone: the console's reads are
  generated like the rest. The two bodies GCC 15 flagged in S2 initialize
  `source`.
- **Call sites.** In a program with fiber blocks, a blocking native's call
  names its `_call`. `debug.log` names the native itself: pure code runs
  off a fiber, where a `_call` would find fibers live and stop the program
  (choice 1). Emit passes "this program has fiber blocks" down as a `Bool`
  from `append_function` to `c_callable`, since no record already threaded
  through those functions could carry it, and the coordinator ruled out
  refactoring emit's parameter lists in 5c1 (see the follow-ups).
- **Admission (choice 4).** `blorp_task_run_console_job` admits one console
  user at a time: `read_line`, `read_exact`, `terminal.read_input` and
  `process.run`, which `console_user` lists in a match beside
  `system_job`. The carrier owns the holder and a queue of waiting users.
  Admission passes on as soon as the holder's job wait ends, before the
  holder resumes, in one of two places: when the carrier routes the job's
  completion from the inbox, or when the holder's own park finds its wait
  already ended. That park returns `BLORP_FIBER_STOP_YIELDED`, which is how
  5c1 read "finds its wait already ended"; the coordinator accepted the
  reading, `blorp_carrier_pass` says so where admission passes on, and a
  direct-C case covers it.
- **Choice 5's overlap.** `blorp_scope_run_started`, called between a mixed
  block's starts and its beside, runs the started fibers to their first
  wait. Off a fiber, it runs one carrier pass over the ready queue; on a
  fiber, the opener ends its own wait and parks, so it yields behind them.
- **The pool's start and the descriptor limit.** In a program with fiber
  blocks only, `main` calls `blorp_blocking_start()` first. Its once-only
  body records the signal mask, as before, and raises the soft limit on
  open files to the hard limit, which on macOS it clamps to
  `kern.maxfilesperproc`, as Go's runtime does. A refusal keeps the limit.
- **A program without fibers keeps its C,** the compiler's included: no
  `_call`, no job, no `blorp_task_current` and no `blorp_blocking_start`.
  The review's renamed line-lock refusal is the one exception: it changes
  the compiler's own C and four console programs' ("Review
  measurements").

**The `Launch` reading.** 5c's Contents named `Launch`, but 5f's own
Contents make `capture`, `output` and `run` `Launch`, whose body exists only
to wait beside a cancel and to start nothing once cancelled. Nothing
cancels a task until 5e. So in 5c1 `capture` and `run` stay `Unbounded`
jobs, which hold a helper for the child's life, and 5f adds the variant
with its behavior.

**The lock order, corrected.** This note and `scheduler.brp` said the fork
lock was innermost, with nothing taken under it. `run` and
`exit_interrupted` take the terminal's claim under the fork lock's write
side, so the rule is now: no kernel lock is taken under the fork lock; under
its write side, `run` and `exit_interrupted` take only the terminal's claim;
nothing takes the fork lock under the claim, nor a stdio lock under either;
and only the fs readers' ended-pipe mutex may be held when the fork lock is
taken. The comment in `scheduler.brp` says the same, and so does "Lock
order" above.

**The window until 5c2.** In 5c1, `exit_interrupted` on a fiber is a job,
and the carrier runs other fibers during it, whose print jobs can write
between its flush and its raise. So a racing print's line longer than
stdio's buffer can be cut, which S3 measured in 57 to 297 of 300 runs with
5,000-byte lines ("S3 results"). 5c2 holds the stdio locks from the flush
to the raise, which S3 found closes it.

**The split and its corrections,** each a coordinator correction under the
standing delegation (2026-12-08):
1. **The split.** 5c's estimate came to about +430 production and +1,800
   tests against +500 and +950, so 5c became 5c1 (+460, +1,150) and 5c2
   (+100, +850) ("The landing sequence").
2. **After a growth audit:** 5c1's production ceiling +460 → +540 and its
   test ceiling +1,150 → +1,300. The emit flag costs 81 lines, most of
   them the formatter wrapping argument lists that the flag pushes past
   width 100: a copy of `emit.brp` without it formats to 6,289 lines
   against 6,370. The generator's exhaustive `audio_job` and `NativeJob`'s
   construction rule cost the rest of production's excess. In tests, the
   e2e suite needs shell cases for standard input and a closed standard
   output, which the harness's `NativeRun` cannot express.
3. **Tests +1,300 → +1,400.** The coordinator's three additions, the two
   `test_emit` cases, the orphan-free `many_captures` and its hard-limit
   check, cost 149 lines, and the ceiling leaves room for a review round's
   test or two.

**Lines before review,** from `6cc4873e4`, against ceilings of +540 and
+1,400 (corrected, above):
- **production:** +769 and −244, so +525 net: `native_jobs.brp` +259,
  `emit.brp` +164, `system.brp` +90, `scheduler.brp` +68, `fs.brp` +21,
  `blocking.brp` +21, and `console.brp` −98, its hand-written jobs gone;
- **tests:** +1,510 and −178, so +1,332 net: `system_job_test.c` +435,
  `jobs.brp` +283 and its five fixtures +325, `scheduler_test.c` +176,
  `system_job_suite.brp` +108, `test_runtime_requirements.brp` +59,
  `console_test.c` −75 and the rest +21.

**`many_captures` leaves no child behind.** Its 256 leaves and its
coordinator are shell children waiting on FIFOs, and two runs aborted
mid-wait left 427 of them blocked for good. Blorp's file API can hold a
FIFO only as a reader, since a reader opens with `O_NONBLOCK` and a writer
replaces its file, and `capture` writes a child's input eagerly and closes
it. So the program holds a lifeline FIFO open for reading, and never reads
it, until the block has ended. Each child opens the gate and arrivals FIFOs
for reading and writing, which never waits, and hands those writers to a
`cat /dev/zero` into the lifeline, keeping only what it reads itself. The
`cat` fills the lifeline once and blocks; it is there to end. When the
program closes the lifeline or dies, every `cat` dies by SIGPIPE, the FIFOs
lose their writers, and every child's read ends. A probe confirmed that a
writer blocked on a full FIFO on macOS dies by SIGPIPE when the reader
closes. Runs killed at 15 to 220 ms, and aborts at hard limits of 256, 600
and 1,000, left no process behind.

**The descriptor limit.**
- **What `many_captures` needs.** Its 257 helpers hold two descriptors
  each, and its 257 captures two each while they wait and more while
  they start their children. Lowering the hard limit on macOS, runs failed
  at 1,040 three times in three, failed once in three at 1,060 and 1,100,
  and passed from 1,150. Near the floor, a leaf's capture fails with
  EMFILE and the barrier waits for the run's timeout.
- **So the test checks first.** `jobs.brp` requires a hard limit of
  2,048 (1,024 since the test shrank, in "`many_captures` on CI" below),
  and a lower one fails the test with "many_captures needs a hard limit of
  at least 2048 open files, since the pool raises its soft limit to it;
  this host's is 1500".
- **The harness lowers only the soft limit** (`ulimit -S -n`), so a program
  with fiber blocks can raise it. A descriptor limit in a native run now
  bounds only a program without them; `files/lines` and
  `streaming/compare`, the two runs that set one, have none.
- **Hard limits seen:** this Mac, unlimited (`kern.maxfilesperproc`
  122,880); the Docker image `blorp-test-linux26-amd64:product-forwarding`,
  1,048,576, soft and hard. CI's GitHub-hosted runners (ubuntu-latest,
  ubuntu-24.04-arm, macos-15) were not read: only a CI run can show them.

**Tests:**
- e2e (`test_compile/jobs.brp`): `jobs/overlap`, `jobs/many_captures`,
  `jobs/debug_log_beside_fibers`, `jobs/console_readers` and
  `jobs/print_closed_pipe`, each with exact output and strict allocations;
- `system_job_suite`: every native's job compiled under `-Werror` with an
  emitted program's fragments, and S2's run table, 15 cases each run in
  place and on a fiber with the same output and allocations;
- direct C (`scheduler_suite`): admission's order, its hand-on when the
  holder's park yields, and choice 5's entry off a fiber and on one;
- `test_emit`: a fiber program's blocking native calls its job's `_call`
  and emits the job; a program without fibers emits no `_call`, no job and
  no `blorp_task_current`.

**Bites** (`build/concurrency/landing5/5c/bites/summary.log`), each built on
its own:

| Bite | Failed |
| --- | --- |
| The flag forced off | `test_emit`'s fiber case |
| The flag forced on | `test_emit`'s no-fiber case, and the clock origin's |
| Jobs in place | `overlap` timed out, and `many_captures` |
| No raised limit | `many_captures`: "cannot start a blocking helper: pipe failed: Too many open files" |
| The SIGPIPE handler never installed | `print_closed_pipe` on macOS: exit 141, not 7 |
| `debug.log` given a job | `debug_log_beside_fibers`: "scheduler invariant broken: impure code ran off a fiber while fibers are live" |
| The generator dropping an argument | `system_job_suite`'s build: "too few arguments" |
| No admission | `admission_order`: "two console jobs ran at once" |
| No pass on a yield | `admission_yielded`'s holder assertion |
| Beside first | `started_first`'s assertion |

**Measurements,** on an Apple M4 under macOS 26.7.1, with the logs in
`build/concurrency/landing5/5c/`:
- **The gate** (`gate-1.log`), on `b658098b6`: exit 0, 5,078 passed and
  none failed. `make -C blorp test-runtime-tsan` (`tsan-1.log`): exit 0,
  52 passed, `admission_order`, `admission_yielded` and `started_first`
  among them.
- **The compiler's cost** (`cost-1.log`, `self-compile-cost 6cc4873e4
  b658098b6 --rounds 3 --stage2`): the compiler's C is identical, for the
  fixed input and at stage 2 (`525c4f026d945f3a`), so `--rounds 5` was not
  needed.

| Row | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 16,263,206 | 16,263,206 | +0.0000% |
| Fixed-input peak heap | 234,719,094 | 234,719,094 | +0.0000% |
| Fixed-input instructions | 17,955,038,822 | 17,962,765,432 | +0.0430% |
| Stage-2 allocations | 16,263,206 | 16,263,206 | +0.0000% |
| Stage-2 peak heap | 234,719,097 | 234,719,097 | +0.0000% |
| Stage-2 instructions | 17,947,245,820 | 17,955,148,493 | +0.0440% |
| Own-source allocations | 16,263,206 | 16,336,503 | +0.4507% |
| Own-source instructions | 17,946,029,057 | 18,046,198,964 | +0.5582% |

  Own source is the compiler compiling itself, so its rows grow with the
  525 lines it adds.
- **The read path** (`bench/`, `bench-3.txt`), on S2's bench adapted to
  the generated jobs: `-O2`, N = 200,000, whole-process instructions from
  `/usr/bin/time -l`, per operation, less the median of an N = 0 run in
  every round.

| Operation | Native | Its `_call` | Change | Ceiling |
| --- | ---: | ---: | ---: | ---: |
| `write` of a 13-byte line, off a fiber | 5,353.4 | 5,357.6 | +0.080% | +0.15% |
| `entry_kind`, off a fiber | 13,071.4 | 13,077.8 | +0.049% | +0.15% |
| `read_line`, off a fiber | 5,928.4 | 5,933.8 | +0.091% | +1.0% |

  `read_line` on a fiber, never spinning, took 36,451 instructions
  (`bench-2.txt`, 7 rounds; ceiling 40,000; S2 measured 36,598), and
  782.8 ns while spinning. The branch costs 4.2 to 6.4 instructions a call;
  S2 found 4 to 6. Every job's allocations equal its in-place run's in the gate's
  `system_job_suite` run table ("after the same allocations").
- **How the bench was settled.** Two earlier runs read higher, and both are
  kept. The first (`bench-1.txt`: write +0.421%, `entry_kind` +0.198%)
  passed each native through a function pointer, which S2's driver does
  not, so the native and the branch could not inline. The second
  (`bench-2.txt`, S2's direct calls: write +0.204%, `entry_kind` +0.044%)
  subtracted one N = 0 run per operation, as S2's `bench.sh` does, and
  the native's ran high: 28.09M instructions, where 28 of the third run's
  30 fell between 27.39M and 27.68M. That is 3.5 instructions an
  operation, most of what the branch costs. The third run takes an N = 0
  run in every round, over 15 rounds.
- **Fixture C** (`compare-1.txt`), every fixture compiled by each side:
  697 identical, 149 refused by both with the same message, 5 new (the
  `jobs/` fixtures), and 4 fiber programs changed (`impure_generic`,
  `impure_tasks`, `mixed_tasks`, `nested_impure`). Each of those adds
  `blorp_string_print`'s job, names its `_call` at the call site, calls
  `blorp_blocking_start` once and `blorp_scope_run_started` 2, 0, 2 and 1
  times. Their other 131 changed lines are the same runtime fragments in
  all four. A program without fiber blocks compiles to the same C.
- **GCC 15** (`gcc15-1.log`), in `blorp-test-linux26-amd64:product-forwarding`
  (GCC 15.2.0) with `-std=c11 -Wall -Wextra -Werror -pedantic -pthread
  -fstack-clash-protection`: `system_job_test.c` with every native's job,
  `scheduler_test.c`, and the nine fiber fixtures' C each built clean at
  `-O0` and `-O2`, 22 builds; and the run table's 15 cases, built with GCC
  at `-O2`, printed the same in place and on a fiber.
- **`-Wnewline-eof`** (`newline-eof-1.log`): the same sources pass
  `clang -Wnewline-eof -Werror`, and every runtime file they include ends
  in a newline; a fragment without one fails it.

**Review fixes.** The review found 2 blockers, 4 minors and 4 nits, and
5c1 fixes them all:
- **File read jobs without a whole-path read** (blocker). Every file read
  body came after `blorp_fs_read_path_job`, which calls
  `blorp_fs_read_descriptor`, and only `read_text`'s and `read_bytes`'
  fragment defines that. So a fiber program that read with `fold_lines`
  or `read_chunk`, but neither of those, failed to compile its C. The
  helper is now `FS_READ_PATH_JOB_RUNTIME`, emitted only with those two
  bodies, and both helpers are `static`. The suites missed it because
  `system_job_suite` and `fs_suite` compile every body and every fragment
  together, and no e2e fixture read a file on a fiber. `jobs/file_readers`
  does: two fibers count a file's lines with `fold_lines` while a third
  reads its first chunk.
- **`called_native` is exhaustive** (blocker): its seven native arms;
  `DebugLogLine`, kept in place by choice 1; one arm for the pure
  computations; and one for the four that specialization lowers away. A
  new operation is a compile error there. A wildcard cannot be bitten
  except by compiling, which the build does.
- **Admission refuses a claim other than `QUEUE`:** a waiting user parked
  in the run that queued it, and nothing else ends an admission wait, so
  `blorp_admission_pass` stops the program with "an admission wait was
  ended by another party", as `blocking.brp` does on `LOST`.
  `scheduler_suite`'s `admission_lost` case checks that message: the
  third of three console users ends the second's admission wait, then
  releases the first's job. With the old `== QUEUE` test the program stops
  later, as stuck, so the case fails.
- **`NativeJob` from its native alone,** and `FileReadBody` in place of
  `JobBody`'s symbol and fragment ("What landed").
- **Docs:** "Lock order" above now matches `scheduler.brp`; "The window
  until 5c2" above; 4c's publication after submit and leave lock move to
  5e in the obligations, since nothing cancels a job before it; the README
  says that children inherit the raised soft limit.
- **The console's trylock refusal** names console admission, not the
  removed kernel: "a cancellable console read found the line lock held:
  console admission runs one console user's job at a time". The console
  and terminal suites assert the new text.
- **Nits:** emit's stale "5b submits no job" comment; `started_first`'s
  job waits on `admission_yielded`'s condition variable instead of
  spinning on `sched_yield`; `CallShape` and `JobField` records replace
  the generator's tuples, and audio's three handle waits are named; emit
  writes `blorp_scope_run_started` once, before any beside, and the flag
  is `fiber_blocks` everywhere.

**Review measurements,** on `0db8e0af0`, rebased on `33cff5089`, and on
`5a691bf78`, which adds the admission case, with the logs in
`build/concurrency/landing5/5c/`:
- **Lines,** from `33cff5089`: production +793 and −248, so +545 net, and
  tests +1,581 and −181, so +1,400 net. The review fixes added 20
  production lines, within the +560 the coordinator allowed for review
  growth (2026-12-08): `emit.brp` +12 (`called_native`'s arms),
  `native_jobs.brp` +12 (`CallShape`, `JobField`), `fs.brp` +6 and
  `scheduler.brp` +2, against `system.brp` −12 (`JobBody` gone). Tests
  grew by 93: `jobs/file_readers` +49, `scheduler_test.c` +25 (the
  condition variable and the admission case), `jobs.brp` +12 and
  `scheduler_suite.brp` +7. At `5a691bf78` tests are +1,606 and −181, so
  +1,425 net.
- **Test ceiling +1,400 → +1,430,** a coordinator correction for review
  growth (2026-12-08): every refusal needs a test that checks its message,
  and the admission case, about 25 lines, did not fit under +1,400.
- **The gate** (`gate-3.log`, on `0db8e0af0`): exit 0, 5,099 passed and
  none failed. `make -C blorp test-runtime-tsan` (`tsan-2.log`): exit 0, 52
  passed. On `5a691bf78`, the last code commit: the gate (`gate-4.log`)
  exit 0, 5,100 passed and none failed, `admission_lost` among them, and
  `test-runtime-tsan` (`tsan-3.log`) exit 0, 52 passed, since
  `admission_yielded` now shares the case's setup.
- **The compiler's cost** (`cost-2.log`, `self-compile-cost 33cff5089
  0db8e0af0 --rounds 3 --stage2`):

| Row | Base | Candidate | Change |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | 16,264,557 | 16,264,557 | +0.0000% |
| Fixed-input peak heap | 236,861,033 | 236,861,033 | +0.0000% |
| Fixed-input instructions | 18,031,912,113 | 18,045,619,261 | +0.0760% |
| Stage-2 allocations | 16,264,557 | 16,264,557 | +0.0000% |
| Stage-2 peak heap | 236,861,036 | 236,861,036 | +0.0000% |
| Stage-2 instructions | 18,048,198,618 | 18,038,613,962 | −0.0531% |

  The stage-2 C is identical. The fixed-input C differs in 8 lines, all of
  them the console line lock's comment and its trylock refusal, which the
  compiler's own console reads include: the renamed refusal of review
  item 6. Nothing else in the compiler's C changed, and the coordinator
  accepted the difference (2026-12-08). `5a691bf78` changes only tests, so
  the compiler is unchanged and this run stands for it.
- **Fixture C** (`compare-2.txt`, against `33cff5089`): 693 identical, 149
  refused by both with the same message, 6 new (the `jobs/` fixtures, with
  `file_readers`), the same 4 fiber programs changed, now by 133 runtime
  lines each (the admission refusal's 2 more), and 4 programs without
  fibers (`console/lines`, `console/prompt`, `console/protocol`,
  `terminal/input`) changed only by that refusal's 8 lines, which the
  coordinator accepted.
- **GCC 15** (`gcc15-2.log`): `system_job_test.c`, `scheduler_test.c` and
  the ten fiber fixtures, `file_readers` among them, each built clean at
  `-O0` and `-O2`; the run table's 15 cases printed the same in place and
  on a fiber; `file_readers` printed `3 3 14`; and `admission_order`,
  `admission_yielded` and `started_first` passed. `-Wnewline-eof`
  (`newline-eof-2.log`) is clean.
- **Bites** (`bites/summary.log`): with the file read fix reverted,
  `jobs/file_readers`' C fails to build on "call to undeclared function
  'blorp_fs_read_descriptor'"; with the old admission test,
  `admission_lost` stops as stuck instead; and with an arm dropped from `called_native`,
  the compiler's own build fails on "non-exhaustive match", which is the
  only way to bite an exhaustive match.

**`many_captures` on CI.** Seed CI on `baef580c6` (run 48235608446)
failed one test: `jobs/many_captures`' normal binary timed out after 10 s
on the macOS ARM64 runner, with nothing on standard error, so no leaf's
capture had failed. Its hard-limit check passed there, so that runner's
hard limit is at least 2,048. On this Mac the run takes 0.8 s.
- **How it scales,** on an Apple M4 under macOS 26.7.1, built as the
  harness builds its normal binary (ASan and UBSan, `-O0`) and at `-O2`
  without sanitizers, each run under `ulimit -S -n 256`, medians of three
  (`build/concurrency/landing5/5c/scale/`):

| Leaves | Build | Real | User | Sys | Max RSS | Forks, time in `fork` |
| ---: | --- | ---: | ---: | ---: | ---: | --- |
| 64 | ASan `-O0` | 0.18 s | 0.14 s | 0.42 s | 121 MB | not measured |
| 128 | ASan `-O0` | 0.38 s | 0.30 s | 1.00 s | 156 MB | 130, 257–286 ms |
| 256 | ASan `-O0` | 0.82 s | 0.59 s | 2.31 s | 220 MB | 258, 597–651 ms |
| 64 | `-O2` | 0.07 s | 0.10 s | 0.19 s | 9 MB | not measured |
| 128 | `-O2` | 0.15 s | 0.19 s | 0.42 s | 16 MB | 130, 75–78 ms |
| 256 | `-O2` | 0.32 s | 0.38 s | 0.92 s | 29 MB | 258, 186–197 ms |

- **Where the time goes.** `capture` forks the whole program under the
  fork lock, one fork at a time, and a fork costs more as the program
  grows: 2.3 to 2.5 ms each at 256 leaves under ASan, whose map has about
  5,500 regions, against 0.75 ms at `-O2`. At 256 leaves the forks alone
  take 0.6 s of the 0.8 s run, and halving the leaves more than halves
  the run. CI's runner took more than 12 times as long as this Mac; at
  that ratio 128 leaves take about 4.6 s there, but only a CI run can
  show it.
- **Descriptors.** `lsof`, while the 256 leaves waited, showed 1,028
  pipes: two for each of the 257 helpers and two, standard output's and
  standard error's, for each waiting capture. A capture holds five more
  while it starts its child: the child's ends of those two pipes, the
  exec report's pipe and `/dev/null` for its input.
- **Where the 220 MB is.** While the 256 leaves wait, `vmmap` finds the
  ASan build 197 MB resident. 100 MB of it is the process's own: ASan's
  regions 67 MB, the 512 fibers' stacks 12 MB (about 24 KB touched of
  each 8 MiB), the 258 threads' stacks 4 MB and page tables 5.5 MB. The
  rest is shared library pages. The peak comes later, as fibers end:
  ASan's poisoning of each of the 64 cached stacks writes 1 MiB of
  shadow, and without it the peak falls from 223 MB to 157–160 MB. The
  `-O2` build's own footprint is 16.7 MB, 8 MB of it fiber stacks and
  4 MB thread stacks. Nothing here is out of proportion for 512 fibers.
- **The new size.** Seven deep, 128 leaves and the coordinator wait on
  129 helpers, more than the 126 that fit under 256 descriptors
  ("Descriptors on a default macOS", `CONCURRENCY_PLAN.md`), so the
  helpers' 258 descriptors alone pass the limit, and with the captures'
  `lsof` finds 516 pipes while they wait. Six deep, 65 helpers and captures
  would need about 260, at the limit's edge. Lowering the hard limit, runs
  at 128 leaves failed three times in three at 500 to 520, once in three
  at 530 and 560, and passed all 24 from 570 to 700, so `jobs.brp` now
  requires 1,024, about the margin 2,048 gave 256 leaves. The fixture's
  strict run makes 1,963 allocations, and its compile ceiling is 227,810.
- **The bite still bites.** With `blorp_blocking_raise_descriptors`
  returning first, the 128-leaf run is killed by SIGABRT with "error:
  cannot start a blocking helper: pipe failed: Too many open files"
  (`bites/no_raised_limit_128.log`).
- **Lines:** the fixture's header says why it is no larger, 3 lines more,
  so tests are +1,609 and −181 from `33cff5089`, +1,428 net, within
  +1,430; production is unchanged at +545.

**Follow-ups:**
- **`capture` without a fork of the whole program.** Each `capture` forks
  the program, one at a time under the fork lock, so a program with many
  fibers and helpers pays for its whole address space in every capture:
  2.3 ms each at 256 leaves under ASan here, and more than 10 s for 257
  on CI's macOS runner. `posix_spawn` would avoid the copy, on macOS and
  on Linux, where glibc spawns with `CLONE_VM`. The child's setup would
  move to spawn attributes and file actions, and its working directory
  needs `posix_spawn_file_actions_addchdir_np`, an extension on both.
- **An emit context record.** One record for what every `append_` function
  threads (`unions`, `records`, `types`, `nearest`, and now
  `fiber_blocks`) would pay back the flag's 81 lines and shorten each
  signature.
- **A child's descriptor limit.** A program with fiber blocks raises its
  soft limit, and the children it starts inherit the raised limit. Go
  restores the original in each child; 5f does the same (moved there on
  2026-12-09).
- **The flush's cost,** S2's finding, is still open.

## 5c2 results

**What landed:** `exit_interrupted` holds the stdio locks, `run` reports its
leave's defect after the fork lock is released, blocking helpers retire
after ten idle seconds, and S3's exit cases and `jobs/child_mask` are
tests.
- **`exit_interrupted`'s stdio locks.** It takes stdout's and then stderr's
  lock before its flush, and releases them once the fork lock is released.
  `print` writes its line and newline under one `flockfile`, so a print job
  racing the call either writes its whole line before the flush or does not
  begin until the process has ended. A print blocked on a full pipe holds
  its stream's lock, so the call waits behind it, as it waits at that print
  in place.
- **`fault` is unchanged.** It never flushes, and takes no stdio lock but
  stderr's, for its own line; the 5c2 entry said "or takes a stdio lock",
  which was too strong (corrected there).
- **`run`'s leave.** `blorp_process_leave_interrupts` reported an
  unbalanced leave, a runtime defect, with `fprintf(stderr)` under the fork
  lock's write side. Beside `exit_interrupted`, which holds stderr's lock
  while it waits for that side, the defect would hang instead of aborting.
  The leave now sets an `unbalanced` out-parameter, and `run` reports the
  defect once it has released the lock (the lock-order audit's one
  finding; the coordinator chose this fix, 2026-12-09).
- **Retirement.** A helper with no job waits on its idle with
  `blorp_idle_wait_for`, which spins as `blorp_idle_wait` does and then
  waits on its condition variable until a deadline. The deadline is on
  `CLOCK_REALTIME`, which `pthread_cond_timedwait` uses on macOS, where
  `pthread_condattr_setclock` does not exist; a step of the wall clock
  only moves it. At the deadline, `blorp_blocking_retire` takes the pool's
  lock and retires the helper only if no submit has handed it a job, which
  it otherwise runs. A retiring helper is unlinked from the idle list,
  where it must be, or the pool stops as broken; it goes on a `retired`
  list, its cancel pipe is closed after the lock is released, from a copy,
  and its thread returns. `blorp_blocking_choose` takes an idle helper,
  then a retired one, then a new one.
- **Why ten seconds** (`BLORP_HELPER_IDLE_MILLISECONDS`): tokio's blocking
  pool keeps an idle thread that long. A program whose blocking calls come
  in a steady rhythm keeps its helpers, and a burst's helpers, two
  descriptors each, are given back. A suite may define it smaller, as it
  may `BLORP_IDLE_SPINS`.
- **Why retired records are kept:** a submit notifies the helper it handed
  a job after releasing the pool's lock, so that notify can still be inside
  `blorp_idle_notify`, on the helper's mutex and condition variable, after
  the helper has run the job, waited out its idle and retired. A freed
  record would make that a use-after-free, which a bite shows under ASan.
  A kept record keeps its idle wait, so its reuse makes none, and the list
  holds at most the peak number of helpers; the thread and its two
  descriptors are what retirement gives back.
- **Cancels:** a cancel writes a job's helper's cancel pipe only under the
  pool's lock while the job runs, and a helper retires only from its own
  loop, with no job, so no cancel reaches a closed pipe.
- **The helpers' mask needs no reset.** `jobs/child_mask` finds that a
  child a fiber's `capture` starts holds back the same signals as one
  started outside any block, on macOS and on Linux (below).

**The lock-order audit.** The order is the stdio locks, then the fork lock,
then the terminal's claim. A deadlock needs a stdio lock taken while the
fork lock or the claim is held; the brief stated the rule the other way
round (corrected, below). Both directions were checked:
- **A stdio lock held, then the fork lock taken:** only by
  `exit_interrupted`, by design. `print` takes its SIGPIPE guard, whose
  first-use install is a `sigaction` under `pthread_once`, before its
  stream's lock, and holds that lock only around its write.
- **The fork lock or the claim held, then a stdio lock taken:** only by
  `run`'s leave defect, now reported after the release.
  - `run` and `capture` flush before the write side, and under it make
    only `sigaction` calls, the claim and `fork`. Both children's setup
    between `fork` and `exec` is async-signal-safe and uses no stdio.
  - The claim and the give-back write with `write(2)`. The terminal
    flushes before every claim: its entry, its leave and its exit handler.
    Its signal handlers use no stdio.
  - The read side's holders use none: `blorp_process_pipe`, the terminal's
    set-up, the fs readers' `end_fifo` and the blocking spawn's pipe.
  - The fork lock's own failures, and `end_fifo`'s `fcntl` failure, call
    `abort()`, whose macOS flush skips a stream another thread has locked.
- **`fork()`** does not wait on a stdio lock another thread holds, on macOS
  or on glibc 2.43: "fork took 1 ms" with both locks held for 500 ms.
  Nothing takes glibc's stdio list lock while fibers are live: the
  runtime's only `fopen` and `fclose` are the allocation-sites report's,
  at start and finish, and stdout's close at exit, all on `main`.

**The exit audit.** The runtime calls `exit()` only before `main`'s code,
and `_exit()` only in a child:
- `join.brp:259`, the `BLORP_THREADS` refusal: emitted `main` calls
  `blorp_join_requested_threads()` before any program code, and nothing in
  the compiler or the library sets the environment, so a later read finds
  the value already accepted;
- `memory.brp:235`, `:240` and `:270`: the leak check's and the
  allocation-sites report's refusals, in `blorp_memory_start`, `main`'s
  first call;
- `process.brp:462`: `_exit` in a forked child whose `exec` failed.

`terminal.brp:400`'s comment named join's refusal as an `exit()` that skips
a scope's leave; it now says the runtime calls `exit()` only before
`main`'s code.

**Tests:**
- **The exit suite** (`exit_suite.brp`, `fixtures/exit_test.c`). Each of
  S3's twelve cases runs in a child under `alarm()`, on the system job
  suite's runtime, and its own test, named by the fixture's table, runs it
  on an ASan and UBSan probe whose idle waits never spin and on an `-O2`
  probe. ThreadSanitizer runs every case but two: `fault_beside_blocked_print`,
  which hangs under it alone (S3, "Not root-caused"), and
  `normal_exit_closed_stdout` (see "Found, not done"). The probe checks
  how the child ended, its stderr exactly, every line whole and in order,
  a pty cooked again, and, from an exit handler registered first, that
  every helper started is on the idle list, or on the retired one once its
  idle wait gave up, with no job handed and none queued. Wrappers stall a printer's line between its
  halves, open a gate once `exit_interrupted`'s flush is done for a print
  that writes half its line and waits (the deterministic `whole_lines`,
  which fails unless that print writes its half line or reaches stdout's
  lock within the gate), stall a helper in its last completion's tail, and
  check that a scope's report drain and give-back run on `main` with no
  fiber live.
- **The tail stall.** A helper goes back on the idle list before its
  completion's tail, so a stall in a mid-program tail delays the next job
  handed to that helper, not the exit. `normal_exit_tail_stalled` stalls
  the helper of the program's last job in that tail:
  - the stall is armed once every helper has finished its last job's tail,
    so no earlier job's helper can take it;
  - the last job prints only once the carrier waits on its idle condition,
    read under the carrier's idle mutex, so its completion must notify the
    carrier;
  - the stall is recorded just before that notify's unlock, after which the
    exit may come at any time;
  - the stall never ends, so an exit that waits for the helper hangs until
    the child's 10 s alarm. An exit that gave up waiting sooner would pass.

  The first form had none of these guarantees, and failed in about 1 run in
  80 on a loaded Linux host (found 2026-12-17). Its limit of 3 s on the
  whole case would have caught an exit that waited between 3 and 10 s, but
  also failed when the host paused.
- **Retirement, in direct C:** `helper_retires_after_idle`,
  `submit_races_retirement` and `notify_races_retirement`, on the ASan,
  `-O2` and ThreadSanitizer probes. Wrappers land a submit exactly when an
  idle wait gives up, and stall a notify, on the thread that submitted,
  until the helper it reaches has retired. That helper's deadline is held
  until the notify, so a late carrier cannot miss the race (review), and
  a missed race says so rather than hang.
- **`jobs/child_mask`:** a shell reports each signal whose trap never ran
  after it sent the signal to itself, so blocked or ignored, since macOS's
  `ps` shows no mask. Outside any block and on two fibers the reports are
  equal; with SIGINT and SIGUSR1 blocked and SIGUSR2 ignored, all three
  read "held back: INT USR1 USR2", on macOS and on Linux. Its compile
  ceiling is 171,037 (148,728 measured), and its strict run makes 43
  allocations.
- **The probes' builder** puts a probe's flags after its source, so they
  may name libraries, as the exit probe's audio link flags do.

**Bites** (`build/concurrency/landing5/5c2/bites/summary.log`):

| Bite | Fails |
| --- | --- |
| `fault` flushes first | `fault_beside_blocked_print` hangs until its alarm |
| `exit_interrupted` without its stdio locks (the base) | `exit_interrupted_whole_lines`: a cut line at the end, on `-O2`, ASan and ThreadSanitizer |
| helpers record a mask with SIGINT toggled | `exit_interrupted_sigint_blocked_job` ends by SIGINT; `exit_interrupted_job_mid_print` exits 0; `jobs/child_mask`'s reports differ |
| retirement without the `handed` check | `submit_races_retirement` stops with "a retiring helper with no job was not on the idle list" |
| retirement frees the record | `notify_races_retirement`: ASan's heap-use-after-free in `blorp_idle_notify`; the `-O2` and ThreadSanitizer probes fail its reuse checks |

**Decisions on the brief,** each the coordinator's (2026-12-09):
1. **`run`'s leave reports its defect after the release** (option A),
   the lock-order audit's one finding.
2. **The audit rule's direction.** The brief said no path may take the fork
   lock while it holds a stdio lock, which `exit_interrupted` does by
   design. The deadlocking direction is a stdio lock taken while the fork
   lock or the claim is held; "Lock order" and `scheduler.brp` now say so.
3. **`terminal.brp:400`'s stale example,** fixed in place, since the exit
   audit found it.

The child's descriptor limit moved to 5f, as the brief asked, since 5f's
launches change the child's setup.

**Budget corrections,** each the coordinator's under the standing
delegation (2026-12-09):
1. **The C that changes.** The compiler's own C differs in
   `blorp_process_exit_interrupted` and in `run`'s leave, so the cost
   step's condition reads "the compiler's C differs only in those two",
   and the table's column adds every `run` program. The cost ceilings are
   unchanged. The column also names programs that enter a terminal scope,
   whose C changes only by `terminal.brp:400`'s comment.
2. **The test ceiling,** +850 → +900. S3's twelve exit cases each get a
   test of their own, listed from the probe itself, so no hand-kept list
   can drift; the listing costs about 35 lines over one test per probe, the
   system job suite's precedent. Nothing is compressed and no coverage is
   dropped. Production stays at +100.
3. **Review growth,** tests +900 → +930, as in 5c1: the review's fixes
   (the notify race's held deadline, `whole_lines`' check that its print
   raced, the refused empty listing and the second case left out of
   ThreadSanitizer) took tests from +891 to +925.

**Measurements,** with the logs in `build/concurrency/landing5/5c2/`:
- **Lines,** from `79643505a`, after the review's fixes: production +119
  and −32, so +87 net (ceiling +100); tests +941 and −16, so +925 net
  (ceiling +930, corrected twice).
- **Cost** (`self-compile-cost 79643505a fefbcaba8 --rounds 3 --stage2`,
  `cost-1.log`), on macOS arm64:

  | Measure | Base | Candidate | Change |
  | --- | --- | --- | --- |
  | Fixed-input allocations | 16,357,624 | 16,357,624 | +0 |
  | Fixed-input peak heap | 237,920,135 | 237,920,451 | +0.0001% |
  | Fixed-input instructions, median of 3 | 18,096,147,117 | 18,093,252,435 | −0.016% |
  | Stage 2 allocations | 16,357,624 | 16,357,624 | +0 |
  | Stage 2 peak heap | 237,920,138 | 237,920,138 | +0 |
  | Stage 2 instructions, median of 3 | 18,073,685,942 | 18,076,518,441 | +0.016% |

  The fixed-input C differs only in `blorp_process_exit_interrupted` and
  `run`'s leave (`compiler-c-fixed-input.diff`); stage 2's is identical.
  Each instruction change is far inside ±0.15%, so three rounds sufficed.
- **Fixture C** (`compare-1.txt`): 694 fixtures keep their C and 149 are
  refused by both with the same message. The ten fiber programs share one
  change, 89 lines of retirement, the timed idle wait and the lock-order
  comment. Without fibers, `process/run_exit_interrupted` changes by the
  stdio locks and `run`'s leave, `process/run_terminal` by `run`'s leave,
  and `terminal/input` by the comment. `jobs/child_mask` is new.
- **Gates:** `make -C blorp compiler && make -C blorp test` on
  `fefbcaba8` exited 0, 5,173 tests passing and none failing
  (`gate-1.log`); `make -C blorp test-runtime-tsan` exited 0, 56 runs
  (`tsan-1.log`). After the review's fixes, on `6b84b8689`: the gate
  exited 0, 5,173 passing and none failing (`gate-2.log`), and
  `test-runtime-tsan` exited 0, 56 runs (`tsan-2.log`). The compiler
  built there emits the cost run's fixed-input C byte for byte
  (`compiler-c-2.txt`); its own `build/blorp.c` differs from
  `fefbcaba8`'s only in the three fragments it carries as text.
- **The notify race** (`notify_races_retirement`, `-O2`, 10,000 rounds
  a run): 200 runs, eight at once beside twice the cores' `yes` load,
  none failing (`flake-stress-2.log`). With the review's 40 ms delay
  before the second submit it passed 5 of 5; without the held deadline
  it stops at its assert, "the second submit did not notify the sleeping
  helper" (`flake-delayed-2.log`).
- **GCC 15** (`blorp-test-linux26-amd64`, glibc 2.43, emulated x86-64,
  `docker-gcc15-1.log`): the exit and blocking probes and
  `jobs/child_mask`'s C build under `-Werror` at `-O0` with ASan and UBSan
  and at `-O2`. Every exit case and the three retirement cases pass on
  both, with LeakSanitizer active (`docker-lsan-check.log` shows it
  reports a leak there), and `jobs/child_mask` passes on both, plainly and
  with signals blocked and ignored. Apple clang's `-Wnewline-eof` finds
  nothing in the new C or the runtimes they include (`newline-eof-1.log`).

**Found, not done:**
- Under ThreadSanitizer alone, `fault` beside a blocked print still hangs
  (S3, "Not root-caused"); the suite leaves that case out of its
  ThreadSanitizer run.
- Under ThreadSanitizer on macOS, `normal_exit_closed_stdout` ended by
  SIGABRT in 2 runs of 30: "ThreadSanitizer: CHECK failed:
  tsan_interceptors_posix.cpp:2184 ((thr->slot)) != (0)", in its signal
  handler, called while `blorp_fiber_destroy`'s `__tsan_destroy_fiber`
  finished the fiber's thread state. macOS sends a write's SIGPIPE to the
  process, so it can land on `main` there; Linux sends it to the writer,
  whose guard blocks it. It is ThreadSanitizer's own check, so the suite
  leaves that case out of its ThreadSanitizer run too; the other probes
  run it.
- A helper stalled in a completion's tail is on the idle list, so the next
  job handed to it waits for the stall (see "Tests"). It costs a
  preempted helper's delay, not correctness.


## 5d1 results

**What landed:** a sleep on a fiber parks it on its scheduler's clock and
holds no thread; a pass's batch of wakes is queued in an order drawn from
its scheduler's PRNG (choice 6); and `blorp_simulate(seed, body, argument)`
runs a scheduler of its own on its calling context, with a virtual clock,
serial pool work and admission by "Who gets it". 5d2 brings `simulate` to
the language.
- **S4's carrier, ported.** A fiber's context records the carrier that
  first ran it, and `blorp_fiber_run(carrier, fiber)` takes it at every
  call, so a fiber carries fibers. A carrier's `resumer` is put back after
  each run, and park checks the carrier, not the thread. The brief named
  one entry point, so `blorp_fiber_run` takes the carrier and S4's wrapper
  pair is gone; the probes pass the thread's own context.
- **A scope names its scheduler,** and a scheduler holds its carrier task,
  its ready queue, its batch, its timer heap, its own counts of live tasks
  and jobs, its clock and its PRNG. The real one is static, beside the
  flag that says its PRNG was seeded, and keeps its arrays for the life of
  the process; a simulated one
  lives in `blorp_simulate`'s frame and frees them when it returns. Both
  arrays grow with `realloc`, outside the Blorp allocator, as the pool's
  memory is, so the leak check and the peak heap count only the program's
  own values; a failed growth stops the program with a message naming the
  call. A process-wide count of live tasks serves choice 1.
- **Timers.** A sleeping task's timer is in its own record: deadline,
  arming sequence and wait generation. The heap orders by deadline, then by
  sequence. Each pass routes the inbox, fires every expired timer into the
  batch, so equal deadlines fire together and a timer leaves the heap
  before its wait returns, then queues the batch. A sleep of 0 or less arms
  no timer and yields once. With nothing ready, the real clock idles until
  the earliest deadline through `blorp_idle_wait_for`, which now takes
  nanoseconds; the helpers' retirement wait converts its milliseconds, and
  `blocking_test.c`'s override still reaches it.
- **The virtual clock** starts at zero and jumps to the earliest deadline
  only when nothing is ready and nothing of its own is in flight; a job
  takes no virtual time, since the loop idles on the inbox for it.
- **Choice 6.** splitmix64, as the brief recommends, since every seed,
  0 included, gives a full-period stream; a Fisher–Yates shuffle over the
  batch, and a batch of one draws nothing. The real scheduler seeds once,
  at its first outermost scope, from `getentropy`, or from the monotonic
  clock if that fails; a simulated one from `seed`.
- **The stuck check** of a scheduler counts its own jobs, and a console user
  of its own waiting for admission while the holder's job is in flight,
  whose end passes admission on. Without that term a nested scheduler whose
  only waiter waits on an outer holder would stop the program. It scans the
  admission queue for such a user, since the queue alone records it (the
  review dropped a per-scheduler count that repeated it).
- **Admission** passes to the first waiting user of the scheduler whose loop
  runs. A user of a suspended scheduler keeps its place, and when
  `simulate` returns, its caller's scheduler is offered admission if it is
  free.
- **The give-way** (the coordinator's decision on the review, below). A
  holder admitted but not yet resumed starts its job only when its own
  scheduler runs it, and from `simulate`'s entry that scheduler is
  suspended until the nested loop ends. So `blorp_root_wait` takes
  admission from it before the loop runs, keeps it in its frame, and gives
  it back when the loop ends, before the holder's scheduler can run it;
  only then, with no holder given back, is free admission offered. The
  holder never resumes without admission, and `blorp_task_run_console_job`
  refuses if it does ("a console user resumed without admission"). The
  nested loop's users have all finished when it ends, so admission is free
  then, and `blorp_root_wait` refuses if it is not.
- **Serial pool work.** `THREAD_RUNTIME` gains a thread-local depth that
  `blorp_simulate` raises on its calling thread. While it is not zero,
  `blorp_join` runs its halves in order and `blorp_join_range` runs the
  range as one piece, here, before `pthread_once`, so the pool never starts
  for them. A pool program without fibers names no scheduler symbol.
- **`sleep` and `elapsed`.** `SystemJob` gains `Timer` (`ClockSleep`) and
  `ClockReading` (`ClockElapsed`). In a program with fibers their call
  sites name a generated `_call`, after the natives' fragments: off a fiber
  each runs the native in place; on one, the sleep parks through
  `blorp_task_sleep`, and the reading returns the virtual clock under
  `simulate` and otherwise the native's. A program without fibers keeps
  its C. A fiber program selects the clock helpers, which the timers read.

**Tests:**
- **The scheduler suite** (`scheduler_suite.brp`, `fixtures/scheduler_test.c`):
  - S4's cases under `blorp_simulate`, seed 0: `simulate_off_fiber`,
    `simulate_on_fiber`, `simulate_nested_twice`, `outer_job_during_simulate`
    and `nested_job`, and the refusals `nested_stuck`,
    `outer_run_while_suspended`, `simulated_two_roots`,
    `simulate_holding_lock`, `simulate_off_fiber_live` and
    `impure_off_fiber_under_simulate`;
  - `nested_console_admission`: outer user A's job is in flight and outer
    user B waits behind it; a fiber's `simulate` starts C, which waits for
    admission. C is admitted when A's job ends, and B once `simulate`
    returns, with no stop;
  - the give-way (review): `simulates_in_a_row`, where the first
    `simulate`'s return admits outer user 1, which cannot run until its
    scheduler resumes, and the same fiber's second `simulate` starts user 3;
    and `admitted_then_simulate`, where the outer loop's routing admits
    user 1, queued behind a task that then calls `simulate`. In both, user 3
    is admitted, user 1 holds admission again when `simulate` returns, and
    nothing stops;
  - timers on the real clock (`timers`): a sleep of 0 arms no timer and
    only yields, so a task started after it runs first, and no sleeper
    wakes before its deadline. Deadline order is `virtual_clock`'s alone,
    since a late wake on the real clock can put two deadlines in one batch,
    whose order is drawn (the review stalled the probe and saw it fail 10
    times in 12);
  - the virtual clock (`virtual_clock`): it jumps to each deadline, and two
    equal deadlines fire in one batch; `nested_clock`: a nested
    `simulate`'s clock starts at zero and takes none of its caller's;
  - `seeded_order`: 50 seeds, each run twice, give the same wake order
    for the same seed and at least two orders across them;
  - simulate's depth: each simulated task sees it at 1 or more, and
    `all_idle` at 0 once every `simulate` has returned.
- **The fiber suite** (`fixtures/fiber_test.c`): `nested_carried`, also
  under ThreadSanitizer, and the refusals `nested_parked_by_outer`,
  `nested_run_by_outer` and `run_on_fiber`.
- **The system-job suite:** `scheduler_calls` builds the generated
  `_call`s for every system operation: a thousand fibers sleeping 1 ms
  start no helper thread, and under `blorp_simulate` a 5 s sleep takes
  under a second of real time while `elapsed` reads exactly 5 s. The probe
  counts thread starts through a `pthread_create` hook, as
  `blocking_test.c` does, in every mode (review). `clock_sleep` left the
  blocking cases, since a sleep is no longer a job.
- **The pool suite:** `serial_under_simulate`, at 1, 2, 4 and 8 threads:
  under `simulate` `blorp_join` runs its halves in order and
  `blorp_join_range` the range as one piece, and no thread starts.
- **`time/sleep_yields`** (`jobs.brp`): a task started after one that
  sleeps 50 ms reads the clock before the sleeper wakes, and the sleeper
  wakes at least 50 ms after it started. It compares clock readings, not
  print order, since two print jobs' order is a race. Since carriers became
  several, it runs at `BLORP_THREADS=1` (2026-12-25): with more, a sleep that
  held its carrier passed (the waker ran on another carrier), and a waker's
  thread stalled past 50 ms failed it (once in `linux-arm64-clang` at load
  20; every run with a 60 ms stall injected into the generated C). At one
  carrier the held sleep prints `False` and the stalled run `True`, 20 of 20
  each. No e2e test now observes a sleep parking at more than one carrier.
- **The exit probe** reads the process-wide live count, since the
  scheduler's own count is now plain and read only on its carrier.

**Bites** (`build/concurrency/landing5/5d/bites/summary.log`, and after
the review, against its runtime, `bites-review/c-bites.log`). Each is one
edit, built alone against the probes:

| Bite | Fails |
| --- | --- |
| `sleep` as a blocking job, as before 5d1 | `scheduler_calls`: the sleepers start helpers (`bites-review/sleep-as-job.log`) |
| no give-way: an admitted holder keeps admission across `simulate` (review) | `simulates_in_a_row` and `admitted_then_simulate` stop with "every fiber waits" |
| simulate's depth never raised (review) | `simulate_off_fiber` and `simulate_on_fiber`, at `simulated_entry`'s assert |
| a `sleep` that blocks the carrier | `timers`' zero-sleep assert; `time/sleep_yields` prints `False` |
| a zero sleep that does not yield | `timers` |
| a clock that never jumps | `virtual_clock` hangs until killed at 30 s |
| an ignored seed | `seeded_order`: every seed gives one order |
| the shuffle drawn from the real scheduler's PRNG | `seeded_order`: one seed gives two orders |
| a shared clock; the clock not reset by a nested `simulate` | `nested_clock` |
| equal deadlines fired one per pass | `virtual_clock` |
| admission handed to a suspended user | `nested_console_admission` stops with "a task ran under a scheduler other than its own", which fires before "every fiber waits" |
| no admission offered when a suspended scheduler resumes; the stuck check without its admission term | `nested_console_admission` stops with "every fiber waits" |
| park without the carrier check (S4) | `nested_parked_by_outer` exits 7 |
| no carrier check at a run | `nested_run_by_outer` exits 7 |
| a carrier's `resumer` not put back (S4) | `nested_carried` stops with "a fiber parks only when its carrier ran it" |
| an outer completion routed onto the nested queue (S4) | `outer_job_during_simulate` stops with the other-scheduler refusal |
| the nested stuck check reading the outer jobs (S4) | `nested_stuck` hangs until its alarm |
| the outermost check on the process-wide count (S4) | `simulate_on_fiber` and `simulate_nested_twice` stop with "an outermost scope's wait returned with other fibers live" |
| choice 1 on the real scheduler's count alone (S4) | `impure_off_fiber_under_simulate` exits 7 |
| no serial check in `blorp_join`, or in `blorp_join_range` | `serial_under_simulate` at 4 threads |

5d2 adds the end-to-end forms that need `simulate` in the language.

**Decisions on the brief.** The coordinator's (2026-12-09): `native_simulate`
is 5d2's; no `restricted_builtin` row; the arrays grow with `realloc`;
elapsed's `_call` only in fiber programs; `blorp_idle_wait_for` in
nanoseconds; the admission term in the stuck check. Mine, each open to
review:
- **One entry point,** `blorp_fiber_run(carrier, fiber)`, as the brief
  names it, in place of S4's wrapper pair; every probe passes the
  thread's own context.
- **`ClockReading`,** a `SystemJob` variant of its own for `elapsed`,
  rather than `InPlace` with a flag: the emitter's choice of a `_call` is
  then one match on the job, and a new clock reading cannot be missed.
- **`scheduler_call_runtime(operation)`** generates both `_call`s from the
  operation, as `native_job` does for the jobs, and the public
  `has_fiber_call` is the one test that names a `_call` at a call site.
- **Admission offered on resume:** when `simulate` returns, its caller's
  scheduler is offered admission if it is free, since a waiter there could
  not be passed it while suspended.
- **The scheduler's counts are plain,** read only on its carrier; the
  process-wide `blorp_fibers_live` is the atomic one, which choice 1 and the
  exit probe read.
- **`blorp_thread_simulation_depth` has external linkage,** since an unused
  static thread-local fails `-Werror` in a program that never calls
  `simulate`.

**Decisions on the review** (`build/concurrency/landing5/5d/review-1.md`),
each the coordinator's (2026-12-09):
- **The give-way** (its blocker). Decision 2 stands: an admitted holder
  whose job has not started, and whose scheduler is suspended, gives way
  to a running scheduler's user and keeps its place at the front. "Who
  gets it" states the rule.
- On the real clock, `timers` asserts only that no sleeper wakes early and
  the zero sleep's yield; `virtual_clock` owns the order.
- A direct-C case shows that sleeps start no helper thread, counted through
  a `pthread_create` hook, with the "`sleep` as a blocking job" bite.
- Simulate's depth is asserted in `simulated_entry` and `all_idle`.
- The per-scheduler count of admission waiters is gone; the stuck check
  scans the queue.
- The nits: the real scheduler's `seeded` is a static beside it; one
  decision per idle branch; `blorp_thread_simulation_depth`; `deadline`
  bound first, with designated fields; the design sections name
  `ClockReading` and the batch; and one instruction count on
  `concurrency/fibonacci`, below.

Mine, on the give-way:
- **It lives at `simulate`'s entry, not at the grant.** A holder admitted
  but not yet resumed is linked in its scheduler's ready queue, or in the
  list of a pass under way, through the `next` field the admission queue
  also uses, so it cannot go back into the queue. At the entry
  `blorp_root_wait` keeps it in its frame instead. The nested loop is the
  whole span in which its scheduler is suspended, so giving it admission
  back when the loop ends keeps its place ahead of every waiter, and it
  covers both of the review's probes.
- **No second wait.** The holder then never resumes without admission, so
  the decision's re-wait in `blorp_task_run_console_job` would be
  unreachable; it is a refusal instead.

**The second review** (the blocker alone, `build/concurrency/landing5/5d/review-2/`):
the blocker is closed, with none of the three refusals or stops reachable,
and 0 blockers, 0 should-fix and 1 nit, on this section's wording, now
fixed. A probe beyond the suite passes 20 runs in 20, sanitized and at
`-O2`, for each of these shapes:
- give-ways two levels deep;
- a holder's job in flight at `simulate`'s entry, ending after it or
  during it, unrouted, or two levels deep;
- two `simulate`s off a fiber, one after the other.

Its bites show that the deeper level needs the give-way too.

**Measurements,** with the logs in `build/concurrency/landing5/5d/`, on
the branch rebased onto `f6ef9960b`, after the review:
- **Lines,** from `f6ef9960b`: production +487 and −113, so +374 net
  (ceiling +380); tests +863 and −61, so +802 net (ceiling +810). The
  review added +8 production and +70 tests; before it they were +366 and
  +732. The coordinator corrected the test ceiling from +780 to +810
  (2026-12-09, review growth): the +70 are the blocker's two direct-C
  cases, the thread-start hook and the depth asserts the review asked
  for.
- **Cost** (`self-compile-cost f6ef9960b d1cfad082 --rounds 3 --stage2`,
  `cost-3.log`), on macOS arm64:

  | Measure | Base | Candidate | Change |
  | --- | --- | --- | --- |
  | Fixed-input allocations | 16,259,404 | 16,259,404 | +0 |
  | Fixed-input peak heap | 230,750,141 | 230,750,141 | +0 |
  | Fixed-input instructions, median of 3 | 17,783,944,927 | 17,794,960,635 | +0.062% |
  | Stage 2 allocations | 16,259,404 | 16,259,404 | +0 |
  | Stage 2 peak heap | 230,750,144 | 230,750,144 | +0 |
  | Stage 2 instructions, median of 3 | 17,752,191,294 | 17,762,700,981 | +0.059% |

  The fixed-input C and stage 2's are identical, so both instruction
  changes are noise, and each is more than 0.05 points inside ±0.15%. The
  compiler uses neither fibers nor the pool, so it emits the same C. Its
  own `build/blorp.c` differs from the base's only through its source: the
  fragments it carries as text, `SystemJob`'s two variants and the
  generated calls, which renumber its types and functions. Before the
  rebase, from `fad5e43d3`, five rounds gave the same picture
  (`cost-2.log`).
- **Fixture C** (`compare-2.txt`, against `f6ef9960b`; `compare-1.txt`
  before the rebase has the same classes): 664 fixtures keep their C and
  149 are refused by both with the same message. The eleven fiber programs
  gain the scheduler's timers, batches, admission and `simulate`, and
  eight of them the clock helpers, which the other three had. The two
  that also join pure work, and the 33 pool programs without fibers, gain
  the serial check: in `blorp_join`, and in `blorp_join_range` for the 24
  that call it. `time/sleep_yields` is new, and alone calls `sleep` and
  `elapsed`, so alone gains their `_call`s.
- **The serial check's cost** (`fibonacci-instructions.txt`), on
  `concurrency/fibonacci`, whose every call joins two tasks: each side's C
  at `-O2` without diagnostics, 11 runs a side, alternating. With
  `BLORP_THREADS=1` the median of instructions retired goes from
  22,537,306 to 23,547,587, +4.5%, about 13 for each of its 75,024 joins:
  macOS reads a thread-local through a call. At the default thread count
  the runs spread from 31 to 45 million either side, which hides it.
- **`time/sleep_yields`' ceiling** is 108,913 compile allocations: its
  measured 94,707 plus 15%, as `jobs.brp` sets each ceiling. Main's
  calendar (`31b90179c`) grew `time.brp`, which the fixture imports, from
  184 lines to 1,146; with the pre-rebase library the fixture compiles in
  75,622 allocations and with main's in 94,526, without the packages root
  the harness adds, and 5d1's edit to `time.brp`'s header adds one.
- **Gates:**
  - `gate-3`, the coordinator's, on the rebased `23da11c48`, failed only
    `time/sleep_yields`' compile ceiling, 94,708 over 86,981, for the
    reason above.
  - `gate-4`, on `d1cfad082`, failed one first run:
    `constant_memory_dict`'s timed out at 10 s. My scratch runner had
    passed `/usr/bin/cc` where the Makefile resolves `clang`, so the
    toolchain stamp emptied the binary cache, the gate linked all 759
    programs again, and their first runs met another session's load
    (load average near 10). The program runs in 0.02 s, and 5d1 leaves
    its C alone.
  - `gate-5`, on `d1cfad082`, exited 0: 5,248 tests passing and none
    failing. `make -C blorp test-runtime-tsan` exited 0: 66 runs, the
    give-way cases among them (`tsan-2.log`).
  - Before the rebase: `gate-2` exited 0 with 5,196 passing, and
    `tsan-1.log` 64 runs.
  - The squashed commit, rebased onto `c7067c774`, as `e2410bc46`:
    - `gate-6` exited 0, with 5,248 passing;
    - `scripts/blorp-fixpoint --prove` passed (`fixpoint-2.log`);
    - `scripts/ci --host mac-studio --after` passed every job, both seed
      jobs among them (`ci-2-record/`).
  - The same tree on `1fcec27a9` passed the same jobs (`ci-1-record/`,
    `fixpoint-1.log`).
  - Later commits on main changed only documents and `scripts/land`.
- **GCC 15** (`blorp-test-linux26-amd64`): before the review, the
  scheduler, fiber and pool probes (`docker-gcc15-1.log`); after it,
  those and the system-job probe with its hook (`docker-gcc15-2.log`).
  Each builds under `-Werror` at `-O0` with ASan and UBSan and at `-O2`,
  and every case run passes on both; `time/sleep_yields` builds and passes
  at `-O0` with ASan, as the harness builds it. Apple clang's
  `-Wnewline-eof` finds nothing in the changed C or the runtimes it
  includes.

**Found, not done:**
- Every pool program pays the serial check on each join, about 13
  instructions on macOS (above), though only a program that calls
  `simulate` can raise the depth, and none can until 5d2. 5d2's emitter
  knows which programs call it, so 5d3 emits the check in those alone
  (done in 5d3, "5d3 results").
- GCC 15 at `-O2` refused, under `-Werror=infinite-recursion`, the C of a
  program with fiber blocks that reaches the library's `fault`, since
  `fault` and `fault_again` call each other. It predated 5d1, and the
  harness builds programs at `-O0`, where GCC does not report it. **Fixed
  after 5d1:** a program without fiber blocks was never refused, since
  GCC sees that `blorp_process_fault` never returns, through
  `blorp_process_defect`'s `_Noreturn`. With fiber blocks the call goes
  through the job's `_call`, which returned the job's result, so GCC
  could not see it. A native whose call never returns (`call_returns` in
  `system.brp`, false for `ProcessFault` alone) now ends its `_call` in
  `abort()`, and the jobs e2e suite builds `time/sleep_yields`' C at
  `-O2` with `-Wall -Wextra -Werror -pedantic`. Only GCC catches it, on
  the `linux-arm64-gcc` lane: without the fix that lane fails on this
  case alone. Under GCC 15.2, `sleep_yields` was refused at `-O2`, `-O3`
  and `-Os`, and the three `jobs/` fixtures whose fibers capture at `-O3`
  alone; none is refused for recursion now. Those three also failed at
  `-O1` and `-Os`, which this fix did not touch, with
  `-Wmaybe-uninitialized` on `launch.argv` and `launch.envp` in
  `blorp_process_capture`: a separate defect, fixed since (next bullet).
  `self-compile-cost --rounds 3 --stage2 b306c91fa` against the fix, on an
  Apple M4 under load: allocations and peak heap +0 on the
  fixed-input and stage-2 rows, and both compilers' C identical
  (`53f6a170a3fc2840`). The instruction medians, fixed input +0.11% and
  stage 2 −0.06%, are inside the rounds' own spread of up to 0.5%. The
  raw samples, the GCC matrix and the lanes' logs are in the main
  checkout's ignored `build/fault-recursion/`.
- GCC 15.2 at `-O1` and `-Os`, and GCC 13.3 at `-O1` to `-Os`, refused
  under `-Werror=maybe-uninitialized` the C of every program that calls
  `capture`, with fiber blocks or without. **Fixed after 5d1:** the
  runtime's `blorp_process_prepare` began with the SIGCHLD check and
  filled its caller's launch only on success. GCC cannot see that every
  error code is nonzero, so it saw a path to exec with the launch unset.
  `run` had escaped it since W0 by initializing its launch for GCC 13.
  The check is now its own call, `blorp_process_check_waitable`, and
  `prepare`, which cannot fail, returns the launch; neither caller
  initializes a placeholder. The harness's `verify_optimized_builds`
  builds a program's C at `-O1`, `-O2`, `-O3` and `-Os` with warnings as
  errors. The process e2e suite builds `natives_together` and
  `natives_run` with it, and the jobs suite's `sleep_yields` case,
  previously at `-O2` alone, uses it too. Without the fix the
  `linux-arm64-gcc` lane fails on the `natives_together` case alone; with
  it, 4,463 cases pass there. Under GCC 15.2 and 13.3, ten programs that
  capture, run or fault, built at `-O0` to `-Og`, are now all clean.
  `self-compile-cost --rounds 3 --stage2 aa6d037e9` against the fix, on
  an Apple M4 under load: allocations and peak heap +0 on the
  fixed-input and stage-2 rows, and both stage-2 compilers' C identical
  (`5983d371511a2a06`). The instruction medians, fixed input +0.11% and
  stage 2 −0.07%, are inside the rounds' own spread of up to 0.37%. The
  raw samples, the GCC matrix and the lanes' logs are in the main
  checkout's ignored `build/capture-uninit/`.
- A sleep of years gives `blorp_idle_wait_for` a deadline centuries away.
  `time_t` is 64 bits on every supported platform, so it does not
  overflow, but no test covers `pthread_cond_timedwait` with such a
  deadline; an `EINVAL` there would make the wait spin, not hang.

## 5d2 results

**What landed:** `simulate` in the language. `first.brp` declares
`simulate(seed, body)`, which forwards to a private `native_simulate` whose
body is `builtin("concurrency.simulate", scheduler)`; a user imports
`first: simulate`.
- **Decision 12's authority.** `scheduler` is a contextual word, seeded last
  in `names.brp` and never reserved, so a function or binding may still be
  named `scheduler`. The parser takes it as a `builtin(...)` authority,
  refuses it in `allow` and mixed with permissions, and names it in the
  authority lists of its two messages; the formatter writes it back; the
  grammar's `builtin_authority` has it. Check accepts it exactly for
  `RuntimeScheduler` labels and refuses a mismatch either way in `fault`'s
  shape ("builtin "concurrency.simulate" is a `scheduler` operation, but this
  declaration specifies `Clock`"). No `restricted_builtin` row: check already
  refuses an impure builtin in a user module.
- **`CallableRuntimeType(Purity, CallableTypes)`** replaces
  `PureCallableRuntimeType`: parallel map passes `Pure` and `simulate`
  `Impure`, so the variant cannot disagree with its callable's purity.
- **Specialize:** `CallTarget.SimulateBody(SimulatedBody)`, a direct instance
  or a stored closure of the result type. `forwarded_callee` finds what a
  native's forwarded callable names, a `StaticInstance` or a
  `StoredClosure`, for parallel map's callback and simulate's body alike.
- **Own and verify:** a direct body's instance is pinned to the borrowed
  callable ABI, as a map callback's is; verify checks the call's signature:
  the seed, then the environment or the closure, and the body's value.
- **Evaluate** refuses a `SimulateBody` call as a compiler fault. Check
  refuses a constant's call of `simulate` first, since it is impure, so a
  test holds that boundary.
- **Emit:** a job per body. Its struct holds where the body's value goes and
  what the body borrows, its environment or its closure; its `_body`
  function runs the body on the simulated task's fiber and stores the value;
  its `_run` function, which the call names, calls `blorp_simulate` and
  returns the value, owned, as any call's. A Void body stores the `uint8_t`
  every Void call returns. A program with a simulate job selects the fiber
  runtime. `lent_value` writes the lent member, parameter and initializer for
  the map, filter and simulate jobs alike.
- **Permissions:** `simulate`'s call runs its body there, so it needs the
  body's permissions, and `simulate` adds none: "`simulate` requires
  permission `Clock`, which is not allowed here" at the call.

**The ceilings' correction** (the coordinator's, 2026-12-10): production
from +300 to +350, and tests from +490 to +560, after a growth audit. The
growth is emit's three job forms (direct, direct with an environment, and a
closure) with Void's slot; verify's `simulate_signature`; and the six e2e
programs with their cases, two of which read standard input through the
shell. The audit's cut, sharing the lending code between the map, filter and
simulate jobs, saved 2 lines net, since the shared function has its own
comment and signature.

**Decisions** (mine, accepted by the coordinator on 2026-12-10):
- the authority's phrase is "is a `scheduler` operation";
- `first.brp`'s header is trimmed to `simulate`, and 5e restores `First`'s
  lines;
- `forwarded_callee` is shared by `pooled_callback` and `simulated_body`;
- `invoked_at` and `callback_result` are shared by `finish_value_call`,
  parallel map's arm and simulate's;
- the job holds a pointer to the result, in the run function's frame, so it
  starts with a field as a map's does and the lending code is shared;
- evaluate's refusal is tested through check's, which keeps it unreachable;
- the order tests read standard input, since console admission is the only
  order a fiber can observe as a value;
- the programs live in `jobs.brp`, beside 5d1's `time/sleep_yields`;
- the whole-library audit names no module count.

**Measurements,** with the logs in `build/concurrency/landing5/5d2/`, on
`024a88a8b`, macOS 26.7.1 arm64:
- **Lines** (`lines-2.txt`), from `b306c91fa`: production +479 and −136, so
  +343 net (ceiling +350); tests +571 and −21, so +550 net (ceiling +560).
  The production count includes `first.brp`'s 18 lines. After the review's
  fixes (`lines-3.txt`): production +501 and −158, still +343 net, since the
  two named types cost what the reshaped `simulate_signature` and the
  record's fields saved; tests +617 and −21, so +596 net. The review's
  growth is its contract-mismatch test (+32), the split `scheduler`-name
  tests (+20) and the admission fixture's corrected premise (+2), less the
  late input (−5) and the audit's row (−3). The coordinator corrected the
  test ceiling from +560 to +600 for that review growth (2026-12-10).
- **Cost** (`self-compile-cost b306c91fa 024a88a8b --rounds 3 --stage2`,
  `cost-1.log`):

  | Measure | Base | Candidate | Change |
  | --- | --- | --- | --- |
  | Fixed-input allocations | 16,266,261 | 16,266,261 | +0 |
  | Fixed-input peak heap | 230,956,382 | 230,956,325 | −57 bytes |
  | Fixed-input instructions, median of 3 | 17,735,700,611 | 17,739,241,585 | +0.020% |
  | Stage 2 allocations | 16,266,261 | 16,266,261 | +0 |
  | Stage 2 peak heap | 230,956,385 | 230,956,385 | +0 |
  | Stage 2 instructions, median of 3 | 17,763,732,597 | 17,760,951,824 | −0.016% |

  The fixed-input C and stage 2's are identical, since the compiler does
  not call `simulate`, so both instruction changes are noise, well inside
  ±0.15%. Compiling its own source costs +0.31% allocations and +0.33%
  instructions, for the larger source.
- **Fixture C** (`compare-2.txt`, against `b306c91fa`): 708 fixtures keep
  their C, 149 are refused by both with the same message, and the six
  `simulate/` programs are new. One differs:
  `lookup_errors/append_modules`, which compiles the compiler's own syntax
  modules, so its C carries the new word, label and authority.
- **Gates:**
  - `gate-1`, on `024a88a8b`, exited 0: 5,259 tests passing and none
    failing;
  - before it, `e2e-platform-1.log` exited 0, with the six programs among
    its 814 passes, and `components-1.log` and `components-2.log` the
    component suites;
  - TSan was not run, since 5d2 changes no runtime text.
- **The programs** run normal and strict, with exact output and balanced
  allocation counts: `virtual_sleep` reads exactly `5000000000` ns, in less
  real time; `nested_clock` reads `3 0 1 3`; `pure_tasks_serial` logs in
  order at four threads, where the same work outside `simulate` races
  (`fixtures-manual-1.log`); `from_fiber`; `seeded_order` gives 22 orders
  over 50 seeds; and `nested_console_admission`, whose input comes a second
  late, reads A, C, B.
- **Bites** (`bites/summary.log`): an ignored seed fails `seeded_order`; a
  shared clock fails `nested_clock` (`3 3 4 4`); admission handed to a
  suspended user stops `nested_console_admission` with "a task ran under a
  scheduler other than its own"; the seed arm of the permissions removed
  fails the sleeping-body refusal; and `simulate` declared `pure func` fails
  the check, evaluate and whole-library audit suites.

**The review** (Opus, `build/concurrency/landing5/5d2/review-1/` holds its
probes): 0 blockers, 1 major, 5 minor and 6 nits, all fixed before landing,
with no second round. The major was rule 13's: the README's list of builtin
authorities lacked `scheduler`. It found ownership sound and GCC 15 at `-O2`
clean on all six programs, apart from the known `fault`/`fault_again`
refusal. Its probes showed the one-second delay on
`nested_console_admission`'s input was not load-bearing: given at once, it
passed 300 runs in 300, and with the admission bite it stopped 30 in 30,
since a pass runs the block's three tasks before any completion is routed.
The input is now given at once.

**Found, not done:**
- `eval_runtime_call`'s `RuntimeScheduler` arm is not reached: a call of
  `simulate` reaches `native_simulate` as a declared function, whose summary
  is the seed's, and permissions does not evaluate a builtin's synthesized
  body. Removing it fails no test. It stays, as parallel map's pair does.
  The follow-up, for map and simulate together, is one source for a
  builtin's flow, or both arms a loud internal error.
- Each operation's effect is written three times, in `runtime_effect`,
  `parsed_runtime_effect` and the contract's `effect`, which predates 5d2.
  So making `simulate`'s `runtime_effect` pure fails no test: the authority
  check reads the contract's. The comment above `runtime_effect` in
  `builtins.brp`, that `RuntimeContract` uses it, is false. The follow-up is
  `effect = operation.runtime_effect()` in each contract.
- `grammar.ebnf`'s `builtin_label` list lacks six labels, `parallel_map` and
  `parallel_filter` among them, which predates 5d2.


## 5d3 results

**What landed:** the serial check only in programs that call `simulate`.
`JOIN_RUNTIME` and `JOIN_RANGE_RUNTIME` now end at the opening line of
`blorp_join` and `blorp_join_range`; `SERIAL_JOIN_ENTRY` and
`SERIAL_RANGE_ENTRY` hold the depth test, and `JOIN_FORK_RUNTIME` and
`JOIN_RANGE_FORK_RUNTIME` the rest, so emit puts the test between the halves
only when `RuntimeRequirements.simulates` (from the inventory's simulate
jobs) is set. `blorp_thread_simulation_depth` is `THREAD_SIMULATION_RUNTIME`,
exported from `thread.brp`, which every program with fibers takes (a program
that calls `simulate` already has `fibers`). The direct-C scheduler, system
job and pool suites take the depth fragment; the pool suite builds both
entries.

- **Fixtures** against 5d2 (`build/concurrency/landing5/5d3/compare-1.txt`):
  679 identical; 35 pool programs without `simulate` lose the test;
  `simulate/pure_tasks_serial` keeps both tests and differs only in the
  range's C comment (back to its pre-5d1 wording, plus one line above the
  test). Against `f6ef9960b` (`compare-2.txt`) every pool program without
  fibers is identical; the 12 that differ have fibers.
- **`concurrency/fibonacci`**, `-O2`, `BLORP_THREADS=1`, 11 runs alternating,
  median instructions: `f6ef9960b` 22,403,551; 5d2 23,460,073; 5d3
  22,399,528 (its C is byte-identical to `f6ef9960b`'s).
- **Cost** (`self-compile-cost edb606655 HEAD --rounds 3 --stage2`): fixed
  input allocations and peak heap +0.0000%, instructions -0.04%; the
  fixed-input C is identical, stage 2's too.
- **Lines** from 5d2: production +51, tests +19.
- **Bites** (`bites/summary.log`): pool suite without the checks fails
  `serial_under_simulate`; the depth fragment left out fails to build a
  `simulate/` program.

## 5e1 results

**What landed:** the runtime half of 5e ("5e's split"): races, the cancel
walk and cancelled tasks in `SCHEDULER_RUNTIME`, a cancel that only signals
in `BLOCKING_RUNTIME`, and the console reads' cancelled reply in their
generated `_call`. Nothing in Blorp calls them until 5e2. The evidence is
under `build/concurrency/landing5/5e1/`, `5e1/` below.
- **Turns.** The ready queue, the batch and the timer heap hold turns. A
  `struct blorp_turn` heads both a task's record and a race's, and says
  which it is. A race's deadline is a turn of its own, so its timer's firing
  puts it in the pass's batch, and it decides the race at its drawn place
  there (choice 6's ties). Two options were rejected. A deadline as a task
  of its own would map a fiber stack per timed race, against Linux's limit
  on mappings. A deadline that decides as its timer fires wins every tie,
  which is the bite. The inbox and the admission queue still link tasks.
- **Timers.** Each turn's timer records its slot in the heap, so a cancel
  takes a sleeper out at once. The measurement is of the heap alone, 1,000
  timers over 10,000 rounds (`5e1/heap-bench/`).
  Firing costs 309 instructions a timer with the slot and 304 with a
  search. Cancelling all 1,000 in the walk's order costs 70 with the slot
  and 2,075 with a search. A sleep's wait generation moved to the task,
  where the admission wait shares it.
- **Scopes and tasks.** A scope holds its newest start (the rest through
  `sibling`), its parent's previous innermost scope (`outer`), its race if
  it has one, a cancelled flag and the walk's worklist link. A task holds
  its innermost open scope, which replaces 5d's count of open scopes.
  Waiting on any other scope is refused.
  - A task started in a cancelled scope starts cancelled, and a scope that
    a cancelled task opens opens cancelled.
  - `simulate`'s root is its caller's innermost scope, so a cancelled
    caller's body starts cancelled.
  - `blorp_scope_wait` refuses a join that ended while children remain.
- **The walk** (`blorp_scope_cancel`) is a loop over a worklist threaded
  through the scopes' `pending` links, never the C stack. A scope's flag
  guards its push, so each scope is visited once. For each unfinished task
  but the claiming branch, which is not cancelled, it sets the flag, then
  switches on the task's wait, with no default, so `-Wswitch` asks what a
  cancel does to a new kind of wait:
  - a timer: the walk claims the wait, removes the node and queues the task
    in the batch;
  - a console read's admission: the walk claims the wait with
    `BLORP_BLOCKING_CANCELLED`, unlinks the task from the queue and queues
    it, and never passes admission on;
  - a terminal `run`'s admission: the walk leaves it, since its job cannot
    see a cancel (5f);
  - a job: the walk calls `blorp_blocking_signal`;
  - a join: nothing.

  The two admission waits are kinds of their own, set by
  `blorp_task_run_console_read` and `blorp_task_run_console_launch`, which
  emit chooses from the operation's `ConsoleUse`. So whether a cancel ends
  the wait has one source; the walk first read it from the job's kind
  (review). A race scope that the walk reaches is cancelled
  (`blorp_race_cancel`): an undecided race gives `Timeout`, and an armed
  deadline leaves the heap.
- **Races.** A `struct blorp_race` holds its deadline's turn, its scope,
  where its deadline is (armed, due or spent) and its winner. The deadline
  counts as a child of the race's scope until it is spent. So the race's
  wait cannot return while the deadline is in the heap, the batch or the
  ready queue, and the wait checks on its way out that the deadline is out
  of the heap and spent. A race
  opened in a cancelled task is decided as `Timeout` at once and arms no
  deadline.
- **A deadline of 0 or less** is armed like any other and fires in the
  next pass, after the turns already ready. A branch that finishes without
  waiting therefore wins, and one that waits at all, even a yield, gives
  `Timeout`.
- **Jobs (§5, the coordinator's decision).** `blorp_blocking_signal`
  reaches a `Cancellable` or `FileRead` job and never withdraws a job. A
  running one is signalled at once. One still queued or handed keeps the
  signal in its `cancel_pending`, under the pool's lock, and the helper
  that takes it writes the byte to its own cancel pipe and starts it
  `SIGNALLED` (the coordinator's decision, 2026-12-10). Its last job's
  byte was drained before the take, so the pipe still holds at most one
  byte. A regular file then reads as usual, bounded, and drains the byte,
  and a stream ends at the cut. The flag is read only while the job is
  queued or handed; two more states would make every queue and hand-off
  check name four. Without it a cancel in that window was lost, and a read
  waited for input. `blorp_blocking_signal_locked` keeps one source of
  truth for the job's states and is shared with the withdrawing
  `blorp_blocking_cancel`, which 5f will call. `BLORP_BLOCKING_CANCELLED`
  is the outcome a cancel gives a wait that it ended before its job ran.
- **Decision 6's reads** (moved from 5f, the coordinator's decision,
  2026-12-10). `blorp_task_run_job` submits the job of a task already
  cancelled with its cancel kept: `blorp_blocking_submit` sets
  `cancel_pending` under the lock that publishes the job, so the helper
  that takes it starts it signalled. The cancel reaches every
  `Cancellable` job and every file read: a read starts with its cancel
  readable, so a stream ends at the cut and a regular file reads as usual,
  and tcp's connect, and its receive's wait for the socket, start
  signalled too, as a cancel while they ran would leave them. A tcp send
  and `discard_input` are `Unbounded`, so no cancel reaches them. A
  console read in a cancelled task never waits for admission another task
  holds: `blorp_task_run_console_read` yields once, as a cancelled sleep
  does, so a loop of such reads still lets the holder's end be routed, and
  returns `BLORP_BLOCKING_CANCELLED`; its `_call` gives the cancelled
  reply, leaving the buffer. With admission free it runs, signalled, and a
  buffered line is delivered. `capture` and `run` stay 5f's.
  A signal sent just after the submit, as first written, raced the take:
  in the Linux TSan lane a new helper took the job and ran it first, so
  `late_loser` and `late_console_read` found the cancel unread in 50 of 50
  runs, which macOS's scheduling hid. The fixture's `probe_submit` now
  holds the job a case names in `retires_at_submit` until it retires, so
  that order fails on every platform.
- **Publication.** A task's `job` is set exactly while it waits for its
  job, from its submit until its wait returns, and `wait` is cleared as
  that wait ends, so a job wait always has its job.
  `blorp_blocking_signal` refuses a job that was not submitted.
- **The leave lock is not needed.** By choice 1, a scheduler's fibers and
  its walk share one carrier. The walk runs on a claiming branch's fiber,
  or in the carrier's loop for a deadline's turn. A parked waiter resumes
  only when that carrier runs it, after the walk returns, so it cannot
  leave its wait and free its job while the walk holds it. Helpers never
  cancel, and a nested `simulate` suspends the outer scheduler, so no
  outer cancel arrives during it. No interleaving that needs the lock was
  found, so it is gone from the lock-order comment and from "Lock order"
  above.
- **Console reads.** `system.brp`'s `console_user` became `ConsoleUse`, which
  since 2026-12-14 is part of the operation's job, `Cancellable(body,
  ConsoleUser(use))`: `ConsoleRead`, `TerminalRead` or `ConsoleLaunch`
  (`NETWORKING_PLAN.md`, "N4's results"). A read's `_call` gives its use's
  reply without reading when a cancel ended its admission wait, or when its
  task was cancelled before it asked while another task held admission.
  `read_line` and `read_exact` give no bytes, which is the end of input.
  `read_input` gives `NothingYet`'s tag byte alone, which is what a cancel
  during its wait gives and what the terminal library accepts. What the
  console buffered stays for the next reader.
- **`cancelled()`'s C** is `int blorp_task_cancelled(void)`: the running
  task's flag, or 0 off a fiber. It skips choice 1's check, since a pure
  task may ask on any thread. A sleep in a cancelled task yields once.

**The API 5e2 calls:**
```c
/* In the opener's frame; its branches start in race->scope, branch i the i-th. NULL arms no deadline. */
void blorp_race_open(struct blorp_race *race,const int64_t *timeout);
void blorp_scope_start(struct blorp_scope *scope,struct blorp_task *task,void (*entry)(void *argument),void *argument);
/* On the branch's fiber once its work returns: 1 keeps its result, 0 drops it. */
int blorp_race_claim(struct blorp_task *self);
/* Once every branch has finished: the winner's index, or BLORP_RACE_TIMEOUT. */
ptrdiff_t blorp_race_wait(struct blorp_race *race);
int blorp_task_cancelled(void);
```
The timeout is a pointer, as tcp's natives take their deadline, so that no
sentinel value means "none". A branch's index is counted from its
`sibling` links at its claim, so the task needs no field for it.

**Tests.** The scheduler suite gains 19 cases, each with its own
`alarm()`:
- `deadline_wins`, `branch_wins` (with and without a deadline, and the
  winner not cancelled) and `zero_deadline`;
- `winner_kept_when_cancelled` and `cancelled_without_deadline`;
- `nested_cancel`, with sleepers three levels down. Each level's wait
  returns only after its children's;
- `deep_nesting`: 2,500 nested scopes on 64 KiB fiber stacks, or
  `PTHREAD_STACK_MIN` where that is larger;
- `started_cancelled` and `simulate_cancelled`;
- `ties`: 50 seeds give both outcomes, and each seed gives the same one
  twice;
- `ticker`: the plan's ticker sleeps until 1, 2 and 3 s, its fourth sleep
  is cut at 3.5 s, and its loop ends;
- `signal_not_withdraw`, `admission_cancel_lost` and
  `signal_before_take`, which race helpers and also run under
  ThreadSanitizer. `admission_cancel_lost` is the "Admission handed to a
  cancelled waiter" risk: the holder's job ends in the pass whose claim
  cancels the next waiter, and that waiter keeps admission.
  `signal_before_take` holds a helper's thread before it takes a handed
  read until the claim's walk has reached the read, which then starts
  with its cancel readable;
- `launch_keeps_waiting`, `late_loser`, `late_console_read`,
  `cancelled_read_held` and `cancelled_reads_yield`, which also run under
  ThreadSanitizer. A terminal
  run that a cancel finds waiting for admission waits on and runs. A loser
  that starts a read after its race was decided starts it with its cancel
  readable, as a plain job or as a console read with admission free. A
  console read in a cancelled task gets the end of input at once while
  another task holds admission, and never queues; a loop of them still
  lets the holder finish.

There are three refusals: a claim for another branch, a claim by a
`concurrent:` task, and a wait on a scope out of order. The system job
suite's `admission_wait_cancelled` pipes standard input: three reads
cancelled behind a holder get their replies, and the holder reads the
first line written. Once the holder's read returns, the cancelled
`read_line` reads again, with admission free, and gets the second line,
which was left buffered (decision 6). The blocking suite's
`signal_queued_read` signals a file read queued behind the cap: the
signal is kept once, and the read starts with its cancel readable.

**Bites** (`5e1/bites/summary.log`, rerun on the final fixture in
`summary-final.log`, and on the review round's runtime, every one, in
`summary-review.log`), each failing in both probes:
- the walk claims a join: fails `nested_cancel` by the join's refusal, or,
  with that check also removed, by the case's own order check;
- the walk recurses: fails `deep_nesting` with ASan's stack overflow, and
  with SIGBUS at -O2, rerun at 2,500 levels;
- started-cancelled skipped: fails `started_cancelled`;
- the deadline decides as its timer fires: fails `ties`, since the deadline
  wins all 50 seeds;
- the walk withdraws a handed job: fails `signal_not_withdraw`;
- a signal that finds a job queued or handed drops it, as before the
  fix: fails `signal_before_take`, and the blocking probe's
  `signal_queued_read`, whose signal is not kept;
- the take ignores a kept signal: fails both, the read starting with no
  cancel;
- the deadline left in the heap: fails `branch_wins` by the race wait's
  exit check;
- the console reads' `_call` without its cancelled reply: fails the system
  job probe's `admission_wait_cancelled`, since the cancelled `read_line`
  no longer succeeds with no bytes;
- the walk ends a terminal run's admission wait as a read's: fails
  `launch_keeps_waiting`;
- a cancelled task's job submitted unsignalled: fails `late_loser` and
  `late_console_read`;
- a console read in a cancelled task queued behind the holder: fails
  `cancelled_read_held`, since it is admitted and runs;
- that read's return without its yield: fails `cancelled_reads_yield`,
  whose loop then starves the holder until the case's alarm;
- the claim's walk cancels the winner: fails `branch_wins`;
- a deadline's turn left due: fails `deadline_wins` by the race wait's new
  exit check.

**`deep_nesting`'s depth.** Each level holds a live fiber, so at 10,000
levels the case peaked at 979 MB under ASan with fake stacks, as the suite
runs it. The recursive-walk bite overflows from these depths
(`5e1/deep-depth/`, bisected with `threshold.py`):

| Platform, fiber stack | Compiler | ASan, fake stacks | -O2 |
| --- | --- | ---: | ---: |
| macOS arm64, 64 KiB | Apple clang | 90 | 690 |
| Linux arm64, 128 KiB | GCC 15.2 | 2,737 | 1,646 |
| Linux arm64, 128 KiB | clang 21 | 190 | 1,373 |

The case now runs 2,500 levels. Each compiler catches the bite in at least
one build, at 1.5 times the levels that overflow or more: Apple clang by
28 and 3.6 times, clang 21 by 13 and 1.8, and GCC at -O2 by 1.5. GCC's
ASan build no longer catches it: it overflows only from 2,737 levels,
about 48 bytes a level on 128 KiB. Turning fake stacks off does not change
that, since the bitten walk still passes at 2,500
(`5e1/deep-depth/linux-arm64-fake-stacks.txt`), so the suite keeps them.
Catching it there too, by 1.5 times, needs over 4,000 levels, which peak
above 400 MB on macOS. Peak resident memory, from 10,000 levels to 2,500:

| Platform | ASan, fake stacks | -O2 |
| --- | ---: | ---: |
| macOS arm64, Apple clang | 979 → 257 MB | 165 → 42 MB |
| Linux arm64, GCC 15.2 | 747 → 199 MB | 42 → 12 MB |
| Linux arm64, clang 21 | 539 → 149 MB | 42 → 12 MB |

**Batch order.** A batch without a deadline holds the same tasks in the
same order as before and draws the same permutation, so no existing order
changes. `seeded_order`'s fixture, changed to print each of 50 seeds'
orders, prints the same output before and after, with 22 distinct orders
(`5e1/order-probe/`).

**Fixture C** (`5e1/compare-review.txt`, at `fb58a464a`; before the
review, `compare-1.txt`): 698 programs are identical, every program
without fibers among them. 19 fiber programs differ: 16 by
`SCHEDULER_RUNTIME`'s and `BLOCKING_RUNTIME`'s text alone, and the three
that call `read_line` (`jobs/console_readers`,
`simulate/nested_console_admission` and `simulate/seeded_order`) also by
their `_call`, which calls `blorp_task_run_console_read` and gives the
cancelled reply. No fixture calls `run` on a fiber, so none shows
`blorp_task_run_console_launch`. The brief expected the scheduler's text
alone, but §5's signal entry is in `BLOCKING_RUNTIME`, and §6's reply is
in the `_call`.

**Cost** (`self-compile-cost e2d29676f HEAD --rounds 3 --stage2`, on an
Apple M4 under other sessions' load). Allocations, peak heap and the first
instruction column are measured on the final code commit, `fb58a464a`
(`5e1/cost-3.log`); the earlier rounds measured `a11dfaea8`, whose
production code the kept signal and the review round have since changed:

| Row | Allocations | Peak heap | Instructions at `fb58a464a`, 3 rounds (`5e1/cost-3/`) | Earlier: `a11dfaea8`, 3 rounds (`cost-1/`), then 5 (`cost-2/`) |
| --- | ---: | ---: | ---: | ---: |
| Fixed input | +0 | +0 | +0.0701% | +0.1503%, +0.0447% |
| Stage 2 | +0 | +0 | +0.0542% | −0.3906%, −0.0399% |
| Own source | +0.0349% | +0.1106% | +0.1108% | −0.1028%, +0.0902% |

The fixed-input and stage-2 C are identical (`efde2dd6ca824e24`), since
the compiler starts no fiber, so the instruction changes are noise; the
final fixed-input median is inside the ±0.15% ceiling. At `a11dfaea8` the
3-round median was 0.0003 points over it, with the two sides' samples
overlapping, and 5 rounds gave +0.0447%. Compiling its own source costs a
little more, for the larger runtime text.

**Lines** (`5e1/lines-5.txt`), from main `088ef9d6f` with the TSan lane's
fix: production +582 and −212, so +370 net (estimate +350, ceiling +400),
of which `scheduler.brp` is +277 net and `blocking.brp` +47; tests +820
and −30, so +790 net (estimate +650, ceiling +790, corrected from +700,
see "5e1's and 5f's test ceilings"), of which the scheduler fixture is
+591 net. The review rounds added +39 production and +110 tests, and the
TSan lane's fix +4 and +5. The cost and fixture C above are `fb58a464a`'s;
later changes touch only the runtime's text, which the compiler's own C
does not hold.

**Found, not done:**
- **A terminal `run` ignores a cancel.** It waits for admission whatever
  a cancel does, and runs to its end, as `capture` does, until 5f makes
  both `Launch` with results of their own.
- **The plan's ticker prints four times.** Its print follows the sleep
  that the deadline cuts, so it prints "still working" a fourth time, at
  3.5 s, before its loop sees the cancel. The case keeps the plan's shape.
  5e2's README example may want `if cancelled(): break` after the sleep.
- **`read_input`'s reply has no emitted caller yet.** No task can use a
  terminal, which is a resource, so no emitted program has its `_call` on a
  fiber. Only the system job probe compiles that reply until 5k lends a
  resource to a `first:` branch.

## Cancelled-read flakes (2026-12-22)

Three tests failed once each on 2026-12-21 and passed when rerun. Each was
a race: one in the runtime and two in the tests. The logs are under
`build/concurrency/cancelled-read-flakes/`. Every rate below is from runs
12 at a time, and the macOS ones ran beside 8 `yes` loops.
- **A cancelled task's read lost its line**
  (`first/console_line_delivered`, `jobs.test.brp`). The cancel walk sets
  a task's flag before it reaches the task's wait. In between, the task
  saw `cancelled()` and submitted its read, which carries the cancel from
  its submit (decision 6's row). The walk then withdrew that read before a
  helper took it, so the read gave the end of input with a line still
  buffered. The task's own check after its submit already spared a job
  submitted cancelled. `blorp_blocking_cancel` now spares it too, so it
  runs with its cancel readable. The probe `blocking_test
  carried_cancel_runs` fails without the change. In the amd64 CI image
  under emulation (strict build, input piped by `cat`): 4 failures in 600
  runs before, 0 in 6,000 after. In 1,200 runs of a build traced at the
  withdrawal, each of the 36 failing runs withdrew such a read, and no
  passing run did.
- **`next_lines` cut by `first:` lost its carried line**
  (`first/next_lines_cut_when_cancelled`). The fixture's writer sent
  `first`, a newline and `carried` with the shell's `printf`. macOS's `sh`
  sometimes writes that as two writes (43 times in 300), and the cut can
  fall between them. The writer now copies a file with `cat`, which makes
  one write of less than `PIPE_BUF`, and a FIFO delivers that whole: 17
  failures in 3,000 runs before, 0 in 30,000 after.
- **`cancelled_read_held` saw its read run** (`scheduler_tsan.test.brp`).
  The probe released the holder before its cancelled read, on the belief
  that the holder's end is routed in a later pass. The helper that ends a
  job releases admission at once (`blorp_inbox_push`), so the read could
  find admission free and rightly run. The probe now releases the holder
  once the read returns, so a read that queued would hang until the alarm.
  Under TSan: 10 failures in 1,000 runs before, 0 in 10,000 after, and 0
  in 2,000 runs of the looping variant, which still releases first.

The runtime change is one condition in `blocking.brp`'s runtime text,
which no compiler phase runs, so it adds no compile cost. Lines:
production +3 net, tests +58 net.

## Native-job failures under load (2026-12-23)

The native `test-e2e-platform` job failed three times on 2026-12-22 and 23,
at a load average of 50 to 150, with output that named no cause. The logs
(three attempts, a fourth, and the runs below) are under
`build/native-job-flakes/`.
- **`tls` and `certificates` timed out at 10 s** (`NATIVE_TIMEOUT_MS`).
  The checks are CPU-bound: the slowest, `tls_protocol`'s "OpenSSL's retry
  for P-256, cut and changed", needs 2.35 s of CPU and took 14.4 s of wall
  time at a load average of 33. The bound is now 120 s, as the rule in
  `TEST_SPEED_PLAN.md` says, since it only has to catch a hang.
- **`cancelled_send` failed once** (`system_job_test.c`, "killed by signal 6"
  at `assert(blorp_task_cancelled() == 1)`; its `[FAIL]` line was 77 lines
  above the program's "exited 1"). `cancelled_discard_input` has the same
  shape and got the same fix. The parked branch's own call deadline was 1 s.
  When the canceller did not get a turn for a second, the call timed out
  before the cancel it exists to meet. A copy of the probe with a 1.5 s stall
  in the canceller fails at that assertion every time (exit 134), and passes
  at 0 and 0.5 s; with the deadline now one named 10 s `CANCEL_WAIT_DEADLINE`
  it passes with the stall. A buffer that reopened after a pause was ruled
  out: with `TCP_NODELAY`, as this runtime's sockets have, a blocked send
  stayed blocked. 60 plain runs and 150 beside CPU burners never failed,
  which is why only the stall shows it.
- **Two shards exited 98 and a third exited 1, with no output**
  (`e2e_platform_runtime`, once). 98 is `UNREPORTED_STATUS`: `test.record`
  could not open or write the report, and nothing said why. The exit 1 has no
  `[FAIL]` anywhere in its log and is not explained. Neither trigger is
  known. 5 rounds of the four runtime shards at once, a whole `make` run and
  five more beside 24 busy loops (load averages of 26 to 300) did not repeat
  them, and the disk had room. `test.record` now prints the cause on the
  error stream (`could not write the test report PATH: No such file or
  directory`), and the driver's line for a failed program names each test
  its report records as failed, so a `[FAIL]` that is far from the "exited 1"
  is named there too. If it happens again the log names what it can.
- **Probe cases timed out at 60 s** (`fiber_suite`'s `wake_race` in a
  five-run job beside 24 busy loops and the other three shards, and
  `console_suite`'s `whole_lines` in the landing gate at a load average of
  113). `wake_race` hands work from thread to thread 100,000 times: 1.5 s on
  a quiet machine, 14 s beside the busy loops (10 CPUs). Every 60 s bound of
  the runtime suites is now 300 s, as `threaded_probes.brp` and `tls_suite`
  already had, so each only catches a hang.
- **`https.test.brp`'s "on time" check said "late" once in 5 runs** at load
  averages of 100 to 300 (10 CPUs; `five-runs-run2-https.log`).
  `report_timed` in `fixtures/network/https.brp` ends a fetch that has a
  400 ms deadline as "late" after `LATEST`, which must stay under
  `trusting.h`'s 6 s judging and `tls_peer.c`'s wait. `LATEST` is now 4 s,
  not 2.5 s, and the wait 8 s, not 3 s; nothing on the success path waits for it.
- **Left alone:** at least these fixed deadlines of 10 s and 30 s, in suites
  that ran without a failure: `RUN_TIMEOUT_MS` in `jobs.test.brp`,
  `console.test.brp` and `audio.test.brp`, `COMPARISON_TIMEOUT_MS` in
  `files.test.brp`, `SHELL_TIMEOUT_MS` in `current_directory.test.brp`,
  `CHILD_TIMEOUT_MS` in `peak_heap_suite`, `process_suite`, `static_probes`
  and `allocation_sites_suite`, `PROBE_TIMEOUT_MS` in `recursive_union_suite`
  and `list_reuse_suite`, `CASE_TIMEOUT_MS` in `fs_suite` and `string_suite`,
  and the terminal-read deadlines of `system_job_test.c`. They are the same
  kind of bound. Each is to be raised when it fails, as the rule says.
- **Cost:** `test.record`'s message is C in the runtime text, which no
  compiler phase runs: compiling a one-test suite takes 169,505 allocations
  before and 169,506 after, and no more instructions. Importing the decoder
  from `files/write` into the test runner instead cost 14% more allocations
  (169,505 to 193,564) for every test program, so the native prints.
