# Streams and channels: concurrency landing 6

**Status: approved, 2026-12-22,** against main at `bd057ef06`. This is the
design note for landing 6 of [`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md)
("the plan"), as [`FIBERS_PLAN.md`](FIBERS_PLAN.md) was for landing 5. It
replaces the plan's Go-style channels with two blocks that share one pair of
ends:
- **a `stream` block,** which cannot deadlock;
- **a `channel` block,** which wires its lines freely and gives a deadlock
  back as a value.

Keith decided its two questions: B1 and E1 ("B1, E1, land it"). It opens
with a spike that measures what deadlock detection costs, and splits the
landing into sub-landings 6a to 6j.
The evidence was in the main checkout's ignored `build/concurrency/landing6/`,
which a cleanup removed on 2026-12-23; the paths below name where each piece
was:
- `plan-evidence/` held the streams spike;
- `syntax-review/` held the review of this surface: parser, ergonomics and
  soundness, with their model checks;
- `note-review/` held this note's review, with a model of the runtime's
  actions on a knot.

6i1's design note, its model check and its measurements were in the
coordinating session's notes folder and the implementer's ignored `build/`;
what they established is in "The C runtime" and in 6i1's results.

Spike 6a's evidence is on mac-studio, in `~/blorp-spikes/detector-6a/`. The
spike met every ceiling once its review found the forward exit ("The deadlock
detector"); Keith, shown the first pass's misses: "Measure it".

**How landing 6 got here.** Keith, 2026-12-18: "Before we get into channels,
I want to talk about whether they are truly needed, and how safe they can be.
Currently our concurrency and parallel abilities are safe. I want to lean
into 'fearless concurrency'." Then: "Write streams up". A streams-only draft
followed and was not landed. On 2026-12-22 he weighed both: "It seems like
channels may be worth the chance of deadlocks.... But having a stream
capability could be a nice safe subset."

**One form per job.** Sending the surface to review, Keith said: "I want to
make clear that I want our solution to be clear and concise; I don't want a
bunch of variations on the same thing.." The review converged on one surface,
and "What review cut" lists what it removed.

**Tests.** Approving this rewrite, Keith said: "Please pay attention to
designing tests for these. We'll need tests that nest all the concurrency
forms we have; and we'll need to test a wide range of program types; as well
as ensuring that our deadlocks are properly reported. Reminder that we we
don't want to create a ton of new e2e programs; we can create several which
test a number of different things -- mostly we want to avoid lots of extra
compilation." "Tests" answers this.

**Typed headers.** Reading the draft, Keith said: "Just noting that
"Sender" is pretty vague. It would be nice to have the type on the channel
for readability. I think that could simplify inferrence as well." He chose
the header `paths: Channel[Path](0)` and the end types `ChannelSender[t]` and
`ChannelReceiver[t]`. A channel's type is written once, in its header, and
nothing about it is inferred.

**The buffered round trip's gap** is accepted (Keith, 2026-12-18: "Accept the
gap"). Spike K measured a buffered round trip at 8.9 to 10.4× its C baseline.
Channel state lives in runtime C ("The C runtime"), so no Blorp transition is
on a send's path.

## The case

### What each block keeps

| Property | Today, after landing 8 | `stream` block | `channel` block |
| --- | --- | --- | --- |
| No data races | value semantics | value semantics; elements are `Sendable` | the same |
| No orphaned tasks | every block joins its tasks | the same | the same |
| No deadlocks | by construction; 5k's console stall aside | by construction ("Why a stream block cannot deadlock") | found exactly at run time; the block gives `Err(Deadlock)`, naming the stuck tasks |
| Assignment copies | always | always: an end is lent, never stored, returned or sent | the same |
| Cleanup | automatic | a channel ends when its writer line finishes; nothing closes | the same |
| Wiring | none | each line reads only channels written above it | free: feedback, request and reply, rings |

### Three Go failures, and what each block does with them

| Failure | `stream` block | `channel` block |
| --- | --- | --- |
| a forgotten close: the reader waits forever | cannot be written: there is no `close`, and a channel ends when its writer line finishes | the same |
| a reader that stops early: the writer parks forever on a full buffer | the writer line is cancelled at its next wait | the writer's sends give `False` |
| a cycle: two tasks each wait to send to the other | refused at compile time (rule S1) | allowed; if it knots, the block gives `Err(Deadlock)` |

### What waits on landing 6

1. **Event loops** (`TUI_PLAN.md`, TU-F; `LIBRARY_DOMAINS_PLAN.md`, LD4):
   worked example 3.
2. **Streaming with backpressure, and worker pools:** examples 1 and 2.
3. **Work queues that feed themselves, and request and reply:** example 4.
4. **State shared across `serve`'s handlers** (`NETWORKING_PLAN.md`, "No state
   across requests"): not covered ("Not in landing 6").

## The surface

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender
    files/read: read_text
    list: repeat
    path: Path


func offer_all(files: List[Path], paths: ChannelSender[Path]) -> Void:
    for file in files:
        if paths.send(file).not():
            break                                  -- every reader has finished
    void


func count_lines(paths: ChannelReceiver[Path], counts: ChannelSender[Int]) -> Void:
    for file in paths:                             -- ends once offer_all's line has finished
        count = match file.read_text():
            Ok(text): text.lines().length()
            Err(_): 0
        if counts.send(count).not():
            break
    void


func count_all(workers: Int, paths: ChannelReceiver[Path], counts: ChannelSender[Int]) -> Void:
    repeat(0, workers).concurrently(workers).each(func(_: Int) -> Void: count_lines(paths, counts))


func sum_all(counts: ChannelReceiver[Int]) -> Int:
    var total = 0
    for count in counts:
        total = total + count
    total


func total_lines(files: List[Path], workers: Int) -> Int:
    stream paths: Channel[Path](0), counts: Channel[Int](16):
        offer_all(files, paths.sender)
        count_all(workers, paths, counts.sender)   -- its workers share counts.sender
        total = sum_all(counts)
    total
```

### The ends

| Form | Value | Behaviour |
| --- | --- | --- |
| `out.send(value)` | `Bool` | waits while the buffer is full; `True` once the value is buffered or handed to a reader; `False` once every reader line has finished, the channel has ended, or this task is cancelled |
| `values.receive()` | `Option[t]` | waits while the buffer is empty; `None` once the channel has ended and its buffer is drained, or this task is cancelled |
| `for item in values:` | a loop | receives until `None` |
| a `first:` branch that is one `send` or `receive`, alone or as a variant's only payload | a commit | commits only if it wins: a losing receive takes nothing, and a losing send delivers nothing |

### A block

- **The header declares the channels,** each `name: Channel[t](capacity)`:
  its name, the type of value it carries and how many values it holds.
  `Channel[t]` names a channel only here; functions take its ends. A
  capacity is an `Int` evaluated in the scope around the block before any
  line starts. `0` hands each value straight to a reader, and a negative
  capacity is `0`.
- **In the block, `name` is the channel's `ChannelReceiver`,** and
  `name.sender` is its `ChannelSender`. `.sender` resolves only on a channel
  name of the block that declares it, never on a parameter or another
  `ChannelReceiver`.
- **Every line is a task,** as in `concurrent:`. The one line that mentions
  `name.sender` is the channel's **writer line**. A line that mentions `name`
  is one of its **reader lines**.
- **A channel ends when its writer line finishes,** with every task that line
  started. No end outlives its block.
- **The ends are lent,** as a resource is. A line passes them to the calls
  it makes, and a closure that captures one is scoped, so it may go to a
  library function's `scoped` callback, as `fold_lines`' is. Unlike a
  resource, an end may also be captured by the tasks a line starts, including
  `concurrently`'s callbacks. An end is never stored, returned or sent.
- **A task reaches at most one sender,** counting the senders its callbacks
  capture. To send two kinds of value, send one channel of a union.
- **A module that writes a block imports `Channel` from `channel`,** as one
  that writes `first:` imports `First` from `first`.

### The `stream` block: a statement that cannot deadlock

- **A line reads only channels written above it.** So the wiring runs one
  way, top to bottom, and no two lines wait on each other.
- **When every reader line of a channel has finished,** its writer line is
  cancelled. Every wait a cancel ends, a sleep, a send, a receive or a
  cancellable read, ends at once; a regular-file read runs to its end, as
  the README's cancellation table says.
- **A writer line binds nothing,** since a cancel would lose the value. A
  writer that can fail sends its failure as an element, as in
  `ChannelSender[Result[String, ReadError]]`.
- **The other lines' bindings join the scope after the block,** as a
  `concurrent:` block's do.

### The `channel` block: an expression that reports a deadlock

```blorp
func crawl(start: Url, workers: Int) -> Result[List[Page], Deadlock]:
    channel work: Channel[Url](16), found: Channel[Found](16):
        repeat(0, workers).concurrently(workers).each(func(_: Int) -> Void: fetch_all(work, found.sender))
        dispatch(start, found, work.sender)        -- dedupes links and gives the pages
```

- **Any line may read any channel of the block,** its own included.
- **When every reader line of a channel has finished,** its sends give
  `False`. Nothing is cancelled.
- **Its value is given once every line has finished:** `Ok` of the last
  line's value, or `Err(deadlock)` if the runtime found a deadlock in the
  block. No line's binding leaves the block.
- **When stuck tasks that only each other could wake all wait to receive,
  the work is done.** No value can arrive, so the channels they wait on end,
  their receives give `None`, and the lines carry on. This is how the crawl
  stops: no counter, no close.
- **When such a group has a task waiting to send, it is a deadlock.** The
  runtime cancels the innermost channel block that encloses every channel
  the group waits on, and that block gives `Err(deadlock)`. A `Deadlock` is
  `Stringable`, and its text names each stuck wait:

```text
deadlock in the channel block at ring.brp:14:5
  ring.brp:6:12 in relay: a task waits to send on left, which is full
  ring.brp:6:12 in relay: a task waits to send on right, which is full
```

### Polling

A loop that must not wait races a receive against a zero deadline:

```blorp
next = first:
    timeout(milliseconds(0))
    snapshots.receive()          -- Finished(Some(s)); Finished(None) once ended; Timeout if nothing is ready
```

A `first:` tries its commits before it arms its deadline, so a ready value
always beats a zero deadline, on any number of carriers. A deadline needs
`Clock`, as every `first:` deadline does.

### What a user can rely on

The README's "Streams and channels" section states these.
- **Order:** one sender's values arrive in the order sent. Several senders'
  values interleave, so a pool's results come in completion order.
- **`True` means accepted, not read.** Values buffered when every reader has
  finished, or at a cancel, are dropped.
- **Readers compete:** each value goes to one reader. There is no broadcast.
- **An ended channel's `receive` gives `None` at once,** so it wins every
  `first:` it is in. A loop over several sources merges them into one channel
  of a union (worked example 3).
- **A stage takes its input's `ChannelReceiver` and its output's
  `ChannelSender`,** and the block wires the stages.
- **A pure loop between two sends is not interrupted.** A cancelled writer
  stops at its next send or wait, since Blorp's cancel is cooperative and has
  no `return`.

## The rules

Each rule lives in the type model or the check IR, in the phase named. Its
messages extend today's wording where a rule extends one. Every message is
tested with its help and span ("Tests").

### For both blocks

**R1. Elements are `Sendable`.** An element type holds no function, at any
depth. Ends and resources are lent, and a lent type cannot be a type
argument, so `Sendable` rules out only callables, and with them the
permissions a callable carries across tasks outside the permission analysis.
Check derives it from a type's fields, as automatic equality is derived.

| Program | Message / help |
| --- | --- |
| `func relay(values: ChannelReceiver[t], out: ChannelSender[t]) -> Void`, `t` unbounded | `ChannelReceiver[t] requires t: Sendable` / `add Sendable to t's bounds, importing it: channel: Sendable` |
| `jobs: Channel[Job](4)` in a header, where `Job` holds `run: () -> Int` | `Job is not Sendable: Job.run is a function` / `a Sendable type holds no function; send the data the function needs, and call it where the value is received` |
| `implements Sendable for Job` | `Sendable is derived from a type's fields, so it cannot be implemented` / `remove this implementation; a type is Sendable when it holds no function` |

**R2. Ends are lent.** A `ChannelSender` or `ChannelReceiver` is lent as a
declared resource is, through the same classification (`LentType`, "Check"),
so it gets the resource rules and their wording:
- it may be a whole parameter or argument of an impure function or callable;
- it is never a result, a field or other aggregate part, a `var`, a
  constant or a type argument;
- a closure that captures one is scoped, so it may be passed to a `scoped`
  parameter, as example 2's callbacks are, and never to an unscoped one.

Unlike a resource, an end may be captured by a `concurrent:` task, a
`first:` branch and a `concurrently` callback, since each joins before the
call that lent the end returns.

| Program | Message / help |
| --- | --- |
| `func keep(out: ChannelSender[String]) -> ChannelSender[String]: out` | `the channel end ChannelSender[String] cannot be returned` / `send on it inside the call, and pass it to the functions that send` |
| `record Holder { out: ChannelSender[String] }`, a `var`, a constant | `the channel end ChannelSender[String] cannot be stored` / `pass the sender to the functions that send on it` |
| `ChannelReceiver[ChannelSender[Int]]`, `List[ChannelReceiver[Int]]` | `the channel end ChannelSender[Int] cannot be a type argument` / `pass the end itself to the function that uses it` |
| `pure func fill(out: ChannelSender[Int]) -> Void` | `pure functions cannot take the channel end ChannelSender[Int]` / `remove pure from the function: sending is impure` |
| `simulate(0, func() -> Void: fill(out))`; a `serve` handler that captures an end | `this body captures out, a sender, but simulate may keep the body past this call or run it on another fiber` / `send before or after the call, and pass the body plain values` (today's kept-capture message, with a new captured kind) |

**R3. One writer line per channel.** Every `name.sender` sits in one line.

| Program | Message / help |
| --- | --- |
| `paths.sender` in two lines | `paths.sender is used by two lines of this block` / `a channel has one writer line: send from one line, and start the tasks that share the sender from that line` |
| no line uses `lines.sender` | `lines has no writer: no line of this block uses lines.sender` / `pass lines.sender to the line that sends, or remove lines` |
| no line reads `lines` | `lines is never read: no line of this block reads it` / `read lines in a line of the block, or remove it` |
| `offer_all(files, paths)`, the receiver where a sender is wanted | today's mismatch, `expected ChannelSender[Path], found ChannelReceiver[Path]` / `paths is the reading end; the writing end is paths.sender` |
| `lines.close()` | today's unknown function / `a channel ends when its writer line finishes, so nothing closes it` |

**R4. One sender per task.** A task reaches at most one sender of the channels
declared outside it, counting the senders its callbacks and nested tasks
capture. A line may share its sender with the tasks it starts, and a block
nested in a line counts only the outer senders it uses, so a chain of nested
blocks, each writing its own channel, is allowed. This is what keeps a stream
block free of the artificial deadlock of bounded Kahn networks ("A task that
writes two channels").

| Program | Message / help |
| --- | --- |
| `merge(left, right, counts.sender, errors.sender)` in one line | `this task can reach two senders, counts.sender and errors.sender` / `a task sends on one channel; send one channel of a union, as ChannelSender[Event]` |

**R5. `.sender` names a channel of its own block.**

| Program | Message / help |
| --- | --- |
| `func feed(paths: ChannelReceiver[Path]) -> Void: offer_all(files, paths.sender)` | `.sender names the writing end of a block's channel, and paths is a parameter` / `pass the ChannelSender itself: the block's writer line passes paths.sender` |

**R6. The header declares each channel's type and capacity,** as
`name: Channel[t](capacity)`. The capacity is evaluated before the block
starts any line, in the scope around the block, so it cannot read a channel.
Every use of a channel is checked against its declared type, so a wrong use
gets today's mismatch message at that use. `Channel` is resolved as any type
is, so a module that writes a block imports it.

| Program | Message / help |
| --- | --- |
| `stream lines(64):` | `a channel in a stream block's header names the type it carries` (or `a channel block's`) / `write lines: Channel[String](64)` (the parser) |
| `stream lines: Channel[String]:` | `a channel in a stream block's header needs a capacity` (or `a channel block's`) / `give one, as lines: Channel[String](64), or (0) for each send to wait for a receive` (the parser) |
| a header in a module that does not import `Channel` | 6b's `unknown type Channel` / `Channel is in the standard library; import it: channel: Channel` |
| `count_all(workers, paths, lines.sender)` where `lines: Channel[String]` and a `ChannelSender[Int]` is wanted | today's mismatch, `expected ChannelSender[Int], found ChannelSender[String]` |
| `stream sized: Channel[Int](lines.receive().get_or(8)), lines: Channel[Int](4):` | `lines is a channel of this block, and a capacity is evaluated before the block starts` / `use a value bound before the block as the capacity` |

**R7. `Channel[t]` names a channel only in a header.** A channel stays in its
block, so nothing else may have its type.

| Program | Message / help |
| --- | --- |
| `func drain(lines: Channel[String]) -> Void` | `Channel[String] declares a channel in a block's header, so it cannot be a parameter's type` / `take ChannelReceiver[String] to read from it, or ChannelSender[String] to send on it` |

**R8. A block's names end with it.** A channel's name is visible only in its
block's lines, and does not join the scope after the block.

| Program | Message / help |
| --- | --- |
| `total = sum_all(counts)` after the block that declares `counts` | `counts is a channel of the stream block above, so it ends with the block` / `read it in a line of the block` |

**R9. Neither block may stand in a pure function,** since its lines send.

| Program | Message / help |
| --- | --- |
| a `stream` block in a `pure func` | `a stream block's lines send, so a pure function cannot hold one` / `remove pure from the function` |


### For the `stream` block

**S1. A line reads only channels written above it.** A channel's reader
lines come after its writer line, and the writer line cannot read it.

| Program | Message / help |
| --- | --- |
| `total = sum_all(counts)` above `count_all(workers, paths, counts.sender)`: out of order, no cycle | `this line reads counts, whose writer line is below it` / `in a stream block a line reads only channels written above it; move this line below counts's writer` |
| `relay(right, left.sender)` above `relay(left, right.sender)`: a cycle | `this line reads right, whose writer line is below it` / `these lines read each other's channels, so they can wait on each other; a channel block allows that, and gives Err(Deadlock) if they do` |
| `echo(lines, lines.sender)` | `this line writes lines, so it cannot read it` / `read lines in a line below this one` |

A stream line, like a `concurrent:` task, has no value, so a last line that
is an expression must be `Void`: `this stream block's line gives a value that
is unused` / `bind it, as total = sum_all(counts)`. A user used to the channel
block's last line meets this first.

**S2. The last reader cancels the writer.** When every reader line of a
channel has finished, its writer line is cancelled, with every task under
it. A reader line finishes when it returns, not when it leaves a loop, so a
line that stops reading and then works for a long time keeps its writer
parked until it returns. The README shows the restructure: read in a
function that returns what the work needs, and do the work in a later line
or after the block.

**S3. A writer line binds nothing.**

| Program | Message / help |
| --- | --- |
| `sent = offer_all(files, paths.sender)` | `this line writes paths, so it binds no value: a cancel would lose it` / `send what it computes, or bind it in a line that writes nothing` |

**S4. A stream block is a statement.**

| Program | Message / help |
| --- | --- |
| `total = stream counts: Channel[Int](4): ...` | `a stream block has no value` / `bind values in its lines: a line that writes nothing may bind, and the binding joins the scope after the block` |

### For the `channel` block

**C1. A channel block is an expression,** standing where `first:` may: as a
binding's whole value or a body's last expression. Its type is
`Result[t, Deadlock]`, with `t` the last line's type, or `Void` when the last
line is not an expression. Its value is given once every line has finished.

| Program | Message / help |
| --- | --- |
| `pages` read after the block, bound by a line that is not the last | `pages is bound by a line of this channel block, which gives only its last line's value` / `make that value the block's last line` |
| a channel block as a statement, an argument or a `Void` function's tail | `first:`'s messages for the same places, worded for the channel block (`render.brp`'s race-position messages) |

**C2. Abandonment refuses sends.** When every reader line of a channel has
finished, its sends give `False`. The writer is not cancelled, since in a
channel block it may still be reading for another line.

**C3. The natural end.** A **knot** is a group of parked tasks whose waits
only the group's own members could end, and which holds no smaller such group
("The deadlock detector": a bottom component of the stuck set). When a knot
only waits to receive or to join, no value can arrive on the channels it
waits on. Those channels end: their receives give `None`, and a later send on
one gives `False`.

**C4. A deadlock is found exactly.** A knot with a task that waits to send is
a deadlock. The runtime evaluates whenever a task of the block parks or
finishes, so a block that can deadlock gives `Err` on every schedule, a
block that cannot gives `Ok`, and no report names a task that something
could still wake. A task that waits on a knot without being in it is
neither: it moves, or is evaluated again, once the knot is resolved.

Two things are not the same on every schedule (6i1's model check):
- **Which knot a report names, when one block holds two independent
  knots.** It names the one that formed first, since that knot's cancel
  stops the other from forming.
- **A knot completed by tasks whose cancel is decided but not yet marked.**
  It is reported, to a block whose value reaches only code that is already
  cancelled: a `first:` with a zero deadline whose branch deadlocks in its
  own channel block and prints the result prints it on some schedules. A
  losing branch can already observe whether its cancel has been marked, so
  this adds no new kind of difference.

**C5. The innermost block is cancelled.** On a deadlock, the runtime cancels
the innermost channel block enclosing every channel the knot waits on.
Its cancelled waits return at once, its lines finish, and it gives
`Err(deadlock)`. An enclosing block carries on and sees that value.

**C6. A channel block that cannot deadlock is a stream block.** Its wiring is
a graph from each channel's writer line to its reader lines. When that graph
has no cycle, a line reading its own channel counting as one, and its last
line writes no channel, the block is refused, whatever order its lines are
in, so each job has one form and no caller handles an `Err` that cannot
happen. A block whose last line writes is accepted: its value is a writer's,
which a stream block cannot give (S3), since only a channel block never
cancels its writers. Such a block cannot deadlock:
"Why a stream block cannot deadlock" holds over the graph's order, and with
C2 in place of S2 a send to finished readers returns `False`.

| Program | Message / help |
| --- | --- |
| a `channel` block whose wiring has no cycle, and whose last line writes no channel | `this channel block cannot deadlock: no line waits, through its channels, on itself` / `write stream in place of channel, with each line below the writers of the channels it reads, and bind the last line's value, as total = sum_all(counts); a writer line then binds nothing, and is cancelled once its readers finish` |

## Why a stream block cannot deadlock

### Setting

Every task is a line of a block: a `stream`, `channel`, `concurrent:` or
`first:` block, or the program's root. A line is a task with everything it
starts, including `concurrently`'s callbacks and `serve`'s handlers. A line
can wait:
- to receive from a channel of an enclosing block, written above it (S1);
- to send on a sender lent to it: its own block's, or an enclosing block's
  that its line holds (R2, R4);
- for a block or `first:` it started, or for `concurrently`'s workers (a
  join): `concurrently` runs at most its limit of workers, each claiming the
  next item, so no task waits for a place;
- for a timer, I/O or the console, which only add progress.

A cancelled task's waits return at once, so cancellation only adds progress.

**Exclusive queues.** A channel never has a parked sender and a parked
receiver at once: a send hands its value to a parked receiver, a receive
takes from the buffer or a parked sender, and a race tries every commit
before it registers any. So a parked receiver means the channel is empty, and
a parked sender means it is full.

**A block's interface.** For a block B, its inputs are the channels B's lines
may read that B does not declare, and its outputs are the senders lent into
B.

### The claim, and its proof

**Claim.** If every unfinished task under a stream block B waits on a
channel, a join or a race without a deadline, then some task under B waits on
B's interface.

**Proof, by induction on nesting.** Assume the claim for the blocks inside
B's lines, and suppose no task under B waits on B's interface.
1. Every unfinished line of B has a task waiting on a channel B declares.
   Joins point at unfinished tasks under the same line, and a line's own
   stream blocks wait, by the hypothesis, on their interface, which is made
   of B's interface and B's channels. A line's own channel block either
   waits on its interface in the same way or is resolved by C3 to C5: its
   natural end or its cancel lets it finish.
2. Let Lk be the last unfinished line. It does not wait to send on a channel
   it writes: that channel's readers are later lines (S1), all finished, so
   Lk's line has been cancelled (S2) and its sends return. So Lk waits to
   receive on a channel written by an earlier line Lj.
3. That channel is empty and has not ended, so Lj is unfinished, and it has a
   task waiting on a channel of B. That task is not sending on the channel
   Lk waits on, which has a parked receiver, so is empty (exclusive queues),
   nor on another channel, since its tasks reach one sender (R4). So it
   receives on a channel written by a line before Lj.
4. Step 3 repeats along ever earlier lines of B, which is impossible.

**Conclusion.** A program whose channel waits are all in stream blocks never
sticks on them. A `first:` block declares no channel, so it is stuck only
when a branch waits on its interface. A deadline always fires.

The proof needs each rule: R2 and R4 for the interface, R8 so every reader
is a line of its block, S1 for the descending chain, S2 so the last line
never waits on its own readers, and the end on the writer line's finish in
step 3.

### A task that writes two channels

Bounded Kahn process networks deadlock artificially when one process writes
two channels whose paths meet at a reader that reads them in an order the
writer does not keep (T. M. Parks, *Bounded Scheduling of Process Networks*,
1995). R4 rules it out: no task reaches two senders. The review's extended
spike shows the rule is needed: with one line owning two senders, 27
programs of two tasks and two channels give 3 deadlocks ("Evidence").

## The deadlock detector

### What it decides

A channel block's tasks are its lines and every task under them: nested
blocks' tasks, `first:` branches and `concurrently`'s workers. Nested
channel blocks, and every block inside them, share their outermost channel
block's **region**: one lock and one set of records.

A task of a region is **parked** while it waits on:
- a channel of the region, to send or receive;
- a race with no deadline: its commits, and a join on its work branches;
- a join on a block it started, or on `concurrently`'s workers.

Every other wait, a timer, I/O, the console, a blocking job, a race with a
deadline or a channel outside the region, counts as moving: it ends without
the region's help, or by the stream argument above.

**Who can end a wait:**
- a receive on channel c: any unfinished task under c's writer line, which
  may send or finish and so end c;
- a send on c: any unfinished task under c's reader lines, which may receive
  or finish and so abandon c;
- a join: the block's unfinished tasks;
- a race: whoever can end any of its waits.

**The stuck set** K is the largest set of parked tasks such that everyone who
could end a member's wait is in K. The runtime finds it as the complement of
a least fixed point: start from the unfinished tasks that are not parked,
and add each parked task some member of the growing set could wake.

**The runtime acts on K's bottom components,** not on K whole. K holds the
knots and also tasks that only wait on a knot; acting on K whole would make
the outcome depend on which of them parked first. In K's graph of "could be
woken by", a bottom strongly connected component is a group whose members
only its own members could wake:
- **a bottom component of receives and joins** is the natural end (C3): the
  channels its receives wait on end;
- **a bottom component with a waiting send** is a deadlock (C4): the
  innermost channel block enclosing its channels is cancelled (C5), and the
  report names that component's waits;
- **every other member of K** waits on a bottom component, and is evaluated
  again once that component has moved.

Both steps are linear in the region's tasks and their waits: the fixed point,
then Tarjan's algorithm over K, with intrusive fields of the records as their
stacks, so an evaluation allocates nothing.

**The forward exit skips the evaluation at most parks.** Let F be the parked
tasks the parker could wake, directly or through other parked tasks. If the
parker has a waker outside F, other than itself, the park completes no new
bottom component, and nothing is evaluated: a bottom component holding the
parker would hold each of its wakers, and the parker could wake each through
the component's parked members, so each would be in F. A moving waker is
never in F, so the common case costs one count per wait.
- **Why it matters:** in a ring of 1,000 relays at 4 and 8 carriers, almost
  every park finds its writer parked, and an evaluation per hop cost 12 to 33×
  the baseline. With the exit, F is the one relay or none between the parker
  and the token, and a hop costs 1.13 to 1.27× (6a). The runtime as built
  costs 1.11 to 1.54× on that ring (6i1's results).
- **Checked:** against the oracle's every record set, at every park; counting
  a waker in F as outside it gives 4,706,636 disagreements (6a).
- **A finish** has its own exit, argued in 6a's `RESULTS.md`; otherwise it
  evaluates.

### When it runs, and why every record is under one lock

The model checks found each condition necessary:
- **Parks and finishes.** Evaluating only when a task parks misses knots that
  a finish completes: a task waiting on a channel whose last other writer
  just returned. Every finish in a region counts, a worker's or a nested
  task's as much as a line's.
- **One consistent view.** Under M:N, a detector that reads one task's record
  a moment before the rest reports knots that do not exist. Every record is
  therefore written under the region's lock, in the same critical section
  that changes it, and the detector reads only those records.
- **Bottom components.** Acting on K whole gives two outcomes for one
  program: 443 of 5,000 random programs that obey R3, R4 and C6 changed
  outcome with the schedule, and none did under bottom components
  (`note-review/soundness/random-2.log`).

**The invariant:** a record says parked only while its wait's end condition
is unmet. Every party that starts, ends or joins a task in a region updates
the records in the critical section that does it: a task started, a
hand-over, an end, an abandonment, a task finished, a join's last task
finishing and a cancel.

**What it costs** is measured before anything else lands: 6a, "The spike".
Only tasks in a region pay. A program with no channel block emits none of
it.

### Evidence

All runs exhaustive over their tier unless random; each mode with a negative
control that must fail.

| Model | Programs | Result | Negative control |
| --- | ---: | --- | --- |
| stream rules, one writer per task (`plan-evidence/streams-spike`, mode 2) | 1,486,926 | 0 deadlocks | each relaxed rule deadlocks at 2 or 3 tasks |
| one line owning two senders (`syntax-review/soundness/streams-spike-extended`, mode 7) | 27 | 3 deadlocks | is the control: R4 is needed |
| a reader minting its input's sender (mode 8) | 45 | 1 deadlock | is the control: R5 is needed |
| stream workers in `concurrently` callbacks (`followup/pool-spike`, mode 2) | 2,811,132 | 0 deadlocks | workers that also write their input: 9 of 45 deadlock |
| channel detector, flat blocks of 2 and 3 (`channel-detector`, `flat2`, `flat3`) | 3,361,390 | exact detector: 0 false positives, 0 missed | a broken detector: 116,292 false positives caught |
| channel detector, nested blocks (`nested`) | 43,492 | 0 false positives, 0 missed | park-only evaluation misses 3,284; torn reads report 3,924 false knots |
| channel detector, random (`random`) | 12,000,000 | 0 false positives, 0 missed | — |
| the runtime's actions: natural end and cancel (`note-review/soundness/runtime_model.py`, P1 to P5) | 5 shapes, every schedule | one outcome each under bottom components, the self-cancel and every finish evaluated | acting on K whole: 2 to 8 outcomes; skipping the parker's own cancel, or evaluating line finishes only: hangs |
| the same actions, random (`random_search.py`, seed 2) | 5,000 | 0 programs whose outcome depends on the schedule | acting on K whole: 443 |
| acyclic channel blocks in any line order, C6's claim (`note-review/soundness/round2/dag_search.py`) | 3,000, 1,512 with an inner block | 0 stuck sets, `Err`s or hangs on any schedule | an outer cycle allowed: 995 of 1,000 stick |
| the runtime's records, locks and events as 6i1 builds them (`6i-runtime/review/model.py`) | 30 configurations, 131,516 states, every interleaving | six properties hold | 21 of 22 mutants fail one; without the unstarted-line rule, 21 of 30 configurations fail |

The flat and nested tiers also classify every stuck end: some all-receive
(the natural end), some with a waiting send (a deadlock). In race-free
programs with room in every buffer, every all-receive end survives and every
waiting-send end vanishes, which is why only a waiting send is a deadlock.
`channel_detector.c`'s header states the model, the detectors and the six
checks; each directory's `run.sh` reruns it.

## Worked examples

Each is complete and uses the surface as proposed, and every library call
but example 4's `web` module exists on main.

### 1. A worker pool

"The surface" is one: `offer_all` feeds the `paths` channel, `count_all`
runs a run-time number of workers that share `counts.sender`, and `sum_all`
reads the counts. When `offer_all` returns, `paths` ends, each worker's loop
ends, and `counts` ends with the last of them, so `sum_all` returns. Had
`sum_all` stopped early, `count_all`'s line and its workers would have been
cancelled (S2).

### 2. A pipeline that stops early

Read, clean and write a file too large for a `List`. A read error travels
down the channel as its last element, so the writer fails and
`with_atomic_writer` discards what it wrote. The writer stops on purpose
after `limit` lines. Its line returns, so the cleaner is cancelled (S2); the
cleaner's line returns, so the reader is cancelled; `fold_lines` stops at
the next `send` and closes the file, and the rest is never read.

```blorp
import:
    bytes: to_bytes
    channel: Channel, ChannelReceiver, ChannelSender
    files/read: ReadError, fold_lines
    files/write: WriteError, Writer, with_atomic_writer, write_all
    path: Path


-- Why a copy failed.
union CopyError:
    Unreadable(ReadError)
    Unwritable(WriteError)


-- Why reading stopped before the end of the file.
union ReadStop:
    ReadFailed(ReadError)
    NobodyReads


-- Sends each line of source, then the read error if there is one.
func read_lines(source: Path, out: ChannelSender[Result[String, ReadError]]) -> Void:
    outcome = source.fold_lines(
        0,
        func(count: Int, line: String) -> Result[Int, ReadStop]: send_line(out, count, line),
        pure func(error: ReadError) -> ReadStop: ReadFailed(error)
    )
    match outcome:
        Err(ReadFailed(error)):
            told = out.send(Err(error))
            void
        Ok(_) | Err(NobodyReads): void


func send_line(out: ChannelSender[Result[String, ReadError]], count: Int, line: String) -> Result[Int, ReadStop]:
    match out.send(Ok(line)):
        True: Ok(count + 1)
        False: Err(NobodyReads)


-- Sends each line that is not a comment, trimmed, and passes an error on.
func clean_lines(lines: ChannelReceiver[Result[String, ReadError]], out: ChannelSender[Result[String, ReadError]]) -> Void:
    for item in lines:
        listening = match item:
            Ok(line):
                cleaned = line.trim()
                match cleaned.starts_with("#"):
                    True: True
                    False: out.send(Ok(cleaned))
            Err(error): out.send(Err(error))
        if listening.not():
            break
    void


-- Writes until limit lines are written. A read error fails the copy.
func write_first(writer: Writer, lines: ChannelReceiver[Result[String, ReadError]], limit: Int) -> Result[Int, CopyError]:
    var written = 0
    var failed: Option[CopyError] = None
    for item in lines:
        match item:
            Ok(line):
                match writer.write_all("${line}\n".to_bytes()):
                    Ok(_): written = written + 1
                    Err(error): failed = Some(Unwritable(error))
            Err(error): failed = Some(Unreadable(error))
        if failed.is_some().or(written == limit):
            break
    match failed:
        Some(error): Err(error)
        None: Ok(written)


func copy_clean(source: Path, target: Path, limit: Int) -> Result[Int, CopyError]:
    stream (
        lines: Channel[Result[String, ReadError]](64),
        cleaned: Channel[Result[String, ReadError]](64)
    ):
        read_lines(source, lines.sender)
        clean_lines(lines, cleaned.sender)
        written = target.with_atomic_writer(
            func(writer: Writer) -> Result[Int, CopyError]: write_first(writer, cleaned, limit),
            pure func(error: WriteError) -> CopyError: Unwritable(error)
        )
    written
```

### 3. The TUI loop of TU-F

Keys, a frame deadline and a background task's results in one `first:`. Keys
and loaded steps merge into one channel of a union, so the loop races one
receive against its frame deadline. The key reader opens the terminal inside
its own task, since the plan's decision 6 keeps resources out of tasks
that did not open them. When the user
quits, `run` returns, `events` is abandoned, and its writer line is
cancelled: the key read and the loader's sleep end at once, and
`with_alternate_screen` restores the screen.

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender
    console/output: flush
    first: First(Finished, Timeout)
    keys: EMPTY_DECODER, Key(Character, Escape), TerminalEvent(Closed, KeyPressed), read_events
    terminal: Terminal, TerminalError, with_alternate_screen
    time: milliseconds, seconds, sleep


-- Everything the screen reacts to, merged into one channel.
union Event:
    -- The alternate screen is up, so drawing may start.
    Opened
    Input(List[TerminalEvent])
    Loaded(Int)


record View {
    shown: Bool,
    steps: Int,
    open: Bool
}


-- Background work: ten slow steps, each sent as it finishes.
func load_steps(out: ChannelSender[Event]) -> Void:
    var step = 1

    while step <= 10:
        sleep(milliseconds(300))

        delivered = out.send(Loaded(step))

        if delivered.not():
            break

        step = step + 1

    void


-- Sends Opened, then each batch of key events, until nobody reads.
func read_keys(terminal: Terminal, out: ChannelSender[Event]) -> Result[Void, String]:
    var decoder = EMPTY_DECODER
    var listening = out.send(Opened)

    while listening:
        read = terminal.read_events(decoder, seconds(60)) -- quitting cancels this wait (S2)
        decoder = read.decoder
        listening = out.send(Input(read.events))

    Ok(void)


-- The writer line: a task per source, each sending on the one sender.
func all_events(out: ChannelSender[Event]) -> Void:
    concurrent:
        screen = with_alternate_screen(
            func(terminal: Terminal) -> Result[Void, String]: read_keys(terminal, out),
            pure func(error: TerminalError) -> String: "cannot use the terminal"
        )

        load_steps(out)

    match screen:
        Ok(_): void
        Err(message): print_error(message)


pure func handled(view: View, event: Event) -> View:
    match event:
        Opened: { view | shown = True }
        Loaded(step): { view | steps = step }
        Input(events): closed(view, events)


pure func closed(view: View, events: List[TerminalEvent]) -> View:
    var updated = view

    for event in events:
        match event:
            KeyPressed(Character("q"), _) | KeyPressed(Escape, _) | Closed:
                updated = { updated | open = False }
            _:
                void

    updated


pure func drawn(view: View) -> String:
    "\u{1b}[H\u{1b}[2J${view.steps} of 10 steps. Press q to quit."


func run(events: ChannelReceiver[Event]) -> Void:
    var view: View = { shown = False, steps = 0, open = True }

    while view.open:
        if view.shown:
            print_inline(drawn(view))
            flush() -- the key reader flushes only as its read starts

        next = first:
            timeout(milliseconds(250)) -- the frame deadline
            events.receive() -- keys and steps alike

        view = match next:
            Finished(Some(event)): handled(view, event)
            Finished(None): { view | open = False }
            Timeout: view

    void


func main() -> Int:
    allow Clock, Console, Terminal:
        stream events: Channel[Event](4):
            all_events(events.sender)
            run(events)

    0
```

### 4. A crawler that feeds itself

Workers fetch pages and report their links; the dispatcher dedupes them and
hands out new work. The wiring is a cycle, `work` to the workers to `found`
to the dispatcher, so it is a channel block. The dispatcher races handing
out the next url against taking the next report, so it never waits only to
send. The crawl ends when nothing is in flight: every worker waits on
`work`, the dispatcher waits on `found`, and that all-receive set is the
natural end (C3). Both channels end, the dispatcher's receive gives `None`,
and its line gives the pages.

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender, Deadlock
    first: First(Finished, Timeout)
    list: repeat
    set: Set, from_list
    web: Page, Url, fetch, links          -- a stand-in: an HTTP client and a link parser, with a Hashable Url


-- What a worker reports for one url.
union Found:
    Fetched(Page, List[Url])
    Unreachable(Url)


-- One dispatcher turn: the frontier's head went to a worker, or a worker reported.
union Step:
    -- False: no worker reads any more.
    Handed(Bool)
    -- None: the crawl is done.
    Reported(Option[Found])


-- One worker: fetches each url it is handed and reports the page and its links.
func fetch_all(work: ChannelReceiver[Url], found: ChannelSender[Found]) -> Void:
    for url in work:
        report = match url.fetch():
            Ok(page): Fetched(page, page.links())
            Err(_): Unreachable(url)
        if found.send(report).not():
            break
    void


-- Hands out the head of the frontier, or takes the next report, whichever is ready first.
func next_step(next: Url, work: ChannelSender[Url], found: ChannelReceiver[Found]) -> Step:
    raced = first:
        Handed(work.send(next))
        Reported(found.receive())
    match raced:
        Finished(step): step
        Timeout: Reported(None)        -- no deadline: only a cancel of this task gets here


-- Keeps the frontier and the pages until the crawl is done.
func dispatch(start: Url, found: ChannelReceiver[Found], work: ChannelSender[Url]) -> List[Page]:
    var frontier = [start]
    var seen: Set[Url] = from_list([start])
    var pages: List[Page] = []
    var crawling = True
    while crawling:
        step = match frontier.get(0):
            Some(next): next_step(next, work, found)
            None: Reported(found.receive())
        match step:
            Handed(True): frontier = frontier.drop(1)
            Handed(False): crawling = False
            Reported(Some(Fetched(page, links))):
                pages = pages.append(page)
                for link in links:
                    if seen.contains(link).not():
                        seen = seen.insert(link)
                        frontier = frontier.append(link)
            Reported(Some(Unreachable(_))): void
            Reported(None): crawling = False
    pages


func crawl(start: Url, workers: Int) -> Result[List[Page], Deadlock]:
    channel work: Channel[Url](16), found: Channel[Found](16):
        repeat(0, workers).concurrently(workers).each(func(_: Int) -> Void: fetch_all(work, found.sender))
        dispatch(start, found, work.sender)
```

## Tests

### How the tests are shaped

- **Few native programs, each checking many things.** Landing 6 adds three
  e2e programs, and a PTY fixture for TU-F at 6j. Each compiles once per run
  and executes several times. Every case in a program is a function that
  prints one line and flushes it (`console/output`'s `flush`); `main` calls
  them in order. On a timeout the harness prints the stdout it captured, as
  it prints stderr today (`capture_for_timeout`), so a hang names the last
  case that finished.
- **Every run is cheap beside a compile,** so each program runs with
  `BLORP_THREADS` unset, 1, 4 and 8: the concurrency suite's three counts,
  and 8, since the region lock's races grow with carriers. Each run must
  print the same exact stdout.
- **Balanced allocations, exact where the schedule cannot change them.**
  `streams.brp` and `nesting.brp` check an exact count
  (`BalancedAllocations`). To keep it exact, every case that stops at a
  cancel or an abandonment sends `Int`s or values built before the block, no
  race arm allocates, and a ring is allocated whole when its block opens;
  cases that drain fully send managed values and check each is released
  once. `channels.brp` checks balance at any count (`BalancedAtAnyCount`),
  since the crawler's and the retry queue's collections grow in completion
  order, and so does `streams.brp`'s I/O run, whose readers stop early while
  the writers read managed lines.
- **Output never depends on scheduling.** A case prints a sum, a count, a
  sorted list or a report whose knot every schedule reaches. Where order is
  the point, the case runs inside `simulate` with several seeds and prints
  the same line for each, and one seed's exact interleaving. A claim about
  timing, such as a ready value beating a zero deadline on many carriers, is
  the runtime probe's, with an injected interleaving.
- **Rules are component tests, not programs.** Every refusal is checked by
  the check suites in process, with exact message, help and span; nothing is
  compiled to C. So the rules add no compile time to the e2e groups.
- **The runtime is tested in C,** by one probe compiled once and run in many
  modes, and the same probe under ThreadSanitizer, under `AGENTS.md`'s direct
  C exception for runtime helpers.
- **The programs grow with the sub-landings.** Each sub-landing adds its
  cases to the same files ("The landing sequence"), so no sub-landing adds a
  program after 6e2 and 6i create them. Each sub-landing lists the breaks
  that make its cases fail; a missed cancel or a missed deadlock hangs, and
  the harness's time limit catches it.

| New program | Created by | Cases from |
| --- | --- | --- |
| `fixtures/channels/streams.brp` | 6e2 | 6e2, 6f, 6g, 6h |
| `fixtures/channels/nesting.brp` | 6e2 | 6e2, 6g, 6h, 6i |
| `fixtures/channels/channels.brp` | 6i | 6i: the channel-block programs, then every deadlock case and near miss |
| the TU-F PTY fixture, in the terminal suite | 6j | 6j |

Their cases are listed in `test/test_compile/channels.test.brp`, one `test`
per program, in the platform group (`PLATFORM_SUITES`), as the concurrency
suite is, and selectable as `TARGET_E2E_SUITES=channels`. Each program's
compile ceiling is its measured allocations plus 15%, as the concurrency
suite's are. `streams.brp` runs once more with an argument that selects its
I/O cases, the file pipeline and the standard-input filter, with standard
input a FIFO held open, as `jobs.test.brp` runs
`simulate/nested_console_admission`.

### A wide range of program types

Every channel-block case names its cycle, since C6 refuses one without.

| Program type | Block | Program | What the case checks |
| --- | --- | --- | --- |
| rendezvous hand-off | stream | `streams` | capacity 0; 1,000 managed values arrive in order and are released once |
| bounded pipeline | stream | `streams` | three stages, capacity 4, 10,000 values in order |
| early stop and search | stream | `streams` | a reader takes 5 `Int`s of an endless writer; a writer asleep between sends ends at once; three stages cancel upstream in turn |
| a file pipeline | stream | `streams`, its I/O run | example 2's shape: `fold_lines` and `with_atomic_writer` callbacks that capture ends, over a file the case writes first; the reader stops early, and the writer's regular-file read finishes before the cancel ends its send |
| a standard-input filter | stream | `streams`, its I/O run | the reader stops after 5 lines, and the cancel ends the writer's read of a FIFO no one closes |
| errors as elements | stream | `streams` | a writer's `Err` arrives last and the reader reports it |
| merged sources, aggregated | stream | `streams` | two sources in one writer line's `concurrent:`; one owner line totals the events per variant |
| worker pool | stream | `streams` | 8 workers from a run-time count, in `concurrently` callbacks; the sum is exact |
| commits | stream | `streams` | a send commit against a deadline; a receive commit wrapped in a variant, `Tick(ticks.receive())` |
| polling and game loop | stream | `streams` | a zero-deadline poll loop collects every value in order and then `Finished(None)`, however many `Timeout`s it sees; under `simulate`, one seed's exact sequence; a paced loop sees every event in order |
| a chain built at run time | stream | `streams` | 50 stages by recursion, each a nested block |
| competing readers | stream | `streams` | two reader lines of one channel; every value read once |
| an empty and a negative capacity | stream | `streams` | a writer that sends nothing; `(-1)` behaves as `(0)` |
| feedback work queue | channel | `channels` | the crawler over a synthetic link graph, 8 workers, ends at the natural end; under `simulate`, seeds 1 to 5, the same pages |
| request and reply | channel | `channels` | 1,000 requests answered in order; a replier that finishes without answering gives the waiting request `None` |
| ring | channel | `channels` | a token around four relays ten times, then the natural end |
| retry queue | channel | `channels` | failed items fed back up to three times, then the natural end |
| abandonment without cancel | channel | `channels` | a worker whose reader finished keeps answering another line and counts its refused sends |
| sends after the natural end | channel | `channels` | a task woken by the end gets `False` from a later send |
| the block as a value | channel | `channels` | as a binding's value and a body's last expression; a `Void` last line |

### Every concurrency form, nested both ways

The forms today are impure and pure `concurrent:` blocks, `parallel`'s map
and filter, `concurrently`'s `each` and `map`, `first:` with work branches,
commits and deadlines, `simulate` and `serve`; landing 6 adds `stream` and
`channel`. `nesting.brp` puts each inside and around a stream line and a
channel line, and cancels through each.

| Form | A block inside it | It inside a line | A cancel through it | A deadlock through it |
| --- | --- | --- | --- | --- |
| impure `concurrent:` | a stream and a channel block in a task | tasks share the line's sender and read its channels | a stopped reader cancels a writer line's nested tasks | a channel block whose line joins a nested block |
| pure `concurrent:`, `parallel` | refused (R9), in the check suites | a reader line maps and filters each received batch | — | — |
| `concurrently` | a block per callback | `each` and `map` callbacks capture the line's ends | a stopped reader cancels a writer's workers | a deadlock counts its 4 stuck workers |
| `first:` | a block in a work branch | commits and work branches in one race; a race over an inner and an outer block's channels | a losing branch's block is cancelled; a deadline cancels a branch's channel block | a race with a send commit and a work branch, no deadline, is stuck |
| `simulate` | a block in the body, under several seeds | `simulate` in a line; a body that captures an end is refused (R2) | — | a deadlock inside `simulate` gives the same report |
| `serve` | a stream block per connection: one new case in the network suite's server fixture | — | `serve`'s shutdown cancels a handler's block | — |
| `stream` | a stream block in a stream line; 50 deep in `streams` | the same | the inner block's writer is cancelled with the outer line | — |
| `channel` | a channel block in a channel line, and in a stream line | a stream block in a channel line | an outer deadlock cancels the inner block | the inner knot is the inner block's `Err`; a knot across both is the outer's |

### Deadlocks are reported properly

`channels.brp`'s second half has a case per kind of knot and per near miss.
Each prints the `Deadlock`'s text exactly, or `ok`. No case holds two
independent knots in one block (C4), so every schedule reaches the same
knots and the text is the same at every thread count and seed.

| Case | Expected |
| --- | --- |
| two lines each send twice into a capacity-1 channel the other reads | the report names both sends |
| a line sends on a channel only it reads | the report names it, and the line, cancelled by its own park, finishes |
| a ring of three relays with full buffers | three sends |
| a knot through a join: a line waits for its nested block, whose tasks wait to send to a line that waits on the first | the join and the sends |
| a knot that a `concurrently` worker's return completes, not a line's | the report, at once |
| a race with no deadline, a send commit and a work branch, all stuck | the race's site, "to send on work, or for its branches to finish" |
| four `concurrently` workers stuck sending | one site, "4 tasks" |
| an inner channel block that knots while an outer line waits on the line holding it | the inner block's `Err`; the outer block is `Ok` |
| a knot across an inner and an outer block | the outer block's `Err`; the inner block is cancelled |
| a knot that forms after the last line has finished | `Err`, since the value waits for every line |
| a deadlock inside `simulate`, seeds 1 to 5 | the same report for each |
| a deadlock in each of three `concurrently` workers' blocks | three reports |
| a channel block that knots in a `first:` work branch under a 10-second deadline | `Err` well before the deadline |
| a knot of receives that a third line waits to send to | `ok`: the natural end ends the knot's channels, and the third line's value is then read |
| every stuck task waits to receive | `ok`: the natural end |
| a receiver waits while its writer sleeps 50 ms | `ok` |
| a receiver waits while its writer reads a file on a blocking helper | `ok` |
| stuck tasks beside a `first:` whose deadline then wakes the writer | `ok` |
| 10,000 rendezvous round trips between two lines, and a 64-worker feedback pool over 100,000 items | `ok` at every thread count: no torn view reports a knot |

A stuck race's receive commit is never in a deadlock's knot, so no case
has one: a channel has one writer line and a line reaches at most one
sender (R4), so from a receive commit only receivers and joiners can be
reached, and such a knot is the natural end. The runtime's text for a race
of several commits is the probe's to test.

The stuck-state backstop, for a stall outside every channel block, keeps its
existing case, the scheduler probe's `input_finish_simulate_console_deadlock`
mode, whose expected stderr becomes the report ("Finding a stuck state").
(`simulate/nested_console_admission` is the stall avoided: it succeeds.)

### The component suites

In process, with no C compiled:
- **check:** `stream_blocks.test.brp` and `channel_blocks.test.brp` in
  `test/test_common/test_analysis/test_check/`: every message of "The rules",
  with its help and span, and what each rule accepts: a header's type
  checked against every use, a qualified `channel.Channel`, capture by
  `concurrently`'s callbacks, a closure that
  captures an end passed to a `scoped` parameter, a line sharing its sender
  with nested tasks, nesting of each block in the other, and C6 over a
  cycle written in either order, a self-loop, an acyclic block written out
  of order, and an acyclic block whose last line writes, which it accepts.
- **the `Sendable` derivation:** through a private variant, a phantom
  parameter, a recursive union, `Dict`, `Option`, tuples and `List`, and a
  user's own `Sendable` type in a module that does not import `channel`.
- **parse, format and the language server:** the contextual keywords
  (`stream = 5` and `stream(5)` stay a binding and a call), the header with
  its missing-type and missing-capacity messages, the formatter's wrapped
  header, the keywords' tokens, and hover on a channel's name showing its
  declared type.

### The runtime probe

`channel_probe.brp` and `channel_suite.test.brp` in
`test/test_common/test_codegen/test_runtime/`, each mode a `test`, and
`channel_tsan.test.brp`, the same probe under ThreadSanitizer at 2 to 8
carriers:
- **queues:** first in, first out; a rendezvous; a full buffer parks its
  sender; the end waking receivers after the drain; abandonment waking
  senders with `False` and dropping buffered values under the strict leak
  check; the end and abandonment re-reading a queue's head after each wake;
- **cancel:** a stream writer asleep, and the tasks under it; a cancelled
  task's send and receive yield once and take nothing;
- **races:** a losing receive takes nothing and a losing send delivers
  nothing; with a value made ready before the race starts, by an injected
  stall, a ready commit beats a zero deadline 10,000 times on 8 carriers; a
  race opened in a cancelled task registers nothing; a race over two blocks
  whose addresses map to one lock shard takes it once;
- **the detector, against an oracle:** every region record set up to three
  tasks and three channels, with each wait kind, compared with knots found
  by trying every subset (the smallest nonempty sets closed under "could be
  woken by"), and with the block each knot cancels;
- **the detector's events:** the model check's first park-only miss, which
  only a finish completes; a knot that a worker's finish completes; a knot
  that a park completes, whose parker cancels itself;
- **the report:** sites sorted by position, grouped with their task counts;
- **under ThreadSanitizer:** a rendezvous storm, parks and finishes racing
  in one region, races over nested blocks' channels against the cancel walk,
  and 100,000 park and wake cycles with the detector evaluating, none of
  which may report a knot.

## Keith's decisions

Keith, 2026-12-22: "B1, E1, land it". The options he did not choose stay
below, so the reasons are kept.

### B. Where `Channel`, `ChannelSender`, `ChannelReceiver`, `Deadlock` and `Sendable` live

The blocks are syntax, but a header names `Channel`, and a function that
takes an end names its type.

**B1. A module, `channel.brp`, imported explicitly (chosen):**
`import: channel: Channel, ChannelReceiver, ChannelSender`.
- **As `first:` does:** a module that writes `first:` imports `First` from
  `first`, and one that writes a block imports `Channel` (R6).
- **No prelude cost and no rotation,** since `src` never imports it, and no
  name is reserved: a user module that does not import `channel` may declare
  its own `Sendable`.
- **Its cost:** an import per program that names an end; 6b's hint names it
  when a program forgets it.

**B2, not chosen. In `_base`, with a prelude row,** as `concurrently` is:
no import, but every program pays the prelude's reading of the row (about
2.5% of a small program's compile instructions, `PARALLEL_LIST_PLAN.md`), the
new types need a seed rotation, and `Channel`, `ChannelSender`, `ChannelReceiver`, `Deadlock`
and `Sendable` become reserved; no fixture or library module declares them
today. 6b is then not needed for these types.

### E. Whether `simulate` changes

`FIBERS_PLAN.md`'s decision 2, which Keith accepted on 2026-12-01, gives
`simulate` the type `Result[t, Deadlock]` with landing 6. This design makes
deadlocks values of the channel block that has them, so the question is
whether `simulate` still needs one.

**E1. Keep `simulate(seed, body) -> t` (chosen),** withdrawing decision 2
(`FIBERS_PLAN.md` records it). An end cannot cross into or out of `simulate`: it is lent, so a body that
captures one is refused (R2), and none can be returned. A stream block cannot
deadlock, and a channel block inside the body gives its own `Err`. What is
left is 5k's console stall, which stops the program with its report ("Finding
a stuck state"). No caller changes, and `first.brp` never imports `channel`.

**E2, not chosen. Keep decision 2:** `simulate[t: Sendable](seed, body) -> Result[t,
Deadlock]`, for the console stall alone. About 38 call sites in 18 files
change, and `first.brp` imports `Sendable`, so every program that writes
`first:` runs the derivation. About 220 production and 380 test lines.

## What review cut

One line each, so no variant returns:
- **a header form whose writer declares `sends T`,** with an implicit
  `send` and an `as` binding: a second form for the same job;
- **one keyword whose type the checker decides:** two keywords say which
  guarantee a block gives;
- **a `for … in stream` shorthand:** a second way to write a block;
- **naming both ends:** `name.sender` is enough;
- **`take_ready`:** polling is a `first:` with a zero deadline;
- **a detector that follows chains of single waiters:** it missed knots the
  exact detector finds;
- **`produce`, `Stream` and `Sink`,** the streams-only draft's surface;
- **a `report` function on `Deadlock`:** it is `Stringable`, as other
  library errors are;
- **a wait for a place under `concurrently`'s limit:** workers claim items,
  so no task waits for one;
- **a channel's type inferred from its uses,** and the names `Sender` and
  `Receiver`: the header names the type (Keith).

## The design, by phase

### Syntax

```ebnf
(* `stream` and `channel` head a block only outside a control header, and only
   before a name and ":", or before "(", a name and ":". So `stream = 5`,
   `stream: Int = 5`, `stream (5)`, `stream.next()` and `if channel:` read as
   before. To report a header's mistakes the parser also takes a reserved word
   as the name, a name followed by "(", "," or "=", and the word followed by
   ":" and a line end; none of these parses today. Each line of either block is
   a task, read as a concurrent_block's lines are, so `?=`, and `break` or
   `continue` outside a loop the line holds, are refused. A stream_block is a
   statement, refused in value position (S4); its last line is a task like the
   others. A channel_block stands where a first_block does and gives its last
   line's value as Result[t, Deadlock]. Check verifies each type resolves to
   Channel[t] (R6). *)
stream_block   = "stream" required_spaces channel_header spaces ":" NEWLINE INDENT block DEDENT ;
channel_block  = "channel" required_spaces channel_header spaces ":" NEWLINE INDENT block DEDENT ;
channel_header = channel_list | "(" spaces channel_list trailing_comma spaces ")" ;
channel_list   = channel_decl { spaces "," spaces channel_decl } ;
channel_decl   = value_name spaces ":" spaces type_annotation spaces "(" spaces expression spaces ")" ;
statement      = binding | tuple_binding | while_loop | for_loop | concurrent_block | stream_block
               | assert_statement | "break" NEWLINE | "continue" NEWLINE | expression NEWLINE ;
control        = if_expr | match_body | lambda | permission_block | first_block | channel_block | mock_block ;
```

The lexical contracts add `stream` and `channel` to the words that stay
names in the host, and both blocks to the places the syntax recognises
them. A parser and ergonomics check of this header (2026-12-23) found no
program that parses today changing meaning, and shaped the rest of this
section.

- **The head rule.** The parser reads `stream` or `channel` as a block head,
  outside a control header, when the word is followed by a name and then
  `:`, `(`, `,` or `=`; by `(`, a name and `:`; or by `:` and a line end. A
  name is an identifier or a reserved word. Only the name with `:` and the
  parenthesized form begin a valid header; the other shapes, none of which
  parses today, exist to report mistakes, and none needs more than four
  tokens, so a wrapped header is read from its first line. So
  `name = channel or "general"` keeps today's binding error instead of
  opening a block with a channel named `or`, and `if stream:` and
  `for x in channel:` read as before, since control headers are skipped as
  `first:` skips them (`at_race_colon`). `allow (…):` and `mock (…):` are
  the precedents for the shape.
- **Each line is a task,** read with `ConcurrentTask` as `concurrent:` and
  `first:` read theirs, so `?=` and a `break` or `continue` that would leave
  the line get today's "cannot leave a concurrent task".
- **S4 is the parser's.** `consume_operand` applies the head rule and
  refuses a stream block in value position with S4's message, as it refuses
  `detach` and `select:`; check never sees the block there.
- **The formatter** uses `emit_mock_block`'s rule. A header stays on one line
  when it fits within the width at its position and holds no comment;
  otherwise it prints `stream (`, one channel per line one level in, a comma
  after each but the last, and `):` at the statement's indentation, one
  channel included. A name and its type never break; the capacity breaks as
  a call's one argument; a comment inside a channel gets the existing
  header-comment refusal. A one-channel parenthesized header that fits is
  printed bare, and a trailing comma is dropped:

```blorp
    stream (
        lines: Channel[Result[String, ReadError]](64), -- raw lines
        cleaned: Channel[Result[String, ReadError]](64),
        counts: Channel[Int](16)
    ):
```

- **The language server** colours both keywords, and `concurrent`, which
  `syntax_tokens.brp` leaves uncoloured today, and walks each capacity and
  body. `name.sender` is coloured as a member through its own referent,
  since it has no field:

```blorp
-- `name.sender`: the writing end of the channel the enclosing block declares as `name`.
ChannelSenderReferent(ScopedBindingId)
```

  A misnamed channel gets the name check's wording through a
  `DeclaredChannel` role whose noun is "channel". After `stream ` or
  `channel ` completion offers nothing, as after `var`; after `paths.` it
  offers `sender` when `paths` is a channel of an enclosing block, by
  binding identity (R5), and after `paths.sender.`, `send`. Hover for
  locals, a channel's declared type among them, is a change of its own.
- **The header's messages.** Each help quotes the name, type and capacity
  the user wrote, and fills only what is missing with the example values. A
  channel block's say "a channel block's".

| Program | Phase | Message / help |
| --- | --- | --- |
| `stream paths = Channel[Path](0):` | parse, at `=` | `a stream block's header declares each channel with ':', not '='` / `write ':' in place of '=', as paths: Channel[Path](0)` |
| `stream paths: Channel[Path]:`, or `(…)()` | parse, at the type | `a channel in a stream block's header needs a capacity` / `give one, as paths: Channel[Path](64), or (0) for each send to wait for a receive` |
| `stream paths: Channel(0):` | check | `Channel requires one type argument` / `write Channel[String] for a channel of Strings`, as `List`'s |
| `stream paths:`, `stream paths(64):` | parse, at the name | `a channel in a stream block's header names the type it carries` / `write paths: Channel[String](64)` |
| `stream paths: Channel[Path](0)`, the line ending | parse | `expected ':' after the channels` / `separate channels with ',' and end the header with ':'` |
| `stream paths: Channel[Path](0),:` | parse, at `,` | `an unparenthesized header does not allow a trailing comma` / `remove the trailing ',', or wrap the channels in parentheses: stream (...):` |
| `Channel[Path](capacity = 0)`, `(0, 16)` | parse | `expected ')' after the channel's capacity` / `write the capacity alone, as paths: Channel[Path](0); Blorp has no named arguments` |
| `stream paths, lines: Channel[Path](0):` | parse, at the first `,` | `each channel in a stream block's header gives its own type and capacity` / `write paths: Channel[Path](0), lines: Channel[Path](0)` |
| `stream type: Channel[Int](0):` | parse | today's reserved-keyword message; `stream first:` and `stream stream:` stay valid |
| `stream Paths: …` | parse | `a channel is written in lower_snake_case` / ``write `paths` `` |
| `stream(paths: …):` | parse, at `(` | ``expected a space between `stream` and `(` `` / ``write `stream (...):` with a space before `(` ``, as `allow`'s |
| `stream:` and a line end | parse | `a stream block declares its channels in its header` / `write stream paths: Channel[String](64):, then use paths in its lines; tasks without channels go in concurrent:` |
| `total = stream counts: …:` | parse | S4's message |
| `stream paths: Path(0):` | check | `a channel's type is Channel[t], and Path is not a Channel` / `write Channel[Path] for a channel that carries Path` |
| `paths.send(file)` | check | `expected ChannelSender[Path], found ChannelReceiver[Path]` / `paths is the reading end; send on paths.sender` |
| a body on the header's line | parse | `` `stream` blocks must be indented on the next line`` / ``put the body on an indented line under `stream ...:` ``, as `allow`'s |

### Load and namespace

- `LibraryContents` gains `channel_path`, and assembly `channel_home`, as
  `first_path` and `terminal_path`.
- `TypeHead` gains `ChannelHead`, `ChannelSenderHead` and
  `ChannelReceiverHead`. `RuntimeOperation` gains
  `ChannelCall(ChannelOperation, element)`, whose effect is
  `ImpureEffect(RuntimeScheduler)`, so it needs no permission.
- **6b's import hint.** When check finds an unknown type, the
  compile command looks through the library's modules for one that publicly
  declares it, parsing them on the error path only, and names the import:

```text
before: pool.brp:4:22: error: type does not accept a type argument
        help: apply a declared generic union or record, such as Box[Int]
after:  pool.brp:4:22: error: unknown type ChannelReceiver
        help: ChannelReceiver is in the standard library; import it: channel: ChannelReceiver
```

  The spelling serves only a diagnostic, which `blorp/AGENTS.md` principle 4
  allows, and the shell still does all reading (principle 5).

### Check

**The types.** `TypeRef` gains `ChannelSenderType(TypeRef)` and
`ChannelReceiverType(TypeRef)` beside `ListType`, with 4f's audit of every
`TypeRef`, `InferenceType` and `TypeHead` match as the model.

**Lent types.** `as_resource` (`check/resource_types.brp`) becomes the one
place that classifies a lent type:

```blorp
-- What makes a type lent: a declared resource, or an end of a channel.
union LentType:
    DeclaredResource(AggregateId)
    -- ChannelSender[t] or ChannelReceiver[t], the type itself, for its messages. Tasks, branches and
    -- concurrently's callbacks may capture one.
    ChannelEnd(TypeRef)
```

Every loan rule reads it, so a closure that captures an end is scoped, as
one that captures a resource is, and the resource messages name "the channel
end ChannelSender[String]" where they name "the resource type X" today. The
task-capture rule (`errors.TaskResource`) refuses only `DeclaredResource`,
and `CapturedKind` gains `CapturedChannelEnd`, rendered "a sender" or "a
receiver" from the type.

**A block.** Both blocks resolve to one model, distinguished by the
guarantee they give:

```blorp
-- A stream or channel block, resolved: its channels and the lines that start as its fibers.
record ChannelBlock {
    kind: ChannelBlockKind,
    -- In header order, each with its writer line and its reader lines.
    channels: List[BlockChannel],
    -- The block's lines, in order, each a fiber.
    lines: List[BlockTask]
}


union ChannelBlockKind:
    -- Readers below writers, writer lines cancelled by their last reader; no value.
    StreamKind
    -- Free wiring; the value of the last line, as Result[t, Deadlock].
    ChannelKind(TypeRef)


record BlockChannel {
    name: ScopedBindingId,
    -- The t of the header's Channel[t], resolved as any type annotation is.
    element: TypeRef,
    -- Checked in the scope around the block, evaluated before it starts a line.
    capacity: CheckedExpr,
    -- By position among the block's lines: one writer, at least one reader.
    writer: Int,
    readers: List[Int]
}
```

- **Writers and readers are positions in the block's own line list,**
  validated once where the block is built: every position is in range, each
  channel has one writer and at least one reader, and under `StreamKind`
  every reader is after its writer. They come from the lines' captures, so a
  worker inside a line's call is part of that line.
- **R4 is checked from the captures the block already computes:** each line,
  and each task and callback it starts, reaches at most one sender of a
  channel declared outside it.
- **C6** looks for a cycle in the graph from each channel's writer to its
  readers, a self-loop included, by one search from line to line through
  the channels each reads (`waits_on`); under `ChannelKind` a block without
  one is refused unless its last line writes a channel. S1's help reads the
  same pass, so it suggests a channel block only for lines that form a cycle.
- **A channel's type comes from its header,** before any line is checked:
  the annotation must resolve to `ChannelHead` (R6), and its argument must
  be `Sendable` (R1). Each line is then checked against known types, with no
  element type left to infer. `ChannelHead` resolves anywhere else only to
  be refused (R7).
- **A channel's name** is in scope in the lines only, never in a capacity,
  and leaves no binding after the block (R8). Under `StreamKind` the lines
  that write nothing bind into the enclosing scope; under `ChannelKind` no
  line does.
- **A block with channels always starts fibers,** since pure code cannot
  touch an end (R2, R9), so every channel operation runs on one.

**`concurrently`'s callbacks are tasks.** `each` and `map` take unscoped
callbacks, which is what keeps resources out of them (README, "Bounded
fan-out"). Check designates the two functions, by the `concurrent_list`
module's home and their names, resolved once to function ids as the
race-safe resource functions are, and admits a lambda passed as their
callback as it admits a `concurrent:` task's closure:
- it may capture an end, since `fiber_each` and `fiber_map` join every
  worker before they return;
- it still may not capture a resource or a scoped callable, with today's
  messages;
- a `scoped` callable parameter forwarded to `each` is refused with today's
  message, and an unscoped one could never have held an end.

This is sound while `each` and `map` do not keep their callback, which a
comment at each says. Making them builtin operations over the
`ConcurrentList`, as this plan first had it, would need no such convention,
and was sized at about 350 lines through every phase with every
`concurrently` fixture's C changed (6h).

**The `Sendable` derivation** follows automatic equality, and shares its
round loop (`derive_rounds` in `check/traits.brp`); it runs first, since an
authored `implements Equatable for [t: Sendable]Box[t]` needs its rows.
Candidates are every record and every union that is not a resource; the base
rows come from the library's builtin types, matched exhaustively: the seven
primitives, and `List[t]` and tuples of 2 to 4 elements requiring `Sendable`
of their elements; callables get none. Equality's member summaries infer
each candidate's requirements, private variants included, and a phantom
parameter gets no requirement. The result is memberless `Sendable` rows in
the implementation table, so every later proof is the ordinary bound proof.
As equality does, the derivation keeps its failures, and the path to the
function is worked out only when an error is reported:

```blorp
-- Why a type is not Sendable: the path to the function it holds.
record SendableUnavailable {
    owner: AggregateId,
    path: List[EqualityMember]
}
```

It runs only in programs that import `channel`.

**The operations** are impure library functions with builtin bodies, so they
resolve to `DeclaredTarget`s, as `cancelled` does, and a pure caller gets
today's "pure functions cannot call impure functions".

**`for` over a receiver** is a third `CheckedIteration` variant,
`ChannelReceiverIteration`, beside the list and range forms.

**Commits in `first:`.** A race's branches are all `BlockTask`s today. A
branch becomes work or a commit:

```blorp
-- Work that runs as a fiber, or one channel operation that commits only if it wins.
union RaceBranch:
    WorkBranch(BlockTask)
    CommitBranch(ChannelCommit)


record ChannelCommit {
    operation: CommitOperation,
    element: TypeRef,
    -- The variant whose only payload is the operation, if any.
    wrap: Option[VariantId],
    span: Span
}


-- Only a send carries a value, so the value lives in its variant.
union CommitOperation:
    -- The receiver; gives Option[t].
    CommitReceive(CheckedExpr)
    -- The sender and the value; gives Bool.
    CommitSend(CheckedExpr, CheckedExpr)
```

- **What a commit is:** `resolve_first` makes a branch a commit when it is a
  `send` or `receive` call, in either call syntax, or a variant constructor
  whose only payload is one. A commit's end, and a send's value, are
  evaluated before the race, in branch order, after the deadline.
- **A branch that hides a channel operation** could lose a value it took, so
  a `send`, a `receive` or a `for` over a receiver that is not the whole
  branch is refused: `values.receive() inside map(...) could lose its value
  if this branch loses` / `write the branch as Loaded(values.receive()), or
  receive before the race`, and the same for a send and a loop.
- **A block of commits alone is allowed.** The grammar's "at least one work
  branch" becomes "at least one branch".

### Specialize, own, verify and emit

- **Specialize:** `ChannelSenderType` and `ChannelReceiverType` become
  concrete; each operation becomes a runtime call naming its element instance,
  as `ListAppend` does; `ChannelBlock` and `ChannelCommit` take their concrete
  forms, and a race's branches become work or commit instances.
- **Own:** an end is a lent pointer, never counted. `send` borrows its value,
  and the channel retains its own copy when it buffers or hands one over. A
  received value is the receiver's.
- **Verify:** ends are unmanaged pointers; a race's operand count matches its
  branches.
- **Emit:** a `struct blorp_channel_type` per element instance; each channel
  in its block's runtime slots, opened with its ring before the block starts
  a line; each line's trampoline tells the runtime that the line finished;
  after the join, the channels are closed and their rings freed. Each `send`
  and `receive` passes a static site, the call's position and function, for
  the report. `receive`'s `Option` is built from the returned flag, as
  `ListGet`'s is, and `ChannelReceiverIteration` is a loop that leaves on 0.
- **A channel block** is the stream block's path with three differences:
  its open (`blorp_channel_block_open`, with its sites), its close
  (`blorp_channel_block_close`, which gives the report or `NULL`), and its
  value, `Ok` of the last line's result or `Err` of the report, with every
  other line's result released. Specialize carries the block's kind with
  its concrete `Result[t, Deadlock]`; `Deadlock` is a union of one private
  variant holding the text, which the compiler already stores as its
  payload, so `Err` holds the report string and verify checks that.
- **Sites exist only in a program with a channel block.** There every
  send, receive, race with commits, channel block and line has a static
  `blorp_site`, every block opens through the region runtime with its line
  index storage in its frame, and every channel is named. Emit takes the
  program's source text for the positions, and a function's name from its
  label, which is declared, a lambda's or derived. A program without a
  channel block passes `NULL` and lays out none of it.

```c
/* stream lines: Channel[String](64): read_all(paths, lines.sender); total = sum_scores(lines)   (names illustrative) */
blorp_channel_open(&blorp_runtime_7.channel_0,&blorp_channel_type_2,&blorp_runtime_7.block,64,&blorp_channel_name_7_0);
blorp_scope_start(&blorp_scope_7,&blorp_runtime_7.task_0,line_7_0,&blorp_runtime_7);  /* read_all, then blorp_block_line_done */
blorp_scope_start(&blorp_scope_7,&blorp_runtime_7.task_1,line_7_1,&blorp_runtime_7);  /* sum_scores, then blorp_block_line_done */
blorp_scope_wait(&blorp_scope_7);
blorp_channel_close(&blorp_runtime_7.channel_0);
```

### The C runtime

Channel state is runtime C, as Go keeps `hchan` in its runtime: the
scheduler keeps its state in one language, and the cancel walk, races and
detector read a waiter directly. A channel cannot outlive its block, so it
lives in that block's slots, with no count. The core is `CHANNEL_RUNTIME` in
`src/common/codegen/runtime/channel.brp`, emitted only by programs that use
a block; the detector is emitted only by programs with a channel block.

```c
/* What a channel needs of its element type, one per instance: emit's storage operations, NULL where t has no count. */
struct blorp_channel_type {
    size_t size;
    void (*retain)(const void *value);
    void (*release)(void *value);
};
/* In its block's slots, which outlive every line of the block: lent, so never counted. */
struct blorp_channel {
    const struct blorp_channel_type *type;
    const struct blorp_channel_lines *lines;          /* emit's static wiring: its writer line and its reader lines */
    struct blorp_block *block;                        /* its block: the lines' tasks, and the lock */
    unsigned char *ring;                              /* allocated whole at open when capacity > 0 */
    size_t head,count,capacity;
    struct blorp_channel_waiters senders,receivers;   /* first in, first out; intrusive, doubly linked */
    size_t open_readers;                              /* its reader lines still running */
    int ended;                                        /* its writer line finished, or the natural end */
};
```

**Locks.** M:N carriers landed in `29206aa56`, so every channel operation
takes a lock. Each block's channels use one lock: its region's when it is in
a channel block, else its own stream block's. Block locks are static sharded
leaf locks, keyed by the block's address, as `blorp_task_locks` are, and
join the scheduler's lock order at its level 8 ("never nest two"), with one
exception: a race's offer of its commits takes the tree lock, its own task
lock, and then the shards its commits' blocks map to, in index order, each
once. Two blocks can share a shard, so an order by nesting would not do: it
could take one lock twice, which `blorp_kernel_lock` cannot, or two shards
in opposite orders. Every other path holds at most one shard: a counterpart
that decides a race holds only its own channel's, and the cancel walk takes
none for a race.

A task that parks takes its task lock (level 7) and then the block lock, as
console admission does, since parking writes the task's wait, which the task
lock guards, and the cancel walk takes the task lock before any leaf lock. A
wake is claimed under the block lock with the fiber's wait word, and the
fiber is made ready after both locks are released. Anything that takes the
tree lock (level 6), such as S2's cancel of a writer line, runs after them.

**A send,** in outline:

```c
int blorp_channel_send(struct blorp_channel *channel,const void *value){   /* 6i adds the site its report names */
struct blorp_task *const self=blorp_task_running;          /* never NULL: lines always run as fibers */
if(blorp_task_cancelled(self)){blorp_task_yield(self);return 0;}   /* takes nothing, after yielding once, as sleep does */
blorp_block_lock(channel->block);
if(channel->ended||channel->open_readers==0){blorp_block_unlock(channel->block);return 0;}
struct blorp_channel_waiter *const receiver=blorp_channel_claim_first(&channel->receivers);
if(receiver!=NULL){blorp_channel_hand_over(channel,receiver,value);blorp_block_unlock_and_wake(channel->block,receiver);return 1;}
if(channel->count<channel->capacity){blorp_channel_buffer(channel,value);blorp_block_unlock(channel->block);return 1;}
return blorp_channel_park(channel,self,BLORP_CHANNEL_SENDER,(void *)value);  /* records the wait; in a region (6i), evaluates */
}
/* Simplified: a send that would park releases the block lock, takes the task lock and then
   the block lock, and checks again, so that the park writes self->wait under the task lock.
   6a measured taking the task lock first on every operation at 1.5x on a buffered pipeline,
   and this order at 2 to 4% slower on a rendezvous. */
```

- **A line's finish** (`blorp_block_line_done`) ends the channels it writes,
  waking every receiver, and counts down the channels it reads; a count that
  reaches zero wakes every sender with `False` and drops buffered values, and
  in a stream block cancels the writer line (S2) after the block lock is
  released. In a region, it records the finish and evaluates.
- **Every task in a region is recorded,** not only its lines: in programs
  with a channel block, `blorp_scope_add`, `blorp_scope_wait` and
  `blorp_task_finish` update the region's records when a callback, a
  `concurrent:` task or a branch starts, joins or finishes, and every finish
  evaluates. A knot that a worker's return completes is otherwise missed and
  hangs (the model's P5).
- **The cancel walk** gains `BLORP_TASK_WAIT_CHANNEL`: under the block lock it
  unlinks the waiter, in a region updating its record. The walk's switch has
  no default, so `-Wswitch` finds the case.
- **Cancelling a writer line** is `blorp_scope_cancel`'s worklist rooted at
  one task, never the running one: only a reader's finish cancels, and no
  reader runs under its writer. It runs after the block lock is released.
- **A race** (`blorp_race_offer`) tries its commits before any work branch
  starts and before its deadline is armed, in an order drawn from the
  carrier's generator, or the scheduler's seeded one under `simulate`. The
  try and the registration are one section under the tree lock, the
  opener's task lock and the race's shards, so nothing else can decide the
  race during it: a ready commit decides the race by a compare-and-swap
  that cannot fail, and with none ready the offer arms the opener's race
  wait and links a waiter per commit. After that the race is passive.
  Whoever moves its winner off undecided (a counterpart under its one
  shard, a work branch, the deadline or the cancel walk) ends that wait,
  once.
  - **Losing takes nothing,** because a counterpart wins the race's
    compare-and-swap before it copies a byte (`blorp_channel_first_live`),
    in both directions.
  - **A decided race's waiters stay queued** until the woken opener
    withdraws them, one shard at a time, in `blorp_race_park`; until then
    every scan unlinks them as stale and goes on to the next live waiter,
    so first in, first out holds among live waiters and no wake is lost.
    Unlinking them at the decision instead would have a decider take other
    shards out of order, or split one transfer over two sections.
  - **A counterpart does not cancel the race's scope,** since it holds a
    shard; the opener does when it wakes. A work branch added to a decided
    race therefore starts cancelled, and one already running runs until
    the opener's cancel, about one scheduling round.
  - **A branch's index is emit's,** passed to `blorp_race_claim`, since
    commits sit among the work branches and are not tasks. Emit writes a
    `blorp_race_commit` for each commit: its channel, the address of the
    send's value or of the receive's slot, its index and its direction.

**The detector** is `runtime/region.brp`, two sections
(`REGION_HEADER_RUNTIME`, `REGION_RUNTIME`) that only a program with a
channel block includes. Every hook in the scheduler and the channel core
sits under `#ifdef BLORP_REGION_RUNTIME`, which only the header defines.
- **A record per task,** in the task: moving, sending, receiving, joining,
  racing or finished, with the wait a parked state names. It is written
  only under the region's lock, in the critical section that changes the
  task's state. The region's lock is the block lock shard keyed by the
  region, so the lock order gains nothing: tree (6), task (7), shard (8).
  Every block of a region keeps, per line, counts of unfinished and parked
  tasks, which the exits read.
- **A line not yet started is a moving waker.** A block's opener starts its
  lines one at a time, so a line can park on a channel whose writer or
  reader line has no task yet. Each block of a region, stream blocks
  included, counts the lines it has `started`, and a line at or past that
  count can end any wait on it. Without this the model reports a knot, or
  ends channels, in a block whose remaining lines would have run.
- **An evaluation** runs at every park and every finish, over the records
  alone: the fixed point, then Tarjan's search over the stuck set, with
  intrusive fields as their stacks, so it allocates nothing. Three exits
  skip it: a parker with a moving waker, the forward exit, and a finish
  that leaves a mover behind ("The deadlock detector"). Each has its
  argument in a comment.
- **A line's channels come from an index,** not a scan. For each line the
  runtime derives, when a block of a region opens, the channels it writes
  and the channels it reads, from the block's channel table, into storage
  the opener's frame provides; it is read-only after. The table is the one
  source of the wiring. A scan of the table per activation cost 2.65× a
  stream block at 16 channels and 8 carriers.
- **A cancel takes effect when it is marked.** The cancel walk moves a
  task's record in the section that marks it, tree lock then region lock,
  so no cancelled task is ever recorded parked. Between a cancel's decision
  and its marking a doomed task is a running task and its record is true.
- **A race** is recorded only when it has no deadline, every commit is on
  the region's channels, it is undecided and its opener is not cancelled. A
  counterpart moves the record in its claim; a work branch, the deadline or
  the walk moves it before the opener's wait ends. A join on a timed race's
  scope is never recorded. A race does not span two regions: one with a
  commit outside the opener's region counts as moving.
- **A finish** is recorded on the task's own fiber, after its work returns
  and before it counts itself out of its scope.
- **A deadlock** marks the block it cancels, so later events do not report it
  again, builds the report from the knot's static sites under the lock, and
  cancels the block after releasing it, since `blorp_scope_cancel` takes the
  tree lock. A knot that a park completes holds the parker, which
  `blorp_scope_cancel` skips as the running task, so when the cancelled
  block encloses the parker, the parker cancels itself in the section where
  it finds itself in the knot: it unlinks its waiter, or moves its join's or
  race's record, and returns from the park cancelled. Otherwise a line that
  sends on a channel only it reads would park forever.
- **The cancel after unlock runs before the evaluating task counts itself
  out of its scope.** That task is always under the block it cancels, since
  a new deadlock component holds the parker or has the finisher as a waker
  of a member, so the block cannot close before the walk reaches it.
- **The natural end** marks the channels a knot's receives wait on as ended
  and wakes those receivers, in a second pass once every component of the
  evaluation is known.
- **The report** is text: `deadlock in the channel block at PATH:LINE:COLUMN`,
  then a line per site, `  PATH:LINE:COLUMN in FUNCTION: a task waits …` or
  `N tasks wait …`, sorted by position and grouped. A stuck join names the
  line of the channel block it is under, since a join has no site of its
  own in the source.
- **The interface emit writes against:** a `struct blorp_site` per send,
  receive, race, channel block and line; `blorp_channel_block_open(block,
  scope, sites, index)` and `blorp_stream_block_open(block, scope, index)`
  for the blocks of a program with a channel block; and
  `blorp_channel_block_close(block)`, which gives the report or `NULL`. The
  runtime finds a block's outer block and region from the running opener.

**Finding a stuck state.** `blorp_carrier_run` breaks an invariant today when
no fiber can run, nothing is in flight and no timer is armed. It now looks
first for a task waiting for console admission: 5k's stall, a nested
`simulate` whose body uses the console while an outer task holds admission.
That stall is reported:

```text
deadlock: every task is waiting
  a task waits for the console, which a task outside this simulate holds
help: a simulate run cannot use the console while a terminal read outside it waits to finish; use the console before or after simulate
```

Any other stuck state, channel waits included, stays a broken invariant,
whose message says the stream rules and the detector should make it
impossible. The report goes to stderr, standard output is flushed first,
with SIGPIPE ignored, since glibc's `abort()` drops what `print` left
buffered, and the program stops with `abort()`. The flush is written in
`SCHEDULER_RUNTIME` itself: `blorp_console_flush_stream` is in the console
helpers, which emit leaves out of print-only fiber programs.

### The library

```blorp
-- channel.brp: 6d brings the trait, 6e1 the ends, 6i Deadlock.
---
Channels between the lines of a stream or channel block. A channel ends when its
writer line finishes, and its sends give False once every line that reads it
has finished.
---
import:
    _base: Bool, Int, List, Option, String, Void


---
A type a channel can carry: one that holds no function, at any depth. The
compiler derives it from the type's fields.
---
trait Sendable = builtin


---
A channel, as a block's header declares it: `name: Channel[t](capacity)`. Only a
header names it; functions take its ends.
---
type Channel[t: Sendable] = builtin


---
The reading end of a block's channel: the channel's name in the block.
---
type ChannelReceiver[t: Sendable] = builtin


---
The writing end of a block's channel: `name.sender`, in the channel's writer line.
---
type ChannelSender[t: Sendable] = builtin


---
What a channel block gives when its tasks deadlock: the stuck waits, one line each.
---
union Deadlock:
    private Report(String)


---
Waits for room, then buffers `value` or hands it to a reader: True. False once
every reader has finished, the channel has ended, or this task is cancelled.
---
func send[t: Sendable](out: ChannelSender[t], value: t) -> Bool:
    builtin("channel.send", scheduler)


---
Waits for a value: Some(value), or None once the channel has ended and every
value has been read, or when this task is cancelled.
---
func receive[t: Sendable](values: ChannelReceiver[t]) -> Option[t]:
    builtin("channel.receive", scheduler)


---
The stuck waits, one line each, by source position: where, in which function, how
many tasks, and what each waits for.
---
implements Stringable for Deadlock:
    pure func to_string(value: Self) -> String:
        match value:
            Report(text): text
```

`builtin_type` gains `Channel`, `ChannelSender` and `ChannelReceiver`, and
`trait_declaration` gains `= builtin`, a trait whose implementations check
derives; each is accepted only in the channel home, as 4f's `Guarded` was.
`Deadlock` is an ordinary union with a private variant, so only the
compiler's channel block makes one, and it needed no builtin type, no
builtin operation and no seed rotation (6i2).

### New types and targets

| Name | Phase | Producer | Consumers |
| --- | --- | --- | --- |
| `stream_block`, `channel_block`, `channel_decl` | syntax | parse | check, format, language server |
| `Channel`, `ChannelSender`, `ChannelReceiver` builtins; `trait ... = builtin` | syntax | parse | namespace |
| the library's modules, by import name | cli | `library_modules` | `blorp doc`; the import hint of `compile`, `run` and `test` (6b) |
| `channel_path`, `channel_home` | load, assembly | the loader | namespace; check's home rule |
| `ChannelHead`, `ChannelSenderHead`, `ChannelReceiverHead`, `ChannelCall` | namespace | builtins | check (the header, R6; elsewhere, R7), specialize |
| `ChannelSenderType`, `ChannelReceiverType` | check | type resolution | every `TypeRef` match; specialize |
| `LentType`, `CapturedChannelEnd` | check | `resource_types.brp` | the loan rules; render |
| `ChannelBlock`, `ChannelBlockKind`, `BlockChannel` | check | the block's resolution | permissions, specialize |
| `Sendable` rows, `SendableUnavailable` | check | the derivation | the bound proof; render |
| `ChannelReceiverIteration` | check | `resolve_for` | permissions, recursion, resource scopes, specialize, lower |
| `RaceBranch`, `ChannelCommit`, `CommitOperation` | check | `resolve_first` | specialize |
| the concrete forms of the above | specialize | specialize | own, verify, emit |
| `blorp_channel`, `_type`, `_waiter`, `blorp_block`, `blorp_site` | C | emit; the core | the scheduler; the detector |
| `BLORP_TASK_WAIT_CHANNEL`; the region records | C | the core | the cancel walk; the detector; the report |
| `channel.brp` | library | the home | users |

## The landing sequence

**Calibration,** from `FIBERS_PLAN.md`'s estimates against its results:
production ran 1.45× overall. Ceilings use runtime C × 1.1, other production
× 1.45 and tests × 1.24, and, where 4f's compiled `Guarded` applies, its
actuals (+630 production net outside the runtime, +1,899 tests) × 1.1. Every
figure is an estimate from uncompiled sketches; exceeding one triggers a
growth audit (root `AGENTS.md`).

**Self-compile ceilings** (`scripts/self-compile-cost`, fixed-input row):
allocations and peak heap +0.01%, and instructions ±0.15%, for every
sub-landing but 6e1, which adds two `TypeRef` variants to every phase, as 4f
added one (ceiling ±0.5%, measured +0.19%); so 6e1's is ±0.5%. The compiler
imports `channel` nowhere.

**E2E ceilings.** Every e2e fixture compiled by the base and the candidate
gives the same status, stdout and stderr. Each sub-landing says which
fixtures' C may change.

**No sub-landing rotates the seed** under B1. Each sub-landing's tests run
without a later one's.

| Sub-landing | Production | Tests |
| --- | ---: | ---: |
| 6a. The spike: what detection costs | 0 | 0 |
| 6b. The unknown applied type, with an import hint | 210 | 190 |
| 6c. The channel core, in C | 600 | 1,000 |
| 6d. `Sendable` | 620 | 620 |
| 6e1. The channel ends, through every phase | 920 | 2,400 |
| 6e2. Stream blocks, end to end | 1,070 | 1,030 |
| 6f. `for item in receiver:` | 330 | 500 |
| 6g1. A race's commits, in C | 275 | 600 |
| 6g2. Commits in `first:`, through the compiler | 760 | 870 |
| 6h. Ends in `concurrently`'s callbacks | 320 | 420 |
| 6i1. The detector, in C | 1,075 | 1,580 |
| 6i2. Channel blocks and `Deadlock`, through the compiler | 1,130 | 1,770 |
| 6j. TU-F | 0 | 235 |
| **Total** | **7,310** | **11,215** |


**6a. The spike: what detection costs.** Before any production change. A
direct-C prototype of the channel core with block locks, the region records
and the detector, built on today's `SCHEDULER_RUNTIME`. Its evidence is
on mac-studio under `~/blorp-spikes/detector-6a/`.
- **Workloads,** each at `BLORP_THREADS` 1, 4 and 8, as a channel block
  and as a baseline of the same wiring without region records (for acyclic
  wiring, a stream block):
  - 1,000,000 rendezvous round trips;
  - a three-stage pipeline of 1,000,000 values at capacity 64;
  - a feedback pool of 64 workers over 100,000 items;
  - 1,000 parked workers while a dispatcher parks and wakes 100,000 times;
  - the detector's worst case, where a parked task can move only through a
    chain of parked tasks: a token around a ring of 1,000 relays, 1,000 times,
    and a 100-stage stream pipeline inside a channel line, 100,000 values.
- **Measures:** retired instructions and elapsed time per operation, per hop
  in the ring and the inner pipeline, and lock waits per operation on 8
  carriers.
- **Ceilings, set now:** a channel block's operations within 1.3× of the
  baseline in the first two workloads, 1.5× in the next two, and 2× per hop
  in the last two; a stream block's operations within 1.1× of the core with
  no block lock beyond the channel's own; ThreadSanitizer clean; the
  prototype's detector agreeing with the oracle of "The runtime probe" on
  every record set.
- **If a ceiling is missed,** the spike stops and its measurements go to
  Keith before 6c starts.
- **Results,** 2026-12-22 and 23; `RESULTS.md`, the sources and the samples
  are on mac-studio in `~/blorp-spikes/detector-6a/`:
  - the detector agreed with brute force on 4,589,480 record sets,
    ThreadSanitizer was clean in 72 runs, and every negative control failed;
  - the first pass missed only the ring and the 100-stage pipeline, at 4 and
    8 carriers (32.6× and 4.0× elapsed at worst), where each hop ran a full
    evaluation. Keith: "Measure it";
  - with the forward exit every ceiling is met. The worst ratio at 1, 4 or 8
    carriers, instructions or elapsed: rendezvous 1.09, pipeline 1.02, pool
    1.15, parked workers 1.09, ring 1.27, 100-stage pipeline 1.90 (1.12 at
    capacity 64); a stream block 1.10 of the core;
  - taking the task lock before every operation cost 1.5× on the buffered
    pipeline, so an operation takes it only when it would park (the send
    outline);
  - the task lock's shard is `(task >> 6) & 63`, so 456-byte tasks in an
    array map 100 tasks onto 20 of the 64 shards. 6i, which adds the region
    record to the task, checks the spread.

**6b. The unknown applied type, with an import hint.** The
`NonApplicableType` fix, a shared listing of the library and the hint, before
the ends give users a library type to forget.
- **Tests:** `ChannelReceiver[Int]` and `SortedList[Int]` without an import; a
  type no module declares gives no hint.
- **Bites:** hint without parsing the module that declares it, and the
  no-hint test fails; restore `NonApplicableType`, and the unknown-type test
  fails.
- **Ceilings:** production 210, raised from 175 (raw 120 × 1.45), tests 190
  (raw 150 × 1.24). Every fixture's status and C unchanged.
- **Results:** production 210 lines net, tests 101. The first build was 233.
  Its growth audit found 75 lines repeating `blorp doc`'s listing of the
  library, so that listing moved to `common/cli/library_modules.brp`, which
  both commands use, with unreadable files returned as data (doc −66). The
  coordinator raised the ceiling to 210 as a routine correction: the estimate
  had left out that shared listing, and the rest is the hint's own parsing.
  The layout rules keep the listing in `cli`, since analysis may not import
  the source walk. Self-compile on the fixed input: allocations and peak heap
  +0.0000%, instructions −0.15%, emitted C identical; all 416 fixtures give
  the same status, output and C. A follow-up gave `blorp run` and `blorp
  test` the hint too (Keith, 2026-12-23): production +46 against a ceiling
  of 30 that the coordinator raised to 46, since the layer rules force a
  second copy of the choice between the embedded library and a directory, in
  `launch` beside `compile`; tests +40 against 40. The language server still
  gives the message without the hint.

**6c. The channel core, in C.** `CHANNEL_RUNTIME`'s structs and operations
without the detector: block locks, waiters and their claims, the end and
abandonment, the writer line's cancel, the cancel walk's case and the
cancelled task's yield; the stuck-state report, its flush and stop. The
probe drives it, since nothing emits it yet.
- **Tests:** the probe's queue, cancel and ThreadSanitizer modes; the
  console stall's existing fixture expecting its report, with a channel
  reader waiting under it; output printed before the stop kept under glibc.
- **Bites:** serve last in, first out; skip a cancel's unlink; drop nothing
  at abandonment; skip the writer's cancel (the sleep mode hits its time
  limit); remove the flush (the glibc check fails).
- **Ceilings:** production 600 (raw 420 × 1.1, plus raw 120 × 1.1 for the
  locks), tests 990 (raw 800 × 1.24). `SCHEDULER_RUNTIME` gains the wait kind
  and the admission check, so every fiber fixture's C changes inside it and
  no other fixture's does; allocations unchanged.
- **Results:** production 377 lines net, tests 993, over their 990, which
  the coordinator corrected to 1,000 for the cases review asked for: a cancel
  racing the park, the same cancel forced between the two tries (the race
  alone hits that window in at most 6 of 1,000 rounds), the oversized
  capacity's stop, and abandonment wrapped around the ring. The probe's 17
  modes pass under the strict leak check, and the storm and both cancel
  races under ThreadSanitizer at 2, 4 and 8 carriers; each bite fails its
  test, the flush's under glibc only, since macOS keeps standard output at
  `abort()`. Abandoned values are released after the block's lock, so no
  release runs under a shard lock other blocks share.
  Of 422 fixtures, all give the same status and output, and 49 fiber
  programs' C differs only inside `SCHEDULER_RUNTIME`; self-compile
  allocations are unchanged. The reader waiting under the stall is the
  channel probe's `console_stall` mode, since the scheduler probe has no
  `CHANNEL_RUNTIME`. `send` and `receive` take no site until 6i's report
  needs one. `blorp_scope_cancel` became a walk that can start at one task,
  for S2's cancel of a writer line.

**6d. `Sendable`.** The builtin trait form, the home holding only the trait,
the derivation, its base rows, the refused implementation and the messages.
- **Tests:** the derivation cases of "The component suites", each message.
- **Bites:** leave private variants out (a function behind an opaque wrapper
  passes); require phantom parameters; drop the import from the help.
- **Ceilings:** production 550 (raw 380 × 1.45), tests 620 (raw 500 × 1.24).
  Fixtures without `channel` keep identical C and compile cost.
- **Results:** production 612 lines net, over its 550, which the
  coordinator corrected to 620 after a growth audit: about 65 lines are the
  requirer plumbing that gives a call's and a type application's failed
  bound Sendable's own messages, decided after the sketch, and about 25 are
  trait-body call chains the formatter wraps. Tests 604. Every fixture
  keeps identical status, output and C; self-compile allocations are
  unchanged and instructions −0.02%. Review added two messages R1
  lacks, `() -> Int is not Sendable: it is a function` and a builtin trait
  outside the channel home, and a supertrait's unmet Sendable now gives the
  path rather than "add implements Sendable". The home's one builtin trait
  is Sendable by structure: `= builtin`, the home path, and a refusal of a
  second.
- **Follow-ups:** a Sendable bound reached through a trait method or a
  constructor keeps the generic bound message, whose help is right for a
  parameter; an error inside a matched row names the innermost type
  (`hold([run])` names `() -> Int`); and `test-target-components` does not
  rebuild the embedded library, so a new library module needs
  `make -C blorp build/generated/embedded_library.brp` first. 6e2 measures
  compile cost for a program that imports `channel`, where every record and
  union gets a row.

**6e1. The channel ends, through every phase.** `ChannelSender[t]` and
`ChannelReceiver[t]` through every phase, as 4f took `Guarded`; `send` and
`receive` through specialize, own, verify and emit; `LentType` and the
capture exception, with R2's messages; R1 on the end types; and 6b's hint
reading builtin type declarations. `channel.brp` gains the two end types
and the two operations. No program makes a channel yet, as 6c and 6d landed
without a consumer; the header check split 6e here, so that each growth
audit weighs one kind of work and review keeps the type plumbing apart from
the blocks' semantics.
- **Tests:** the check suite's R1 and R2 rows, each written with an end as a
  parameter, the `simulate` and `serve` captures and the capture exception
  through `concurrent:` and `first:` included (`concurrently`'s callbacks
  are 6h's); 6b's
  `ChannelReceiver[Int]` no-hint test turned into the hint; emit tests of the
  generated C of functions that take ends, send and receive.
- **Bites:** treat a closure that captures an end as unscoped (its
  scoped-parameter case is refused); let an end be a field (R2's stored row
  compiles); leave builtin declarations out of the hint (the hint test
  fails).
- **From 6b:** the import hint reads a module's public unions and records,
  but `channel.brp` declares its types `= builtin`. 6e1 makes the hint read
  builtin type declarations too, which carry no visibility, so each counts,
  and turns 6b's `ChannelReceiver[Int]` no-hint test into the hint
  `channel: ChannelReceiver`.
- **Ceilings:** production 920 (4f's 630 × 1.1 = 690 for the types through
  the phases, plus raw 160 × 1.45 = 230 for the operations, R2 and the
  hint); tests 2,400 (4f's 1,899 × 1.1 = 2,090, plus raw 250 × 1.24 = 310);
  self-compile instructions ±0.5%. Fixtures keep identical C.
- **Results:** production 853 lines net, tests 913. The first build was 992,
  over its 920: about 140 lines repeated each sender variant for the receiver,
  and about 145 were import lists the formatter breaks once they name both.
  The coordinator had each layer carry the direction in one variant instead,
  as `ChannelEndType(ChannelDirection, element)`, the way Go's `types.Chan`
  does, which also removed a direction lookup that could fail. Every fixture
  keeps identical status, output and C; self-compile allocations are unchanged
  and instructions −0.34% in cachegrind's exact count (`instruction-profile
  ab2d3f15b` against 6e1), with emitted C identical: the C compiler's code for
  the generic drop helpers fell by more than check's new work added. Review
  found that verify refused the ends that tasks and scoped closures capture,
  so every capture check accepts stopped the compiler: an environment now
  holds a captured end as an uncounted pointer, and
  `concurrency/channel_end_captures.brp` runs one in a task, a `first:` branch
  and a scoped closure. Verify refuses an end as a union payload or a List
  element; a declared record that holds one is check's to refuse, since
  specialize drops a record's origin. An end cannot implement a trait, the
  channel module declares the ends only beside its builtin `Sendable`, and a
  task whose value is lent gets its own message.
- **Follow-ups:** a task cannot capture a closure that holds an end, which is
  stricter than needed and 6h revisits with `concurrently`; a `first:` branch
  whose value is an end reads "a concurrent task's value cannot be", which 6g
  words for branches as it reworks them; a program that imports `channel` now
  runs body admission, about +0.3–0.7% instructions when it holds no end; the
  formatter splits `if out.send(value).not():` over five lines; four tests
  spell out the whole builtin-label list; `[[ ]]` span markers cannot mark a
  span that starts right after `[`; and the import hint has no component test.

**6e2. Stream blocks, end to end.** `Channel` and R7; the syntax, formatter
and language server as "Syntax" gives them, with the header's messages;
`ChannelBlock` under `StreamKind`; R3 to R6, R8, R9 and S1 to S4 with their
messages, and the wiring's cycle pass that S1's help and C6 share; emit's
descriptors, slots, rings and trampoline calls; the harness printing a
timed-out run's stdout; the README's "Streams and channels" section; the
plan's "Channels" marked replaced.
- **Tests:** `streams.brp` and `nesting.brp` created, written with `while`
  and `receive` since `for` is 6f's: the rendezvous, pipeline, early-stop,
  file-pipeline, standard-input, errors, merge, competing-reader, capacity
  and chain cases, and the nesting rows for `concurrent:`, `first:` work
  branches, `simulate`, nested stream blocks and `serve`; the check suite's
  stream half; the parser, formatter and token tests, each header message
  among them; emit tests of the generated C. Compile cost is measured for a
  program that imports `channel`, where every record and union gets a
  `Sendable` row.
- **Bites:** leave out a reader's line-done call (the early-stop case hits
  its time limit); count readers by type, not line (a pool's input is
  abandoned while workers read); let a channel name join the enclosing scope
  (R8's refusal compiles); drop R4's check (its refusal compiles); read a
  block's lines outside `ConcurrentTask` (a `?=` line compiles); drop the
  head rule's `:` after a name (`name = channel or "general"` opens a block).
- **From 6c:** S2's cancel assumes a writer line has started before any of
  its readers can finish, so emit starts a stream block's lines in source
  order. `struct blorp_block` takes the line tasks as an array, and
  `blorp_channel_open` treats a negative capacity as 0.
- **Ceilings:** production 1,070 (raw 735 × 1.45); tests 1,030 (raw 830 ×
  1.24); self-compile instructions ±0.15%; 10,000 values through a
  capacity-64 channel make exactly one allocation, the ring. Fixtures
  without blocks keep identical C. The likeliest growth audit.
- **Results:** production 2,404 lines net, tests 2,583, documents 104.
  - **Lines.** The sketch counted the rules and left out what a block costs
    around them. Parse and check came to 1,843: the header parser with its
    eleven messages, each help quoting what the user wrote, is about 480; the
    rules and the wiring in check about 700; the rule messages 180; the
    formatter 125; and the language server, namespace and declarations the
    rest. Specialize, own, verify and emit came to 459, of which about 110
    define a block's ends by statements specialize puts before the block's
    call. Keeping block-free programs off the new paths added 102. The first
    build of parse and check was 1,812 against 1,070 for the whole
    sub-landing; the audit cut 79 lines (one rule-to-text table, one shared
    task fold) and found no second copy of anything. Keith raised the ceiling
    to about 2,100 on 2026-12-23 with the header messages kept whole, and
    accepted 2,404 on 2026-12-24, the excess being the ends' statements and
    the cost work. Tests are 2.5 times their estimate for the same
    reason: 49 check tests and a parser test for each header message.
  - **Only `stream` is wired.** `ChannelBlock` carries a kind, and the
    `channel` block, its region and `Deadlock` are 6i's.
  - **Departures from "The design, by phase".** The capacities are the
    block call's operands, so they are evaluated as any argument is; R7's
    message names the type and not the site; emit writes one static
    descriptor for each channel, not one for each element type; and a
    capacity that is not an `Int` has its own message. R8's rewrite of a
    name's error reaches lambda bodies and task lists, and not a use that
    follows a loop holding the block, which keeps the plain unknown-name
    message.
  - **Fixtures.** 428 compared: every fixture without a block keeps its
    status, output and C. `fixtures/network/race_serve.brp` now runs a
    stream block in each connection. The three channel fixtures build with
    `-Werror -Wall -Wextra -pedantic` under clang and gcc and run clean
    under the address and undefined-behaviour sanitizers and the strict leak
    check at 1, 4 and 8 threads; `one_allocation.brp` makes one allocation.
  - **Bites.** Leaving out a reader's line-done call failed the channels
    suite three runs of three; counting one reader for every channel printed
    `competing: 10` for `500500`; four of the six check and parse bites were
    run and each failed its own tests.
  - **Self-compile** (`instruction-profile 8f0a22c65 7d59043cd`, the base's
    source, emitted C identical; cachegrind in the CI image on an arm64 Mac):
    allocations 20,789,751 in both, peak heap +39 bytes of 294,588,481.
    Instructions at `-O2` 18,207,038,536 to 18,266,697,854, **+0.3277%**,
    over the ±0.15% ceiling; Keith accepted it on 2026-12-24 on the count
    that follows. The same pair with `-O2 -fno-inline`, where
    each instruction counts in the function that runs it: 32,175,457,944 to
    32,200,961,523, **+0.0793%**. So a block-free compile does about 25
    million more instructions of work (`elaborate_value` +3.3 million, the
    specialize test for a block's ends about 4, the drop and copy helpers
    about 7, parse 1.4, emit 1.5), and the other 34 million at `-O2` are the
    C compiler choosing differently what to inline: with two more variants
    in `CallTarget` it inlines that union's copy and stops inlining the
    copies of the two unions that carry it (`blorp_union_dup_N` +22.9
    million, lower's and own's callers −16). The first build measured
    +0.3712%. Three rounds removed a closure built for every statement
    block, an empty list copied with every check context, a statement list
    rebuilt for every body and a `Bool` that grew `ExpressionWork` from 120
    bytes to 128; each change removed its own cost and the total moved
    little, because the inlining moved again.
- **Follow-ups:** the C compiler's inlining of the generated copy and drop
  helpers decides more of a change's instruction count than the change does
  (here, and 6e1's −0.34%), so a ceiling of ±0.15% at `-O2` cannot separate a
  change's work from it: `instruction-profile` should report the
  `-fno-inline` count beside the `-O2` one; a "concurrent task" wording
  inside a stream line wants the block's kind in `Caller`; verify does not
  compare a slot's element with the channel's; no retained test covers a
  timed-out run printing its stdout, which was checked by hand; the two
  type-mismatch helps and the `lines.close()` help are generic; the
  worker-pool fixture is 6h's; and 6g's and 6i's estimates are re-made from
  6e2's actuals before either starts.

**6f. `for item in receiver:`.** `ChannelReceiverIteration`, lower's loop, and
the purity message (`for value in values receives, so a pure function cannot
use it` / `remove pure from the function`).
- **Tests:** `streams.brp`'s cases rewritten with `for`; the end and drain, a
  cancel, `break`, `continue`, a carried `var`, a header read with `receive`
  before the loop.
- **Bite:** end only at the writer's finish, ignoring a cancel, and the
  cancel case hits its time limit.
- **Ceilings:** production 330 (raw 230 × 1.45), tests 500 (raw 400 × 1.24).
  A `for` over a receiver makes exactly the allocations of the same `while`
  loop.
- **Results:** production 312 lines net, tests 379, documents 17.
  - **Lines.** The first build was 361, and the review's fixes took it to
    376. About 60 of those quoted the loop's own words in the purity
    message, which needed a record of the binder's names, the tuple and `_`
    forms and a case for an iterable that is not a name. A pure function
    cannot take an end at all (R2), so only a pure lambda that captures a
    receiver reaches the message. It is now fixed text, `for over a
    ChannelReceiver receives, so a pure function cannot use it`, which is
    the one departure from this entry's wording.
  - **The shape.** Lower's `ForInput` is `IndexedFor(IndexedInput) |
    ReceivingFor(ReceiverInput)`: a receiving loop has no index, so the list
    and range loops keep theirs and nothing invents one. Each turn is the
    `receive` call, a test of the option's variant and a borrow of its
    payload, so own, verify and emit are unchanged. `NonIterableFor`'s
    message names the receiver, and resource scopes admit the receiver as
    `receive`'s operand is admitted, not as a list's storage is.
  - **From the review.** A tail-recursive function's scalar admission checks
    the option each turn owns as well as the element, as the `while` form
    does through its `receive` call; both forms admit an `Int` element and
    refuse a managed one. The help of "pure functions cannot take the
    channel end" read "receiveing is impure", and is corrected.
  - **Tests.** `receiving_loops.brp` covers the drain, an empty channel, a
    header read, `continue`, `break`, carried `var`s, `String` and record
    elements, and a cancel (a reader in `first:` with a 20 ms deadline while
    its writer sleeps an hour): 25 allocations, balanced at 1, 4 and 8
    threads. The readers of `streams.brp`, `nesting.brp` and
    `one_allocation.brp` are rewritten with `for` and keep their output and
    allocation counts; `first_lines` stays a `while`. The two `sum_all`
    forms make 3 allocations each. A loop body cannot return early: the
    language has no `return`, and `?=` is refused in a loop.
  - **Bite.** The loop has no cancel logic of its own, so the bite went in
    the runtime: `blorp_channel_receive` waiting for the writer's finish
    made the cancel case, and `streams.brp`, time out at 120 s.
  - **Fixtures.** 432 compiled by the base and the candidate: 261 emit the
    same C, 165 are refused with the same diagnostics, and 6 differ, each
    rewritten, new or carrying the widened message.
  - **Self-compile** (`instruction-profile 517d8eb91 010f31109`, `-O2`):
    instructions 18,338,043,505 to 18,338,663,182, +0.0034%, emitted C
    identical. Fixed-input allocations 21,083,701 to 21,084,965, +0.0060%,
    and peak heap unchanged (`self-compile-cost`, measured before the
    message became fixed text, which removed check code only).
- **Follow-ups:** the permission evaluator gives a loop's item the
  receiver's summary where `receive` gives an empty one, which is
  conservative; `(a, b) ?= value` is a parse error, so a pair from a
  `Result` takes a binding and then a destructuring; hover and completion
  on a receiving loop's item were not checked.

**6g. Commits in `first:`.** `RaceBranch`, the hidden-operation rule and its
messages, emit's waiters and wraps, the explicit index, `blorp_race_offer`
with its commits tried before the deadline is armed, and race waiters in the
cancel walk. It lands in two parts, as the channel core did before its
users: **6g1,** the runtime and the explicit index, driven by the probe, and
**6g2,** check through emit.
- **Sized against the code** before either part (2026-12-24), since this
  entry's ceilings were multiplied up from a sketch, as 6e2's were:
  production about 935 (6g1 250, 6g2 690) and tests about 1,130, against 820
  and 1,040. The table above first gave 6g2 what 6g1 left of those, 545
  and 440. A second sizing, made against the code once 6g1 had landed, came
  to more, and Keith set 6g2's ceilings from it at production 760 and tests
  830 (2026-12-24). The coordinator corrected the test ceiling to 870 when
  the review's required cases (a commit's own error, the call through a
  module alias) took the tests to 862, and the rebase over 6h to 864.
- **The hidden-operation rule is a teaching rule** (Keith, 2026-12-24): it
  refuses a `send`, a `receive` or a `for` over a receiver written directly
  in a branch that is more than that operation, with fixed text. A work
  branch that sends or receives through a function it calls stays legal,
  as `sum_all(values)` under a deadline is today, and loses what it took
  when it loses; the README says so. Refusing every channel end in a work
  branch would make it a guarantee, and would refuse that program.
- **Tests:** `streams.brp`'s commit, polling and game-loop cases;
  `nesting.brp`'s race rows, the race over an inner and an outer block's
  channels included; the probe's race modes, the shared-shard mode included.
- **Bites:** count siblings for the index (a mixed race picks the wrong
  winner); arm the deadline first (the probe's ready commit loses to a zero
  deadline); hold the end's next waiter across a wake (the two-receive mode
  breaks the claim invariant); take shards by nesting, not index (the
  shared-shard mode hangs).
- **Ceilings:** production 820 (raw 430 × 1.45, plus raw 180 × 1.1), tests
  1,040 (raw 840 × 1.24). 10,000 selections over two channels allocate
  nothing; race fixtures' C changes only by the index argument.
- **6g1 results:** production 217 lines net, tests 588.
  - **The protocol** is "The C runtime"'s race paragraph, which this
    landing rewrote. It was written down and attacked before it was built:
    a model of its steps explored every interleaving of 14 small
    configurations, about 590,000 states (two races crossing two channels
    with two cancel walks the largest, 181,952), and held nine invariants:
    one winner, losers transfer nothing, each value copied and released
    once, no waiter outlives its race, the race wait ended once, no lost
    wake, first in, first out among live waiters, the lock order, and a
    cancelled opener's race decided. Eleven mutations, this entry's bites
    among them, each broke one.
  - **What the model changed.** Registering one shard at a time is unsound:
    once a race has linked a waiter, a retry that meets another race's
    waiter must change two visible winners at once. So the offer takes
    every shard, in index order, under the tree lock, which shuts out the
    cancel walk. A branch started after a counterpart decided would have
    run uncancelled, so `blorp_scope_add` starts it cancelled. An offer
    after a branch has started or the deadline is armed stops the program.
  - **Tests.** Fourteen probe modes and a stop case, under the strict leak
    check, and six storms under ThreadSanitizer at 2, 4 and 8 carriers; the
    storm modes passed 20 runs in a row, sanitized and at `-O2`. The test
    ceiling was 420, from a sizing that counted seven modes; the
    coordinator corrected it to 520, 545 and then 600 as the brief's
    twelve modes and the two reviews' cases came in.
  - **Bites.** Each failed its mode: counting siblings for the index;
    arming the deadline first, in the probe's hand-written sequence, since
    emit decides that order; an end loop that drops its lock while holding
    the next waiter (the sanitizer reports the withdrawn waiter's use);
    shards taken by nesting (8 modes hang); stopping at the first stale
    waiter; copying before the compare-and-swap; starting a late branch
    uncancelled; and preferring plain waiters to a race's.
  - **Fixtures.** Of 374 compiled by the base and the candidate, 209 emit
    the same C, 55 differ only inside the runtime sections and by
    `blorp_race_claim`'s index (23 have a race), and 110 are refused alike.
    `blorp_race_arm` is the deadline half of `blorp_race_open`, in
    `SCHEDULER_RUNTIME`, so a fiber program's runtime text changes though
    its behaviour does not. Self-compile allocations and peak heap are
    unchanged; that tool runs the seed's runtime, so it sees emit's index
    only.
  - **The tree lock's cost,** measured and not gated (an Apple M4 MacBook
    Air, `-O2`, medians of 5, two scope loops beside two pairs offering a
    million commits each): at 4 carriers the scope loops run 928,000
    operations a second alone, 873,000 beside plain receives and 416,000
    beside the offers, and offers alone run 909,000 a second against plain
    receives' 1,860,000. At 8 carriers the figures are noisy. A `first:`
    under a frame deadline offers a few times a second.
- **6g1 follow-ups:** if a polling loop makes the tree lock's cost matter,
  the offer can decide itself first and undo on failure, publishing
  `armed` only in a re-check under the tree lock (sound in the model; as
  first sketched, without that re-check, it parks an opener forever); the
  probe suites delete their runtime directory, so one probe cannot be
  rebuilt while iterating; under the nesting bite, a mode without an alarm
  waits out the harness's 300 s; 6i must choose which region records an
  opener whose race spans two, and must not count a decided race's queued
  waiters as waiting (6i1: no region records it, and the record, not the
  queue, is what the detector reads).

- **6g2 results:** production 758 lines net, tests 864, documents 43.
  - **What was wrong.** A loop polling a channel under a zero deadline took
    6 of 8 buffered values at 4 carriers and 4 of 8 at 8: the receive ran
    as a task, and the race timed out with a value ready or cancelled the
    task after it had taken one. With the receive a commit, the loop
    takes 8 of 8 in 20 runs each at 1, 4 and 8 carriers.
  - **The model.** Check's `RaceBranch` is `WorkBranch(BlockTask) |
    CommitBranch(ChannelCommit)`. A commit holds its operation
    (`CommitReceive` or `CommitSend`, each carrying its own operands), its
    element type, its wrap and its span, so a commit has no task and a work
    branch no channel. Lower, own, the permission policy and the runtime
    are unchanged.
  - **What makes a commit** is resolved identity: the branch is the builtin
    channel `send` or `receive`, in either call syntax or through a module
    alias, alone or as a variant's only payload. A syntactic test only
    picks the scope the branch is checked in, and a function of the user's
    own named `send` is work. A wrap in a union of one variant is erased,
    as that union's values are everywhere.
  - **Order.** A commit's operands are checked in the enclosing scope and
    evaluated before the race, after the deadline's duration, in branch
    order. Emit offers the commits before it starts a work branch or arms
    the deadline, which is the order 6g1's runtime enforces. A race of
    commits alone has no job and no slots.
  - **The teaching rule** has three fixed messages, for a receive, a send
    and a receiving loop written inside a larger branch; each says what is
    lost and gives the rewrite ("make the receive the whole branch, as in
    Loaded(values.receive()), or receive before the race"). A send in a
    branch's nested lambda is not refused.
  - **From the review.** A branch the syntactic test took for a commit, and
    whose resolution then failed, had its error discarded and was checked
    again as work, so the user read a work branch's error for a mistake in
    a commit; the commit's own error is now reported. A call through a
    module alias was classified as work and is now a commit.
  - **Tests.** `streams.brp` gains the commit, polling and game-loop cases
    and `nesting.brp` a race that mixes a receive, a send and a work
    branch, whose C is read for the zeroed slot, the indexes and the offer
    before the start. `selections.brp` makes ten thousand selections over
    two channels with no allocation. `channel_end_captures.brp`'s race
    branch was a receive alone, which is now a commit and captures
    nothing, so it calls a function that receives.
  - **Bites.** Arming the deadline before the offer stops `streams` and
    `nesting` at the runtime's invariant; claiming by the work branch's
    position among work branches makes `nesting` print `tick none`;
    without the teaching walk the three refusal tests fail; and with a
    wrapped branch treated as work the wrapped-commit test fails.
  - **Fixtures.** Of 371 compiled by the base and the candidate, 259 emit
    the same C, 109 are refused alike, `selections` is new and `streams`
    changed, and `nesting` compiles on the candidate alone. The compile
    ceilings are the measured cost plus 15%: `streams` 238,051
    allocations, `nesting` 157,563 and `selections` 85,927.
  - **Self-compile:** 18,376,466,471 to 18,371,283,211 instructions at
    `-O2`, -0.028%, and -0.0003% with inlining off (`instruction-profile`,
    before the rebase over 6h); against 6h, fixed-input allocations
    21,130,727 on both, peak heap unchanged, and the same C.
- **6g2 follow-ups:** a race of commits alone emits an empty `if(...){}`;
  `channel_end_captures.brp`'s header still says no block opens a channel;
  the teaching walk could share a walker with the other body walks.
- **A receiving loop's task, fixed after 6g2.** Check infers a task's
  purity from its calls, and a `for` over a receiver calls nothing, so a
  `concurrent:` task or a `first:` branch whose only effect was that loop
  was inferred pure. `concurrent:` ran it on a pool thread, and at 4 or
  more carriers the program stopped with "a channel operation ran off a
  fiber". 6f left the gap and 6g2's implementer found it. The loop now
  records an impure call on its task, as the impure block forms do:
  production 5 lines net, tests 90. `nesting.brp` gains two tasks that
  only drain a channel each, which stop without the fix; its compile cost
  is 162,617 allocations. No other fixture's C changed, so none had a
  wrongly pure task.

**6h. Ends in `concurrently`'s callbacks.** Check designates `each` and
`map` over a `ConcurrentList` and applies a task's capture rule to their
callbacks ("Check").
- **Tests:** `streams.brp`'s worker pool and aggregator; `nesting.brp`'s
  `concurrently` rows, `map` included; the check suite's capture cases; and
  today's refusals of a resource and a scoped callable in a callback
  (`concurrent_list.test.brp`), unchanged.
- **Bites:** check the callback as an ordinary scoped argument, and today's
  resource refusal compiles; skip the forwarded-parameter refusal, and its
  test compiles.
- **Ceilings:** production 320, tests 420. `concurrently` fixtures keep
  identical C.
- **Results:** production 70 lines net, tests 289, documents 12.
  - **A designation, not builtin operations.** Sized against the code
    before it started, the builtin form came to about 350 production lines
    (a union-typed builtin parameter through signatures, specialize, verify
    and emit) and changed every `concurrently` fixture's C, which the
    ceiling line above forbids. The designation leaves specialize through
    emit untouched; what it costs is the convention "Check" records.
  - **The rule** is a role on the closure's admission, `ClosureRunner`: a
    block's work, a joined callback, or an argument its callee may keep.
    Only the last refuses an end. The two designated lists travel as one
    record, so they cannot be swapped.
  - **The stream rules needed no change:** a line's captures include its
    nested lambdas', so one writer line, one sender per task and a writer
    reading its own channel fire through a callback, each with a test.
  - **The forwarded parameter** needed no code: forwarding a `scoped`
    parameter was already refused, and the second bite above tests nothing.
    The bites run were: admit the callback as a kept argument (the pool
    does not compile); admit a callback's resource capture (today's
    refusal compiles); designate by name without the module (a user's own
    `each` accepts an end).
  - **Fixtures.** `streams` gains a pool of 8 workers and an aggregator;
    `nesting` gains the `concurrently` rows, with a stopped reader
    cancelling `each` and `map` workers that sleep an hour. Of 432 fixtures
    compiled by both compilers, 262 emit the same C, 168 are refused alike,
    and the two changed here differ.
  - **Self-compile:** 18,376,466,471 to 18,375,972,597 instructions at
    `-O2`, -0.003%; allocations and peak heap unchanged; the same C.
  - **In passing:** the help "pass a action that captures only plain
    values" now reads "give action a function that captures only plain
    values".
- **Follow-ups:** a stored closure that holds an end is still refused as an
  argument of `each` (6e1's follow-up; about 95 lines, a three-state fact
  in the admission's bindings).

**6i. Channel blocks, the detector and `Deadlock`,** in two sub-landings, as
6g was: 6i1, the region records and the detector in the C runtime, tested
by the probe; and 6i2, `ChannelKind`, C1 to C6 with their messages,
specialize through emit, `Deadlock` and the fixtures.
- **Ceilings.** This plan gave 6i production 1,210 and tests 1,650, from
  uncompiled sketches. Sized against the code before it started, 6i came
  to about 2,000 and 2,650: the sketch had no hooks for cancels in flight
  or races, no sites, and no oracle beyond 6a's. Keith approved building it
  at 6i1 production 1,075, tests 1,375, and 6i2 production 1,130, tests
  1,540 ("Build 6i now", 2026-12-25). The coordinator then corrected 6i1's
  test ceiling from 1,375 to 1,480, for two coverage gaps its code review
  found (an event mode that could not catch the unstarted-line rule's
  removal, and no interleaving test of a race recorded as waiting), and
  from 1,480 to 1,580, for those tests written at normal density, the
  line index's probe storage, a test of the unnamed-channel stop and a
  fix to the new race mode's own scaffolding; the review audited the
  growth and found about 7 lines to cut, which were.
- **Tests:** `channels.brp` created; `nesting.brp`'s channel rows; the
  check suite's channel half; the probe's detector, events, report and
  ThreadSanitizer modes.
- **Bites:** evaluate on parks only (the finish-completed knot hangs);
  evaluate on line finishes only (the worker-completed knot hangs); read a
  task's state outside the region lock (the storm case reports a false knot
  under ThreadSanitizer or at 8 threads); count a sleeping task as parked
  (the sleep case reports a deadlock); act on the whole stuck set (the
  hanger-on case prints a report on some schedules, and the oracle
  disagrees); skip the parker's own cancel (the self-send case hangs);
  cancel the outermost block (the nested case's output changes); report a
  natural end as a deadlock (the crawler prints a report).
- **From 6a:** the forward exit and the finish's exit, each with its argument
  in a comment; the cancel's invariant above; the probe's oracle extended to
  a race's join part and to nesting below one level, which 6a's did not
  cover; and a runtime deadlock case, since no 6a workload ran the deadlock
  action. Bite: count a waker in F as outside it (the oracle disagrees).

- **6i1 results:** production 1,045 lines net, tests 1,577.
  - **Designed before it was built.** A design note fixed each event's
    locks, record change and whether it evaluates, and a model of it was
    checked over every interleaving before any code ("Evidence"). The model
    found one blocker, the line not yet started ("The C runtime"), and that
    C4 promised more than holds with two knots in one block.
  - **Probe.** The oracle compared 310,709 record sets with knots found by
    trying every subset, at every park and finish: 0 disagreements. The
    sets cover each wait kind, a race's join part, two levels of nesting,
    unstarted lines, a walk part-way through its marking, and races
    decided but still queued. The stress modes
    ran 1,200 times in a row at 1, 4 and 8 carriers with no failure, and
    the ThreadSanitizer suite passes with a mode that records untimed
    races as waiting and decides them by a counterpart, a branch and a
    cancel walk. On Linux that mode first reported a data race in its own
    scaffolding, which read a racer's record before its line had started;
    the runtime reads no record of a line it has not started.
  - **Bites,** 14, each failing a test: the eight above, 6a's waker in F,
    and five the design note added: the walk moves no record, a work
    branch's decision moves no record, a timed race's join is recorded,
    the natural end in one pass, and the unstarted-line rule dropped. Two
    are caught by the oracle alone: the whole stuck set, and the walk's
    record move.
  - **What a program without a channel block pays.** Its status and output
    are unchanged in all 435 fixtures. Its C differs in 57, only inside the
    runtime sections: a site parameter that is `NULL`, two declarations
    moved into the header and a helper for a lock's shard. The hot
    functions compile to the same instructions, and a round trip measured
    407 ns against 411.
  - **What a channel block costs,** against the same wiring with the
    detector compiled out, in instructions: a ring's hop 1.11 to 1.54× from
    16 to 1,000 relays at 1, 4 and 8 carriers, where a scan of the block's
    channel table per activation had cost 2.65× at 16 relays and 10.9× at
    1,000; a 64-worker feedback pool's item 1.05 to 1.31×. The 8-carrier
    counts include idle carriers spinning and vary between runs.
  - **`struct blorp_task`** grows from 144 to 312 bytes in a program with a
    channel block, and not otherwise.
  - **Self-compile:** allocations, peak heap and the C unchanged.
  - **Not modelled:** pool children, `serve`, `simulate`, several regions,
    the offer as more than one step, and programs over about six tasks. The
    code review read each against the code.
- **6i1 follow-up:** a cost counter that leaves out idle carriers'
  spinning, so that multi-carrier figures can be compared.

- **6i2 ceilings:** production 1,130; tests 1,540, which Keith raised to
  1,770 on 2026-12-25 ("Accept"), shown the growth audit: `channels.brp`
  holds each program and each deadlock row of "Tests" once, at about 18
  lines a case, and the estimate had undercounted them.
- **6i2 results:** production 1,130 lines net, tests 1,766, documents 78 (the
  README's section and the grammar).
  - **Two halves.** Syntax through check was built and reviewed against
    main while 6i1 was built; specialize through emit followed on 6i1's
    runtime.
  - **The rules share the stream block's code.** `ChannelBlockKind` gains
    `ChannelKind`, and the rules both blocks share take the kind, so each
    message says "channel block" or "stream block" from one place. Two
    helps are the channel block's own: an unused line value and a line
    that uses another line's binding.
  - **`Deadlock`** is a library union with a private variant, not a builtin
    type ("The library").
  - **A stuck join** is reported at the channel block line it is under.
  - **Fixtures.** `channels.brp`'s cases each print `ok` or the report's
    exact text, the same on 20 runs at each of 1, 4 and 8 threads, with a
    balanced strict leak check. Of the fixtures compiled by 6i1 and by
    this, 48 differ only in a comment of the scheduler section and 8 by
    the `NULL` site argument and the runtime sections; nothing else
    differs.
  - **Bites:** build `Ok` when a report is present (the deadlock cases
    print `ok`); pass the wrong line's site (the join case's position
    changes); open a channel block as a stream block (the scheduler's
    broken-invariant stop); omit the region requirement (the C does not
    compile).
  - **Self-compile:** fixed-input allocations +0.0039%, peak heap -0.0046%, instructions
    +0.10% (median of 3), and the same C; the compiler's own, larger
    source costs 0.85% more allocations.
- **6i2 follow-ups:** `value_line`, `task_lambda` and `race_branch` are
  three copies of one lambda scaffold; in a `Void` function a bound
  `outcome = channel …:` at the end of the body ends it on a binding, as
  `first:` does; the header help quotes a bare `Path`.

**6j. TU-F.** Worked example 3 as a PTY fixture, the README's loops, and
TU-F's row in `TUI_PLAN.md`; the TUI lane can take it. Production 0, tests
80.
- **Ceiling.** The coordinator corrected the test ceiling from 80 to 220
  before the work started, since the fixture is this plan's own program
  of about a hundred lines, and to 235 for the review's fixes to the
  terminal peer.
- **Results:** production 0 lines, tests 228 net, documents 131 in the
  README. It landed before 6i: the loop needs a stream block and a commit,
  not a channel block.
  - **The example never drew.** It compiled as written, entered the
    alternate screen and showed nothing: `print_inline` is buffered, and
    the only flush was the key reader's, as its read starts, in another
    task and before the first frame exists. `run` now calls `flush()`
    after it draws. Worked example 3 above and the README's program are
    the fixture's text.
  - **The test** (`console.test.brp`) runs `terminal/event_loop.brp` under
    a pseudo-terminal, normal and strict. The peer's new mode,
    `quit_on_step`, puts the program's standard output on the terminal,
    forwards what it draws, and types `q` when a frame shows the first
    loaded step. The test requires that frame, status 0, a balanced
    allocation report, and an end inside the 10-second run limit, which
    the key reader's 60-second wait and the loader's sleeps would miss if
    the last reader's finish did not cancel the writer line (S2). It does
    not require the `0 of 10` frame: on a slow host the first step can
    arrive before the screen opens.
  - **Bites.** A loop that never ends fails by the run limit; a program
    that exits before it draws fails at once with the peer's "child exited
    before its first loaded step".
  - **Compile cost:** 287,899 allocations.
- **Follow-up:** a frame drawn in one task is not shown while the program
  waits in another, so a first-time user who writes this loop without
  `flush()` sees a blank screen. The README's new paragraph says so;
  whether a wait should flush standard output is a design question, not
  decided here.

## Risks, and the obligations each sub-landing discharges

| Risk or obligation | Discharged by |
| --- | --- |
| the detector costs too much | 6a, before any production change: met with the forward exit |
| a waiter outliving its frame or channel | 6c: a channel lives in its block's slots, which outlive every line; ASan |
| a value lost or doubled at the end, abandonment, a cancel or a lost race | 6c, 6g: a leak-checked mode per path |
| readers miscounted: a worker counted, or a reader missed | 6e2: readers are lines, from captures; the pool case |
| a cancel reaching a channel still read | 6e2: R4; its refusal test |
| a writer's failure read as a clean end | 6e2: errors as elements; the errors case |
| a channel operation off a fiber | 6e2: a block with channels always starts fibers; 6c asserts it |
| a false or missed deadlock under M:N | 6i: one lock per region, evaluation on every park and every task's finish; the oracle, the storm and the events modes |
| an outcome that depends on the schedule | 6i: action on bottom components only; the hanger-on case and the oracle |
| a lock taken twice, or two locks in opposite orders | 6c, 6g: the task lock before the block lock; shards in index order, each once; the shared-shard probe mode |
| a parker that misses its own cancel | 6i: the self-cancel; the self-send case |
| a natural end reported as a deadlock, or a deadlock as an end | 6i: only a waiting send is a deadlock; the crawler and the knot cases |
| the wrong block cancelled | 6i: the nested cases |
| a stall reported as a defect | 6c: admission checked first |
| the stream argument wrong | the spikes; a broken invariant names channel waits |

## Not in landing 6

- **State across `serve`'s handlers.** A handler could send to an owner's
  channel only if it could capture an end, and could get a reply only from a
  channel made for it, which a lent sender cannot be sent to set up. State
  that spans requests stays outside the process, in a file or a database,
  as `NETWORKING_PLAN.md` says; the README states the gap.
- **Helpers beyond `send` and `receive`,** such as sending a whole `List`:
  follow-ups once a program wants them.

## Found, not fixed

- **Today's infrastructure stops lose printed output on Linux.**
  `blorp_scheduler_broken` and the memory stop write to stderr and call
  `abort()`, which under glibc drops what `print` left buffered. 6c flushes
  only in the stuck-state stop; a shared flushing stop is a change of its
  own.
- **5k's console stall itself** stays possible. Removing it needs `simulate`
  to own its console admission, a fibers change of its own; the report makes
  it understandable meanwhile.
- **A Void function ending in a block statement** (`for`, `concurrent:`,
  and soon `stream`) gets "expected a final expression after the bindings";
  one arm for every block statement could say "expected the function's
  value after this block" / "end the function with `void` on its own line,
  or with the value it returns". A change of its own.
- **The generic "cannot infer the type parameter" help** suggests a concrete
  helper; it could name an annotation wherever a parameter appears only in
  the result.
