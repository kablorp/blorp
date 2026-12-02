# Fibers: concurrency landing 5

**Status: approved, 2026-12-01.** Keith accepted all ten decisions as
recommended ("Accept all ten"), after the soundness and ergonomics reviews
and a second soundness round. This is the design note for landing 5 of
[`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md) ("the plan"), the concurrency
MVP. It records Keith's decision that the scheduler is runtime C and his ten
decisions on the design, and splits the landing into twelve sub-landings (5k, LD4's `first:` rule, was
added on 2026-12-02). It is named
for the fiber, the unit every part of the landing starts and waits for.
Probes are in the main checkout's ignored `build/concurrency/landing5/probes/`.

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
- `first:`, `First[A]`, `cancelled()` and the cancellation tree;
- `sleep` parking a fiber, and `simulate` with virtual `elapsed()`;
- `concurrently` over a `ConcurrentList`, in the prelude;
- every system operation's job generated from `system_job`;
- cancellable reads, `capture`, `output` and `run`, with
  `Command.timeout_ms` deleted;
- Spike K's changes 1, 2, 3, 5 and 6.

**Left to later landings:**
- **6:** channels, `Message`, channel branches, Spike K's changes 7 and 8,
  and deadlocks users can cause;
- **7:** several carriers;
- **8:** readiness I/O;
- **unscheduled:** a repeatable TSan gate and retiring idle helpers (4b and
  4c).

## Decisions for Keith

Keith accepted all ten as recommended on 2026-12-01. They are ordered by
the first sub-landing each one blocks. Each line gives the question, the
decision and where its options and code are.

1. **The kernel: remove it now (5r) and let landing 6 restore it only for
   Blorp channel state?** Yes. See "The kernel".
2. **`simulate`'s result before channels:** `T` now, and `Result[T,
   Deadlock]` with landing 6. No MVP deadlock is possible, since admission
   passes over suspended schedulers (blocks 5d).
   See "`concurrency.brp`".
3. **`First`'s home:** `concurrency.brp`, which each module that writes
   `first:` imports itself, with no automatic load (5e). See "`first:`".
4. **The `timeout` clause beside a user's callable `timeout`:** refuse the
   clause there with a diagnostic, rather than reserve the word (5e). See
   "`first:`".
5. **`first:` as a statement:** refuse it, with the help `bind it: done =
   first:`, rather than let a `First[Void]` stand (5e). See "`first:`".
6. **A read in a task already cancelled:** deliver data already buffered
   when admission is free, rather than return the end at once (5f). See
   "Natives in a cancelled task".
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
| `Option[DesignatedFirst[VariantId]]` | `check_builtin_types` | `first:` typing; specialize |
| `ConcurrencyFiberMap`, `FiberEach`, `Simulate`, `Cancelled` | builtin labels | check's contracts; specialize |
| `StartFibers`, `RaceTasks`, `FiberMap`, `FiberEach`, `SimulateBody` | specialize | own, verify, emit; evaluate refuses them |
| `SystemJob`'s `Timer`, `Launch` and `JobBody` | `runtime/system.brp` | emit's jobs; `system_job_suite` |
| `RuntimeRequirements.fibers` | emit's inventory | fragment selection |
| `blorp_scheduler`, `blorp_scope`, `blorp_task` | `SCHEDULER_RUNTIME` | emitted calls; `blorp_kernel_queue` |

### Impure tasks

**Purity is published once, from what a task calls.** Today a task is always
checked as pure (`bodies.brp:1923`):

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
| `` `fetch` is impure, and concurrent tasks must be pure until the concurrency runtime lands `` | `fetch(url) is impure, so this concurrent block cannot be in a pure function` / `remove pure from the function, or keep only pure tasks in the block` |

**The rewrite places tasks by purity.**
- All pure tasks keep `RunTask` or `JoinTasks`.
- A single impure task runs in place.
- Otherwise the block is one `StartFibers`, whose `beside` holds the pure
  tasks' call, run while the fibers run.

Only the rewrites make the new targets (`model.brp:838-856`):

```blorp
union CallTarget:
    ...
    JoinTasks(BlockTask, BlockTask)
    -- A block's impure tasks as fibers in one scope the call waits for.
    -- Its value is the tuple of the fibers' results, then beside's.
    StartFibers(BlockFibers)
    -- A first: block's work branches, raced; its operand, if any, is the
    -- deadline, evaluated first. Its value is First[A].
    RaceTasks(List[BlockTask])


record BlockFibers {
    fibers: List[BlockTask],
    beside: Option[PureTasks]
}


-- What RunTask and JoinTasks run, without the block.
union PureTasks:
    OnePureTask(BlockTask)
    JoinedPureTasks(BlockTask, BlockTask)
```

Specialization names instances as `TaskJoin` does
(`specialize.brp:323-336`). Each new target has its own record, so none
carries a fact it lacks:

```blorp
    StartFibers(FiberTasks)      -- tasks: List[FunctionInstanceId]; beside: Option[PureTaskCall]
    RaceTasks(TaskRace)
    FiberMap(MapCallback)        -- concurrently's map: a List of results, in order
    FiberEach(MapCallback)       -- its each: Void
    SimulateBody(BodyCallback)   -- a nullary body: no element type


record TaskRace {
    branches: List[FunctionInstanceId],
    deadline: Bool, -- whether the last argument is the deadline
    first: DesignatedFirst[VariantInstanceId]
}


union BodyCallback:
    DirectBody(FunctionInstanceId)
    ClosureBody(TypeRef) -- the body's result
```

**The later phases.**
- **Own.** A fiber task borrows its environment from the frame that opened
  its scope, which is `JoinTasks`' ABI. Results move out of their slots.
- **Verify.** It checks each task against its slot, `TaskRace.deadline`
  against the operands, and that the race's result is the designated `First`.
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

**`First`'s designation (decision 3).** `check_builtin_types` publishes
`first: Option[DesignatedFirst[VariantId]]` in `CheckedFoundation`. It finds
the union by its wired-in name in the module the loader designates by path
(`ModuleKind.ConcurrencyModule`), as `designate_unions` finds `Option`. A
wrong shape is `MalformedDesignatedUnion(FirstUnion)`. A `first:` is
accepted only in a module that itself imports `concurrency`, so the file
shows where `First` comes from.

```blorp
import:
    concurrency: First(Finished, Timeout)


func fastest(path: Path) -> Result[Page, String]:
    answer: First[Result[Page, String]] = first:
        timeout(seconds(25))
        fetch(mirror_a, path)
        fetch(mirror_b, path)
    match answer:
        Finished(result): result
        Timeout: Err("no mirror answered within 25 seconds")
```

**Decision 3's alternatives** are `first.brp`, which is a module for a type
with no functions that reads badly as `first: First(...)`, and `_base`. That
would reserve the name `First`, which fixtures use; its constructors could
not join the prelude either, since `probes/names/some_clash.brp` shows a user
cannot declare a constructor the prelude selects.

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
| no `concurrency` import | `first: needs First, from the concurrency module` / `import it: concurrency: First(Finished, Timeout)` |
| `cancelled()` unimported | the unknown-name error / `import it: concurrency: cancelled`, from a diagnostic-only table of the task API's names |

`select` and `detach` are covered by choice 10. `cancelled()` is the runtime
operation `ConcurrencyCancelled`, returning the designated Bool.

### The library

**`concurrency.brp`** holds `First`, `cancelled` and `simulate`, which is
decision 2's form A:

```blorp
union First[A]:
    Finished(A)          -- a branch finished first, with this value
    Timeout              -- the deadline came first, or the block was cancelled


-- True once a first: above this task has decided without it; off a fiber, False.
func cancelled() -> Bool:
    builtin("concurrency.cancelled")


-- Runs body as the first fiber of its own runtime, with a virtual clock and
-- every choice from seed.
func simulate[T](seed: Int, body: () -> T) -> T:          -- B: -> Result[T, Deadlock]
    builtin("concurrency.simulate")
```

Decision 2's option B publishes an `Err(Deadlock)` that nothing in the MVP
can produce, and every test would have to match it. Under A, landing 6
changes the signature and its callers (rule 14).

**`concurrent_list.brp`** follows `parallel_list.brp`. It reaches the
scheduler only through two private natives, as `parallel_map` reaches the
pool (constraint 3). Their labels are admitted in library modules only. The
impure callable needs `RuntimeType`'s
`CallableRuntimeType(Purity, ...)`, which `simulate` brings first, in 5d.

```blorp
-- Decision 7, A (recommended): a chain. Decisions 8 to 10 as recommended.
union ConcurrentList[T]:
    private Underlying(List[T], Int)


-- Runs each item's work on fibers, at most `limit` at once; below 1, one.
pure func concurrently[T](values: List[T], limit: Int) -> ConcurrentList[T]:
    ConcurrentList.Underlying(values, limit)


func map[A, B](items: ConcurrentList[A], transform: (A) -> B) -> List[B]:
    match items:
        ConcurrentList.Underlying(values, limit): fiber_map(values, limit, transform)


func each[A](items: ConcurrentList[A], action: (A) -> Void) -> Void:
    match items:
        ConcurrentList.Underlying(values, limit): fiber_each(values, limit, action)


private func fiber_map[A, B](values: List[A], limit: Int, transform: (A) -> B) -> List[B]:
    builtin("concurrency.fiber_map")


private func fiber_each[A](values: List[A], limit: Int, action: (A) -> Void) -> Void:
    builtin("concurrency.fiber_each")
```

```blorp
pages = urls.concurrently(8).map(fetch)                                   -- 7A
paths.concurrently(16).each(func(path): send_lines(path, lines))

pages = urls.concurrently(8, func(items): items.map(fetch))               -- 7B, Keith's
paths.concurrently(16, func(items): items.each(func(path): send_lines(path, lines)))
```

**Decision 7: the shape.** Recommended: 7A. It is shorter and needs no
generic `R`, though it departs from 3b's shape, which Keith suggested.
- **7B forces terminal steps anyway.** A statement must be Void
  (`probes/names/discard.brp`; `_ =` is no statement), so `each` cannot
  return `ConcurrentList[Void]`. The pipeline must return what
  `concurrently` returns, `(ConcurrentList[A]) -> R`, and then the lambda
  scopes nothing.
- **Escape is harmless here.** `parallel` keeps `ParallelList` from escaping
  so that its steps may fuse. A ConcurrentList's steps end in a List or Void,
  so nothing fuses, and an escaped one carries its limit.

**Decision 8: the bound** is required because waiting work has no natural
limit; Linux stops near 32,700 live fibers (4b). A typed `at_most(8)` adds a
type and a prelude name. An optional `.at_most(8)` with a default hides a
resource choice.

**Decision 10: the name.** `concurrent` would read as the block's word, and
an adverb is a name no program uses.

**The README** must tell `concurrent:`, `concurrency` and `concurrently`
apart, and say that:
- a plain `for` is sequential;
- nested `concurrently` calls each have their own limit, so their fibers
  multiply;
- a cancelled call's results may be cut short (choice 7).

**`time.brp`** is unchanged in Blorp. `sleep` parks on a fiber, and
`elapsed()` reads virtual time under `simulate`, keeping its program-start
origin.

**`process.brp`** breaks its callers (rule 14; Keith approved the deletion):

```blorp
-- before (process.brp:46-71)
record Command { ..., stdin: Option[String], timeout_ms: Option[Int] }
fixed union Exit:
    Exited(Int)
    Signaled(Int)
    TimedOut

-- after; native_capture loses its timeout, TIMED_OUT_KIND becomes CANCELLED_KIND
record Command { ..., stdin: Option[String] }
fixed union Exit:
    Exited(Int)
    Signaled(Int)
    Cancelled -- the task was cancelled, and the child's group was killed
```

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
- **`struct blorp_scheduler`,** the carrier's alone: the ready queue,
  linked through the task records, a timer heap, counts of live fibers and of jobs in flight, the clock, and a PRNG.
  The real one is static; a simulated one lives in `simulate`'s frame.
- **`struct blorp_scope`,** in its opener's frame: its kind, parent task,
  children and count, a cancelled flag, and for a race the winner and the
  deadline's timer node.
- **`struct blorp_task`,** per fiber: its `blorp_fiber`, scheduler, scope,
  innermost open scope and count of open scopes, cancelled flag, its wait's kind (join, timer, job or
  admission), its job, and its timer node.

**The carrier (choice 1).** On a fiber, `blorp_scope_wait` arms a join wait
and parks. With no current task, it runs the loop on its own stack until its
scope's count is zero. Each pass:
1. routes the inbox to each fiber's scheduler;
2. fires expired timers;
3. queues that batch in random order (choice 6);
4. runs the ready fibers;
5. idles until the next deadline when nothing is ready.

If every fiber waits with no timer, job or pool work pending, it stops the
program: `scheduler invariant broken: every fiber waits and nothing can
wake one`. The scheduler's other refusals: a task counted out of its scope
on a fiber, a task that finishes without waiting for a scope it opened, and
an outermost scope's wait that returns with other fibers live.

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

**Lock order.** A task's leave lock comes before the blocking pool's lock,
and before a `run` call's kill lock. The pool's and the kill lock are never
held together.
- **The fork lock** is innermost: nothing is taken under it, and only the fs
  readers' ended-pipe mutex is held when it is taken. A helper's cancel pipe
  is made after the pool's lock is released.
- **Leaves:** the inbox lock, the console line lock and the fiber cache
  lock. The ready queue, timers and admission queue are the carrier's
  alone and take no lock. A per-thread count of held kernel locks makes a
  fiber's switch away abort when it is not zero, whether it parks or
  finishes, as Go's "schedule: holding locks" does: constraint 6's C
  analogue.

**Cancellation.** A decided race, or a cancelled parent, calls
`blorp_scope_cancel` on the carrier. It:
- sets the scope's flag and each child's;
- ends a timer wait or an admission wait itself, removing its node or
  queue entry;
- for a job wait, calls `blorp_blocking_cancel` under the task's leave
  lock. It ends the wait itself only when the job was withdrawn. A signalled
  job's wait, or one the cancel did not reach, ends with its helper (4c's
  realization of change 6);
- never claims a join (change 5);
- recurses into the children's open scopes.

A task started in a cancelled scope starts cancelled.
- **`simulate` from a fiber.** It opens its root scope as its caller's open
  scope, so a caller already cancelled starts the root cancelled. The outer
  scheduler is suspended while the nested loop runs, since there is one
  carrier, so no outer cancel can arrive meanwhile.
- **The nested loop** also routes the outer scheduler's completions.

**Console admission.** One process-wide queue admits one console user at a
time: `read_line`, `read_exact`, `read_input` and a terminal `run` (choice
4). An exhaustive match beside `system_job` names them.
- **When it passes.** Admission passes on when the carrier routes the user's
  job completion, or when the user finds its wait already ended. It does not
  wait for the user to resume.
- **Who gets it.** It goes to the first waiting user whose scheduler is
  running. A user whose scheduler is suspended under a nested `simulate`
  keeps its place, and its scheduler offers free admission again when it
  resumes. So neither an outer job nor an outer waiter ever holds a
  simulated reader.
- **The line lock.** Admission passes only after the previous job's wait has
  ended, and choice 1 bars in-place reads while fibers live. So whenever
  admission is free, the line lock is free too, and a cancellable body's
  trylock (`console.brp:145`) never finds it held.
- **The flush.** The flush before a read moves out of the cancellable bodies
  into their callers. In place it stays a flush; on a fiber it is its own
  unbounded job.

**Natives in a cancelled task.** The plan's rule (`CONCURRENCY_PLAN.md:549-550`)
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

```blorp
union SystemJob:
    InPlace
    Bounded
    Unbounded
    Timer -- parks on the scheduler's clock
    Cancellable(JobBody) -- was Cancellable(String)
    FileRead(JobBody) -- was FileRead(String)
    Launch(JobBody) -- capture, run: cancellable while waiting, and start nothing once cancelled


record JobBody {
    symbol: String,
    fragment: JobFragment -- selects only the fragments a program's bodies need
}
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

**Under `simulate`:**
- the clock jumps to the earliest timer only when nothing else is pending;
- jobs run with no virtual time passing;
- pool work runs serially.

## Constraints, and where each is honoured

| Constraint | Where |
| --- | --- |
| 1. `concurrent_list.brp` with its own prelude row | `concurrent_list.brp`; 5g, 5i |
| 2. No compiler-only library code; no lookup by name | targets made only by the rewrites; `timeout` a parsed clause |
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
  `console/read_exact`, `console/read_line`, `dict`, `environment`, four
  `files` modules, `float`, `int`, `json`, `list`, `order`, `path`, `string`
  and the prelude.
- **Fixture C.** Each fixture's C is unchanged unless the table lists its
  class. Changed and new fixtures take their measured cost plus the
  harness's 15%.

| Step | Contents | Production, tests (ceiling) | C that changes | Rotation |
| --- | --- | --- | --- | --- |
| 5r | Remove the kernel (decision 1) | −800, −2,200 (at most −600, −1,800) | kernel fixtures only | no |
| 5a | Scheduler core, direct-C suite | +450, +900 (+500, +1,000) | none | no |
| 5b | Impure tasks as fibers | +520, +950 (+580, +1,050); ±0.3% | pool programs: the stack floor moves into `THREAD_RUNTIME` | no |
| 5c | Natives as generated jobs; admission | +450, +850 (+500, +950) | console-reading and terminal (`read_input`) programs, the compiler's included (fixed-input and stage-2): the flush moves to the callers. `capture` and `run` programs only if 5c's mask probe needs a reset | no |
| 5d | Timers, `sleep` and `simulate` | +560, +950 (+620, +1,050) | pool programs: the serial check | no |
| 5e | `first:` and the cancellation tree | +1,100, +1,600 (+1,200, +1,750); ±0.3% | none | no |
| 5f | Cancellable natives; `timeout_ms` deleted | +400, +850 (+440, +940) | `capture` and `run` programs; `with_raw_mode` programs, by `ChildRunning` and the stop fix (`TERMINAL_INPUT_PLAN.md:1043-1053`) | no |
| 5g | `concurrently`, outside the prelude | +470, +1,000 (+520, +1,100); ±0.3% | none | no |
| 5h | Pin the seed built from 5g | 0, 0 | none | yes |
| 5i | The prelude row | +10, +180 (+20, +200) | none | after 5h |
| 5j | Fibers park during pool work (S1) | +180, +350 (+200, +400) | pool programs | no |
| 5k | A `first:` branch on a lent resource (LD4 (a)) | +120, +250 (+150, +300) | none | no |

- **Order.** 5r lands between record-reuse landings. 5j needs 5b and 5d.
  5k needs 5e, and lands after `TERMINAL_INPUT_PLAN.md`'s landing B, which
  also changes `runtime/terminal.brp`; 5c and 5f touch that file too, so
  landing B goes before them as well.
  The rest follow in order.
- **Rotation.** Only 5i brings new labels (`concurrency.fiber_map` and
  `fiber_each`) into what the seed reads.
- **5e's estimate** follows landing 2, whose `concurrent:` front end was
  +1,076.
- **5c's compiler C** is held to allocations +0, peak heap +0.01% and
  instructions ±0.15%, with stage 2 reported.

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
- **Tests:** check's placement, its pure-function rejection and every task
  rule on impure tasks, `Terminal` refused included (4d); specialize's shape;
  verify's wrong slot and owned environment; e2e `concurrency/impure_tasks`,
  `mixed_tasks`, `nested_impure` and `impure_generic`, whose allocations
  equal the serial work's; pure-block identity.
- **Bites:** every task made a fiber; every task published `Pure`; an owned
  environment; `THREAD_RUNTIME` emitted twice, which fails `-Werror`.

**5c. Natives as jobs.**
- **Contents:** generated jobs, `JobBody`, `Launch`, the
  `fs_jobs_runtime` split and print jobs; admission and the flush move;
  job lifetimes, publication after submit, and the leave lock; the
  descriptor limit.
- **Tests:**
  - `jobs/overlap`: task A's `capture` waits for a file that task B creates,
    a readiness handshake;
  - `jobs/console_readers`: each line arrives once and whole;
  - `jobs/many_captures`: 200 at once on macOS's default limit;
  - `jobs/child_mask`: a child forked by a helper reports its mask, and a
    reset is added only if it differs;
  - `system_job_suite`, with `-Werror` on Apple Clang, Clang 18 and GCC 13.
- **Bites:** jobs in place (`overlap` times out); no admission (torn lines);
  no raised limit (EMFILE).

**5d. Timers, `sleep` and `simulate`.**
- **Contents:** the timer heap; `Timer`; `CallableRuntimeType` and
  `SimulateBody`; the nested scheduler, virtual clock, seeded PRNG, serial
  pool work and virtual `elapsed`. README: `sleep` on fibers, and
  `simulate`.
- **Tests:**
  - `time/sleep_yields`: a task that prints at once comes before one that
    sleeps first, whatever the timing;
  - under `simulate`: `virtual_sleep` (exactly `seconds(5)`),
    `same_seed_same_order`, `seeds_differ` (50 seeds, at least two orders),
    `nested_clock`, `pure_tasks_serial`, and a call from a fiber;
  - `nested_console_admission`:
    - outer reader A's job is in flight, and outer task B is queued behind
      it;
    - a fiber then calls `simulate`, whose fiber C reads the console;
    - C gets a line, and B gets the next one after `simulate` returns, with
      no stop.
- **Bites:** a `sleep` that blocks the carrier; a clock that never jumps; an
  ignored seed; a shared clock; admission handed to a suspended user, which
  makes `nested_console_admission` stop with "every fiber waits".

**5e. `first:` and the cancellation tree.**
- **Contents:** the syntax, grammar, formatter and LSP tokens; check's
  rules, `First`'s designation, `cancelled()` and the `detach` and `select`
  messages; `RaceTasks` through every phase; the race scope, cancel walk and
  ties. Natives are not cancelled yet, so a loser blocked in one delays the
  block, as the plan allows. README: `first:`, `cancelled` and the
  cancellation idioms.
- **Tests,** under `simulate`:
  - `first/deadline_wins` gives `(Timeout, seconds(1))`;
  - `branch_wins` and `winner_kept_when_cancelled`;
  - `cancelled_without_deadline` gives `Timeout`;
  - `nested_cancel`, `started_cancelled`, `admission_wait_cancelled`, and
    the plan's ticker;
  - check: every rejection row;
  - parse: `first: Int = 5` stays a binding;
  - formatter round trips.
- **Bites:** a cancel that claims joins (ASan); a walk without recursion;
  started-cancelled skipped; unshuffled ties (the deadline wins all 50
  seeds).

**5f. Cancellable natives.**
- **Contents:**
  - the cancel path and the per-native table above;
  - `capture`, `output` and `run` made `Launch`;
  - `timeout_ms`, `TIMED_OUT_KIND` and `TimedOut` deleted, and
    `RunExit.Cancelled`;
  - the `ChildRunning` refusal, `read_input`'s discard, and the two entries
    waiting on one stop (`TERMINAL_INPUT_PLAN.md`);
  - migration to `first:` with `timeout(...)`, in which the e2e driver
    becomes the first user: `harness.brp`, `selection.brp`,
    `components.brp`, `test_selection.brp`, `cli.brp`,
    `test_compile/files.brp`, `test_process_natives.brp`, `process_child.c`,
    the two process fixtures, and the `process`, `fs`, `fiber`, `blocking`,
    `pool` and `allocation_sites` suites;
  - README: the cancelling-natives table.
- **Tests:** `first/capture_cancelled` (the group is gone, by a PID file and
  `kill -0`), `output_cancelled`, `run_cancelled`, `launch_when_cancelled`
  (no child started), `next_lines_cut_when_cancelled`,
  `console_line_delivered`, `admission_held_returns_end`, raw mode refused
  during a run, and the Linux images.
- **Bites:** a poll without the cancel; a group kill for `run`; a launch
  that starts a child once cancelled; an empty `next_lines` fast path; a
  cancelled read that runs its body while admission is held, which stops
  with the line lock's refusal.

**5g. `concurrently`.**
- **Contents:** `concurrent_list.brp`, which its fixtures import; the labels
  and their restriction; `FiberMap` and `FiberEach`; the C fan-out with one
  allocation for `map`'s results; constraint 7's deletions; choices 8 and 9.
- **Tests:** `concurrent_list/order`, `limit_one_is_sequential`,
  `limit_below_one`, `each_allocates_nothing`, `nested_fan_out`,
  `cancelled_fan_out_runs_all`, a label refused in a user module, and
  `filter`'s methods note.
- **Bites:** completion order; the limit ignored; user modules admitted;
  `each` collecting results.

**5h. Rotation:** the three gates in `blorp/AGENTS.md`, as 3b's step 2 ran
them.

**5i. The prelude row,** `concurrent_list: concurrently, ConcurrentList`,
with the migration, README and grammar.
- **Ceilings:** own-source allocations +0.1%, peak heap +0.05% and
  instructions +0.3%; hello world +4%, from 3b's +2.8% for a 70-line module.
- **Tests:** the reservation message.
- **After it:** the driver may run its cases through `concurrently`
  (`NEXT.md`, T4).

**5j. Fibers park during pool work,** if spike S1 says continue. Pool work
counts as pending, and choice 5 ends. It interacts with 5d's serial check.
- **Test:** a fiber's map overlaps another fiber's timer.
- **Bite:** the carrier running the work itself.

**5k. A `first:` branch on a lent resource,** from LD4 (a) of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md), which Keith accepted
on 2026-12-02. A branch may be one call on a lent resource, as a channel
branch is one operation. The concurrency plan's decision 6 ("no resources
in concurrent tasks") stays for every other task. Today the `Key` branch
below is refused with "terminal is a resource, so a concurrent task cannot
use it":

```blorp
func next_key(terminal: Terminal) -> First[TerminalInput]:
    first:
        timeout(milliseconds(250))
        terminal.read_input(seconds(60))    -- one call on a lent resource
```

- **Review first.** Before code, a short addendum here, reviewed for
  soundness against what decision 6 protects. It must show that the lender
  outlives the call, since `first:` ends and joins its losing branches
  before it returns. It must show that two branches cannot use one
  resource at once, or that console admission orders them. And it must show
  that a losing call consumes and produces nothing: `read_input`'s losing
  wait already consumes nothing ("Cancelling natives" in the concurrency
  plan). A call whose loss would leave an effect, such as a write, stays
  refused, with a message that says why.
- **Tests:** a key beside a timeout, each winning; two branches on one
  terminal; a refused write branch, and a refused branch of two calls, each
  with exact message, help and span.
- **Bites:** the losing read consuming a key; the rule admitting a second
  call.
- **Not in landing 5:** LD4 (a)'s other half, a library fan-out that opens
  each accepted connection in its own fiber under a bound, waits for
  networking.

## Spikes

| Spike | Question | Decides | Budget |
| --- | --- | --- | --- |
| S1. Pool work from a fiber | Can a fiber hand a join, map or filter to the pool and park, the last piece queueing it, keeping work stealing's invariants and allocation counts, and running in place at `BLORP_THREADS=1` and under `simulate`? | 5j, or choice 5 for good | 1 day |
| S2. Generated job shapes | Does every operation's job compile with `-Werror` on all three toolchains? What does a job round trip cost against the in-place call? | 5c's shapes and read-path ceilings | half a day |
| S3. Exits with fibers live | Do `fault` and `exit_interrupted` on a fiber, with helpers mid-print, end as today? Are helpers idle at a normal exit by choice 1 (4a's exit handler)? | 5c's exit rules | half a day |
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
| Cancellable `capture`, `output`, `run`; `timeout_ms` deleted; `run` reaping through the reservation; a cancelled native's child | MVP, 4a | 5f |
| `concurrently` | MVP | 5g to 5i |
| Every job generated, the bodies' wrappers too; 4d's console jobs and `.kind` replaced; the prints; fragment selection; the `fs_jobs_runtime` split | MVP, 4h | 5c |
| `next_lines`' cut when cancelled; `read_input`'s discard; a signalled read that returns a line | MVP, 4h, 4d | 5f (decision 6) |
| Impure-callback help; pooled-callback marking | MVP, 3b | 5g (choice 8) |
| Spike K's changes 1, 2, 3; 5; 6 | Spike K | 5a; 5e; 5c and 5e |
| No kernel step parks; named steps; the cycle rule | 4g | 5r, or landing 6; C analogue 5a |
| Impure tasks by call target, no lookup | MVP | 5b, 5e, 5g |
| A child's mask; `exit_interrupted`'s raise | 4a, 4c | 5c (the raise is settled by 4h's helper mask) |
| Two runs share the terminal; `ChildRunning`; two entries on one stop | 4a, 4d | 5f |
| Helpers idle at exit | 4a | 5c, S3 |
| The map-count message; carriers outlive fibers | 4b | 5a |
| `THREAD_RUNTIME` once; the `PTHREAD_STACK_MIN` floor | 4b, 4c | 5b |
| A repeatable TSan gate | 4b, 4c | deferred; by hand per step |
| The pool started from main; publish after submit; the leave lock; the descriptor limit | 4c | 5c |
| `blorp_kernel_queue`; park once per wait; no touch after destroy | 4c | 5a |
| One console user at a time, the next after the last job ends; console jobs from a fiber, kept alive; the flush; `read_input` among readers | 4d, 4e-1 | 5c |
| A cancel ending an admission wait | 4d | 5e |
| No in-place read while readers are admitted | 4d | 5a (choice 1) |
| `Terminal` refused in tasks | 4d | 5b |
| A fiber parks during pool work | the plan, "Pure tasks" | 5j |
| The kernel's first caller | 4f, 4g | decision 1 |
| The stale `ConcurrencyModule` comment | Block targets | 5a, or 5r if first |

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
  `-fstack-clash-protection` elsewhere. It comes with a fiber case whose
  oversized frame must fault in the guard.
- **B. The race tests reject a stale outcome:** an outcome encodes its
  generation and party.
- **C. A ThreadSanitizer gate in CI:** `make -C blorp test-runtime-tsan`.

They are on origin's `land/fiber-safety` (A `8c877f395`, B `cac4e7fb5`, C
`4afb6754c`). Both reviews' findings, and the steps to land them, are in the
main checkout's ignored `build/concurrency/HANDOFF-2026-12-02.md`.

**5c gains idle helper retirement.** Blocking helpers never exit and each
keeps two descriptors, so a burst raises the footprint for good, and macOS's
default limit of 256 descriptors caps them near 127.
