# W0 terminal input: raw mode, the alternate screen, and their restore

Status: approved, 2026-11-28. Keith accepted every recommendation, G25 to
G33. Landing A landed as `468cff47d` on 2026-11-29, after five soundness
review rounds that produced §6's stop-path invariant. Landing B, the
alternate screen, followed on Keith's go of 2026-12-02, keeping S1 to S7:
since `blorp run` (`67dd91df9`) made the compiler import `terminal`, it
landed in two parts around the seed rotation to `blorp-seed-bb7bd08f1649`
— B0 (`6eb2acaf8`, the compiler, runtime and pty suite), then B1 (the
library's `with_alternate_screen` and its docs). The results of both are
in `GAMES_PLAN.md`'s W0 "Landed".
- **What it is:** the design for `GAMES_PLAN.md` W0, "Terminal input". It
  settles the nine questions of its brief,
  `build/games/w0-terminal/DESIGN_BRIEF.md` in the main checkout.
- **Review:**
  - soundness, two rounds and a check of the last fixes: round 1 found 2
    blockers, both reproduced by probe;
  - ergonomics, one round.

  Every finding was taken.
- **Sources:** code read from `origin/main` at `004aa7513`, and from
  `gravity/prototype` at `daddbed48`.
- **The spike and the reviewer's probes:** `build/games/w0-terminal/spike/`
  and `build/games/w0-terminal/review-probe/`, in the main checkout.
  `jobctl.c` is round 1, and `jobctl2.c` and `facts.c` are round 2. The
  ignored `build/` no longer keeps these files or the brief, so the commands
  below record how the spike ran.

## Summary

- **One state word:** a lock-free atomic with four phases, idle, held,
  suspended and changing. "Changing" is a claim that every party takes,
  and decides from. Suspended follows only a give-back. The prototype's
  exchange-then-restore left the terminal raw under two fatal signals on
  two threads, 3 times in 3.
- **Ctrl-Z** gives the terminal back and stops by SIGTSTP.
- **SIGCONT** takes the terminal back in the foreground, and in the
  background stops the group by SIGTTOU, as the kernel does. A shell's `fg`
  continues only a stopped job.
- **Entry in the background** waits outside the claim on a
  `tcflow(TCOON)`, which changes no settings and which the kernel stops as
  it stops any background terminal call.
- **`read_input`** is a third console reader. "Resumed" reaches it
  through a wake pipe, which ends a wait on any thread.
- **The scopes lend a `Terminal`,** as `with_reader` lends a `Reader`.

## The spike

macOS 26.7.1, arm64, Apple clang 21.0.0, every probe under `forkpty`.
`jobctl` and `jobctl2` put a minimal shell on the pty as session leader,
which runs the program in its own group. `jobctl2` carries this revision's
handlers and entry.

```sh
cd build/games/w0-terminal/spike
cc -std=c11 -Wall -Wextra -O1 -Wno-unused-result -o jobctl2 jobctl2.c
for s in fg bg sigstop bg-entry nested nested-unfixed pipeline pipeline-raise; do ./jobctl2 $s; done   # out/r-<scenario>.txt
cc -std=c11 -Wall -Wextra -O1 -o jobctl jobctl.c && for s in naive-masked naive-open normal-bg orphan; do ./jobctl $s; done
cc -std=c11 -Wall -Wextra -O1 -o shells shells.c && ./shells /bin/zsh out/cont-zsh.log && ./shells /bin/bash out/cont-bash.log
cc -o flags flags.c && ./flags; cc -o dsusp dsusp.c && ./dsusp iexten && ./dsusp off; cc -o facts facts.c && ./facts
cc -o wait wait.c && ./wait; cc -o delivery delivery.c && ./delivery wait && ./delivery busy
cc -o race race.c && ./race prototype && ./race design
blorp compile payload/{none,void,int,task,unused}.brp      # the games worktree's binary, read-only
```

**Ctrl-Z, then `fg`** (`out/r-fg.txt`):

```
program: on_stop gave the terminal back, stopping
shell: after Ctrl-Z: program stopped by Suspended: 18
shell: after Ctrl-Z: terminal cooked, foreground group shell
shell: after fg: program continued
program: SIGCONT in the foreground: took the terminal
reader: resumed
shell: after fg: terminal raw, foreground group program
shell: after SIGTERM: program ended by Terminated: 15
shell: at the end: terminal cooked, foreground group shell
terminal output (56 bytes): <?1049h><?25l><?1049l><?25h><?1049h><?25l><?1049l><?25h>
```

**`bg`, then `fg`** (`out/r-bg.txt`):

```
program: SIGCONT in the background: stopping
shell: after bg: program stopped by Stopped (tty output): 22
shell: after bg: terminal cooked, foreground group shell
program: SIGCONT in the foreground: took the terminal
reader: resumed
```

**SIGSTOP, then `fg`** (`out/r-sigstop.txt`). The settings are re-set and
the escapes are not written again:

```
shell: after SIGSTOP: program stopped by Suspended (signal): 17
shell: after SIGSTOP: terminal raw, foreground group shell
program: SIGCONT in the foreground from held: settings only
reader: resumed
terminal output (28 bytes): <?1049h><?25l><?1049l><?25h>
```

**`./game &`, then `fg`** (`out/r-bg-entry.txt`), with round 2's
`tcsetattr` wait, which should-fix 1 replaces by `tcflow` (both stop by
SIGTTOU, `review-probe/bgcall.c`):

```
program: entry in the background: waiting for the foreground
shell: after the background start: program stopped by Stopped (tty output): 22
shell: after the background start: terminal cooked, foreground group shell
shell: after fg: program continued
program: entered
shell: after fg: terminal raw, foreground group program
terminal output (28 bytes): <?1049h><?25l><?1049l><?25h>
```

**A second Ctrl-Z during a post-stop take slowed to 600 ms**
(`out/r-nested*.txt`), as session leader, whose stop is discarded. With the
re-block:

```
program: post-stop take, slowed, holds the claim
program: the stop did not happen; took the terminal back
program: on_stop gave the terminal back, stopping
program: the stop did not happen; took the terminal back
program: 3 s later: held
program: terminal raw
```

Without it, the program hangs, as in `review-probe/nested.c`:

```
program: post-stop take, slowed, holds the claim
driver: nothing for 8 s: stopping the session (pid 81499)
```

**`game | tee log`, Ctrl-Z, then `bg`** (`out/r-pipeline*.txt`):

```
kill(0): shell: after the program's handler: the second member stopped by Stopped (tty output): 22
raise:   shell: after the program's handler: the second member still running
```

**Round 1's findings stand** (`out/*.txt`):
- a background `tcsetattr` succeeds with every signal blocked, and stops
  the process otherwise (EINTR after `fg`);
- a session leader's stop is discarded;
- neither zsh 5.9 nor bash 3.2 sends SIGCONT for `fg` of a running job;
- IEXTEN swallows Ctrl-O and Ctrl-V, and makes Ctrl-Y suspend;
- `select` refuses more than 10^8 s;
- 400 of 400 SIGCONTs ran on the main thread.

**This round's facts** (`out/facts.txt`, `payload/`):

```
1. after Ctrl-S, the program wrote 'frame'; the terminal got 0 bytes
   after tcsetattr cleared IXON, the terminal got 0 bytes:
   after tcflow(TCOON), the terminal got 5 bytes: frame
2. tcgetpgrp on a terminal that is not the controlling one: -1, Inappropriate ioctl for device
3. controller closed: select 1 (readable 1); read 0, no error
none.brp:6:16: error: a resource union has no type parameters and exactly one private variant with one payload
void.brp: compiles; -Wall -Wextra -Werror -pedantic with ASan and UBSan clean; prints 42 (the token is a uint8_t 0)
task.brp:21:28: error: terminal is a resource, so a concurrent task cannot use it
unused.brp: a Terminal parameter the body never reads compiles under the same flags
```

**For Linux CI.** The pty tests run there in the Seed job, and each
landing records both platforms' results for:
- whether a background `tcflow` stops entry, with EIO for an orphaned
  group. That is the reviewer's reading of Linux's `__tty_check_change`.
  A background `tcsetattr` there is restarted after `fg` (`-ERESTARTSYS`),
  which would write stale settings, and macOS's EINTR cannot show it;
- `EndOfInput` after the controller closes: macOS reads 0 twice, and Linux
  is expected to give EIO;
- `poll`'s wake descriptor and deadline, a path macOS never runs.

Two oracles bite only on macOS: the IEXTEN keys, and the 200-year timeout.

## The design

### 1. SIGTSTP and SIGCONT

**Every handler** has a full `sa_mask` and SA_RESTART, saves `errno`, and
acts as the default in a forked child.

**SIGTSTP,** by the stop path's invariant (section 6):
1. **Number the Ctrl-Z** by the count of ended stops, then claim.
2. **Do nothing if it is served:** a stop has ended since it arrived, or a
   stop is under way. Release unchanged.
3. **Own the suspension.** If held, give back: leave the screen, show the
   cursor, `tcflush`, and restore the settings with `TCSANOW`, retried on
   EINTR. If suspended by an ended stop, it is cooked already. Either way,
   number the suspension with the count. Then count the stop in flight,
   idle or not, and release.
4. **Stop by the default action:** SIG_DFL, then raise SIGTSTP while the
   handler still blocks it, then unblock SIGTSTP and SIGCONT. Raised
   first, it merges with a second Ctrl-Z already pending, so the program
   stops once, and a continue runs `on_continue` nested first.
5. **Re-block both and re-install,** before claiming, so a Ctrl-Z taken on
   another thread meanwhile finds the handler, not SIG_DFL. Then claim, and
   end the flight. The last stop in flight takes the terminal back from
   suspended in the foreground, whichever stop owns it, whether a continue
   ended the stops or the kernel discarded them, as for `exec ./game`:
   count it ended, take, and write the wake byte. Finding idle, after a
   leave, the last writes the wake byte for an entry waiting for it.

**Every continue** counts an ended stop before it claims.

**SIGCONT,** from held or suspended:
- **In the foreground with no stop in flight,** from suspended it takes the
  terminal; from held, which means SIGSTOP, or this continue run on another
  thread after a stop's post-stop take, it sets only the raw settings, so
  `?1049h` is written once. Then it writes the wake byte. After SIGSTOP, a
  redraw lands on whatever screen is showing.
- **In the foreground with a stop in flight,** it releases the phase
  unchanged. The last stop in flight's post-stop check takes the terminal,
  once SIGTSTP is its handler again.
- **In the background,** it releases the phase unchanged and calls
  `kill(0, SIGTTOU)`, which stops a second group member, as `raise` does
  not.
- **The limits, documented:**
  - a parent's ignored SIGTTOU stops nothing;
  - a background read with SIGTTIN ignored or blocked gives EIO, which is
    `EndOfInput`.

**Taking the terminal:** raw settings first, so IXON is off. Then
`tcflow(TCOON)`, since an earlier Ctrl-S outlives IXON (measured). Then
the escapes, which can no longer wait behind a stop.

**The foreground predicate** is `tcgetpgrp(0) < 0 || tcgetpgrp(0) ==
getpgrp()`. A terminal that is not the controlling one gives ENOTTY. It
may be another session's terminal, but the user redirected standard input
there, so entry accepts it with job control off. So suspended always
follows a give-back, and every restore can trust it.

**Async-signal-safe calls only:** lock-free atomics, `getpid`, `getpgrp`,
`tcgetpgrp`, `tcgetattr`, `tcsetattr`, `tcflush`, `tcflow`, `write`, `read`,
`poll`, `sigaction`, `pthread_sigmask` (not `sigprocmask`, unspecified with
threads), `raise` and `kill`.

**Rejected:** deferring re-entry to `read_input`, since the program
meanwhile draws on the shell's screen and `fg` of a running job sends no
SIGCONT; ncurses' re-entry inside the SIGTSTP handler, which misses SIGSTOP
and background continues; and re-reading the settings on resume, which
after SIGSTOP are raw.

### 2. The "resumed" report

**The pipe.** The first entry makes it with `blorp_process_pipe`, private,
with both ends O_NONBLOCK.

**Writing:** every take writes one byte. So does the last stop in flight to
find idle, after a leave, for an entry waiting for it; no scope reads it,
and that entry drains it.

**Reading:**
- `read_input` drains the pipe before anything else, and reports
  `Resumed`.
- Its wait watches the pipe, so a continue ends a wait in progress on any
  thread. A flag alone would leave a helper waiting until its timeout.
- Entry drains the pipe after restoring its mask, so a continue during a
  background entry, or one left from an earlier scope, reports nothing. An
  entry that waits for a stop in flight drains it under the claim first,
  so it waits for the stop's byte, not a stale one.

The pipe is the fact's only record.

### 3. `read_input` through the runtime's standard input

`read_input` joins `read_line` and `read_exact` in
`CONSOLE_INPUT_RUNTIME`, holding the line lock throughout. Each pass:
1. a wake byte: `Resumed`;
2. bytes in `pending`: all of them, as `Typed`;
3. otherwise, wait for input, the cancel descriptor, the wake pipe and the
   deadline;
4. after a ready wait, one `read(2)` into the empty `pending`, through
   `blorp_console_fill`, which is split from the refill.

**No lost bytes:** what `read_exact` leaves in `pending` comes next, and
`read_input` always empties it.

**The end of input.** Ctrl-D is byte 4 in raw mode.
- **A read of 0 waits again.** A Ctrl-Z, without NOFLSH, or the give-back's
  `tcflush` can empty the queue between a ready wait and the read.
  `review-probe/hangup.c` shows a flushed key giving `select` 1, `read` 0,
  then `select` 0, while a hung-up pty stays readable. Only a second ready
  read of 0 is `EndOfInput`; a wake byte between is `Resumed`.
- **EIO** is `EndOfInput` at once.
- **Any other errno faults,** as `time`'s clock functions do, since none can reach a
  held terminal. So `read_input` returns `TerminalInput`, with no
  `ReadInputError` (principle 10).

**The readiness wait** gains a `wake` descriptor and an optional deadline,
a pointer to a `BLORP_CLOCK_ID` reading in nanoseconds.
- **The line reads** pass -1 and NULL. They then wait with no timeout and
  read no clock, exactly as today.
- **Precedence:** cancel, then wake, then input.
- **A signal** waits again for the time that remains.
- **One sleep** is at most a day. macOS `select` refuses more than 10^8 s,
  and Linux `poll` takes an int of milliseconds. A longer timeout sleeps
  again, so there is no cap (G28). Linux rounds up to milliseconds.

**Cancellation:** a cancellable call trylocks the line, and a cancel wins
only in the wait, returning `NothingYet` and consuming nothing. Nothing sets
O_NONBLOCK on standard input.

**Linkage:** `read_input` calls neither the give-back nor the refill, so
the fragment's functions take external linkage. The LSP reads standard
input, so the compiler's C text changes in both fragments.

### 4. Restore on every exit the runtime controls

| Exit | Path |
| --- | --- |
| the scope's end, `Ok` or `Err` | `leave` after `body`, as `with_reader` closes |
| `fault`, failed allocation, any `abort()` | the SIGABRT handler, on the aborting thread |
| SIGINT, SIGQUIT, SIGTERM, SIGHUP | their handler |
| `exit_interrupted` | claims and gives back inside its fork-lock section, before its raise |
| `exit()`, such as join's `BLORP_THREADS` failure | an exit handler, from the first entry |
| SIGKILL, SIGSTOP, SIGSEGV | none; the docs suggest `reset` |

- **The claim across the re-raise.** A fatal handler keeps its claim, so
  nothing takes the terminal back before the end. Arming happens inside a
  claim, so it cannot re-install a handler between a fatal handler's
  SIG_DFL and its raise.
- **Exit statuses.** The default action keeps R5's statuses.
- **Exit-handler order.** Entry's first flush registers the console's exit
  handler first, so it runs after the terminal's. Leaving flushes before
  its escapes.
- **`console.brp`'s comments** "No other atexit handler exists" and
  "Blorp installs no catching signal handler" are updated; every handler
  uses SA_RESTART.

**`process.run` in a scope (G26)** claims, reads the phase, releases it
unchanged, and gives `RunError.TerminalHeld` for any phase but idle. A
scope entered during another task's run is landing 5's.

### 5. Nesting and misuse

| Case | Result |
| --- | --- |
| any scope inside any scope | `Err(InUse)`, from the claimed phase; the terminal unchanged |
| standard input not a terminal | `Err(InputNotATerminal)` |
| `with_alternate_screen` on a non-terminal stdout | `Err(OutputNotATerminal)` |
| a terminal that is not the controlling one | accepted, without job control |
| `./game &` | waits, stopped, until `fg` |
| an entry after a leave during a stop | waits for that stop's post-stop check, then enters |
| a `Terminal` after its scope, or in a task | refused at compile time: scoped, and "terminal is a resource, so a concurrent task cannot use it" |

### 6. Threads

**Which thread runs a handler.**
- **Now:** any thread that does not block the signal. That is the main
  thread or a pool worker, since `join.brp` leaves its workers unmasked.
  SIGABRT runs on the aborting thread.
- **After landing 5:** helpers and carriers too.

The claim orders handlers, and the wake pipe reaches any wait. For every
handler but the stop, no thread choice matters.

**The stop path's invariant.** The phase, `suspended_at` and `stopping`
change only under the claim. `stops_ended` changes only by an atomic add:
every continue adds one at its handler's start, and every post-stop take
adds one.
- **S1. Suspended means given back.** The phase is suspended only after a
  give-back. The terminal is then cooked.
- **S2. A suspension belongs to one stop.** `suspended_at` is the count
  when that stop took the suspension, by a give-back or by taking over an
  ended one.
  - **Under way** while the count still equals it: no continue has ended
    that stop.
  - **Ended** otherwise: the program runs cooked until a take, as after
    `bg` with SIGTTOU ignored.
- **S3. Held means raw,** and no stop is under way or in flight.
- **S4. A Ctrl-Z is numbered** by the count when its handler starts.
  - **It is served** if, at its claim, a stop has ended since then, or a
    stop is under way. A continue discards a pending stop, and default
    stops pending at once stop the program once.
  - **A served Ctrl-Z does nothing.**
- **S5. Only an unserved Ctrl-Z raises a stop,** and first it makes the
  suspension one under way that it owns:
  - from held, it gives back;
  - from an ended suspension, it takes it over;
  - from idle, there is no terminal to give back.

  It is **in flight** from that release to its post-stop claim, idle or
  not. Meanwhile SIGTSTP is at SIG_DFL from the raise to the re-install.
- **S6. Only two parties take the terminal from suspended:**
  - a continue in the foreground with no stop in flight, which has counted
    the stop ended first;
  - the last stop in flight's post-stop check, in the foreground, whichever
    stop owns the suspension, which counts it ended first, whether a
    continue ended it or the kernel discarded it.
- **S7. While a stop is in flight, nothing takes its suspension or enters
  held.** A stop that raises, and a Ctrl-Z that stops the program by
  SIG_DFL meanwhile, find the terminal cooked. With stops in flight, a
  suspension is the latest one's: a later stop takes over only an ended
  suspension, and one that finds idle owns none. A stop still in flight
  may yet raise, so no post-stop check but the last takes.

**Every transition, against it:**
- **`on_stop`'s start** reads the count, outside the claim, before
  anything that could freeze it but `getpid`.
- **The join** releases the phase unchanged.
- **The give-back** goes from held to a suspension under way (S1, S2), and
  the stop is in flight (S7). Held had none in flight (S3).
- **The takeover** goes from an ended suspension to one under way, and
  changes no setting. The stop is in flight.
- **A stop that finds idle** owns no suspension, and is in flight too, so
  an entry waits for it.
- **The raise** follows the release. A continue that arrives before it, by
  SIGSTOP then `fg` or a stray SIGCONT, leaves the suspension (S7), so the
  raise stops the program cooked.
- **The re-install** ends the window in which SIGTSTP is at SIG_DFL. A
  Ctrl-Z another thread takes in that window stops the program by the
  default action, cooked, since nothing took the suspension (S7).
- **The post-stop check** ends its flight. Only if it was the last in
  flight does it take the suspension, in the foreground, whichever stop
  owns it: every stop that could raise has raised, and no other party took
  the suspension meanwhile (S7). An earlier stop may still be in flight
  when a later one's check comes first, since the later stop can take the
  earlier one's ended suspension over before the earlier raise (round 4).
  Its count serves a Ctrl-Z that arrived meanwhile. As the last, finding
  idle, it writes the wake byte for an entry that waits.
- **`on_continue`** counts, then claims:
  - from held or suspended, in the foreground with no stop in flight, it
    takes and wakes (S3, S6);
  - in the foreground with a stop in flight, it releases unchanged (S7);
  - in the background, it leaves the phase unchanged and sends SIGTTOU;
  - from held in the background, after SIGSTOP, it leaves the terminal raw.
    That is SIGSTOP's documented limit.
- **The fatal restore** gives back from held, and from suspended has
  nothing to give back. It keeps the claim until the process ends.
- **Leave and the exit handler** go from held or suspended to idle. A stop
  in flight then raises with no terminal to hold, and its post-stop check
  finds idle.
- **Entry** goes from idle to held only with no stop in flight (S7).
  Otherwise it drains the wake pipe under the claim, releases, and waits
  for the byte the last post-stop check writes, then looks again.
- **`exit_interrupted`** goes from held to idle; held has no stop in
  flight.

**So a stop always finds the terminal cooked,** and only a continue with no
stop in flight, or the last stop in flight's post-stop check, makes it raw
again.

**The stop path, found in landing A's reviews.**
- **On one thread** (round 1). `act_by_default` first unblocked, then
  raised. A second Ctrl-Z, pending while the give-back ran, stopped the
  program at the unblock, cooked. At `fg`, the nested `on_continue` took
  the terminal, and the raise then stopped the program again, raw.
  - Raising while still blocked merges the two (step 4), and a continue
    discards a stop still pending.
  - The same order serves every re-raise: the fatal signals' and a forked
    child's. `exit_interrupted` already raised SIGINT while it was blocked.
- **On a second thread** (round 1). A pool worker, or after landing 5 a
  helper or a carrier, with signals unmasked takes the second Ctrl-Z while
  the first handler's give-back holds the claim. Without S4 it stopped the
  program a second time, and could stop it raw.
- **The post-stop take** (round 2). It took any suspension in the
  foreground, so it took a later stop's: the first stop's check, after
  `fg`, found the suspension of a second thread's Ctrl-Z, numbered after
  the resume, and made the terminal raw before that stop's raise. S6's
  number closed it, until round 4 replaced the number with the last stop
  in flight.
- **The ended suspension** (round 2). Joining every suspension dropped a
  Ctrl-Z after `bg` with SIGTTOU ignored and a shell's `fg`, which sends no
  SIGCONT to a running job. S2's ended suspension lets that Ctrl-Z stop
  the program, and `fg` then takes the terminal raw.
- **The take apart from its stop** (round 3). `on_continue` took any
  suspension in the foreground, so its take could land between a stop's
  give-back and its raise, each time stopping the program raw:
  - SIGSTOP then `fg` in that instant, or a stray SIGCONT;
  - a Ctrl-Z another thread took while SIGTSTP was at SIG_DFL, between a
    stop's continue and its re-install;
  - a leave, then an entry on another thread, which took the terminal from
    idle.

  S7 closes all three: the stops in flight keep every other take away
  until a post-stop check, which now takes the terminal after every
  foreground continue, and entry waits for it.
- **A later stop's check first** (round 4). A stray SIGCONT, or SIGSTOP
  then `fg`, before a stop's raise ended its suspension; a Ctrl-Z another
  thread took then took the suspension over and stopped the program. At
  `fg`, its post-stop check took its own suspension back raw, and the
  first stop's raise then stopped the program raw. Only the last stop in
  flight takes back now.
- **What remains.**
  1. **A second stop, cooked.** A second thread's Ctrl-Z frozen between its
     handler's start and its read of the count is numbered after the stop
     it would have joined. It stops the program a second time, cooked.
  2. **A second `Resumed`.** `fg`'s continue can run its handler on
     another thread after the stopped thread's post-stop check has taken
     the terminal. No stop is then in flight, so `on_continue` takes it
     again from held and wakes the reader again: a second redraw. It cannot
     tell that order from SIGSTOP then `fg`, which no handler sees and which
     needs the take from held. A continue whose handler runs before the
     post-stop check leaves the terminal to it, so only this order remains.
     Seed CI's Linux x64 job showed it in round 2.
  3. **A dropped Ctrl-Z.** A Ctrl-Z typed in the instant after a continue
     is dropped, and a second Ctrl-Z stops the program:
     - before that continue's handler counts, on another thread, it finds
       the stop still under way and joins it;
     - after it counts, but with its claim after the stop's post-stop take,
       which counts too, it finds a stop ended since it arrived.
  4. **A second signalling key as the screen is left (landing B).** Raw mode
     leaves NOFLSH off, so the line discipline flushes output the terminal
     has not read on VINTR, VQUIT or VSUSP. A second Ctrl-C or Ctrl-Z typed
     after a handler writes `?1049l ?25h`, and before the terminal reads
     them, discards them: the shell stays on the alternate screen with the
     cursor hidden. The window is the terminal's read latency, and the
     review reproduced it on a macOS pty. NOFLSH would cover only the
     instant before the restore. `tcdrain` after the escapes would reverse
     "a handler never waits for output to drain", a plan decision, and as
     recalled would not close it on a Linux pty. The README's `reset`
     gotcha names it.
- **Rejected:** every runtime thread blocking SIGTSTP and SIGCONT. A child
  inherits the mask of the thread that forks it, and helpers fork, so its
  Ctrl-Z would stop nothing. The invariant keeps this in the terminal's
  code, whatever threads exist.
- **Tests:**
  - a second Ctrl-Z during a slowed give-back on one thread;
  - on a second thread in each order its claim can take: during the first
    stop, and after `fg`'s resume;
  - a second thread's handler frozen at its start until `fg`'s continue has
    counted, whose stop must be cooked (residual 1), with no `Resumed`
    before it;
  - Ctrl-Z after `bg` with SIGTTOU ignored and `fg`;
  - S7's three windows, each forced and each followed by a cooked stop: a
    Ctrl-Z another thread takes during a slowed re-install; a stray
    SIGCONT, taken by another thread, during a slowed SIG_DFL before the
    raise; and a leave, then an entry on another thread, during the stop,
    with a stale wake byte that the waiting entry must drain, waiting once;
  - two stops in flight: the stray SIGCONT, then a Ctrl-Z another thread
    takes over the ended suspension with, whose stop and post-stop check
    come before the first stop's raise. Both stops must be cooked.

  Each must stop the program the expected number of times, cooked, and
  resume raw with one `Resumed`. The second thread blocks SIGCONT, but for
  the stray continue it takes, so `fg`'s continue runs on the stopped
  thread; residual 2 is not tested.

  A test's second thread must be able to take a signal before it tells the
  shell to send it: macOS parks a signal generated while every thread blocks
  it on one thread, and a later unblock on another never sees it. The
  two-stops case sets its mask first and waits on `stops_ended`. The
  stray-continue case still says so, then calls `sigsuspend`, so a fast shell
  can lose the continue and the case then passes without testing it; it
  follows the two-stops case.

  Known flake, not ours: on macOS under heavy load, a `fg` the moment the
  shell sees a stop can leave the stopped program frozen at the first
  instruction of its continue handler, where no later signal reaches it
  except SIGKILL. A small C program that stops itself as `on_stop` does
  loses one continue in about a thousand, without Blorp code. The suite
  then fails on its 5 s wait with `fg did not report Resumed`, about once in
  ten thousand runs of the two-stops case.

**The wait of an entry for a stop in flight** is the wake pipe, not a timed
retry like the claim's. The post-stop check already claims, so one byte it
writes there ends the wait exactly when entry may take the terminal. No
scope reads the pipe while idle, and the entry drains it, so the byte
reports nothing.

**No deadlock on one thread:**
- A handler blocks every signal, and re-blocks SIGTSTP and SIGCONT after
  its stop.
- Ordinary code blocks every signal around its claimed section.
- A section holds only system calls: the pipe, the exit handler and the
  fork lock, which can abort, come before it or after it.

**The state** is written before "held" is published and read after a
claim. **The helpers' mask** is untouched.

### 7. The API

The library below states it. The names had ergonomics review.

## Code

### The state and the handlers (`runtime/terminal.brp`)

`TERMINAL_STATE_RUNTIME` is the shared fragment `TerminalState`, after
`ProcessHelpers` and `ConsoleHelpers`, selected by the terminal natives,
`run` and `exit_interrupted`.

```c
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"a signal handler may touch only lock-free atomics (C11 7.14.1.1)");
enum blorp_terminal_phase {
    BLORP_TERMINAL_IDLE,      /* no scope: the terminal is as the program found it */
    BLORP_TERMINAL_HELD,      /* a scope holds it: raw, and the alternate screen when `screen` */
    BLORP_TERMINAL_SUSPENDED, /* a scope holds it, and a stop gave it back: published only after the give-back */
    BLORP_TERMINAL_CHANGING   /* claimed: one party is changing the terminal, and every other waits */
};
/* Only the claim's holder writes the fields after `phase`, before it publishes HELD. */
struct blorp_terminal {
    atomic_int phase;
    pid_t owner;            /* the entering process: in a forked child, every handler acts as the default */
    atomic_int stops_ended; /* every continue, and every post-stop take; a stop compares it */
    int suspended_at;       /* SUSPENDED's stop: stops_ended when it took the suspension; under way while equal */
    int stopping;           /* stops in flight: past their give-back's release, not yet at their post-stop claim */
    int screen;             /* with_alternate_screen's scope (landing B) */
    int wake[2];            /* every take writes [1], and the last stop in flight to find IDLE; read_input and a
                               waiting entry wait on [0]; private, both O_NONBLOCK */
    struct termios saved;   /* the settings the scope found */
    struct termios raw;
};
struct blorp_terminal blorp_terminal={BLORP_TERMINAL_IDLE,0,0,0,0,0,{-1,-1}};
/* xterm's DECSET 1049 and DECTCEM 25, from XTerm Control Sequences (landing B). */
static const char BLORP_TERMINAL_ENTER_SCREEN[]="\x1b[?1049h\x1b[?25l";
static const char BLORP_TERMINAL_LEAVE_SCREEN[]="\x1b[?1049l\x1b[?25h";

enum blorp_terminal_phase blorp_terminal_claim(void){
for(;;){
int seen=atomic_load(&blorp_terminal.phase);
if(seen!=BLORP_TERMINAL_CHANGING&&atomic_compare_exchange_weak(&blorp_terminal.phase,&seen,BLORP_TERMINAL_CHANGING))return (enum blorp_terminal_phase)seen;
(void)poll(NULL,0,1);
}
}
void blorp_terminal_release(enum blorp_terminal_phase next){atomic_store(&blorp_terminal.phase,(int)next);}
/* A terminal that is not the controlling one (ENOTTY) may be another session's; the user redirected standard
   input there, so it is accepted, with job control off: no handler finds it in the background. */
int blorp_terminal_foreground(void){
const pid_t group=tcgetpgrp(STDIN_FILENO);
return group<0||group==getpgrp();
}
int blorp_terminal_set(const struct termios *settings){
int result;
do{result=tcsetattr(STDIN_FILENO,TCSANOW,settings);}while(result!=0&&errno==EINTR);
return result;
}
void blorp_terminal_give_back(void){
if(blorp_terminal.screen)blorp_terminal_put(BLORP_TERMINAL_LEAVE_SCREEN);   /* write(2), retried on EINTR */
(void)tcflush(STDIN_FILENO,TCIFLUSH);   /* keys typed for the program never reach the shell */
(void)blorp_terminal_set(&blorp_terminal.saved);
}
/* IXON off first, then output restarted, since clearing IXON leaves an earlier Ctrl-S in force. Returns 0 or the
   errno; the handlers ignore it. */
int blorp_terminal_take_settings(void){
if(blorp_terminal_set(&blorp_terminal.raw)!=0)return errno;
(void)tcflow(STDIN_FILENO,TCOON);
return 0;
}
int blorp_terminal_take(void){
const int number=blorp_terminal_take_settings();
if(number==0&&blorp_terminal.screen)blorp_terminal_put(BLORP_TERMINAL_ENTER_SCREEN);
return number;
}
/* The default action now: SIG_DFL, `number` raised while still blocked, then it (and `also`) unblocked here, so a
   pending one of its kind merges with the raise (landing A's review). Returns only if it neither
   ends nor stops the process. */
void blorp_terminal_act_by_default(int number,int also);
void blorp_terminal_block(int first,int second);   /* pthread_sigmask(SIG_BLOCK) of the two */
```

The handlers, in the entry fragment:

```c
static void blorp_terminal_on_end(int number){   /* SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGABRT */
const int saved_errno=errno;
if(getpid()!=blorp_terminal.owner){blorp_terminal_act_by_default(number,0);errno=saved_errno;return;}
const enum blorp_terminal_phase was=blorp_terminal_claim();
if(was==BLORP_TERMINAL_HELD)blorp_terminal_give_back();
blorp_terminal_act_by_default(number,0);   /* the claim is kept until the process ends */
blorp_terminal_release(was==BLORP_TERMINAL_HELD?BLORP_TERMINAL_IDLE:was);
errno=saved_errno;
}
static void blorp_terminal_on_stop(int number){   /* the stop path's invariant, section 6 */
const int saved_errno=errno;
if(getpid()!=blorp_terminal.owner){blorp_terminal_act_by_default(number,0);errno=saved_errno;return;}
const int arrived=atomic_load(&blorp_terminal.stops_ended);   /* S4: this Ctrl-Z's number */
enum blorp_terminal_phase was=blorp_terminal_claim();
const int ended=atomic_load(&blorp_terminal.stops_ended);
if(ended!=arrived||(was==BLORP_TERMINAL_SUSPENDED&&blorp_terminal.suspended_at==ended)){   /* served */
blorp_terminal_release(was);
errno=saved_errno;
return;
}
if(was==BLORP_TERMINAL_HELD)blorp_terminal_give_back();
if(was!=BLORP_TERMINAL_IDLE){blorp_terminal.suspended_at=ended;was=BLORP_TERMINAL_SUSPENDED;}   /* S5: owned, under way */
blorp_terminal.stopping++;                        /* S7: in flight, idle or not, until the post-stop claim */
blorp_terminal_release(was);
blorp_terminal_act_by_default(SIGTSTP,SIGCONT);   /* raised blocked, then unblocked: stops once; a continue runs on_continue first */
blorp_terminal_block(SIGTSTP,SIGCONT);            /* no stop or continue may nest on the claim below */
blorp_terminal_install(SIGTSTP,blorp_terminal_on_stop);   /* before the claim: a Ctrl-Z on another thread meanwhile */
was=blorp_terminal_claim();
blorp_terminal.stopping--;
if(was==BLORP_TERMINAL_SUSPENDED&&blorp_terminal.stopping==0&&blorp_terminal_foreground()){
atomic_fetch_add(&blorp_terminal.stops_ended,1);   /* S6: the last in flight, continued or discarded */
(void)blorp_terminal_take();
(void)write(blorp_terminal.wake[1],"",1);
was=BLORP_TERMINAL_HELD;
}else if(was==BLORP_TERMINAL_IDLE&&blorp_terminal.stopping==0)(void)write(blorp_terminal.wake[1],"",1);   /* a waiting entry */
blorp_terminal_release(was);
errno=saved_errno;
}
static void blorp_terminal_on_continue(int number){
const int saved_errno=errno;
(void)number;
if(getpid()==blorp_terminal.owner){
atomic_fetch_add(&blorp_terminal.stops_ended,1);   /* every continue ends a stop */
const enum blorp_terminal_phase was=blorp_terminal_claim();
const int held=was==BLORP_TERMINAL_HELD||was==BLORP_TERMINAL_SUSPENDED;
const int foreground=held&&blorp_terminal_foreground();
if(foreground&&blorp_terminal.stopping==0){
/* From held (SIGSTOP, or this continue run after a post-stop take) the screen was never left. */
(void)(was==BLORP_TERMINAL_SUSPENDED?blorp_terminal_take():blorp_terminal_take_settings());
(void)write(blorp_terminal.wake[1],"",1);
blorp_terminal_release(BLORP_TERMINAL_HELD);
}else if(held&&!foreground){
/* Taking the terminal here would take the shell's: stop the group, as the kernel stops a background
   tcsetattr, so that the shell's fg continues it in the foreground. */
blorp_terminal_release(was);
(void)kill(0,SIGTTOU);
}else blorp_terminal_release(was);   /* S7: the last stop in flight takes the suspension */
}
errno=saved_errno;
}
```

Entry, for both labels. Natives take no Bool, so there are two labels,
`terminal.enter_raw_mode` and `terminal.enter_alternate_screen`. The error
codes are `terminal`'s own tags, as `_launch`'s are, or a negated
errno.

```c
uint8_t blorp_terminal_enter(int screen,int64_t *error){
(void)blorp_console_flush_stream(stdout);   /* earlier output stays on the main screen; the console's exit handler first */
int64_t code=blorp_terminal_set_up();        /* once, under a mutex: the wake pipe, owner, the exit handler */
sigset_t all,caller;
(void)sigfillset(&all);
while(code==0){
(void)pthread_sigmask(SIG_SETMASK,&all,&caller);
const enum blorp_terminal_phase was=blorp_terminal_claim();
struct termios found;   /* read under the claim, on every pass */
int64_t (*wait_for)(void)=NULL;
if(was!=BLORP_TERMINAL_IDLE)code=BLORP_TERMINAL_IN_USE;
/* S7: after a leave during a stop, until its post-stop check writes the wake byte; drained first, so it is that byte. */
else if(blorp_terminal.stopping>0){blorp_terminal_drain_wake();wait_for=blorp_terminal_wait_for_stop;}
else if(tcgetattr(STDIN_FILENO,&found)!=0)code=errno==ENOTTY?BLORP_TERMINAL_INPUT_NOT_A_TERMINAL:-(int64_t)errno;
else if(screen&&!isatty(STDOUT_FILENO))code=BLORP_TERMINAL_OUTPUT_NOT_A_TERMINAL;
else if(!blorp_terminal_foreground()&&!blorp_terminal_ignored(SIGTTOU))wait_for=blorp_terminal_wait_for_foreground;
else{
blorp_terminal_arm();                    /* inside the claim; each over a default disposition only */
blorp_terminal.saved=found;
blorp_terminal.raw=blorp_terminal_raw_settings(&found);   /* G27's flags */
blorp_terminal.screen=screen;
const int number=blorp_terminal_take();  /* 0, or the raw settings' errno, before anything is written */
if(number!=0)code=-(int64_t)number;
}
const int entered=code==0&&wait_for==NULL;
blorp_terminal_release(entered?BLORP_TERMINAL_HELD:was);
(void)pthread_sigmask(SIG_SETMASK,&caller,NULL);
if(entered){blorp_terminal_drain_wake();return BLORP_FS_SUCCEEDED;}
/* In the background: wait outside the claim, with the caller's mask, so a pending SIGTERM still acts. A
   tcflow(TCOON) with SIGTTOU unblocked changes no settings, and lets the kernel decide: it stops a background
   process, as it stops any, and gives an orphaned one EIO, which ends the loop. Not tcsetattr: Linux restarts
   it after fg, and would write the settings `found` read while the shell held the terminal. Not tcdrain: after
   fg it could wait behind output the shell's user stopped with Ctrl-S. The next pass reads the settings again.
   For a stop in flight, poll the wake pipe's read end. */
if(wait_for!=NULL)code=wait_for();
}
*error=code;
return BLORP_FS_FAILED;
}
```

**Raw** is the saved settings with ICANON, ECHO, IEXTEN, IXON and ICRNL
cleared, and VMIN and VTIME at 0. ISIG and OPOST stay.

**Leaving** flushes, then claims with every signal blocked, gives the
terminal back if held, and releases idle. The exit handler does the same
when `getpid()` is the owner.

**`exit_interrupted`** claims and gives back inside its fork-lock section.
It unblocks SIGINT only if the caller had it unblocked, and releases only if
its raise returns.

### `read_input` on the console's buffer (`runtime/console.brp`)

```c
enum blorp_terminal_input {      /* the reply's last byte; terminal.brp mirrors these by the suite's literals */
    BLORP_TERMINAL_TYPED=0, BLORP_TERMINAL_NOTHING_YET=1, BLORP_TERMINAL_RESUMED=2, BLORP_TERMINAL_END_OF_INPUT=3
};
uint8_t blorp_terminal_read_input_cancellable(int64_t nanoseconds,${byte_list_type} *reply,int64_t *error,int cancel){
(void)blorp_console_flush_stream(stdout);                 /* the frame shows before the wait */
const int64_t deadline=blorp_clock_deadline(nanoseconds); /* now plus the timeout, saturating */
blorp_console_lock_line(cancel);
enum blorp_terminal_input outcome=BLORP_TERMINAL_NOTHING_YET;
uint8_t succeeded=BLORP_FS_SUCCEEDED;
int empty_reads=0;   /* ready waits in a row whose read gave 0: a flushed key gives one, a hangup two */
for(;;){
if(blorp_terminal_drain_wake()){outcome=BLORP_TERMINAL_RESUMED;break;}
if(blorp_console_input.length>0){outcome=BLORP_TERMINAL_TYPED;break;}
const enum blorp_readiness readiness=blorp_wait_readable(STDIN_FILENO,cancel,blorp_terminal.wake[0],&deadline);
if(readiness==BLORP_READINESS_CANCELLED||readiness==BLORP_READINESS_TIMED_OUT)break;
if(readiness==BLORP_READINESS_WOKEN)continue;
const enum blorp_console_fill_result filled=blorp_console_fill(readiness,error);
if(filled==BLORP_CONSOLE_FILL_ENDED&&++empty_reads==2){outcome=BLORP_TERMINAL_END_OF_INPUT;break;}
if(filled==BLORP_CONSOLE_FILL_ENDED)continue;   /* wait again, for the time that remains */
if(filled==BLORP_CONSOLE_FILL_FAILED&&*error==blorp_fs_other_os_code(EIO)){outcome=BLORP_TERMINAL_END_OF_INPUT;break;}
if(filled==BLORP_CONSOLE_FILL_FAILED){succeeded=BLORP_FS_FAILED;break;}
}   /* FILLED takes it on the next pass; AGAIN (a signal, or a drained ready wait) waits again */
const size_t taken=outcome==BLORP_TERMINAL_TYPED?blorp_console_input.length:0;
${list_root_allocation(byte_list_type, "result", "taken+1")}
if(taken>0)blorp_console_take(result->values,taken);   /* `pending` may still be NULL; memcpy from NULL is undefined */
result->values[taken]=(uint8_t)outcome;
result->length=(int64_t)taken+1;
blorp_console_unlock_line();
if(succeeded!=BLORP_FS_SUCCEEDED){blorp_memory_release(result);return BLORP_FS_FAILED;}
*reply=result;
return BLORP_FS_SUCCEEDED;
}
```

**The reply's shape.** A native has one Ok payload, so the reply is the
bytes and then a tag byte, as `capture` packs its reply.

### The library (`terminal.brp`)

```blorp
-- The terminal while a scope holds it. Only this module builds one. A body
-- cannot keep it past its scope, and a concurrent task cannot use it.
resource union Terminal:
    private Held(Void)

-- Why a scope could not take the terminal.
fixed union TerminalError:
    -- Standard input is a pipe or a file, not a terminal.
    InputNotATerminal
    -- Standard output is not a terminal. Only with_alternate_screen gives
    -- this, so with_raw_mode's on_error never sees it.
    OutputNotATerminal
    -- A scope already holds the terminal: one cannot start inside another.
    InUse
    -- Any other errno, such as EIO in a process group whose shell has gone.
    OtherOs(Int)

implements Stringable for TerminalError:
    pure func to_string(value: Self) -> String:
        match value:
            InputNotATerminal:
                "standard input is not a terminal; run the program directly in a terminal, not with a pipe or a file as its input"
            OutputNotATerminal:
                "standard output is not a terminal; run the program without redirecting its output"
            InUse:
                "the terminal is already in raw mode; use one terminal scope, since one cannot start inside another"
            OtherOs(number):
                "operating system error ${number} while taking the terminal"

-- What read_input found.
union TerminalInput:
    -- The bytes the terminal sent, at least one, not decoded keys: a letter
    -- is its UTF-8, Enter is 13, and an arrow key is an escape sequence that
    -- may be split across two results, so keep an unfinished one and put it
    -- before the next result's bytes. Pasted text arrives as one large result.
    Typed(Bytes)
    -- The timeout passed with nothing typed.
    NothingYet
    -- The program was stopped and continued, and the screen may be blank:
    -- redraw everything. It carries no bytes; keys come with the next call.
    Resumed
    -- The terminal has gone, as when its window closed.
    EndOfInput

-- A window's size in character cells.
fixed record TerminalSize {
    columns: Int,
    rows: Int
}

-- Takes the terminal for body: keys arrive as they are typed, unseen, and
-- Ctrl-C, Ctrl-\ and Ctrl-Z still work. It comes back when body returns and
-- on every exit except SIGKILL and SIGSTOP, after which `reset` restores
-- it. Leaving discards keys typed and not yet read. Started in the
-- background (`./game &`), it waits stopped until `fg`; continued in the
-- background (`bg`), the program stops again until `fg`. process.run refuses
-- to start inside it. A game usually wants with_alternate_screen instead.
-- One scope cannot start inside another.
func with_raw_mode[T, E](
    body: scoped (Terminal) -> Result[T, E],
    on_error: pure (TerminalError) -> E
) -> Result[T, E]:
    entered ?= native_enter_raw_mode()
        .map_err(decode_terminal_error)
        .map_err(on_error)

    outcome = body(Terminal.Held(entered))
    -- Bound because only a Void call can stand alone; a failure leaves nothing to do.
    left = native_leave()
    outcome

-- with_raw_mode's terminal on the alternate screen, with the cursor hidden.
-- The main screen and the cursor come back with it.
func with_alternate_screen[T, E](
    body: scoped (Terminal) -> Result[T, E],
    on_error: pure (TerminalError) -> E
) -> Result[T, E]

-- Waits up to `timeout` for input. A zero Duration only looks, and the
-- timeout has no cap. Enter arrives as 13. Resumed comes first after Ctrl-Z
-- and fg.
func read_input(terminal: Terminal, timeout: Duration) -> TerminalInput:
    match native_read_input(timeout.to_nanoseconds()):
        Ok(reply):
            match reply.decode_input():
                Some(input): input
                None: fault("terminal.read_input replied with ${reply.length()} bytes it cannot send")
        Err(code):
            fault("reading the terminal failed with error ${other_os_number(code)}, which a held terminal does not report")

-- Standard output's window, read each call, so a resized window shows at
-- once. None when standard output is not a terminal, or the terminal does
-- not know its size.
func terminal_size() -> Option[TerminalSize]
```

`RunError` gains this variant:

```blorp
    -- The terminal is in raw mode or on the alternate screen: leave the
    -- terminal scope before process.run.
    TerminalHeld
```

**A frame loop,** for the README. An entry error returns through
`on_error`, and the end of input is an outcome, not an error:

```blorp
func main() -> Int:
    played = with_alternate_screen(
        func(terminal: Terminal) -> Result[Int, String]: Ok(play(terminal, new_game())),
        pure func(error: TerminalError) -> String: "${error}"
    )

    match played:
        Ok(score):
            print("score ${score}")
            0
        Err(message):
            print_error("error: ${message}")
            1


func play(terminal: Terminal, start: Game) -> Int:
    var game = start
    var playing: Bool = True
    draw_all(game)

    while playing:
        match terminal.read_input(milliseconds(16)):
            Typed(bytes): game = game.press(bytes)
            NothingYet: game = game.step()
            -- Redraw everything: the screen may be blank, and no keys came with it.
            Resumed: draw_all(game)
            EndOfInput: playing = False

        draw_changes(game)

    game.score
```

**The README's "Terminal gotchas":**
- bytes, not keys, and the unfinished-sequence rule;
- Enter is 13;
- `Resumed` means redraw everything;
- `./game &` and `bg` stop the program until `fg`;
- `reset` after SIGKILL or SIGSTOP;
- leave the scope before `process.run`;
- typed-ahead keys are discarded on leaving;
- the timeout has no cap;
- one scope at a time, so a game wants `with_alternate_screen` alone.

## Tests (8)

**Where:** the direct-C runtime suite, the sanctioned pty mechanism: the
prototype's `terminal_suite.brp` and `fixtures/terminal_test.c`.
- **Job control** extends the prototype's `lead_the_terminal_session` with
  `setpgid`, `tcsetpgrp` and `waitpid(WUNTRACED|WCONTINUED)`, as
  `jobctl2.c` does.
- **"Slowed" and "flushed"** need G33: a renamed call that stalls once,
  or flushes the input queue once, before passing through.
- **Oracles:** each case's oracle is the bite that must fail it.

| Case | Oracle |
| --- | --- |
| raw flags exact; leaving restores exactly | keep IXON, IEXTEN or ICRNL |
| ^S ^O ^V ^Y CR arrive as 13 0f 16 19 0d | keep IEXTEN (macOS only) |
| Ctrl-S before entry: output flows after entry | no `tcflow(TCOON)` |
| `InUse` for each nesting, from the claimed phase | read the phase before claiming |
| `InputNotATerminal` on a pipe; `OutputNotATerminal` | drop either check |
| not the controlling terminal: SIGCONT, then leave, restores | ENOTTY as background |
| `read_exact(2)` of "abcd", then `read_input`: "cd" | read descriptor 0 |
| `NothingYet` no sooner than the timeout | ignore the deadline |
| a 200-year timeout: each sleep capped | pass it whole (macOS only) |
| EINTR mid-wait waits for the rest | return on EINTR |
| controller closed: `EndOfInput` | read 0 as `NothingYet` |
| a key flushed between wait and read: the next key is `Typed` | `EndOfInput` on the first 0 |
| a cancel in the wait: `NothingYet` at once | drop cancel from the wait |
| a cancellable read, the line lock held: refusal | (the console's) |
| `exit(1)` in a scope: restored, status 1 | no exit handler |
| each fatal signal: restored, ends by it | no handler; no re-raise |
| a parent-ignored SIGTERM stays ignored | install over SIG_IGN |
| an injected EINTR from `tcsetattr` | no retry |
| `exit_interrupted` in a scope: restored, ends by SIGINT | no restore |
| two fatal signals on two threads, slowed | the prototype's exchange |
| a forked child's SIGTERM: parent stays raw | drop the owner check |
| `run` in a scope: `TerminalHeld`, nothing started | drop run's check |
| re-armed after a reset between scopes | arm once |
| Ctrl-Z: SIGTSTP, cooked; `fg`: raw, `Resumed` | no SIGTSTP handler; no wake from the post-stop take |
| `bg`: SIGTTOU, cooked, nothing written; `fg`: raw | drop either foreground check, the continue's or the post-stop take's |
| `bg` with a second group member: both stop | `raise` for `kill(0)` |
| `./game &`: stopped before any change; `fg`: raw | round 1's entry, with no foreground check |
| `./game &`, settings changed, `fg`: leaving restores those at `fg` | wait by `tcsetattr` (Linux) |
| `./game &`, `kill %1`: ends by SIGTERM | wait inside the claim |
| SIGSTOP, `fg`: raw, `Resumed` | take only from suspended |
| session leader, Ctrl-Z: running, raw, `Resumed` | drop the post-stop check |
| session leader, a second Ctrl-Z in a slowed post-stop take | drop the re-block |
| a second Ctrl-Z in a slowed give-back: one stop, cooked; `fg`: raw, `Resumed`, no second stop | unblock, then raise |
| the same, the second Ctrl-Z taken by another thread | no join; join only a stop under way |
| a second thread's Ctrl-Z frozen until after `fg`: its stop cooked | the post-stop take with another stop in flight |
| Ctrl-Z after `bg` with SIGTTOU ignored and `fg`: stops; `fg`: raw | join every suspension |
| a Ctrl-Z another thread takes during a slowed re-install: cooked | the continue takes with a stop in flight |
| a continue between a give-back and its raise: cooked | the continue takes with a stop in flight |
| two stops in flight, the later one's check first: both stops cooked | the post-stop take of its own suspension |
| a leave, then an entry, during a stop: the entry waits once; the stop cooked | enter with a stop in flight; no wake byte for it; wait without draining |
| `Resumed` ends another thread's wait | a flag without the byte |
| a stale wake: nothing in the next scope | no drain at entry |
| `terminal_size`; None off a terminal | (prototype's) |
| B: escapes around a frame, on each signal, Ctrl-Z, `fg` | no flush; no escapes |
| B: SIGSTOP then `fg` writes `?1049h` once | full take from held |

**Elsewhere:**
- `test_standard_library/test_terminal_input.brp` tests the decoders against literal
  codes, and each message.
- The e2e fixture `terminal/input` runs with a pipe on stdin, giving
  `InputNotATerminal` with its message, and no size.

## Landing split and costs (9)

**Recommended (G31):**
- **A:** raw mode, `read_input`, the size, and every restore, Ctrl-Z
  included.
- **B:** the alternate screen.

**Rejected:**
- **The brief's first split** lands Ctrl-Z stopping on a raw terminal.
- **One landing** would be about 2,000 lines to review.

| | Production | Library | Tests |
| --- | ---: | ---: | ---: |
| A | about +500 | about +230 | about +1,720 |
| B | about +70 | about +50 | about +330 |

**The basis:** the prototype's measured +329 production, +180 library and
about +1,300 tests, plus the claim, the stop-and-continue pair, the wake
pipe, the background entry and the messages, less the hold id,
`ChildRunning`, `ReadInputError` and the job. These are uncompiled
estimates, so they are growth-audit triggers.

**Self-compile:**
- The fixed-input C differs in the two fragments' text only, with no
  allocation change. The line reads' wait is unchanged at run time.
- Measure with stage-2 compilers.
- Dispatch Seed CI.

## Landing 5's obligations

**A row for `CONCURRENCY_PLAN.md`'s "Cancelling natives" table:**

| Native | When cancelled |
| --- | --- |
| `read_input` | Returns `NothingYet`. A cancel wins only in the wait, which consumes nothing, so pending bytes and the wake byte stay. If a cancelled task's completed result is discarded, the job gives `Typed`'s bytes back and re-writes the wake byte, so nothing drops. |

**Also for landing 5:**
- `read_input`'s job, counted among the console readers admitted one at a
  time;
- a rule for a scope entered during another task's `run`, such as
  `ChildRunning`;
- keeping the resource refusal in impure tasks;
- **two entries waiting for one stop in flight.** After a leave during a
  stop, an entry waits on the wake pipe for the last post-stop check's one
  byte. With two entries waiting, as two tasks could once impure tasks may
  hold the terminal, the first wakes, enters and drains the byte; the
  second then waits on an empty pipe forever, instead of looking again and
  getting `InUse`. Nothing reaches it today, since impure tasks are
  rejected. Two fixes: a recheck period in the entry's wait, or a wake that
  every waiter sees rather than one byte the first consumes, such as a
  byte for each waiting entry, counted under the claim.

## Owner decisions

Keith accepted every recommendation below on 2026-11-28.

- **G25.** The scopes lend a `Terminal`, which `read_input` takes, so a
  call outside a scope or in a task cannot compile. **Recommended: yes.**
- **G26.** (b) `run` refuses inside a scope (`TerminalHeld`), with no
  arming through the swap. Rejected: (a) the plan's documented rule, and
  (c) vim's `:!`-style hand-back. **Recommended: (b).**
- **G27.** Clear IEXTEN (needed on macOS) and ICRNL (Enter is 13).
  **Recommended: both.**
- **G28.** No timeout cap. **Recommended: no cap.**
- **G29.** `./game &` and `bg` stop the program until `fg`.
  **Recommended: yes.**
- **G30.** One `TerminalError`, `OutputNotATerminal` documented as
  `with_alternate_screen`'s only, as `ReadError`'s `InvalidUtf8` is for
  `read_bytes`. **Recommended: one.**
- **G31.** A is raw mode with every restore; B the alternate screen.
  **Recommended: yes.**
- **G32.** `read_input` returns `TerminalInput`: EIO is `EndOfInput`, any
  other errno faults. **Recommended: yes.**
- **G33.** Approve a renamed-call wrapper that acts once before passing the
  call through, amending `blorp/AGENTS.md`'s "pass it through or return an
  injected failure" in landing A.
  - A stall serves "two fatal signals on two threads" and "a second Ctrl-Z
    in a slowed post-stop take".
  - A flush of the input queue serves "a key flushed between the wait and
    the read".

  Each makes a real interleaving deterministic, which a sleep cannot; the
  reviewer calls it a small extension. **Recommended: approve.**

**A follow-up for the plan:** a key decoder that carries an unfinished
escape sequence to the next result.

## Departures from the plan's requirements

- `read_input` takes the `Terminal`, and returns no `Result` (G25, G32).
- Arming through `run`'s swap is dropped (G26).
- "Document the timeout's cap" becomes no cap (G28).
- "SIGCONT re-enters it all" holds in the foreground. In the background the
  program stops, and entry in the background waits (G29).
- The prototype's TCSAFLUSH becomes `tcflush` with `TCSANOW`, so a handler
  never waits for output to drain.

## Adjacent problems, reported

- SIGSEGV from a fiber stack overflow leaves the terminal raw. Restoring it
  needs `sigaltstack`.
- A fault on the alternate screen writes its message to standard error
  there, and the SIGABRT handler then leaves the screen, so the user never
  sees the message (landing B's pty evidence). Showing it needs the fault
  path to give the terminal back before it writes, which ties
  `process.fault` to the terminal's state; it belongs with W6's `fault`
  row. Until then the README suggests redirecting standard error.
- A handler's escapes can interleave with a frame another thread is
  writing at that moment, so a few of the frame's bytes can land on the
  main screen. A handler runs on its own thread only between system calls,
  so only a write on another thread meets it.
