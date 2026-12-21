# Readiness Poller (Landing 8) and Multi-Carrier Fibers (Landing 7)

This plan specifies two runtime landings originally deferred in
[`CONCURRENCY_PLAN.md`](CONCURRENCY_PLAN.md) ("Landings", 7–8) and
[`NETWORKING_PLAN.md`](NETWORKING_PLAN.md) (§6, "Load on the HTTP server"):

1. **Landing 8 — Shared `kqueue`/`epoll` readiness poller:** replaces the
   blocking-pool helper thread per waiting TCP operation with a carrier-integrated
   readiness poller (`kqueue` on macOS, `epoll` + `eventfd` on Linux), moving
   all five TCP waiting operations off the blocking pool and removing the
   per-connection thread limit from `connection_ceiling()`.
2. **Landing 7 — Multi-carrier M:N fiber scheduling:** lets real-scheduler
   fibers migrate across `BLORP_THREADS` OS carrier threads (`main` as Carrier 0)
   with work stealing, while keeping `simulate` single-carrier deterministic and
   leaving `join.brp`'s pure work-stealing pool untouched.

## Motivation (Measured on `e9325dded`, macOS arm64)

After HTTP/stdlib/compiler cleanups cut HTTP allocations from 126 to 31 per
request (-75%) and user-space CPU in half (`10.4 -> 5.2 µs` at 100 connections),
profiling `blorp/scripts/http-load/run` with macOS `sample` and
`-DBLORP_IDLE_SPINS=0` shows where the remaining gap against the single-thread
C baseline (`baseline.c`) lives:

- **Idle spinning (`BLORP_IDLE_SPINS = 20000`):** 43% of retired instructions
  at 100 connections (`130k -> 75k` with `spin=0`), 54% at 10 connections, and
  75% at 1 connection (`535k -> 136k`, `30.0k -> 35.4k req/s`).
- **Per-connection blocking helpers & thread handoffs:** 65–82% of non-spin
  server CPU (`12.4–16.6 µs/req` system time vs C's `6.6 µs`), ~1,000 OS threads
  and `44.9 MiB` at 1,000 connections, macOS's 8,062-connection thread ceiling,
  and `blorp_kernel_lock` contention that collapses throughput past a few
  thousand connections (`NETWORKING_PLAN.md`, SN1).
- **Single carrier:** once I/O stops dominating, all impure fiber work
  (`3.7 µs/req` on plaintext, much more on JSON/HTML/TLS handlers) serializes on
  one OS thread regardless of `BLORP_THREADS`.

## Decisions Recorded (Keith, 2026-12-20)

- **D1 — Order:** Land **Landing 8 first, then Landing 7**. Landing 8 removes
  the dominant I/O and thread-count bottleneck on the simpler single-carrier
  base, with a multi-carrier-ready lock, generation tags, and poll-owner token
  so Landing 7 plugs directly into it.
- **D2 — Landing 8 I/O scope:** Move **all five TCP waiting operations**
  (`tcp.accept_each`, `tcp.receive`, `tcp.connect`, `tcp.send`,
  `tcp.discard_input`) onto the poller. Keep `console`, `terminal`, `fs`,
  `process`, `dns`, and `tls` on the blocking pool (macOS `kqueue` never reports
  named-FIFO writer close, `CONCURRENCY_PLAN.md:3991`; Linux `epoll` refuses
  regular files with `EPERM`; `/dev/tty` and PTYs have OS-specific readiness
  quirks; `stdin` cannot be set `O_NONBLOCK`).
- **D3 — Landing 7 carrier threads:** Use **dedicated carrier threads** sized by
  `BLORP_THREADS` (`main` = Carrier 0, `BLORP_THREADS - 1` worker carriers
  spawned lazily on the first real outermost scope; `BLORP_THREADS=1` stays
  single-carrier). Leave `join.brp` untouched so pure-only programs and the
  compiler incur zero complexity or TSan-fence risk, and `main` stays Carrier 0
  for future main-thread FFI pinning (`CONCURRENCY_PLAN.md:5627-5631`).
- **D4 — Outer cancel during `simulate` under Landing 7:** Keep `simulate(...)`
  **isolated and single-carrier deterministic**: copy `caller->cancelled` into
  the simulated root on entry, do **not** link the simulated root onto
  `caller->innermost`, and let `caller` observe any new outer cancel once
  `simulate` returns.

---

## Part 1: Landing 8 — Shared `kqueue`/`epoll` Readiness Poller

### 1.1 Architecture: Carrier-Integrated Poller (Multi-Carrier Ready)

A new fragment `POLLER_RUNTIME` in
`blorp/src/common/codegen/runtime/poller.brp` implements a Go `netpoll`-style
poller driven directly by `blorp_carrier_run` (zero extra OS threads in Landing
8; any carrier claiming the atomic `polling` token drives it in Landing 7).

#### Data Structures

```c
enum blorp_poller_event { BLORP_POLL_READ = 1, BLORP_POLL_WRITE = 2 };

/* Outcome of blorp_poller_wait: extends enum blorp_readiness with soft
   resource exhaustion (EMFILE/ENOMEM/ENOSPC) so TCP ops map it to OutOfResources. */
enum blorp_poller_result {
    BLORP_POLLER_READY,
    BLORP_POLLER_TIMED_OUT,
    BLORP_POLLER_CANCELLED,
    BLORP_POLLER_OUT_OF_RESOURCES,
    BLORP_POLLER_UNKNOWN
};

/* Lives on the waiting fiber's stack (zero heap allocation per wait).
   Unlinked from both its fd slot and the deadline heap under blorp_poller.lock
   before blorp_poller_wait returns. */
struct blorp_poller_wait {
    struct blorp_task *task;
    int fd;
    int events;                   /* BLORP_POLL_READ or BLORP_POLL_WRITE */
    int cancellable;              /* 1: accept/receive/connect; 0: send/discard_input */
    int has_deadline;             /* 1 when deadline is armed on monotonic clock */
    int64_t deadline;             /* monotonic ns (blorp_clock_now()) */
    uint64_t deadline_seq;        /* monotonic tie-breaker (never compare raw pointers) */
    uint64_t generation;          /* blorp_wait_arm generation */
    int armed;                    /* 1 while linked into slots[fd] (and deadlines) */
    struct blorp_poller_wait *prev;
    struct blorp_poller_wait *next;
    size_t deadline_slot;         /* index in blorp_poller.deadlines while armed */
};

/* Per-fd entry supporting multiple concurrent waiters (NW8a: two serve fibers
   watching the same Listener fd concurrently in one first:). Generation counters
   increment on every registration (0->1) and deletion (1->0) so stale events
   from a kevent/epoll_wait call in flight across cancel + fd reuse are dropped. */
struct blorp_poller_slot {
    struct blorp_poller_wait *readers;
    struct blorp_poller_wait *writers;
    int registered_mask;          /* BLORP_POLL_READ | BLORP_POLL_WRITE in OS poller */
#if defined(__APPLE__)
    uintptr_t read_gen;           /* packed into kevent.udata for EVFILT_READ */
    uintptr_t write_gen;          /* packed into kevent.udata for EVFILT_WRITE */
#else
    uint32_t gen;                 /* packed into epoll_event.data.u64 = (gen<<32)|fd */
#endif
};

/* Sentinel epoll_event.data.u64 for wake_fd (never collides with valid fd >= 0). */
#define BLORP_POLLER_WAKE_TAG UINT64_MAX

struct blorp_poller_state {
    struct blorp_kernel_lock lock; /* leaf lock (level 8): guards slots, deadlines, init */
    atomic_int fd;                 /* kqueue fd or epoll fd; -1 until lazy init (rel/acq) */
#if !defined(__APPLE__)
    atomic_int wake_fd;            /* eventfd(0, EFD_NONBLOCK|EFD_CLOEXEC); -1 until init */
#endif
    struct blorp_poller_slot *slots;      /* libc realloc/free (outside Blorp allocator) */
    size_t slots_capacity;
    struct blorp_poller_wait **deadlines; /* binary min-heap by (deadline, deadline_seq) */
    size_t deadlines_count;
    size_t deadlines_capacity;
    uint64_t deadline_armed;       /* monotonic sequence for deadline tie-breaking */
    atomic_size_t waiter_count;    /* armed waiters; incremented on link, decremented on unlink */
    atomic_int sleeping;           /* 1 while a carrier is blocked in kevent/epoll_wait */
    atomic_int polling;            /* exclusive poll token: 1 while any kevent/epoll_wait runs */
    _Atomic uint64_t wake_epoch;   /* unified seq_cst Dekker epoch for poller wakes */
};
```

#### Key Invariants & Edge Cases

1. **Lazy, retryable initialization with atomic fd publication (NO `pthread_once`):**
   - `blorp_poller_ensure_ready()` runs under `blorp_poller.lock`. If
     `atomic_load_explicit(&blorp_poller.fd, memory_order_relaxed) < 0`:
     - **macOS:** `kq = kqueue()`, `fcntl(kq, F_SETFD, FD_CLOEXEC)` — **never**
       `blorp_process_private()`, because `fcntl(kq, F_DUPFD_CLOEXEC, 3)` fails
       on kqueue descriptors on macOS (and XNU automatically closes kqueue fds on
       `fork()`). Register `EVFILT_USER` (`ident = 1`, `EV_ADD | EV_CLEAR |
       EV_RECEIPT`) passing `&zero_ts` (retrying `EINTR`). Publish
       `atomic_store_explicit(&blorp_poller.fd, kq, memory_order_release)`.
     - **Linux:** `epfd = epoll_create1(EPOLL_CLOEXEC)` and `efd = eventfd(0,
       EFD_NONBLOCK | EFD_CLOEXEC)`. Register `efd` with `EPOLLIN` and
       `ev.data.u64 = BLORP_POLLER_WAKE_TAG`. Publish `wake_fd` (`release`) then
       `fd` (`release`).
   - Transient failures (`EMFILE`, `ENFILE`, `ENOMEM`) close any partial fd,
     leave `fd == -1`, return `BLORP_POLLER_OUT_OF_RESOURCES`, and retry cleanly
     once descriptors free.
   - `blorp_poller_wake()` loads `fd` (`acquire`; and `wake_fd` on Linux) without
     `blorp_poller.lock`: if `< 0`, returns immediately (TSan-clean); otherwise
     triggers `EVFILT_USER` (`NOTE_TRIGGER`, `&zero_ts`, retrying `EINTR`) or
     writes `uint64_t one = 1` to `wake_fd` (retrying `EINTR`, ignoring
     `EAGAIN`).
2. **Add-on-park / Del-on-leave with per-fd waiter lists (NW8a) & generation tags:**
   - Guard `fd < 0` → `BLORP_POLLER_UNKNOWN` before indexing `slots`.
   - `slots` and `deadlines` use libc `realloc`/`free` (outside Blorp's leak
     allocator). Any `realloc` failure leaves state untouched and returns
     `BLORP_POLLER_OUT_OF_RESOURCES` **before** calling `blorp_wait_arm`.
   - **macOS `kqueue`:**
     - `readers` `0 -> 1`: increment `slot->read_gen` (skipping 0 if needed),
       `EV_SET(&ch, fd, EVFILT_READ, EV_ADD | EV_ONESHOT | EV_RECEIPT, 0, 0,
       (void *)slot->read_gen)`, call `kevent(kq, &ch, 1, &res, 1, &zero_ts)`
       retrying `EINTR`. Check `res.flags & EV_ERROR`: `data == 0` = ok;
       `ENOMEM`/`EMFILE`/`ENFILE` → `OUT_OF_RESOURCES`; other errno → `UNKNOWN`.
     - `readers` `1 -> 0` before fire (cancel/timeout): if `registered_mask &
       BLORP_POLL_READ`, call `EV_DELETE` with `&zero_ts` (ignoring
       `ENOENT`/`EBADF`), clear `BLORP_POLL_READ`, increment `slot->read_gen`.
     - On `kevent` output `(fd, EVFILT_READ, udata)` under `blorp_poller.lock`:
       **drop if `!(slot->registered_mask & BLORP_POLL_READ)` or `(uintptr_t)udata
       != slot->read_gen`** (defeats stale events across cancel + fd reuse!).
       Otherwise clear `BLORP_POLL_READ`, increment `slot->read_gen`, pop all
       `readers` (unlinking each from `deadlines`, setting `armed = 0`,
       decrementing `waiter_count`), call lock-free `blorp_wait_end(fiber, gen,
       BLORP_POLLER_READY)` *while holding `blorp_poller.lock`* (preventing the
       stack-allocated `wait` from unwinding before `blorp_wait_end` completes),
       and collect `BLORP_WAIT_QUEUE` winners into a stack/local array. Enqueue
       winners **after releasing `blorp_poller.lock`**.
     - Symmetrical for `EVFILT_WRITE` / `writers` / `write_gen`.
   - **Linux `epoll`:**
     - Maintain `want_mask = (readers ? R : 0) | (writers ? W : 0)`. On any
       change in `want_mask` (`0 -> nz`, `nz -> nz`, `nz -> 0`), increment
       `slot->gen` and apply `EPOLL_CTL_ADD` / `EPOLL_CTL_MOD` / `EPOLL_CTL_DEL`
       (level-triggered, `ev.data.u64 = ((uint64_t)slot->gen << 32) | (uint32_t)fd`,
       `ev.events = (R ? EPOLLIN : 0) | (W ? EPOLLOUT : 0)`). Ignore
       `ENOENT`/`EBADF` on `DEL`. Error mapping: `ENOSPC`/`ENOMEM` →
       `OUT_OF_RESOURCES`; `EBADF`/`EPERM`/`EINVAL` → `UNKNOWN`.
     - On `epoll_wait` output `e`: if `e.data.u64 == BLORP_POLLER_WAKE_TAG`,
       drain `wake_fd` (`read` until `EAGAIN`) and continue. Otherwise unpack
       `fd = (int)(uint32_t)e.data.u64` and `ev_gen = (uint32_t)(e.data.u64 >> 32)`.
       Under `blorp_poller.lock`, **drop if `ev_gen != slot->gen` or
       `slot->registered_mask == 0`**. Compute `fire_read = (e.events &
       (EPOLLIN | EPOLLERR | EPOLLHUP))`, `fire_write = (e.events & (EPOLLOUT |
       EPOLLERR | EPOLLHUP))` (never wake `EPOLLOUT`-only on `EPOLLRDHUP`). Pop
       fired list(s), immediately sync OS registration via `MOD`/`DEL` +
       `slot->gen++`, claim each popped waiter via `blorp_wait_end`, release
       `blorp_poller.lock`, and enqueue `BLORP_WAIT_QUEUE` winners.
3. **Exclusive `polling` token + never holding `blorp_poller.lock` across syscalls:**
   - **Every** call to `kevent`/`epoll_wait` (both nonblocking `timeout = 0` at
     top of pass AND blocking idle wait) MUST acquire the exclusive token
     `atomic_exchange_explicit(&blorp_poller.polling, 1, memory_order_acquire) == 0`
     and release it with `memory_order_release` when done (after draining events
     and firing expired monotonic deadlines).
   - Blocking `kevent`/`epoll_wait` runs **without** `blorp_poller.lock` so
     other carriers (in L7) can register, cancel, and unlink concurrently.
   - `blorp_poller_poll_nowait()` runs at the top of every `blorp_carrier_run`
     pass whenever `waiter_count > 0`, preventing yielding fibers from starving
     socket readiness or deadlines.
4. **Separate monotonic deadline min-heap (safe under `simulate`):**
   - Socket deadlines live exclusively in `blorp_poller.deadlines` (ordered by
     `(deadline, deadline_seq)` on `blorp_clock_now()`), **never** in
     `scheduler->timers`.
   - `blorp_poller.waiter_count` increments on link and decrements immediately
     on **unlink** (`armed: 1 -> 0` under `blorp_poller.lock`), while
     `scheduler->poller_waits` (`atomic_size_t`) increments on enter and
     decrements on resume (matching `scheduler->jobs`, counted in
     `blorp_scheduler_in_flight`). Thus a suspended outer scheduler's fired
     socket never leaves a stale `waiter_count > 0` during `simulate`.
   - Under `BLORP_CLOCK_VIRTUAL` (`simulate`), when `in_flight` is true, the
     poller sleep timeout comes **strictly** from `blorp_poller.deadlines[0]`
     (infinite if empty) — never from virtual `scheduler->timers[0]`.
   - Timeouts never fire early: `epoll_wait` rounds up `(remaining_ns + 999999)
     / 1000000` and caps at `86400 s`; `kevent` caps `tv_sec` at `86400`;
     `blorp_poller_fire_deadlines` checks `blorp_clock_now() >= wait->deadline`.
   - If `has_deadline && deadline <= blorp_clock_now()` on entry to
     `blorp_poller_wait`, yield once (`blorp_task_yield`) and return
     `BLORP_POLLER_TIMED_OUT` so 0-timeout retry loops cannot starve sibling
     fibers.
   - Poller completions route to `wait->task->scope->scheduler` (via
     `blorp_inbox_push` / `blorp_turn_route`, preserving `batch` Fisher–Yates
     shuffle and suspended-scheduler isolation).
5. **Unified `seq_cst` Dekker wakeup handshake (TSan-clean, zero fences):**
   - Helper `blorp_poller_notify()` performs:
     ```c
     atomic_fetch_add_explicit(&blorp_poller.wake_epoch, 1, memory_order_seq_cst);
     if (atomic_load_explicit(&blorp_poller.sleeping, memory_order_seq_cst) != 0)
         blorp_poller_wake();
     ```
   - `blorp_poller_notify()` is called on **all** state transitions that must
     interrupt a sleeping poller:
     1. `blorp_inbox_push` (after queuing a completed blocking/pool task);
     2. `blorp_poller_wait` whenever a new deadline becomes heap root
        `deadlines[0]`;
     3. `blorp_timers_push` whenever a new monotonic timer becomes heap root
        `timers[0]`;
     4. In L7: `blorp_carriers_wake_root()` (outermost scope `children == 0`)
        and `blorp_carriers_wake_one()` (when ready work is pushed and no
        carrier is waiting on `blorp_carrier_idle`, or when waking a sleeping
        poller to take ready work).
   - Carrier entering blocking poller sleep (holding `polling == 1`):
     1. Read `observed = atomic_load_explicit(&blorp_poller.wake_epoch,
        memory_order_seq_cst)` **before** checking `pending_inbox`,
        `global_ready`, `poller.deadlines[0]`, `scheduler->timers[0]`, and
        `scope->children`.
     2. If `scheduler->jobs > 0` (blocking/pool helpers in flight), optionally
        spin briefly on `blorp_inbox.idle.epoch`; if `scheduler->jobs == 0`
        (pure network wait), **skip spinning completely**!
     3. Store `atomic_store_explicit(&blorp_poller.sleeping, 1,
        memory_order_seq_cst)`.
     4. Recheck `atomic_load_explicit(&blorp_poller.wake_epoch,
        memory_order_seq_cst) != observed`; if moved, clear `sleeping = 0`,
        release `polling`, and loop without blocking!
     5. Call `kevent`/`epoll_wait(timeout)`. On return, clear `sleeping = 0`,
        drain events & deadlines, release `polling`, and route woken turns.
6. **Cancellation, lock order & stack lifetime:**
   - Add `BLORP_TASK_WAIT_POLLER` to `enum blorp_task_wait` and
     `struct blorp_poller_wait *poller_wait` to `struct blorp_task` (gated by
     `#ifdef BLORP_POLLER_RUNTIME`).
   - **Strict lock order (L8 and L7 alike):** always acquire `blorp_task_lock(self)`
     (level 7; no-op in L8, sharded lock in L7) **before** `blorp_poller.lock`
     (level 8), on park, resume, and cancel alike.
   - On entry to `blorp_poller_wait`:
     1. If `cancellable && blorp_task_is_cancelled(self)`: return
        `BLORP_POLLER_CANCELLED` (caller decides whether to look once more or
        yield).
     2. Lock `blorp_task_lock(self)`, then `blorp_poller.lock`:
        - Re-check `cancellable && blorp_task_is_cancelled(self)` under lock
          (unlock both & return `CANCELLED` if set).
        - Ensure poller ready + grow `slots`/`deadlines` + register OS event
          **before** calling `blorp_wait_arm` (so any `OUT_OF_RESOURCES`/
          `UNKNOWN` failure leaves no armed wait).
        - Arm `generation = blorp_wait_arm(self->fiber)`, link `wait` into
          `slots[fd]` (and `deadlines` if `has_deadline`), increment
          `waiter_count` and `scheduler->poller_waits`, publish `self->wait =
          BLORP_TASK_WAIT_POLLER`, `self->poller_wait = &wait`,
          `self->generation = generation`. Record `tightened = (has_deadline &&
          wait.deadline_slot == 0)`.
        - Unlock `blorp_poller.lock`, then `blorp_task_lock(self)`.
     3. If `tightened`, call `blorp_poller_notify()`.
     4. Call `blorp_fiber_park(self->fiber)`.
     5. On resume: read `outcome = blorp_wait_outcome(self->fiber, generation)`.
        Lock `blorp_task_lock(self)`, then `blorp_poller.lock`: if `wait.armed`
        is still 1 (defensive), unlink it; decrement `scheduler->poller_waits`;
        clear `self->poller_wait = NULL`, `self->wait = BLORP_TASK_NOT_WAITING`;
        unlock `blorp_poller.lock`, then `blorp_task_lock(self)`. Return
        `outcome`.
   - `blorp_poller_cancel(task)` (called while holding `blorp_task_lock(task)`):
     locks `blorp_poller.lock`, checks `wait != NULL && wait->armed &&
     wait->cancellable`, unlinks `wait` (decrementing `waiter_count` and
     deleting OS event if list emptied), calls `claim = blorp_wait_end(fiber,
     gen, BLORP_POLLER_CANCELLED)`, unlocks `blorp_poller.lock`, and returns
     `claim` (caller enqueues if `BLORP_WAIT_QUEUE`).

### 1.2 Wiring the 5 TCP Operations (`tcp.brp`, `system.brp`, `native_jobs.brp`, `emit.brp`)

Refactor `tcp.brp` so `connect`, `send`, and `discard_input` share the same
wait-callback pattern `blorp_tcp_receive_with` (`tcp.brp:282`) already uses:

- **Off-fiber (`blorp_task_current() == NULL`):** calls `blorp_wait_socket` in
  place (unchanged; `tcp_suite` and non-fiber programs keep identical C).
- **On-fiber (`blorp_task_current() != NULL`):**
  1. **`tcp.accept_each` (`blorp_tcp_accept_wait`):** calls
     `blorp_poller_wait(self, listener, BLORP_POLL_READ, NULL, 1)`. Maps
     `OUT_OF_RESOURCES`/`UNKNOWN` → `BLORP_READINESS_UNKNOWN` (triggering the
     5 ms→1 s backoff), `CANCELLED` → `BLORP_READINESS_CANCELLED`, `READY` →
     `BLORP_READINESS_READY`.
  2. **`tcp.receive` (`blorp_tcp_receive_wait_poller`):** `blorp_tcp_look` runs
     inline on the fiber; wait callback calls `blorp_poller_wait(self, fd,
     BLORP_POLL_READ, &deadline, 1)`. Preserves buffer-before-cancel and final
     look on timeout/cancel; maps `OUT_OF_RESOURCES` → `BLORP_TCP_OUT_OF_RESOURCES`.
  3. **`tcp.connect` (`blorp_tcp_connect_call`):** if `blorp_task_is_cancelled(
     self)` before opening socket, call `blorp_task_yield(self)` and return
     `BLORP_TCP_CANCELLED` (matching `blorp_task_run_launch` and
     `system_job_test.c:645`). Otherwise runs nonblocking socket creation +
     `connect()` inline; on `EINPROGRESS`/`EINTR`, loops on `blorp_poller_wait(
     self, fd, BLORP_POLL_WRITE, &deadline, 1)`. On `READY`, checks
     `getsockopt(SO_ERROR)` AND defensively checks `getpeername()` when
     `SO_ERROR == 0` (if `ENOTCONN` and `SO_ERROR == 0`, continues waiting
     until `deadline` — eliminating stale-event half-connected sockets!).
  4. **`tcp.send` (`blorp_tcp_send_call`):** tries nonblocking `send()` inline
     on the fiber; on `EAGAIN`/`EWOULDBLOCK`, parks on `blorp_poller_wait(self,
     fd, BLORP_POLL_WRITE, &deadline, 0)` (**never cancelled**, matching
     `system_job_test.c:842`). Preserves single monotonic deadline across partial
     writes and `RESET`/`TIMED_OUT`/`OUT_OF_RESOURCES` (`decode_connection_error`
     in `standard_library/network/tcp.brp:230-238` already decodes
     `BLORP_TCP_OUT_OF_RESOURCES`).
  5. **`tcp.discard_input` (`blorp_tcp_discard_input_call`):** extracts
     `uint8_t dropped[4096]` into `static BLORP_NOINLINE enum blorp_tcp_look
     blorp_tcp_discard_drain(...)` (matching `blorp_tcp_look` so parked fibers
     never keep 4 KiB on their stacks); on `EAGAIN`/`EWOULDBLOCK`, parks on
     `blorp_poller_wait(self, fd, BLORP_POLL_READ, &deadline, 0)` (**never
     cancelled**, safe during HTTP `SIGTERM` linger).
- **Fragment selection (`emit.brp`, `system.brp`):**
  - Replace `TcpReceiveOnFiber` with `TcpOnPoller` covering `TcpReceive`,
    `TcpConnect`, `TcpSend`, `TcpDiscardInput`.
  - Add `requirements.poller: Bool` = `requirements.fibers &&
    (requirements.accepts_connections || any TcpOnPoller op present)`.
  - Emit `#define BLORP_POLLER_RUNTIME 1` + forward declarations before
    `SCHEDULER_RUNTIME`, and `POLLER_RUNTIME` right after `SCHEDULER_RUNTIME`,
    only when `requirements.poller` is True. Programs without fibers or without
    TCP emit **byte-identical C**.

### 1.3 Simplifying `connection_ceiling.brp` & Updating Tests/Docs

- With all 5 TCP ops off the blocking pool, each connection holds **0 helper
  threads**, **1 descriptor** (its socket), and (on Linux) **2 memory mappings**
  (fiber stack + guard):
  - `BLORP_CONNECTION_DESCRIPTORS = 1`, `BLORP_CONNECTION_MAPPINGS = 2`,
    `BLORP_CONNECTION_RESERVE = 128` (covers poller 1–2 fds + bounded pool 32
    fds + listeners + spares; DNS/TLS are reserved separately in `share`).
  - Delete `BLORP_CONNECTION_THREADS` and all OS thread-limit/count readers
    (`kern.num_taskthreads`, `proc_pidinfo`, `RLIMIT_NPROC`, `/proc/self/status`,
    `/proc/loadavg`, `threads-max`, cgroup `pids.max` — ~160 lines removed).
  - macOS ceiling rises from ~8,062 to ~122,740; Linux CI ceiling rises from
    ~65,401 to ~130,900.
- Update `blorp/standard_library/network/tcp.brp` (`OutOfResources.to_string()`
  and `connection_ceiling()` doc), `blorp/standard_library/README.md`,
  `blorp/NETWORKING_PLAN.md`, `tcp_accept_suite.brp`/`tcp_accept_test.c`, and
  `system_job_suite.brp`/`system_job_test.c` (which also feeds `exit_suite.brp`:
  include `POLLER_RUNTIME`, adapt `CASE(tcp)` / `start_failures` /
  `withdrawn_*` / `cancelled_*` to test poller paths with 0 blocking helpers).

---

## Part 2: Landing 7 — Multi-Carrier M:N Fiber Scheduling

### 2.1 Fiber Migration & TLS Safety (L7a)

Because a Blorp program compiles as a single C translation unit, `-O2` can hoist
any `_Thread_local` address or `__errno_location()` (`__attribute__((const))`)
across `blorp_fiber_swap`. Every fiber-reachable TLS and `errno` path is audited
and guarded:

1. **`#ifndef BLORP_NOINLINE` in `KERNEL_LOCK_RUNTIME` (`fiber.brp:1`):**
   defined before `blorp_kernel_lock`/`unlock` so suites omitting `MEMORY_RUNTIME`
   (`blocking_suite.brp`, `fs_suite.brp`) compile cleanly.
2. **All runtime `_Thread_local` accesses via `BLORP_NOINLINE` helpers:**
   - `blorp_task_running` → `BLORP_NOINLINE blorp_task_running_get()` /
     `blorp_task_running_set()` (used by `blorp_task_current`,
     `blorp_task_cancelled`, `blorp_task_pool_mode`, `blorp_mock_slot`,
     `scheduler_test.c:1930`, `exit_test.c:234`).
   - `blorp_fiber_thread` → `BLORP_NOINLINE blorp_fiber_thread_context()`.
   - `blorp_fiber_transfer` → `static BLORP_NOINLINE`, reloading
     `blorp_fiber_thread_context()` after `blorp_fiber_swap` (ensuring ASan
     re-reads `&from->resumer->stack_bottom` cleanly).
   - `blorp_kernel_lock` / `blorp_kernel_unlock` → `BLORP_NOINLINE` so
     `blorp_kernel_locks_held` is never hoisted across a switch.
   - `blorp_thread_simulation_depth` → `BLORP_NOINLINE` helpers
     `blorp_simulation_depth_get()`, `_enter()`, `_leave()` (replacing direct
     reads/writes in `join.brp:446, 579` and `scheduler.brp:910-912, 1024`).
   - `blorp_mock_root` (`mocking.brp:113-116`): always `_Thread_local` whenever
     `thread_pool.or(fibers)` is True.
   - `blorp_memory_mine` and `blorp_release_state`: already `BLORP_NOINLINE` /
     `BLORP_COLD` and never switch fibers.
3. **All fiber-reachable `errno`-touching helpers marked `BLORP_NOINLINE`:**
   - `blorp_tcp_look`, `blorp_tcp_discard_drain`, `blorp_tcp_accept`,
     `blorp_tcp_socket`, `blorp_tcp_send_try`, `blorp_tcp_connect_try`,
     `blorp_fiber_map`, `blorp_fiber_destroy`, `blorp_clock_now`,
     `blorp_string_print_error` (`DebugLogLine`), `blorp_tls_random`,
     `blorp_connection_ceiling`, and all `InPlace` `errno`-reading natives
     (`blorp_system_random_seed`, `blorp_clock_elapsed`,
     `blorp_clock_unix_seconds`, `blorp_terminal_size`, `blorp_tcp_listen`,
     `blorp_tcp_close`, `blorp_tcp_finish_sending`, `blorp_tcp_local_port`,
     `blorp_tcp_peer_address`, `blorp_tcp_peer_port`, `blorp_test_record`).
4. **Migratable vs. pinned fibers (`fiber.brp`) + safe ASan poisoning:**
   - Add `int pinned;` to `struct blorp_fiber_context`:
     - `pinned == 1` (used by `simulate` fibers and `fiber_suite`'s existing
       pinning refusal tests): enforces `to->thread == from->thread` and
       `fiber->context.carrier == carrier`.
     - `pinned == 0` (real-scheduler fibers): `blorp_fiber_run` updates
       `fiber->context.carrier = carrier` and `blorp_fiber_transfer` updates
       `to->thread = from->thread` on every resume.
   - **ASan poison safety:** NEVER poison a stack that will be `munmap`ped
     (`fiber.brp:528-530` skips unpoisoning fresh `mmap`s, so poisoning before
     `munmap` would leave stale poisoned shadow on address reuse!). Instead,
     only poison stacks that are actually pushed into a cache (and in L7c,
     pushing into the carrier's local `stack_cache` needs no global lock at all,
     so ASan poisoning never holds `blorp_fiber_cache_lock`!).
5. **Fix `ConcurrentList` worker race (`emit.brp:3077-3082`):**
   - Change `int64_t next` in `append_fiber_list_job` to `_Atomic int64_t next`
     and rewrite the loop as:
     ```c
     for (;;) {
         const int64_t index = atomic_fetch_add_explicit(&slots->next, 1, memory_order_relaxed);
         if (index >= slots->values->length) break;
         /* step */
     }
     ```
     (never `while (load < len)` + `fetch_add`, which can overrun `length`).

### 2.2 Thread-Safe Scheduler Core & Static Acyclic Lock Hierarchy (L7b)

**Fundamental rule (no dynamic `blorp_kernel_lock`):** `blorp_kernel_unlock`
touches `lock->sleep` *after* releasing `lock->state = FREE` (`fiber.brp:55-58`)
and embeds `pthread_mutex_t` + `pthread_cond_t` with no `destroy`. Therefore
`struct blorp_kernel_lock` is **NEVER embedded inside stack- or heap-allocated
`blorp_scope`, `blorp_task`, or `blorp_tcp_serving`**. All scheduler locks are
**static** (or static sharded tables), eliminating unlock UAFs, TSan mutex
leaks, and per-connection memory bloat.

#### Strict Acyclic Lock Order (Never Held Across `blorp_fiber_swap`)

1. `stdio` locks (`exit_interrupted`)
2. `fs` ended-pipe / `terminal` setup mutex
3. `blorp_process_fork_lock`
4. `terminal` claim
5. *(Barrier: never hold any lock 1–4 while acquiring any kernel lock below, and
   never call `blorp_blocking_submit` — which may take `blorp_process_fork_lock`
   when spawning a cancel pipe — while holding any kernel lock 6–8!)*
6. **`blorp_tree_lock`** (1 static `blorp_kernel_lock`) — guards scope-tree
   structure & lifecycle: `scope->last`, `scope->open`, `scope->cancelled`,
   `scope->children`, `scope->cancel_pins`, `scope->parent_waiting`,
   `scope->join`, `task->innermost`, `task->finished`.
7. **`blorp_task_locks[64]`** (static sharded `blorp_kernel_lock`, indexed by
   `((uintptr_t)task >> 6) & 63`) — guards a task's wait & fiber slot:
   `task->wait`, `task->job`, `task->poller_wait`, `task->generation`,
   `task->fiber`. *(Never acquire two task locks simultaneously.)*
8. **Leaf locks (never acquire another scheduler lock while holding these):**
   - `blorp_timers_lock` (real scheduler's monotonic timer heap + `armed` +
     `race->deadline_place`)
   - `blorp_poller.lock` (fd slots, OS poller calls, poller deadline heap)
   - `blorp_admission.lock` (console `holder`, `holder_state`, `waiting` queue)
   - `blorp_tcp_places.lock` (`live`, `waiting` queue, `scheduler->places`)
   - `blorp_serving_locks[16]` (static sharded, guards `serving->live`,
     `ended`, `admitting`, `admission`)
   - `carrier->queue_lock` / `blorp_global_ready.lock` / `blorp_inbox.lock`
   - `blorp_blocking` lock, `blorp_fiber_cache_lock`, `blorp_console_line_lock`
9. **`blorp_carrier_idle.mutex`** (pure leaf lock — never acquires any lock
   1–8 inside it; re-checks only atomic counts `global_ready_count`,
   `pending_inbox_count`, `carrier->local_count`, `timers_count`,
   `waiter_count`, `live`, and `blorp_carrier_idle.epoch`).

#### Concrete Protocol for Every Multi-Carrier Operation

1. **Atomic counters & flags:**
   - `struct blorp_scheduler`: `atomic_size_t jobs`, `atomic_size_t live`,
     `atomic_size_t poller_waits`, `atomic_int running_carriers`, and
     `struct blorp_task_queue pending_inbox` (guarded by static
     `blorp_inbox.lock`).
   - `struct blorp_task`: `atomic_int cancelled`, `int finished` (guarded by
     `blorp_tree_lock`).
   - `struct blorp_race`: `atomic_ptrdiff_t winner` (`BLORP_RACE_UNDECIDED ->
     winner` via `atomic_compare_exchange_strong`).
2. **Scope lifecycle, `cancel_pins`, and `blorp_scope_wait` (zero lost wakeups,
   zero UAFs, preserves `scope->children == SPAWNED`):**
   - `blorp_scope_open`: initializes `scope->open = 1`, `scope->children = 0`,
     `scope->cancel_pins = 0`, `scope->parent_waiting = 0`. Under
     `blorp_tree_lock`: if `parent != NULL`, copies `scope->cancelled =
     atomic_load(&parent->cancelled)` and pushes `scope` onto
     `parent->innermost`.
   - `blorp_scope_start`: increments `scheduler->live` and `blorp_fibers_live`
     and (under `blorp_tree_lock`) increments `scope->children++` and links
     `task` onto `scope->last` **before** enqueueing `task`!
   - `blorp_scope_wait` (on fiber): under `blorp_tree_lock`, sets
     `scope->open = 0`; if `scope->children == 0 && scope->cancel_pins == 0`,
     pops `scope` from `parent->innermost`, unlocks `blorp_tree_lock`, and
     returns without parking! Otherwise sets `scope->parent_waiting = 1`,
     `scope->join = blorp_wait_arm(self->fiber)`, unlocks `blorp_tree_lock`,
     and calls `blorp_fiber_park(self->fiber)`. On resume, pops `scope` from
     `parent->innermost` under `blorp_tree_lock`.
   - `blorp_scope_count_down` (and `blorp_scope_unpin`): under
     `blorp_tree_lock`, decrements `scope->children` (or `scope->cancel_pins`).
     If `!scope->open && scope->children == 0 && scope->cancel_pins == 0`:
     - If `scope->parent != NULL && scope->parent_waiting`: copy `parent`,
       `parent_fiber = parent->fiber`, `join = scope->join` into locals, clear
       `scope->parent_waiting = 0`, **unlock `blorp_tree_lock`**, then call
       `claim = blorp_wait_end(parent_fiber, join, 0)` and enqueue `parent` if
       `BLORP_WAIT_QUEUE` (never touching `scope` again after unlocking!).
     - Else if `scope->parent == NULL` (outermost scope): unlock
       `blorp_tree_lock` and call `blorp_carriers_wake_root()`.
3. **Pinned `blorp_scope_cancel` (zero task/scope UAFs):**
   - Acquire `blorp_tree_lock` (level 6). Walk the entire reachable subtree
     iteratively using a local heap worklist (no intrusive `scope->pending`):
     - Skip scopes with `s->cancelled` or `(!s->open && s->children == 0 &&
       s->cancel_pins == 0)`.
     - Set `s->cancelled = 1`, increment `s->cancel_pins++`, record `s` in
       local `pinned_scopes[]`.
     - If `s->race != NULL`: CAS `s->race->winner` from `UNDECIDED` to
       `TIMEOUT`, record `s->race` in `races_to_disarm[]`.
     - For each `t` in `s->last`: if `t->finished` skip; if `t != self`, set
       `atomic_store(&t->cancelled, 1)` and record `t` in `tasks_to_cancel[]`;
       push every scope in `t->innermost` onto the walk stack.
   - Unlock `blorp_tree_lock`. While `cancel_pins > 0`, **no pinned scope can
     return from `blorp_scope_wait`**, **no `blorp_scope_release_finished` can
     free tasks from it**, and **every pointer in `races_to_disarm[]` and
     `tasks_to_cancel[]` stays live**.
   - Outside `blorp_tree_lock`:
     - For each `race` in `races_to_disarm[]`: lock `timers_lock` (level 8),
       if `race->deadline_place == BLORP_DEADLINE_ARMED`, remove `&race->deadline`
       from `timers` and set `deadline_place = BLORP_DEADLINE_SPENT`, unlock
       `timers_lock`, then call `blorp_scope_count_down(&race->scope)`.
     - For each `t` in `tasks_to_cancel[]`: lock `blorp_task_lock(t)` (level 7),
       if `t->fiber != NULL`, cancel `t`'s active wait (all subsystem locks are
       level 8 leaf locks!), unlock `blorp_task_lock(t)`, and enqueue `t` if
       `claim == BLORP_WAIT_QUEUE`.
     - Release every `s` in `pinned_scopes[]` by calling `blorp_scope_unpin(s)`.
4. **`blorp_task_finish` vs `blorp_scope_release_finished` (zero UAF):**
   - `blorp_task_finish(task)`:
     1. Cache `scope = task->scope; scheduler = scope->scheduler;`.
     2. Under `blorp_task_lock(task)`: `fiber = task->fiber; task->fiber = NULL;`.
     3. Call `blorp_fiber_destroy(fiber)`.
     4. Decrement `scheduler->live` and `blorp_fibers_live`.
     5. Under `blorp_tree_lock`: set `task->finished = 1` AND run the
        `scope->children` count-down in the **same critical section**; unlock
        `blorp_tree_lock` and never touch `task` or `scope` again.
   - `blorp_scope_release_finished(scope, release)`: under `blorp_tree_lock`, if
     `scope->cancel_pins > 0` unlock and return `0`; otherwise unlink every
     `task` with `task->finished != 0` into a local list, unlock
     `blorp_tree_lock`, free each item via `release(task)`, and return the count
     freed (so `serving->ended` only decrements by the exact count freed).
5. **Race deadlines (`blorp_race_open`, `blorp_timers_fire`, `blorp_race_wait`):**
   - `race->deadline_place` is guarded **exclusively** by `timers_lock` (level 8).
   - `blorp_race_open` holds `blorp_tree_lock` (6) -> `timers_lock` (8) to
     atomically verify `!race->scope.cancelled`, increment `race->scope.children++`,
     push `&race->deadline` onto `timers`, and set `deadline_place = ARMED`
     (calling `blorp_poller_notify()` / timer-sleeper wake outside locks if it
     became `timers[0]`).
   - `blorp_timers_fire` holds ONLY `timers_lock` (8): pops due entries,
     transitions `deadline_place: ARMED -> DUE` for deadlines or calls
     `blorp_wait_end` for sleepers (handling `QUEUE`, `WOKEN`, and `LOST`
     cleanly — never aborting on `WOKEN`/`LOST`!), unlocks `timers_lock`, and
     enqueues `QUEUE` winners + `DUE` deadlines.
   - `blorp_race_wait` checks `blorp_timers_hold` under `timers_lock`.
6. **All wait/cancel paths handle `BLORP_WAIT_WOKEN` & avoid lock inversion:**
   - `blorp_task_cancel_claim` returns `enum blorp_wait_claim` without aborting
     on `BLORP_WAIT_WOKEN`; callers unlink timers/admission and pass admission
     whenever `claim != BLORP_WAIT_LOST`, and enqueue only on `BLORP_WAIT_QUEUE`.
   - `blorp_admission_pass` aborts only on `BLORP_WAIT_LOST` (preserving the
     `admission_lost` refusal test) and handles `BLORP_WAIT_WOKEN` cleanly.
   - `blorp_task_sleep` resets `self->wait = BLORP_TASK_NOT_WAITING` under
     `blorp_task_lock(self)` on resume.
   - `blorp_task_run_job_as` avoids holding `blorp_task_lock(self)` across
     `blorp_blocking_submit` (which can acquire `blorp_process_fork_lock`,
     level 3!):
     1. Under `blorp_task_lock(self)`: read `cancelled = atomic_load(&self->cancelled)`,
        set `job->waiter = self->fiber`, `job->generation = blorp_wait_arm(self->fiber)`,
        unlock `blorp_task_lock(self)`. If `self` holds console admission,
        transition `blorp_admission.state` from `ADMITTED` → `JOB`/`INPUT_JOB`
        under `blorp_admission.lock` **before** calling `blorp_blocking_submit`
        (so a concurrent `blorp_root_wait` can never defer an already-submitting
        holder).
     2. Increment `scheduler->jobs`, call `blorp_blocking_submit(job, cancelled)`
        **outside** any kernel lock.
     3. Re-lock `blorp_task_lock(self)`: if `!cancelled &&
        atomic_load(&self->cancelled)` and `blorp_blocking_cancel(job) ==
        BLORP_CANCEL_WITHDRAWN`, claim `blorp_wait_end(..., CANCELLED)`, keep
        `self->wait = BLORP_TASK_NOT_WAITING; self->job = NULL;`, obtain any
        `next = blorp_admission_pass(...)` if holder, unlock `blorp_task_lock`,
        and enqueue `next` outside all locks; otherwise publish `self->wait =
        wait_kind`, `self->generation = job->generation`, `self->job = job`,
        and unlock `blorp_task_lock(self)`.
     4. Call `blorp_fiber_park(self->fiber)`, then on resume clear `self->wait`
        and `self->job = NULL` under `blorp_task_lock(self)` before popping
        `job` off the stack!
7. **Concurrent `simulate`, per-scheduler `pending_inbox`, `blorp_admission`, and
   `blorp_tcp_places`:**
   - Every `blorp_scheduler` has `struct blorp_task_queue pending_inbox`
     (guarded by static `blorp_inbox.lock`) and `atomic_int running_carriers`
     (`blorp_carrier_count` while `&blorp_scheduler` has an active outermost
     scope, decremented when a real carrier enters `simulate` and incremented on
     return; `1` for an active virtual scheduler, `0` when suspended by nested
     `simulate`).
   - `blorp_inbox_push(task)` locks static `blorp_inbox.lock`, pushes onto
     `task->scope->scheduler->pending_inbox`, records `is_real = (sched ==
     &blorp_scheduler)`, **unlocks `blorp_inbox.lock`**, and wakes real carriers
     if `is_real` else calls `blorp_idle_notify(&blorp_inbox.idle)` +
     `blorp_poller_notify()`. Each scheduler drains **only** its own
     `pending_inbox`.
   - `blorp_admission` stores `struct blorp_task *_Atomic holder` (written
     under `blorp_admission.lock`, fast-path read with `memory_order_acquire` in
     `blorp_task_finish` and `blorp_admission_job_done` so yields/finishes never
     race under TSan) and `enum blorp_admission_state` (`NONE`, `ADMITTED`,
     `JOB`, `INPUT_JOB`, `INPUT_FINISH`) under `blorp_admission.lock`, so
     `blorp_scheduler_in_flight` and `blorp_root_wait` never dereference
     `holder->wait`. `blorp_admission_pass` returns `struct blorp_task *woken`
     so callers enqueue outside both `blorp_admission.lock` and
     `blorp_task_lock` (never nesting two level-8 locks).
   - Both `blorp_admission_pass` and `blorp_tcp_place_free` select the first
     waiter whose `waiter->scope->scheduler->running_carriers > 0`, update
     `places` on both source and destination schedulers, and route the woken
     waiter to **`waiter->scope->scheduler`**!
   - `blorp_root_wait` defers an unstarted `ADMITTED` outer holder iff
     `outer->running_carriers` dropped to `0` (and restores/passes admission on
     return when `outer->running_carriers` transitions `0 -> 1`).
8. **`tcp.serve` concurrency safety (`serving->live`, `serving_lock`, TSan):**
   - Guard `struct blorp_tcp_serving` (`live`, `ended`, `admitting`,
     `admission`) with static sharded `blorp_serving_lock(serving)` (level 8).
   - Increment `serving->live++` under `blorp_serving_lock(serving)` **before**
     calling `blorp_scope_try_start` (and decrement on failure), preventing
     underflow if a stolen handler finishes first.
   - Handler end handles both `BLORP_WAIT_QUEUE` and `BLORP_WAIT_WOKEN` on
     `serving->admission`.
   - Add `tcp_accept_suite` to `test-runtime-tsan` (`driver.brp:692`), making
     shared test counters in `tcp_accept_test.c` atomic.

### 2.3 Multi-Carrier Pool, Work Stealing & `BLORP_IDLE_SPINS` (L7c)

1. **Shared `BLORP_THREADS` parsing (`thread.brp`):**
   - Move `blorp_thread_count_configured()` from `join.brp:268-283` into
     `THREAD_RUNTIME` (keeping `blorp_join_requested_threads()` as a thin
     wrapper so `mock_test.c:395` stays intact).
   - `main` validates `BLORP_THREADS` at startup whenever
     `requirements.thread_pool || requirements.fibers`. `BLORP_THREADS=1`
     spawns 0 worker carrier threads.
2. **Carrier pool (`struct blorp_carrier`, size `N = blorp_carrier_count`):**
   - Carrier 0 = whichever OS thread calls outermost `blorp_scope_wait` (calling
     `blorp_fiber_thread_context()` fresh on each outermost scope so
     `scheduler_test.c`'s `lazy_carrier` moving across threads works cleanly!).
   - Carriers `1 .. N-1` = dedicated OS threads spawned lazily on the first real
     outermost scope via `blorp_thread_start`. `blorp_carriers_start()` calls
     `blorp_blocking_start()` first (idempotent via `pthread_once`) so worker
     carriers restore `blorp_blocking_mask` without racing a later
     `blorp_blocking_start()`.
   - Each carrier owns:
     - `struct blorp_turn_queue local_ready` + `size_t local_count` +
       `struct blorp_kernel_lock queue_lock` (level 8, 100% TSan-clean, zero
       `atomic_thread_fence`).
     - `struct blorp_fiber *stack_cache[16]` + `int stack_cache_count` —
       **flushed back to the global 64-slot `blorp_fiber_cache` (unmapping
       overflow) whenever the carrier enters idle sleep or exits an outermost
       scope**, keeping idle Linux VMA mappings bounded at `<= 128` (fixing the
       mapping-budget / `lazy_carrier` hazards!).
     - Per-carrier `uint64_t random` (`splitmix64`).
   - Global real-scheduler queues & idle sync:
     - `blorp_global_ready` (`blorp_turn_queue` + `blorp_kernel_lock`).
     - `blorp_carrier_idle`: `pthread_mutex_t mutex`, `pthread_cond_t wake`,
       `uint64_t epoch`, `size_t sleeping_carriers`, `int timer_sleeper` (at
       most one carrier sleeps timed to `timers[0]`; others sleep untimed),
       `int root_active`.
     - Single-carrier wakeup (`pthread_cond_signal` + Go-style `wakep()`
       chaining when a woken carrier still sees work in `global_ready`);
       broadcast only on strictly earlier timer or outermost scope exit.
3. **Race-free carrier dispatch & deadlock check:**
   - Every call to `blorp_poller_poll_nowait()` (every 32 local turns and before
     parking) acquires the `blorp_poller.polling` token (`atomic_exchange == 0`)
     so two carriers never call `kevent`/`epoll_wait` simultaneously.
   - **Park & deadlock check (zero false deadlock aborts, zero lost wakeups):**
     1. Flush carrier's local `stack_cache` to global cache, and snapshot
        `earliest_due` under `blorp_timers_lock` (if `timers_count > 0`) before
        taking `blorp_carrier_idle.mutex` (preserving level 9 leaf status).
     2. Lock `blorp_carrier_idle.mutex` (level 9 leaf):
        - Decrement `active_carriers`.
        - Re-check atomic counts (`global_ready_count`, `pending_inbox_count`,
          carriers' `local_count`, `timers_count`, `poller.waiter_count`,
          `blorp_scheduler.live`, and `blorp_carrier_idle.epoch`; Carrier 0
          also checks its own `root_scope->children == 0`, whereas worker
          carriers never dereference `root_scope`).
        - If work exists (or for Carrier 0, `root_scope->children == 0`):
          re-increment `active_carriers`, unlock mutex, and loop/return! (When
          Carrier 0 exits outermost `blorp_scope_wait`, it decrements
          `active_carriers` and clears `root_active = 0` under
          `blorp_carrier_idle.mutex`.)
        - If `active_carriers == 0 && root_active && blorp_scheduler.live > 0 &&
          !in_flight && timers_count == 0 && poller_waiters == 0`: unlock and
          abort `"every fiber waits and nothing can wake one"`.
        - If `blorp_poller_active() && atomic_exchange(&blorp_poller.polling, 1) == 0`:
          unlock `blorp_carrier_idle.mutex`, run blocking `kevent`/`epoll_wait`
          with unified Dekker `wake_epoch`, **re-increment `active_carriers`
          under `blorp_carrier_idle.mutex` BEFORE draining events/timers and
          releasing `polling`**; after releasing `polling`, if `waiter_count > 0`,
          unconditionally call `blorp_idle_notify(&blorp_inbox.idle)` (closing
          the Dekker window for any simulated carrier waiting on `blorp_inbox.idle`)
          and signal one idle carrier if any!
        - Else: increment `sleeping_carriers`, wait on `blorp_carrier_idle.wake`
          (timed to `earliest_due` if `!timer_sleeper` and `timers_count > 0`,
          claiming `timer_sleeper = 1`; else untimed), checking `epoch` under
          `blorp_carrier_idle.mutex` (zero lost wakeups!), then re-increment
          `active_carriers` before unlocking!
4. **Update `connection_ceiling.brp`:** on Linux, add `2 *
   (blorp_thread_count_configured() - 1)` mappings to `share.mappings` when
   `fibers` is enabled (avoiding spawning carrier threads just because
   `tcp.connection_ceiling()` was called before any scope).
5. **Existing test compatibility & new multi-carrier coverage:**
   - Existing single-carrier-order / queue-inspection cases in
     `scheduler_test.c` (~15 cases) and `system_job_test.c` (2 cases) run under
     `BLORP_THREADS=1` while new dedicated `BLORP_THREADS=4` tests cover
     multi-carrier stealing, concurrent cancels, races, nested `simulate`,
     `tcp.serve` under TSan, and CPU-bound impure fan-out scaling.
6. **Measure & tune `BLORP_IDLE_SPINS`:**
   - Benchmark `BLORP_BLOCKING_IDLE_SPINS = 0` vs carrier spins across
     `http-load` (1, 10, 100, 1,000 connections), `scheduler_suite`, and
     `pool_suite`, keeping only what measurably helps.

---

## Sub-Landings, Line-Count Estimates & Cost Ceilings

| Slice | Scope | Est. Prod Lines (Ceiling) | Est. Test Lines | Self-Compile Cost Ceiling |
| --- | --- | ---: | ---: | --- |
| **L8a** | `runtime/poller.brp` (generation-tagged `kqueue`/`epoll`, monotonic deadline heap, unified Dekker `wake_epoch`, exclusive `polling` token), `#ifdef BLORP_POLLER_RUNTIME` hooks in `scheduler.brp`, `poller_suite.brp` + `poller_test.c` (ASan/UBSan, `-O2`, TSan) | +460 (+660; revised from +600) | +700 | Fixed-input C identical; +0.0% allocs / +0.1% insns |
| **L8b** | Wire 5 TCP ops (`tcp.brp`, `system.brp`, `native_jobs.brp`, `emit.brp`), simplify `connection_ceiling.brp` (~-160 lines), update `tcp_accept_test.c`, `system_job_test.c`, docs & `http-load` benchmark | +150 net (+280) | +200 | Fixed-input C identical for non-TCP; stage-2 <= +0.2% allocs / +0.3% insns |
| **L7a** | `BLORP_NOINLINE` TLS & `errno` audit across all runtime files, `#ifndef BLORP_NOINLINE` in `KERNEL_LOCK_RUNTIME`, migratable/pinned fibers, safe ASan poisoning, `_Atomic` `ConcurrentList.next`, multi-thread migration torture suite (`-O2`, ASan UAR, TSan) | +170 (+260) | +340 | Stage-2 <= +0.2% allocs / +0.3% insns |
| **L7b** | Thread-safe scheduler core (static `blorp_tree_lock`, sharded `blorp_task_locks[64]`/`blorp_serving_locks[16]`, `cancel_pins`, `task->finished`, `timers_lock`, `WOKEN`-safe waits, per-scheduler `pending_inbox`, `running_carriers`, isolated `simulate`), add `tcp_accept_suite` to TSan | +380 (+520) | +320 | Stage-2 <= +0.2% allocs / +0.3% insns |
| **L7c** | Multi-carrier pool & work stealing, shared `BLORP_THREADS`, per-carrier run queues + idle-flushed stack caches, poller token handoff, `BLORP_IDLE_SPINS` measurement, multi-carrier stress & `http-load` benchmarks | +420 (+610; revised from +560) | +380 | Stage-2 <= +0.2% allocs / +0.3% insns |

**Recorded budget corrections (coordinator standing delegation):**
- **L8a production lines:** `+600 -> +660` (actual `+649`: `poller.brp` 606 + `scheduler.brp` +43; test lines `+1,132` across `poller_suite.brp`, `poller_test.c`, `driver.brp`). After factoring macOS `EVFILT_READ`/`EVFILT_WRITE` sync and wake helpers (`-22` lines), remaining lines are dual-platform `kqueue` + `epoll`/`eventfd` generation tags, retryable init, monotonic deadline min-heap, exclusive `polling` token, and Dekker wakeup; cutting further would require compressed formatting.
- **L7c production lines:** `+560 -> +595 -> +610` (actual `+607` net prod lines across `scheduler.brp` +486, `fiber.brp` +63, `poller.brp` +47, `thread.brp` +19, `connection_ceiling.brp` +7, `emit.brp` -1, `join.brp` -14). Pre-review implementation stood at `+555` (within `+560`) after factoring `blorp_turn_queue_pop`/`blorp_carrier_push_local`/`blorp_carrier_append_local` and removing the unused `BLORP_CARRIER_IDLE_SPINS` loop; `+40` lines above `+555` were Round-1/Round-2 review soundness fixes (`sleepers == 0` poller notify, `timer_sleeper`/`poller_wait_multi`/`blorp_timers_fire`/`blorp_root_wait` duty handoff, post-unlock non-root `cancel_pins` decrement, `blorp_poller.idle_waiting` busy-spin fix, and `timer_sleeper` quiescence check); the final `+12` lines are Linux CI UBSan/TSan soundness fixes (`aligned_alloc` + `_Static_assert` for 128-byte aligned `struct blorp_carrier`, and `seq_cst` Dekker publication of `atomic_int blorp_carrier_count` after `blorp_carrier_idle`/`blorp_carriers` init).

### Recorded Measurements

#### Landing 8 (L8a + L8b)
- **Host & toolchain:** macOS 26.7.1 (25G241), arm64, Apple clang 21.0.0 (`clang-2100.3.34.2`).
- **Revisions:** base `main` (`a3023be4d`), candidate L8b (`b63a71681`; +34 net prod lines, +322 net test lines).
- **Self-compile cost** (`blorp/scripts/self-compile-cost --stage2 main HEAD`, raw samples under ignored `blorp/build/self-compile-cost/a3023be4d-b63a71681/run-7ih0obgm`):
  - Fixed input: `20,483,207 -> 20,483,228` allocs (`+0.0001%`), `279,649,172 -> 279,649,630` B peak heap (`+0.0002%`), `20,752,650,702 -> 20,719,064,101` median-of-11 insns (`-0.1618%`); C differs (`5a72ee5a8d8de4f6` vs `5fb6b172ca8b6cc3`) due to `fs.brp` `EBADF` `/dev/fd` fix and updated stdlib `tcp.brp` error strings.
  - Own source: `20,483,207 -> 20,522,102` allocs (`+0.1899%`), `20,731,110,685 -> 20,745,626,449` insns (`+0.0700%`).
  - Stage 2: `20,331,383 -> 20,331,383` allocs (`+0.0000%`), `279,649,175 -> 279,649,175` B peak heap (`+0.0000%`), `20,511,864,597 -> 20,503,544,145` median-of-11 insns (`-0.0406%`); stage-2 fixed-input C identical (`5a72ee5a8d8de4f6`).
- **Interleaved `http-load`** (3 runs x 4 s window after 2 s warmup, `-O2`, 0 errors, `31.00` allocs/req, `server_new` on `e9325dded` vs `server_l8` vs C `baseline.c`; raw JSONL in scratch `http_load/compare_l8_results.jsonl`):
  - 1 conn: `14,679 -> 18,983` req/s; server CPU `63.5 (26.9 sys) -> 21.6 (12.0 sys)` us/req (`6.12x -> 2.08x C`); insns `581,616 -> 157,113` (`9.10x -> 2.46x C`).
  - 10 conns: `45,474 -> 66,166` req/s; CPU `33.7 (18.4 sys) -> 14.0 (10.1 sys)` us/req (`3.32x -> 1.38x C`); insns `213,895 -> 62,724` (`5.91x -> 1.73x C`); p99 `1,365 -> 390` us.
  - 100 conns: `88,145 -> 75,433` req/s (1-core saturated vs multi-helper main); CPU `22.8 (13.5 sys) -> 12.4 (8.8 sys)` us/req (sys `1.00x C`, total `1.35x C`); insns `130,332 -> 61,938` (`1.87x C`); peak heap `5,985 -> 3,664` KiB (`-39%`).
  - 1,000 conns: `71,076 -> 73,195` req/s; CPU `26.1 (15.1 sys) -> 13.1 (9.1 sys)` us/req (sys `1.00x C`, total `1.37x C`); insns `137,407 -> 62,226` (`1.91x C`); p99 `47,792 -> 23,948` us (`-50%`); peak heap `40,362 -> 21,926` KiB (`-46%`).

#### Landing 7 (L7a + L7b + L7c)
- **Host & toolchain:** macOS 26.7.1 (25G241), arm64 (10 cores), Apple clang 21.0.0 (`clang-2100.3.34.2`).
- **Slice line counts (all within ceilings):**
  - **L7a** (`86e2a3b14`): `+53` net prod lines (ceiling `+260`).
  - **L7b** (`7ed7b7bf4`): `+516` net prod lines (ceiling `+520`), `+193` net test lines.
  - **L7c**: `+607` net prod lines (ceiling `+610`, revised from `+560` after Round-1/Round-2 and Linux CI soundness fixes), `+575` net test lines.
- **Idle-spin tuning (`BLORP_CARRIER_IDLE_SPINS`, 2 runs x 3 s after 1 s warmup, `spin_sweep_results.jsonl`):**
  - `0` beat `200` and `2000` on CPU/instructions at 1 conn (`500k` vs `948k` vs `3,239k` insns), 10 conns (`116k` vs `138k` vs `279k`), and on throughput/p99 at 1,000 conns (`101k` req/s, `16.3 ms` p99 vs `94k`/`22.4 ms` and `98k`/`21.4 ms`). The unused spin loop was removed, and dropping `blorp_idle_spin` before `kevent`/`epoll_wait` + keeping the first real-scheduler woken task local in `blorp_poller_route_woken` cut `c=1` server CPU from `110.3 -> 51.5 us` (`t=4`) and `31.5 -> 22.1 us` (`t=1`, `209k -> 93.7k` insns) while preserving full poller/timer duty handoff.
- **Interleaved `http-load`** (3 runs x 3 s window after 2 s warmup, `-O2`, 0 errors, exact `31.00, 31.00` allocs/req under `BLORP_LEAK_CHECK=strict` at both `BLORP_THREADS=1` and `BLORP_THREADS=4`; raw JSONL in scratch `http_load/compare_l7_final_results.jsonl`):
  - **1 conn:** `main` 18,308 -> `l7-t1` **20,707** (`22.1 us` CPU, `93,656` insns = **`1.86x C`**, `-85%` vs `main`) / `l7-t4` **22,975** / `l7` **22,639** req/s (`+25%` vs `main`, `43 us` p50, `71 us` p99, `51.5 us` CPU vs `66.2 us` on `main`, `-57%` insns vs `main`).
  - **10 conns:** `main` 92,158 -> `l7-t1` 89,485 (`11.1 us` CPU, `1.28x C`, sys `7.8` vs C `8.2 us`) / `l7-t4` **105,708** req/s (**93% of C's 114,218**); insns `152,195 -> 61,159` (`t=1`) / `82,967` (`t=4`).
  - **100 conns:** `main` 103,994 -> `l7-t4` **117,244** req/s (**99% of C's 118,598**), p99 `1,397 us`, insns `113,501 -> 68,178` (`-40%`, `2.11x C`), peak heap `5,985 -> 4,832` KiB (`-19%`); `l7` 97,506 req/s.
  - **1,000 conns:** `main` 102,856 -> `l7` **113,762** req/s (**101% of C's 112,090**), `l7-t4` **113,513** req/s (**101% of C**); p50 `8,930 us` / p99 `10,994 us` (C `8,808 / 11,253 us`, `main` `9,682 / 18,496 us`); insns `117,526 -> 66,629` (`t=4`, `-43%`) / `71,782` (`auto`, `-39%`); peak heap `39,050 -> 23,206` KiB (`-41%`).
- **Realistic loopback HTTP workloads** (3 interleaved rounds, `bench_client`, raw JSON in scratch `http_load/compare_l7_realistic.json`):
  - `typical` (8 headers) `c=1 p=1`: `main` 17,951 -> `l7-t4` **24,819** req/s (`+38%`), CPU `67.2 -> 24.1 us`, insns `648,399 -> 120,053` (`-81%`).
  - `typical` `c=1 p=64`: `main` 97,914 -> `l7-t4` **122,484** req/s (`+25%`), CPU `18.8 -> 7.8 us`, insns `229,571 -> 73,009` (`-68%`).
  - `typical` `c=8 p=1`: `main` 84,825 -> `l7-t4` **93,320** req/s (`+10%`), insns `188,212 -> 119,113` (`-37%`).
  - `post` (40 B) `c=1 p=1`: `main` 18,020 -> `l7-t4` **26,762** req/s (`+49%`), CPU `68.4 -> 21.5 us`, insns `630,521 -> 94,892` (`-85%`).
- **CPU-bound HTTP handler multi-core scaling** (`server_cpu.brp`, 50,000 mix steps/req, 16 conns, 3 interleaved runs x 2 s, 0 errors, raw JSONL in scratch `http_load/compare_l7_final_cpu.jsonl`):
  - `BLORP_THREADS=1`: `12,138` req/s (`1.00x`), p50 `1,302 us`
  - `BLORP_THREADS=2`: `24,430` req/s (**`2.01x`**), p50 `665 us`
  - `BLORP_THREADS=4`: `47,650` req/s (**`3.93x`**), p50 `309 us`
  - `BLORP_THREADS=8`: `63,230` req/s (**`5.21x`**, sharing 10-core host with 4 client threads), p50 `227 us`
- **Self-compile cost** (`blorp/scripts/self-compile-cost --stage2 main HEAD`, base `e8fad17d6`, pre-rebase candidate `903cd6624`; raw samples under ignored `blorp/build/self-compile-cost/e8fad17d6-903cd6624/run-5g6lgkdi`; the final rebase onto `e8fad17d6` touched only test-suite migration glue and docs beyond `903cd6624`, leaving compiler and runtime code identical):
  - Fixed input: `21,060,082 -> 21,060,038` allocs (`-0.0002%`), `331,822,105 -> 331,817,584` B peak heap (`-0.0014%`), `21,378,414,594 -> 21,369,034,870` median-of-11 insns (`-0.0439%`).
  - Stage 2: `20,904,016 -> 20,904,016` allocs (`+0.0000%`, ceiling `<= +0.2%`), `331,822,108 -> 331,822,108` B peak heap (`+0.0000%`), `21,101,191,382 -> 21,093,707,029` median-of-11 insns (`-0.0355%`, ceiling `<= +0.3%`); stage-2 fixed-input C **byte-identical** (`e5d1e589e268c6b4`). (Note: pre-rebase `own source` differed by `-2.55%` allocs / `-2.65%` insns only because `main` had moved 5 commits ahead of branch base `e9325dded` before rebasing.)

## Verification Gates (Every Slice)

1. `make -C blorp compiler && make -C blorp format-check && blorp/build/blorp doc --check ./blorp/standard_library`
2. Direct-C runtime suites under **ASan + UBSan** and **`-O2`** (strict leak check = 0 leaked).
3. **`make -C blorp test-runtime-tsan`** (including `poller_suite` from L8a and `tcp_accept_suite` from L7b).
4. Full `make -C blorp test-e2e-platform` and `make -C blorp test-e2e-language`.
5. `blorp/scripts/self-compile-cost --stage2` against `main`.
6. Before/after **`http-load`** (1, 10, 100, 1,000 connections) plus realistic 8-header/pipelined/CPU-handler benchmarks.
7. Code review (`code-reviewer`) before every commit; `scripts/land` runs macOS native + Linux arm64 Clang + Linux arm64 GCC + Linux TSan before landing.
