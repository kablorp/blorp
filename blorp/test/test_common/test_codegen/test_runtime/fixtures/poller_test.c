/* Native probe of POLLER_HEADER_RUNTIME and POLLER_RUNTIME, built with the unmodified production fragments:
 * kqueue (macOS) / epoll + eventfd (Linux) readiness waits, EOF and reset delivery, monotonic deadlines (non-early,
 * zero/past, huge-cap, tightened root), cancellation and non-cancellable waits, multiple waiters on one descriptor
 * (NW8a), stale-event suppression across close and fd reuse, high descriptors above FD_SETSIZE, lazy retryable init
 * on EMFILE, non-starvation against yielding fibers, simulate virtual/monotonic isolation, and TSan-checked
 * blorp_inbox_push / blorp_poller_wait_idle Dekker wakeups. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/event.h>
#else
#include <sys/epoll.h>
#include <sys/eventfd.h>
#endif

static atomic_int fail_poller_init;
#if defined(__APPLE__)
static int probe_kqueue(void) {
    if (atomic_load(&fail_poller_init)) {
        errno = EMFILE;
        return -1;
    }
    return kqueue();
}
#else
static int probe_epoll_create1(int flags) {
    if (atomic_load(&fail_poller_init)) {
        errno = EMFILE;
        return -1;
    }
    return epoll_create1(flags);
}
#endif

#include "memory_runtime.c"
#include "thread_runtime.c"
#include "join_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
#include "blocking_runtime.c"
#include "poller_header_runtime.c"
#include "scheduler_runtime.c"
#if defined(__APPLE__)
#define kqueue probe_kqueue
#else
#define epoll_create1 probe_epoll_create1
#endif
#include "poller_runtime.c"
#if defined(__APPLE__)
#undef kqueue
#else
#undef epoll_create1
#endif

enum { WATCHDOG_MS = 5000, WATCHDOG_TICK_MS = 10, WATCHDOG_EXIT = 3, ALARM_SECONDS = 30 };
/* A loaded machine, such as the amd64 CI image under emulation, can deschedule a carrier for tens of milliseconds. Once
   two wakes are both due, the runtime may deliver either first, so no case may rely on one short timer firing before
   another, or bound a wait by a few milliseconds or a count of tries. A case orders its events by what it observes
   instead, and bounds its waits by these, far below ALARM_SECONDS:
   - STALL_BOUND_NS: how long it waits for what comes at once on an idle machine (a sibling's turn, a cancel, parked
     waiters) before it takes it as lost;
   - LATE_DEADLINE_NS: how far out it sets a deadline that must come after such an event; a case that uses one lasts
     this long;
   - PARKED_LOOK_NS: how often it looks for parked waiters. */
static const int64_t STALL_BOUND_NS = (int64_t)2 * 1000000000;
static const int64_t LATE_DEADLINE_NS = (int64_t)1000000000;
static const int64_t PARKED_LOOK_NS = 1000000;
static atomic_uint_fast64_t progress;
static atomic_int watching;
static pthread_t watchdog_thread;

static void *watchdog(void *argument) {
    (void)argument;
    uint_fast64_t seen = atomic_load(&progress);
    int still_ms = 0;
    const struct timespec tick = {0, (long)WATCHDOG_TICK_MS * 1000000};
    while (atomic_load(&watching)) {
        nanosleep(&tick, NULL);
        const uint_fast64_t now = atomic_load(&progress);
        still_ms = now == seen ? still_ms + WATCHDOG_TICK_MS : 0;
        seen = now;
        if (still_ms < WATCHDOG_MS) continue;
        fprintf(stderr, "watchdog: no progress for %d ms: a lost wake\n", WATCHDOG_MS);
        _exit(WATCHDOG_EXIT);
    }
    return NULL;
}

static void start_watchdog(void) {
    atomic_store(&progress, 0);
    atomic_store(&watching, 1);
    assert(pthread_create(&watchdog_thread, NULL, watchdog, NULL) == 0);
}

static void stop_watchdog(void) {
    atomic_store(&watching, 0);
    assert(pthread_join(watchdog_thread, NULL) == 0);
}

/* On a fiber: waits until exactly `count` waits are parked in the poller, so that a case acts on parked waiters rather
   than after a timer. 0 if they are not within STALL_BOUND_NS, or the fiber was cancelled meanwhile. */
static int await_parked_waiters(size_t count) {
    struct blorp_task *const self = blorp_task_current();
    const int64_t give_up = blorp_clock_now() + STALL_BOUND_NS;
    while (atomic_load(&blorp_poller.waiter_count) != count) {
        if (blorp_task_cancelled() || blorp_clock_now() >= give_up) return 0;
        blorp_task_sleep(self, PARKED_LOOK_NS);
    }
    return 1;
}

static void run_in_scope(struct blorp_task *task, void (*entry)(void *), void *argument) {
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, task, entry, argument);
    blorp_scope_wait(&scope);
}

static void set_nonblocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    assert(flags >= 0);
    assert(fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
}

static void make_nonblocking_pair(int fds[2]) {
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    set_nonblocking(fds[0]);
    set_nonblocking(fds[1]);
}

static void make_tcp_pair(int fds[2]) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(listener >= 0);
    int yes = 1;
    assert(setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) == 0);
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    assert(bind(listener, (struct sockaddr *)&address, sizeof address) == 0);
    assert(listen(listener, 4) == 0);
    socklen_t length = sizeof address;
    assert(getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    assert(client >= 0);
    assert(connect(client, (struct sockaddr *)&address, sizeof address) == 0);
    const int server = accept(listener, NULL, NULL);
    assert(server >= 0);
    assert(close(listener) == 0);
    set_nonblocking(client);
    set_nonblocking(server);
    fds[0] = server;
    fds[1] = client;
}

static size_t fill_socket_buffer(int fd) {
    uint8_t chunk[4096];
    memset(chunk, 0x5A, sizeof chunk);
    size_t total = 0;
    for (;;) {
        const ssize_t wrote = send(fd, chunk, sizeof chunk, 0);
        if (wrote > 0) {
            total += (size_t)wrote;
            continue;
        }
        if (wrote < 0 && errno == EINTR) continue;
        assert(wrote < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
        break;
    }
    return total;
}

static void drain_socket_buffer(int fd, size_t expected) {
    uint8_t chunk[4096];
    size_t got_total = 0;
    while (got_total < expected) {
        const ssize_t got = recv(fd, chunk, sizeof chunk, 0);
        if (got > 0) {
            got_total += (size_t)got;
            continue;
        }
        if (got < 0 && errno == EINTR) continue;
        assert(got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
        break;
    }
    assert(got_total > 0);
}

/* ---- 1. read_write_ready (including full-duplex concurrent reader + writer on same fd) ---- */

struct rw_context {
    int fds[2];
    size_t filled;
    atomic_int read_ok;
    atomic_int write_ok;
};

static void rw_reader(void *argument) {
    struct rw_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char received[4] = {0};
    const ssize_t got = recv(context->fds[0], received, sizeof received, 0);
    assert(got == 4 && memcmp(received, "ping", 4) == 0);
    atomic_store(&context->read_ok, 1);
}

static void rw_writer_trigger(void *argument) {
    struct rw_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    assert(send(context->fds[1], "ping", 4, 0) == 4);
}

static void rw_write_waiter(void *argument) {
    struct rw_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, context->fds[1], BLORP_POLL_WRITE, NULL, 1) == BLORP_POLLER_READY);
    const char byte = 'x';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
    atomic_store(&context->write_ok, 1);
}

static void rw_drain_trigger(void *argument) {
    struct rw_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    drain_socket_buffer(context->fds[0], context->filled);
}

static void duplex_reader(void *argument) {
    struct rw_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, context->fds[1], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(context->fds[1], &byte, 1, 0) == 1 && byte == 'Q');
    atomic_store(&context->read_ok, 1);
}

static void duplex_writer(void *argument) {
    struct rw_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, context->fds[1], BLORP_POLL_WRITE, NULL, 1) == BLORP_POLLER_READY);
    const char byte = 'W';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
    atomic_store(&context->write_ok, 1);
}

static void duplex_peer(void *argument) {
    struct rw_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    blorp_task_sleep(self, 10000000);
    /* Wake reader first in its own poller pass so Linux exercises EPOLL_CTL_MOD READ|WRITE -> WRITE. */
    const char q = 'Q';
    assert(send(context->fds[0], &q, 1, 0) == 1);
    while (!atomic_load(&context->read_ok)) blorp_task_sleep(self, 2000000);
    assert(atomic_load(&context->write_ok) == 0);
    drain_socket_buffer(context->fds[0], context->filled);
}

static void case_read_write_ready(void) {
    struct rw_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);

    /* Read readiness. */
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, rw_reader, &context);
    blorp_scope_start(&scope, &t2, rw_writer_trigger, &context);
    blorp_scope_wait(&scope);
    assert(atomic_load(&context.read_ok) == 1);

    /* Write readiness after filling send buffer. */
    context.filled = fill_socket_buffer(context.fds[1]);
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, rw_write_waiter, &context);
    blorp_scope_start(&scope, &t2, rw_drain_trigger, &context);
    blorp_scope_wait(&scope);
    assert(atomic_load(&context.write_ok) == 1);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);

    /* Full-duplex: concurrent reader and writer on the same fd[1]. */
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);
    context.filled = fill_socket_buffer(context.fds[1]);
    struct blorp_task t3;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, duplex_reader, &context);
    blorp_scope_start(&scope, &t2, duplex_writer, &context);
    blorp_scope_start(&scope, &t3, duplex_peer, &context);
    blorp_scope_wait(&scope);
    assert(atomic_load(&context.read_ok) == 1 && atomic_load(&context.write_ok) == 1);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 2. eof_and_reset ---- */

struct eof_context {
    int fds[2];
    int saw_eof;
    int saw_reset;
};

static void eof_waiter(void *argument) {
    struct eof_context *const context = argument;
    assert(blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(context->fds[0], &byte, 1, 0) == 0);
    context->saw_eof = 1;
}

static void eof_closer(void *argument) {
    struct eof_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    assert(shutdown(context->fds[1], SHUT_WR) == 0);
}

static void reset_waiter(void *argument) {
    struct eof_context *const context = argument;
    assert(blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    const ssize_t got = recv(context->fds[0], &byte, 1, 0);
    assert(got == 0 || (got < 0 && (errno == ECONNRESET || errno == EPIPE)));
    context->saw_reset = 1;
}

static void reset_sender(void *argument) {
    struct eof_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    const struct linger abortive = {.l_onoff = 1, .l_linger = 0};
    assert(setsockopt(context->fds[1], SOL_SOCKET, SO_LINGER, &abortive, sizeof abortive) == 0);
    assert(close(context->fds[1]) == 0);
    context->fds[1] = -1;
}

static void case_eof_and_reset(void) {
    struct eof_context context;
    memset(&context, 0, sizeof context);
    make_tcp_pair(context.fds);
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, eof_waiter, &context);
    blorp_scope_start(&scope, &t2, eof_closer, &context);
    blorp_scope_wait(&scope);
    assert(context.saw_eof == 1);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);

    make_tcp_pair(context.fds);
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, reset_waiter, &context);
    blorp_scope_start(&scope, &t2, reset_sender, &context);
    blorp_scope_wait(&scope);
    assert(context.saw_reset == 1);
    assert(close(context.fds[0]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 3. deadlines_non_early_and_cap ---- */

struct deadline_context {
    int fds[2];
    int fds2[2];
    atomic_int sibling_ran;
    int64_t short_deadline;
    int64_t short_end;
    enum blorp_poller_result huge_outcome;
    int tightened_ok;
};

/* Yields until its sibling has run. With several carriers the sibling may be on another carrier's thread, so the bound
   is STALL_BOUND_NS, not a count of tries: 10,000 yields took 2 to 3 ms in the amd64 CI image under emulation. */
static void past_deadline_waiter(void *argument) {
    struct deadline_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    const int64_t past = blorp_clock_now() - 1000;
    const int64_t give_up = blorp_clock_now() + STALL_BOUND_NS;
    do {
        assert(blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, &past, 1) == BLORP_POLLER_TIMED_OUT);
    } while (atomic_load(&context->sibling_ran) == 0 && blorp_clock_now() < give_up);
    assert(atomic_load(&context->sibling_ran) == 1);
    const int64_t min_deadline = INT64_MIN;
    assert(blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, &min_deadline, 1) == BLORP_POLLER_TIMED_OUT);
}

static void mark_sibling_ran(void *argument) {
    struct deadline_context *const context = argument;
    atomic_store(&context->sibling_ran, 1);
}

static void short_deadline_waiter(void *argument) {
    struct deadline_context *const context = argument;
    context->short_deadline = blorp_clock_now() + 25000000;
    assert(blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, &context->short_deadline, 1) ==
           BLORP_POLLER_TIMED_OUT);
    context->short_end = blorp_clock_now();
}

static void huge_deadline_waiter(void *argument) {
    struct deadline_context *const context = argument;
    const int64_t huge = INT64_MAX;
    context->huge_outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, &huge, 1);
}

static void huge_deadline_host(void *argument) {
    struct deadline_context *const context = argument;
    struct blorp_race race;
    struct blorp_task branch;
    const int64_t timeout = 15000000;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &branch, huge_deadline_waiter, context);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
}

static void long_waiter(void *argument) {
    struct deadline_context *const context = argument;
    const int64_t later = blorp_clock_now() + (int64_t)5 * 1000000000;
    assert(blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, &later, 1) == BLORP_POLLER_READY);
}

static void tightener(void *argument) {
    struct deadline_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    blorp_task_sleep(self, 5000000);
    const int64_t soon = blorp_clock_now() + 15000000;
    assert(blorp_poller_wait(self, context->fds2[0], BLORP_POLL_READ, &soon, 1) == BLORP_POLLER_TIMED_OUT);
    assert(blorp_clock_now() >= soon);
    const char ok = '!';
    assert(send(context->fds[1], &ok, 1, 0) == 1);
    context->tightened_ok = 1;
}

/* A cancelled waiter must be cancelled before its own deadline, so the cancels come once every waiter is parked, not
   on a timer, and the deadlines are LATE_DEADLINE_NS out. */
enum { HEAP_GROW_WAITERS = 20 };
struct heap_grow_context;
struct heap_grow_entry {
    struct blorp_task task;
    /* So that a cancel host's claimer reaches the shared latch. */
    struct heap_grow_context *grow;
    int fds[2];
    int64_t deadline;
    int cancel_me;
    enum blorp_poller_result outcome;
};
struct heap_grow_context {
    struct heap_grow_entry entries[HEAP_GROW_WAITERS];
    int64_t shared_deadline;
    /* Set once all HEAP_GROW_WAITERS waits were in the poller at once, before the first cancel lowers the count. */
    atomic_int all_parked;
};

static void heap_grow_waiter(void *argument) {
    struct heap_grow_entry *const entry = argument;
    entry->outcome = blorp_poller_wait(blorp_task_current(), entry->fds[0], BLORP_POLL_READ, &entry->deadline, 1);
}

/* Wins its race, cancelling the waiter beside it, once every waiter's deadline is in the heap, so that each cancel
   removes a node from a full heap, often from its middle. It gives up at the shared deadline, so that a setup slower
   than that fails the outcome check rather than waiting for the alarm. */
static void heap_grow_claimer(void *argument) {
    struct heap_grow_context *const grow = ((struct heap_grow_entry *)argument)->grow;
    struct blorp_task *const self = blorp_task_current();
    /* Not await_parked_waiters: the first cancel lowers the count below HEAP_GROW_WAITERS, so the later claimers go by
       the latch instead. */
    while (!atomic_load(&grow->all_parked) && blorp_clock_now() < grow->shared_deadline) {
        if (atomic_load(&blorp_poller.waiter_count) == HEAP_GROW_WAITERS) atomic_store(&grow->all_parked, 1);
        else blorp_task_sleep(self, PARKED_LOOK_NS);
    }
    assert(blorp_race_claim(self, 1) == 1);
}

static void heap_grow_cancel_host(void *argument) {
    struct heap_grow_entry *const entry = argument;
    struct blorp_race race;
    struct blorp_task waiter, claimer;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &waiter, heap_grow_waiter, entry);
    blorp_scope_start(&race.scope, &claimer, heap_grow_claimer, entry);
    assert(blorp_race_wait(&race) == 1);
}

static void case_deadlines_non_early_and_cap(void) {
    struct deadline_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);
    make_nonblocking_pair(context.fds2);

    /* Past and INT64_MIN deadlines yield so sibling runs and return TIMED_OUT without overflow. */
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, past_deadline_waiter, &context);
    blorp_scope_start(&scope, &t2, mark_sibling_ran, &context);
    blorp_scope_wait(&scope);

    /* Short monotonic deadline never fires early. */
    run_in_scope(&t1, short_deadline_waiter, &context);
    assert(context.short_end >= context.short_deadline);

    /* Huge INT64_MAX deadline clamps cleanly and cancels via race. */
    const int64_t huge_start = blorp_clock_now();
    run_in_scope(&t1, huge_deadline_host, &context);
    assert(context.huge_outcome == BLORP_POLLER_CANCELLED);
    assert(blorp_clock_now() - huge_start < (int64_t)2 * 1000000000);

    /* Tightening deadlines[0] wakes sleeping poller early instead of waiting 5s. */
    const int64_t tight_start = blorp_clock_now();
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, long_waiter, &context);
    blorp_scope_start(&scope, &t2, tightener, &context);
    blorp_scope_wait(&scope);
    assert(context.tightened_ok == 1);
    assert(blorp_clock_now() - tight_start < (int64_t)2 * 1000000000);

    /* Deadline heap growth (> 16), equal-deadline tie-breaking, and middle-node removal on cancel. */
    struct heap_grow_context grow;
    memset(&grow, 0, sizeof grow);
    grow.shared_deadline = blorp_clock_now() + LATE_DEADLINE_NS;
    blorp_scope_open(&scope);
    for (int i = 0; i < HEAP_GROW_WAITERS; i++) {
        grow.entries[i].grow = &grow;
        make_nonblocking_pair(grow.entries[i].fds);
        grow.entries[i].cancel_me = (i % 5 == 2);
        grow.entries[i].deadline = (i % 3 == 0) ? grow.shared_deadline : grow.shared_deadline + (int64_t)(i % 4) * 2000000;
        if (grow.entries[i].cancel_me) {
            blorp_scope_start(&scope, &grow.entries[i].task, heap_grow_cancel_host, &grow.entries[i]);
        } else {
            blorp_scope_start(&scope, &grow.entries[i].task, heap_grow_waiter, &grow.entries[i]);
        }
    }
    blorp_scope_wait(&scope);
    for (int i = 0; i < HEAP_GROW_WAITERS; i++) {
        const enum blorp_poller_result expected = grow.entries[i].cancel_me ? BLORP_POLLER_CANCELLED : BLORP_POLLER_TIMED_OUT;
        if (grow.entries[i].outcome != expected) {
            fprintf(stderr, "heap entry %d (cancelled %d, all parked %d): outcome %d, expected %d\n", i,
                    grow.entries[i].cancel_me, atomic_load(&grow.all_parked), (int)grow.entries[i].outcome, (int)expected);
        }
        assert(grow.entries[i].outcome == expected);
        assert(close(grow.entries[i].fds[0]) == 0 && close(grow.entries[i].fds[1]) == 0);
    }

    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(close(context.fds2[0]) == 0 && close(context.fds2[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 4. cancel_and_non_cancellable ---- */

struct cancel_context {
    int fds[2];
    int send_byte;
    enum blorp_poller_result outcome;
};

static void cancellable_waiter(void *argument) {
    struct cancel_context *const context = argument;
    context->outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1);
}

static void cancellable_race_host(void *argument) {
    struct cancel_context *const context = argument;
    struct blorp_race race;
    struct blorp_task branch;
    const int64_t timeout = 15000000;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &branch, cancellable_waiter, context);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
}

/* Its race's winner cancels it once it is parked, then sends its byte if it sends one, so the cancel always comes
   first. Waiting for a byte, its deadline is past any stall; waiting for its deadline, it is LATE_DEADLINE_NS out. */
static void non_cancellable_waiter(void *argument) {
    struct cancel_context *const context = argument;
    const int64_t deadline = blorp_clock_now() + (context->send_byte ? STALL_BOUND_NS : LATE_DEADLINE_NS);
    context->outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, &deadline, 0);
    assert(blorp_task_cancelled() == 1);
}

static void immediate_winner(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    blorp_task_sleep(self, 5000000);
    (void)blorp_race_claim(self, 1);
}

/* Wins the race, cancelling the parked non-cancellable waiter, then sends its byte if it sends one. */
static void parked_winner_then_sender(void *argument) {
    struct cancel_context *const context = argument;
    assert(await_parked_waiters(1));
    assert(blorp_race_claim(blorp_task_current(), 1) == 1);
    if (context->send_byte) {
        const char byte = 'K';
        assert(send(context->fds[1], &byte, 1, 0) == 1);
    }
}

static void non_cancellable_race_host(void *argument) {
    struct cancel_context *const context = argument;
    struct blorp_race race;
    struct blorp_task b0, b1;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &b0, non_cancellable_waiter, context);
    blorp_scope_start(&race.scope, &b1, parked_winner_then_sender, context);
    assert(blorp_race_wait(&race) == 1);
}

static void invalid_and_precancelled_branch(void *argument) {
    struct cancel_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, -1, BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_UNKNOWN);
    assert(blorp_poller_wait(self, context->fds[0], (enum blorp_poller_event)99, NULL, 1) == BLORP_POLLER_UNKNOWN);
    /* The winner's cancel ends this sleep, after its own 5 ms. A sleep of a fixed 15 ms could end in the same carrier
       pass as the winner's, which wakes them in an order its PRNG draws, so it waits as long as STALL_BOUND_NS. */
    blorp_task_sleep(self, STALL_BOUND_NS);
    assert(blorp_task_cancelled() == 1);
    context->outcome = blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, NULL, 1);
}

static void precancelled_race_host(void *argument) {
    struct cancel_context *const context = argument;
    struct blorp_race race;
    struct blorp_task b0, b1;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &b0, invalid_and_precancelled_branch, context);
    blorp_scope_start(&race.scope, &b1, immediate_winner, context);
    assert(blorp_race_wait(&race) == 1);
}

static void case_cancel_and_non_cancellable(void) {
    struct cancel_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);
    struct blorp_task root;

    /* Invalid fd/event return UNKNOWN, and entering blorp_poller_wait already cancelled returns CANCELLED at once. */
    run_in_scope(&root, precancelled_race_host, &context);
    assert(context.outcome == BLORP_POLLER_CANCELLED);

    /* Cancellable wait cancels promptly. */
    run_in_scope(&root, cancellable_race_host, &context);
    assert(context.outcome == BLORP_POLLER_CANCELLED);

    /* Non-cancellable wait ignores cancel and completes on readiness. */
    context.send_byte = 1;
    run_in_scope(&root, non_cancellable_race_host, &context);
    assert(context.outcome == BLORP_POLLER_READY);
    char drained = 0;
    assert(recv(context.fds[0], &drained, 1, 0) == 1 && drained == 'K');

    /* Non-cancellable wait ignores cancel and completes on its deadline. */
    context.send_byte = 0;
    run_in_scope(&root, non_cancellable_race_host, &context);
    assert(context.outcome == BLORP_POLLER_TIMED_OUT);

    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 5. two_waiters_same_fd (NW8a) ---- */

struct two_waiters_context {
    int fds[2];
    enum blorp_poller_result first_outcome;
    enum blorp_poller_result second_outcome;
};

static void shared_waiter_one(void *argument) {
    struct two_waiters_context *const context = argument;
    context->first_outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1);
}

static void shared_waiter_two(void *argument) {
    struct two_waiters_context *const context = argument;
    context->second_outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1);
}

/* Sends once both waiters are parked on the descriptor, so that the one byte wakes both. */
static void shared_writer_once_parked(void *argument) {
    struct two_waiters_context *const context = argument;
    assert(await_parked_waiters(2));
    const char byte = '2';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
}

/* Once both waiters are parked, wins its race, cancelling waiter one, and sends once that waiter has left the poller,
   so that the byte can only wake waiter two. It sends itself: a writer of its own, looking for the same counts, could
   miss the moment both were parked. */
static void shared_cancel_then_send(void *argument) {
    struct two_waiters_context *const context = argument;
    assert(await_parked_waiters(2));
    assert(blorp_race_claim(blorp_task_current(), 1) == 1);
    assert(await_parked_waiters(1));
    const char byte = 'S';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
}

static void shared_cancel_first_host(void *argument) {
    struct two_waiters_context *const context = argument;
    struct blorp_race race;
    struct blorp_task waiter, canceller;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &waiter, shared_waiter_one, context);
    blorp_scope_start(&race.scope, &canceller, shared_cancel_then_send, context);
    assert(blorp_race_wait(&race) == 1);
}

static void case_two_waiters_same_fd(void) {
    struct two_waiters_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);

    /* Both fibers park on the same fd; a single byte wakes both. */
    struct blorp_scope scope;
    struct blorp_task t1, t2, t3;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, shared_waiter_one, &context);
    blorp_scope_start(&scope, &t2, shared_waiter_two, &context);
    blorp_scope_start(&scope, &t3, shared_writer_once_parked, &context);
    blorp_scope_wait(&scope);
    assert(context.first_outcome == BLORP_POLLER_READY);
    assert(context.second_outcome == BLORP_POLLER_READY);
    char drained = 0;
    assert(recv(context.fds[0], &drained, 1, 0) == 1 && drained == '2');

    /* Cancelling one waiter keeps the fd registered so the surviving waiter wakes later. */
    context.first_outcome = BLORP_POLLER_UNKNOWN;
    context.second_outcome = BLORP_POLLER_UNKNOWN;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, shared_cancel_first_host, &context);
    blorp_scope_start(&scope, &t2, shared_waiter_two, &context);
    blorp_scope_wait(&scope);
    assert(context.first_outcome == BLORP_POLLER_CANCELLED);
    assert(context.second_outcome == BLORP_POLLER_READY);
    assert(recv(context.fds[0], &drained, 1, 0) == 1 && drained == 'S');

    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 6. close_and_fd_reuse_generation ---- */

struct reuse_context {
    int fds[2];
    atomic_int armed;
    atomic_int stale_checked;
    enum blorp_poller_result outcome;
};

static void reuse_cancel_waiter(void *argument) {
    struct reuse_context *const context = argument;
    context->outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1);
}

static void reuse_cancel_host(void *argument) {
    struct reuse_context *const context = argument;
    struct blorp_race race;
    struct blorp_task branch;
    const int64_t timeout = 1000000;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &branch, reuse_cancel_waiter, context);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
}

static void reuse_synthetic_waiter(void *argument) {
    struct reuse_context *const context = argument;
    atomic_store(&context->armed, 1);
    context->outcome = blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1);
}

static void reuse_stale_injector(void *argument) {
    struct reuse_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    while (!atomic_load(&context->armed) || atomic_load(&blorp_poller.waiter_count) < 1) blorp_task_yield(self);
    assert(atomic_load(&blorp_poller.waiter_count) == 1);
    const int fd = context->fds[0];
#if defined(__APPLE__)
    blorp_kernel_lock(&blorp_poller.lock);
    const uintptr_t old_read_gen = blorp_poller.slots[fd].read_gen - 1;
    const uintptr_t old_write_gen = blorp_poller.slots[fd].write_gen;
    blorp_kernel_unlock(&blorp_poller.lock);
    struct kevent stale[2];
    EV_SET(&stale[0], (uintptr_t)fd, EVFILT_READ, 0, 0, 1, (void *)old_read_gen);
    EV_SET(&stale[1], (uintptr_t)fd, EVFILT_WRITE, 0, 0, 1, (void *)old_write_gen);
    blorp_poller_process(stale, 2);
#else
    blorp_kernel_lock(&blorp_poller.lock);
    const uint32_t old_gen = blorp_poller.slots[fd].gen - 1;
    blorp_kernel_unlock(&blorp_poller.lock);
    struct epoll_event stale;
    memset(&stale, 0, sizeof stale);
    stale.events = EPOLLIN | EPOLLOUT | EPOLLERR;
    stale.data.u64 = ((uint64_t)old_gen << 32) | (uint64_t)(uint32_t)fd;
    blorp_poller_process(&stale, 1);
#endif
    /* Stale events MUST be dropped; the parked waiter must remain armed until a real byte arrives. */
    assert(atomic_load(&blorp_poller.waiter_count) == 1);
    atomic_store(&context->stale_checked, 1);
    const char byte = 'G';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
}

static void case_close_and_fd_reuse_generation(void) {
    for (int round = 0; round < 10; round++) {
        struct reuse_context context;
        memset(&context, 0, sizeof context);
        make_nonblocking_pair(context.fds);
        struct blorp_task t1, t2;
        run_in_scope(&t1, reuse_cancel_host, &context);
        assert(context.outcome == BLORP_POLLER_CANCELLED);
        assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);

        /* Reopen a fresh pair and feed synthetic stale prior-generation events into blorp_poller_process. */
        memset(&context, 0, sizeof context);
        make_nonblocking_pair(context.fds);
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &t1, reuse_synthetic_waiter, &context);
        blorp_scope_start(&scope, &t2, reuse_stale_injector, &context);
        blorp_scope_wait(&scope);
        assert(atomic_load(&context.stale_checked) == 1 && context.outcome == BLORP_POLLER_READY);
        char got = 0;
        assert(recv(context.fds[0], &got, 1, 0) == 1 && got == 'G');
        assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    }
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 7. high_descriptor ---- */

struct high_fd_context {
    int read_fd;
    int write_fd;
    int ok;
};

static void high_fd_waiter(void *argument) {
    struct high_fd_context *const context = argument;
    assert(blorp_poller_wait(blorp_task_current(), context->read_fd, BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(context->read_fd, &byte, 1, 0) == 1 && byte == 'H');
    context->ok = 1;
}

static void high_fd_writer(void *argument) {
    struct high_fd_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    const char byte = 'H';
    assert(send(context->write_fd, &byte, 1, 0) == 1);
}

static void case_high_descriptor(void) {
    struct rlimit limit;
    assert(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    rlim_t target = 1500;
    if (limit.rlim_cur < target + 16) {
        rlim_t wanted = target + 16;
        if (limit.rlim_max != RLIM_INFINITY && wanted > limit.rlim_max) wanted = limit.rlim_max;
        if (wanted > limit.rlim_cur) {
            limit.rlim_cur = wanted;
            (void)setrlimit(RLIMIT_NOFILE, &limit);
        }
        assert(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    if (limit.rlim_cur <= target + 8) target = limit.rlim_cur - 8;
    assert(target > 100);

    int fds[2];
    make_nonblocking_pair(fds);
    const int high_fd = (int)target;
    assert(dup2(fds[0], high_fd) == high_fd);
    assert(close(fds[0]) == 0);
    set_nonblocking(high_fd);

    struct high_fd_context context = {.read_fd = high_fd, .write_fd = fds[1], .ok = 0};
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, high_fd_waiter, &context);
    blorp_scope_start(&scope, &t2, high_fd_writer, &context);
    blorp_scope_wait(&scope);
    assert(context.ok == 1);
    assert(close(high_fd) == 0 && close(fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 8. soft_failure_retry ---- */

struct retry_context {
    int fds[2];
    enum blorp_poller_result failed_outcome;
    enum blorp_poller_result recovered_outcome;
};

static void retry_waiter(void *argument) {
    struct retry_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    atomic_store(&fail_poller_init, 1);
    context->failed_outcome = blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, NULL, 1);
    assert(atomic_load(&blorp_poller.fd) < 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
    atomic_store(&fail_poller_init, 0);
    const char byte = 'R';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
    context->recovered_outcome = blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, NULL, 1);
    char got = 0;
    assert(recv(context->fds[0], &got, 1, 0) == 1 && got == 'R');
}

static void case_soft_failure_retry(void) {
    struct retry_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);
    struct blorp_task root;
    run_in_scope(&root, retry_waiter, &context);
    assert(context.failed_outcome == BLORP_POLLER_OUT_OF_RESOURCES);
    assert(context.recovered_outcome == BLORP_POLLER_READY);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 9. yielding_fiber_no_starvation ---- */

struct yield_context {
    int fds[2];
    atomic_int done;
    int64_t started_at;
    int io_ok;
    int timeout_ok;
};

static void yield_spinner(void *argument) {
    struct yield_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    while (!atomic_load(&context->done)) {
        assert(blorp_clock_now() - context->started_at < (int64_t)2 * 1000000000);
        blorp_task_yield(self);
    }
}

static void yield_io_waiter(void *argument) {
    struct yield_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(context->fds[0], &byte, 1, 0) == 1 && byte == 'Y');
    context->io_ok = 1;
    const int64_t deadline = blorp_clock_now() + 15000000;
    assert(blorp_poller_wait(self, context->fds[0], BLORP_POLL_READ, &deadline, 1) == BLORP_POLLER_TIMED_OUT);
    assert(blorp_clock_now() >= deadline);
    context->timeout_ok = 1;
    atomic_store(&context->done, 1);
}

static void yield_writer(void *argument) {
    struct yield_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    for (int i = 0; i < 5; i++) blorp_task_yield(self);
    const char byte = 'Y';
    assert(send(context->fds[1], &byte, 1, 0) == 1);
}

static void case_yielding_fiber_no_starvation(void) {
    struct yield_context context;
    memset(&context, 0, sizeof context);
    context.started_at = blorp_clock_now();
    make_nonblocking_pair(context.fds);
    struct blorp_scope scope;
    struct blorp_task t1, t2, t3;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, yield_spinner, &context);
    blorp_scope_start(&scope, &t2, yield_io_waiter, &context);
    blorp_scope_start(&scope, &t3, yield_writer, &context);
    blorp_scope_wait(&scope);
    assert(context.io_ok == 1 && context.timeout_ok == 1);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 10. simulate_interop ---- */

struct sim_context {
    int outer_fds[2];
    int inner_fds[2];
    atomic_int outer_armed;
    atomic_int simulate_entered;
    atomic_int outer_woke_during_simulate;
    atomic_int simulate_exited;
    int inner_timed_out_at_virtual_zero;
    int inner_virtual_sleep_done;
    int outer_resumed_after_simulate;
};

static void sim_outer_waiter(void *argument) {
    struct sim_context *const context = argument;
    atomic_store(&context->outer_armed, 1);
    assert(blorp_poller_wait(blorp_task_current(), context->outer_fds[0], BLORP_POLL_READ, NULL, 1) ==
           BLORP_POLLER_READY);
    if (!atomic_load(&context->simulate_exited)) atomic_store(&context->outer_woke_during_simulate, 1);
    char byte = 0;
    assert(recv(context->outer_fds[0], &byte, 1, 0) == 1 && byte == 'O');
    context->outer_resumed_after_simulate = 1;
}

static void sim_inner_socket_waiter(void *argument) {
    struct sim_context *const context = argument;
    const int64_t deadline = blorp_clock_now() + 30000000;
    assert(blorp_poller_wait(blorp_task_current(), context->inner_fds[0], BLORP_POLL_READ, &deadline, 1) ==
           BLORP_POLLER_TIMED_OUT);
    assert(blorp_clock_now() >= deadline);
    /* Real I/O took zero virtual time. */
    assert(blorp_scheduler_now(blorp_task_current()->scope->scheduler) == 0);
    context->inner_timed_out_at_virtual_zero = 1;
}

static void sim_inner_virtual_sleeper(void *argument) {
    struct sim_context *const context = argument;
    blorp_task_sleep(blorp_task_current(), (int64_t)10 * 1000000000);
    assert(context->inner_timed_out_at_virtual_zero == 1);
    assert(blorp_scheduler_now(blorp_task_current()->scope->scheduler) == (int64_t)10 * 1000000000);
    context->inner_virtual_sleep_done = 1;
}

static void sim_body(void *argument) {
    struct sim_context *const context = argument;
    atomic_store(&context->simulate_entered, 1);
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, sim_inner_socket_waiter, context);
    blorp_scope_start(&scope, &t2, sim_inner_virtual_sleeper, context);
    blorp_scope_wait(&scope);
}

static void *sim_external_writer(void *argument) {
    struct sim_context *const context = argument;
    while (!atomic_load(&context->simulate_entered)) {
        const struct timespec pause = {0, 1000000};
        nanosleep(&pause, NULL);
    }
    const struct timespec pause = {0, 5000000};
    nanosleep(&pause, NULL);
    const char byte = 'O';
    assert(send(context->outer_fds[1], &byte, 1, 0) == 1);
    return NULL;
}

static void sim_runner(void *argument) {
    struct sim_context *const context = argument;
    /* Let outer_waiter park first. */
    while (!atomic_load(&context->outer_armed) || atomic_load(&blorp_poller.waiter_count) < 1) {
        blorp_task_yield(blorp_task_current());
    }
    const int64_t wall_start = blorp_clock_now();
    blorp_simulate(42, sim_body, context);
    /* The 10s virtual sleep must finish in well under 2s wall time. */
    assert(blorp_clock_now() - wall_start < (int64_t)2 * 1000000000);
    atomic_store(&context->simulate_exited, 1);
}

static void case_simulate_interop(void) {
    /* Verify single-carrier simulate isolation: an outer poller waiter stays queued until simulate returns. */
    setenv("BLORP_THREADS", "1", 1);
    struct sim_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.outer_fds);
    make_nonblocking_pair(context.inner_fds);

    pthread_t writer;
    assert(pthread_create(&writer, NULL, sim_external_writer, &context) == 0);

    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, sim_outer_waiter, &context);
    blorp_scope_start(&scope, &t2, sim_runner, &context);
    blorp_scope_wait(&scope);

    assert(pthread_join(writer, NULL) == 0);
    assert(atomic_load(&context.outer_woke_during_simulate) == 0);
    assert(context.inner_timed_out_at_virtual_zero == 1);
    assert(context.inner_virtual_sleep_done == 1);
    assert(context.outer_resumed_after_simulate == 1);
    assert(close(context.outer_fds[0]) == 0 && close(context.outer_fds[1]) == 0);
    assert(close(context.inner_fds[0]) == 0 && close(context.inner_fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 11. inbox_wakeup_race (TSan Dekker handshake stress) ---- */

enum { INBOX_RACE_ROUNDS = 200 };

struct inbox_race_context {
    int fds[2];
    atomic_int sleeper_armed;
    int completed_rounds;
};

struct noop_job {
    struct blorp_blocking_job job;
    int spin_rounds;
};

static void noop_job_run(struct blorp_blocking_job *base, int cancel) {
    (void)cancel;
    struct noop_job *const job = (struct noop_job *)base;
    for (volatile int i = 0; i < job->spin_rounds; i++) {}
}

static void inbox_race_socket_sleeper(void *argument) {
    struct inbox_race_context *const context = argument;
    atomic_store(&context->sleeper_armed, 1);
    assert(blorp_poller_wait(blorp_task_current(), context->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(context->fds[0], &byte, 1, 0) == 1 && byte == 'D');
}

static void inbox_race_job_driver(void *argument) {
    struct inbox_race_context *const context = argument;
    struct blorp_task *const self = blorp_task_current();
    /* Let socket sleeper park first so the carrier sleeps in blorp_poller_wait_idle / blorp_poller_wait_multi. */
    while (!atomic_load(&context->sleeper_armed) || atomic_load(&blorp_poller.waiter_count) < 1) blorp_task_yield(self);
    uint64_t seed = UINT64_C(0x9E3779B97F4A7C15);
    for (int round = 0; round < INBOX_RACE_ROUNDS; round++) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        struct noop_job job = {
            .job = {.run = noop_job_run, .kind = BLORP_JOB_BOUNDED},
            .spin_rounds = (int)(seed & 255)
        };
        assert(blorp_task_run_job(self, &job.job) == BLORP_BLOCKING_COMPLETED);
        context->completed_rounds++;
        atomic_fetch_add(&progress, 1);
    }
    const char done = 'D';
    assert(send(context->fds[1], &done, 1, 0) == 1);
}

static void case_inbox_wakeup_race(void) {
    blorp_blocking_start();
    start_watchdog();
    struct inbox_race_context context;
    memset(&context, 0, sizeof context);
    make_nonblocking_pair(context.fds);

    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, inbox_race_socket_sleeper, &context);
    blorp_scope_start(&scope, &t2, inbox_race_job_driver, &context);
    blorp_scope_wait(&scope);

    stop_watchdog();
    assert(context.completed_rounds == INBOX_RACE_ROUNDS);
    assert(close(context.fds[0]) == 0 && close(context.fds[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

/* ---- 12. multi_carrier_poller_handoff (BLORP_THREADS=2 wake & timer/poller handoff) ---- */

struct mc_poller_wake_ctx {
    int fds[2];
    atomic_int active;
    atomic_int max_parallel;
};

static void mc_poller_parked_listener(void *argument) {
    struct mc_poller_wake_ctx *const ctx = argument;
    assert(blorp_poller_wait(blorp_task_current(), ctx->fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(ctx->fds[0], &byte, 1, 0) == 1 && byte == 'W');
}

static void mc_poller_barrier_worker(void *argument) {
    struct mc_poller_wake_ctx *const ctx = argument;
    const int cur = atomic_fetch_add(&ctx->active, 1) + 1;
    int prev = atomic_load(&ctx->max_parallel);
    while (cur > prev && !atomic_compare_exchange_weak(&ctx->max_parallel, &prev, cur)) {}
    while (atomic_load(&ctx->max_parallel) < 2) blorp_thread_pause();
    atomic_fetch_sub(&ctx->active, 1);
}

static void mc_poller_wake_spawner(void *argument) {
    struct mc_poller_wake_ctx *const ctx = argument;
    struct blorp_task *const self = blorp_task_current();
    while (atomic_load(&blorp_poller.waiter_count) < 1) blorp_task_yield(self);
    /* Wait briefly while the other carrier parks inside kevent/epoll_wait with sleepers == 0. */
    const int64_t wait_until = blorp_clock_now() + 5000000;
    while (blorp_clock_now() < wait_until) blorp_thread_pause();
    struct blorp_scope inner;
    struct blorp_task b1, b2;
    blorp_scope_open(&inner);
    blorp_scope_start(&inner, &b1, mc_poller_barrier_worker, ctx);
    blorp_scope_start(&inner, &b2, mc_poller_barrier_worker, ctx);
    blorp_scope_wait(&inner);
    const char wake = 'W';
    assert(send(ctx->fds[1], &wake, 1, 0) == 1);
}

static void mc_poller_spin_after_read(void *argument) {
    int *const fds = argument;
    assert(blorp_poller_wait(blorp_task_current(), fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    char byte = 0;
    assert(recv(fds[0], &byte, 1, 0) == 1 && byte == 'S');
    while (!blorp_task_cancelled()) blorp_thread_pause();
}

static void mc_poller_idle_socket(void *argument) {
    int *const fds = argument;
    assert(blorp_poller_wait(blorp_task_current(), fds[0], BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_CANCELLED);
}

static void mc_poller_trigger_sender(void *argument) {
    int *const fds = argument;
    struct blorp_task *const self = blorp_task_current();
    while (atomic_load(&blorp_poller.waiter_count) < 2) blorp_task_yield(self);
    const char byte = 'S';
    assert(send(fds[1], &byte, 1, 0) == 1);
}

static void mc_poller_sleep_then_spin(void *argument) {
    (void)argument;
    blorp_task_sleep(blorp_task_current(), 5000000);
    while (!blorp_task_cancelled()) blorp_thread_pause();
}

static void case_multi_carrier_poller_handoff(void) {
    setenv("BLORP_THREADS", "2", 1);

    /* (a) With sleepers == 0 and Carrier 1 parked in the poller, spawning work wakes Carrier 1. */
    struct mc_poller_wake_ctx wake_ctx;
    memset(&wake_ctx, 0, sizeof wake_ctx);
    make_nonblocking_pair(wake_ctx.fds);
    struct blorp_scope scope;
    struct blorp_task t1, t2;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, mc_poller_parked_listener, &wake_ctx);
    blorp_scope_start(&scope, &t2, mc_poller_wake_spawner, &wake_ctx);
    blorp_scope_wait(&scope);
    assert(atomic_load(&wake_ctx.max_parallel) >= 2);
    assert(close(wake_ctx.fds[0]) == 0 && close(wake_ctx.fds[1]) == 0);

    /* (b) Waking 1 fiber from poller_wait_multi that then spins hands off timer/poller duty to the other carrier. The race's
       deadline is the timer the other carrier must fire, so it stays a timer; LATE_DEADLINE_NS puts it after the byte
       has woken r1, which it must, on a stalled machine too. */
    int fds_a[2], fds_b[2];
    make_nonblocking_pair(fds_a);
    make_nonblocking_pair(fds_b);
    const int64_t timeout = LATE_DEADLINE_NS;
    struct blorp_race race;
    struct blorp_task r1, r2, r3;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &r1, mc_poller_spin_after_read, fds_a);
    blorp_scope_start(&race.scope, &r2, mc_poller_idle_socket, fds_b);
    blorp_scope_start(&race.scope, &r3, mc_poller_trigger_sender, fds_a);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
    assert(close(fds_a[0]) == 0 && close(fds_a[1]) == 0);
    assert(close(fds_b[0]) == 0 && close(fds_b[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);

    /* (c) Expiring 1 timer out of poller_wait_multi (got == 0) while a socket is parked hands off duty before spinning. It
       passes under any stall, since a deadline that comes first ends r1's sleep and r2's wait has no deadline of its own,
       but a stall that brings both timers due at once may leave the handoff untested on that run. */
    make_nonblocking_pair(fds_b);
    const int64_t expiry_timeout = 30000000;
    blorp_race_open(&race, &expiry_timeout);
    blorp_scope_start(&race.scope, &r1, mc_poller_sleep_then_spin, NULL);
    blorp_scope_start(&race.scope, &r2, mc_poller_idle_socket, fds_b);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
    assert(close(fds_b[0]) == 0 && close(fds_b[1]) == 0);
    assert(atomic_load(&blorp_poller.waiter_count) == 0);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    signal(SIGPIPE, SIG_IGN);
    alarm(ALARM_SECONDS);
    if (argc != 2) {
        fprintf(stderr, "usage: poller_probe <case>\n");
        return 2;
    }
    const char *const mode = argv[1];
    if (strcmp(mode, "read_write_ready") == 0) case_read_write_ready();
    else if (strcmp(mode, "eof_and_reset") == 0) case_eof_and_reset();
    else if (strcmp(mode, "deadlines_non_early_and_cap") == 0) case_deadlines_non_early_and_cap();
    else if (strcmp(mode, "cancel_and_non_cancellable") == 0) case_cancel_and_non_cancellable();
    else if (strcmp(mode, "two_waiters_same_fd") == 0) case_two_waiters_same_fd();
    else if (strcmp(mode, "close_and_fd_reuse_generation") == 0) case_close_and_fd_reuse_generation();
    else if (strcmp(mode, "high_descriptor") == 0) case_high_descriptor();
    else if (strcmp(mode, "soft_failure_retry") == 0) case_soft_failure_retry();
    else if (strcmp(mode, "yielding_fiber_no_starvation") == 0) case_yielding_fiber_no_starvation();
    else if (strcmp(mode, "simulate_interop") == 0) case_simulate_interop();
    else if (strcmp(mode, "inbox_wakeup_race") == 0) case_inbox_wakeup_race();
    else if (strcmp(mode, "multi_carrier_poller_handoff") == 0) case_multi_carrier_poller_handoff();
    else {
        fprintf(stderr, "unknown poller_probe case: %s\n", mode);
        return 2;
    }
    return blorp_memory_finish(0);
}
