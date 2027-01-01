/* Native probe of TCP_ACCEPT_RUNTIME, serve's native (NETWORKING_PLAN.md, section 3), built with the unmodified
 * production fragments in the order a program that calls serve emits them: admission at the limit, each class of
 * accept's errors, cancellation where the acceptor waits for the listener, for admission and before it starts, a
 * connection reset before its accept, and the peer a handler reads from its descriptor. Then the connection ceiling
 * (section 6): its formula from fixed readings, the capped helpers' share, its readers, admission under it across two
 * serves, a handler whose fiber cannot be made, and a serve in a handler's simulate. The suite writes tcp_accept_base_runtime.c, every fragment before
 * the ceiling with the peer natives, tcp_accept_ceiling_runtime.c, and tcp_accept_runtime.c. A case's handler stands
 * in for the job's trampoline and serve's lend, and its clients are plain sockets. Each case is the only argument. A
 * case that passes returns the strict leak check's status and prints only its report; a fault stops the program. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macro below, so that it rewrites the native's call and not these headers' declarations. */
#include <arpa/inet.h>
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* mmap and mprotect, as a fiber's create calls them: while `maps_to_fail` or `guards_to_fail` counts down, each fails
 * with ENOMEM, as Linux's guard does at vm.max_map_count. The accept below arms them for one handler's fiber. munmap
 * counts the mappings given back. */
static atomic_int maps_to_fail, guards_to_fail, unmapped;
static void *probe_mmap(void *address, size_t length, int protection, int flags, int descriptor, off_t offset) {
    int expected = atomic_load(&maps_to_fail);
    while (expected > 0) {
        if (atomic_compare_exchange_weak(&maps_to_fail, &expected, expected - 1)) {
            errno = ENOMEM;
            return MAP_FAILED;
        }
    }
    return mmap(address, length, protection, flags, descriptor, offset);
}
static int probe_mprotect(void *address, size_t length, int protection) {
    int expected = atomic_load(&guards_to_fail);
    while (expected > 0) {
        if (atomic_compare_exchange_weak(&guards_to_fail, &expected, expected - 1)) {
            errno = ENOMEM;
            return -1;
        }
    }
    return mprotect(address, length, protection);
}
static int probe_munmap(void *address, size_t length) {
    atomic_fetch_add(&unmapped, 1);
    return munmap(address, length);
}
#define mmap probe_mmap
#define mprotect probe_mprotect
#define munmap probe_munmap
#include "tcp_accept_base_runtime.c"
#undef mmap
#undef mprotect
#undef munmap

/* getrlimit, as the ceiling reads RLIMIT_NOFILE: `descriptors_most`, once set, in place of the soft limit, so that a
 * case can fix the ceiling. */
static rlim_t descriptors_most;
static int probe_getrlimit(int resource, struct rlimit *limit) {
    if (resource != RLIMIT_NOFILE || descriptors_most == 0) return getrlimit(resource, limit);
    limit->rlim_cur = limit->rlim_max = descriptors_most;
    return 0;
}
#define getrlimit probe_getrlimit
#include "tcp_accept_ceiling_runtime.c"
#undef getrlimit

/* accept, as the native calls it. Each call takes the next of `injected`: an errno it fails with, or 0 for the real
 * accept. Once they are spent, each call fails with `then`, or with 0 calls the real accept. Each call notes when it
 * came on the virtual clock, or -1 on the real scheduler. A real accept arms its call's `fiber_failures` for the
 * handler's fiber, which is the next one made, and one that finds the backlog empty counts in `empty_accepts`, which
 * a thread of a case reads. */
enum { MOST_CALLS = 64 };
enum fiber_failure { NO_FAILURE, MAP_FAILURE, GUARD_FAILURE };
static int injected[MOST_CALLS];
static enum fiber_failure fiber_failures[MOST_CALLS];
static int injected_count, then;
static atomic_int accept_calls;
static atomic_int empty_accepts;
static int64_t accept_times[MOST_CALLS];
static int probe_accept(int listener, struct sockaddr *address, socklen_t *length) {
    const int call = atomic_fetch_add(&accept_calls, 1);
    int64_t now = -1;
    if (!blorp_task_virtual_time(blorp_task_current(), &now)) now = -1;
    if (call < MOST_CALLS) accept_times[call] = now;
    const int failure = call < injected_count ? injected[call] : then;
    if (failure != 0) {
        errno = failure;
        return -1;
    }
    const int accepted = accept(listener, address, length);
    if (accepted < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) atomic_fetch_add(&empty_accepts, 1);
    if (accepted >= 0 && call < MOST_CALLS) {
        atomic_store(&maps_to_fail, fiber_failures[call] == MAP_FAILURE);
        atomic_store(&guards_to_fail, fiber_failures[call] == GUARD_FAILURE);
    }
    return accepted;
}
#define accept probe_accept
#include "tcp_accept_runtime.c"
#undef accept

enum { ALARM_SECONDS = 30, LONG_SLEEP = 10 };
static const int64_t MILLISECOND = 1000000, SECOND = 1000000000;

/* ---- listeners and clients, made in place --------------------------------------------------------------------- */

/* A nonblocking listener on `family`'s loopback, on a port the system chooses, as blorp_tcp_listen makes one, and
 * that address. */
static int listening(int family, union blorp_tcp_address *address, socklen_t *length) {
    memset(address, 0, sizeof *address);
    if (family == AF_INET6) {
        address->v6.sin6_family = AF_INET6;
        address->v6.sin6_addr = in6addr_loopback;
        *length = sizeof address->v6;
    } else {
        address->v4.sin_family = AF_INET;
        address->v4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        *length = sizeof address->v4;
    }
    const int listener = socket(family, SOCK_STREAM, 0);
    assert(listener >= 0);
    const int flags = fcntl(listener, F_GETFL);
    assert(flags >= 0 && fcntl(listener, F_SETFL, flags | O_NONBLOCK) == 0);
    assert(bind(listener, &address->any, *length) == 0 && listen(listener, SOMAXCONN) == 0);
    assert(getsockname(listener, &address->any, length) == 0);
    return listener;
}
/* A client whose connect has completed, so the connection waits in the listener's backlog until an accept. */
static int connected(const union blorp_tcp_address *address, socklen_t length) {
    const int client = socket(address->any.sa_family, SOCK_STREAM, 0);
    assert(client >= 0 && connect(client, &address->any, length) == 0);
    return client;
}
static int64_t local_port(int descriptor) {
    union blorp_tcp_address address;
    socklen_t length = sizeof address;
    assert(getsockname(descriptor, &address.any, &length) == 0);
    return ntohs(address.any.sa_family == AF_INET6 ? address.v6.sin6_port : address.v4.sin_port);
}
/* Resets the connection: SO_LINGER 0, then close. */
static void reset(int client) {
    const struct linger abrupt = {1, 0};
    assert(setsockopt(client, SOL_SOCKET, SO_LINGER, &abrupt, sizeof abrupt) == 0 && close(client) == 0);
}
/* Whether a connection still waits in the listener's backlog: one accept takes it, and closes it. */
static int still_pending(int listener) {
    const int connection = accept(listener, NULL, NULL);
    if (connection < 0) return 0;
    assert(close(connection) == 0);
    return 1;
}

/* ---- the handler ---------------------------------------------------------------------------------------------- */

/* What a serve's handlers saw, in the order they began: each one's peer and the first byte it read, the most live at
 * once, and when each began on the virtual clock. Its handlers run on one carrier, so it takes no lock. */
enum { MOST_SERVED = 16 };
struct served {
    int64_t sleeps[MOST_SERVED]; /* how long the handler that begins in each place sleeps before it closes, or 0 */
    int count, live, most_live, cancelled;
    int64_t began[MOST_SERVED];
    int64_t ports[MOST_SERVED];
    char addresses[MOST_SERVED][INET6_ADDRSTRLEN];
    char first_bytes[MOST_SERVED]; /* 0 when there was none to read */
};
/* Handlers live in every serve of a case, and the most at once; probe_lock guards test records across carriers. */
static pthread_mutex_t probe_lock = PTHREAD_MUTEX_INITIALIZER;
static int live_across, most_live_across;
/* The stand-in for the job's trampoline and serve's lend: it reads the peer from the descriptor through the peer
 * natives, closes a connection whose peer has gone unserved, and closes the rest once served. */
static void handle(void *job, int64_t descriptor) {
    struct served *const served = job;
    struct blorp_task *const self = blorp_task_current();
    struct blorp_string *address = NULL;
    int64_t port = 0, error = 0;
    if (blorp_tcp_peer_address(descriptor, &address, &error) != BLORP_FS_SUCCEEDED ||
        blorp_tcp_peer_port(descriptor, &port, &error) != BLORP_FS_SUCCEEDED) {
        if (address != NULL) blorp_string_release(address);
        assert(close((int)descriptor) == 0);
        return;
    }
    int64_t began = -1;
    if (!blorp_task_virtual_time(self, &began)) began = -1;
    char byte = 0;
    if (recv((int)descriptor, &byte, 1, 0) != 1) byte = 0;
    pthread_mutex_lock(&probe_lock);
    const int index = served->count++;
    assert(self != NULL && index < MOST_SERVED && address->length < INET6_ADDRSTRLEN);
    if (++served->live > served->most_live) served->most_live = served->live;
    if (++live_across > most_live_across) most_live_across = live_across;
    served->began[index] = began;
    served->ports[index] = port;
    memcpy(served->addresses[index], address->bytes, (size_t)address->length + 1);
    served->first_bytes[index] = byte;
    const int64_t sleep_for = served->sleeps[index];
    pthread_mutex_unlock(&probe_lock);
    blorp_string_release(address);
    if (sleep_for > 0) blorp_task_sleep(self, sleep_for);
    const int cancelled = blorp_task_cancelled();
    pthread_mutex_lock(&probe_lock);
    served->cancelled += cancelled;
    served->live--;
    live_across--;
    pthread_mutex_unlock(&probe_lock);
    assert(close((int)descriptor) == 0);
}

/* ---- races of serve against a claim --------------------------------------------------------------------------- */

/* A branch of a race: its work, then its claim. */
struct branch {
    struct blorp_task task;
    void (*work)(struct branch *self);
    int won;
    ptrdiff_t index; /* its index in its race, which emit passes to the claim */
};
static void branch_entry(void *argument) {
    struct branch *const self = argument;
    self->work(self);
    self->won = blorp_race_claim(&self->task, self->index);
}
/* One serve: its listener and limit, what its handlers saw, and whether it returned. A case has one, or two with
 * `other`. */
struct serving {
    int listener;
    int64_t limit;
    struct served served;
    atomic_int returned;
};
static struct serving serving, other;
static void serve(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(serving.listener, serving.limit, handle, &serving.served);
    serving.returned = 1;
}
/* The second serve begins `other_delay` after the first, so the first queues for a place first. With
 * `other_cancel_at`, it races a branch of its own that wins at that time on the clock, after counting in
 * `queued_at_cancel` the acceptors queued for a place, and the win cancels the second serve alone. */
static int64_t other_delay, other_cancel_at;
static int queued_at_cancel;
static void serve_other_now(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(other.listener, other.limit, handle, &other.served);
    other.returned = 1;
}
static void cancel_other(struct branch *self) {
    blorp_task_sleep(&self->task, other_cancel_at - other_delay);
    blorp_kernel_lock(&blorp_tcp_places.lock);
    for (const struct blorp_task *queued = blorp_tcp_places.waiting.head; queued != NULL; queued = queued->next)
        queued_at_cancel++;
    blorp_kernel_unlock(&blorp_tcp_places.lock);
}
/* With a cancel, the branch outlives its serve until the claim cancels it, so that its return does not decide
 * race_two_serves. */
static void serve_other(struct branch *self) {
    blorp_task_sleep(&self->task, other_delay);
    if (other_cancel_at == 0) {
        serve_other_now(self);
        return;
    }
    struct branch inner[2] = {{.work = serve_other_now}, {.work = cancel_other, .index = 1}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < 2; index++) blorp_scope_start(&race.scope, &inner[index].task, branch_entry, &inner[index]);
    assert(blorp_race_wait(&race) == 1 && other.returned);
    while (!blorp_task_cancelled()) blorp_task_sleep(&self->task, SECOND);
}
/* Claims once `ready` holds: asked at each turn, or with `poll` every so often, on the scheduler's clock. */
static int (*ready)(void);
static int64_t poll_every;
static void claim_when_ready(struct branch *self) {
    while (!ready()) blorp_task_sleep(&self->task, poll_every);
}
/* serve, or a case's `serve_work`, against claim_when_ready, with no deadline. The claim's win cancels serve, which
 * must return. Under simulate, `ended` is when the race's wait returned. */
static int64_t ended;
static void (*serve_work)(struct branch *self) = serve;
static void race_serve(void *argument) {
    (void)argument;
    struct branch branches[2] = {{.work = serve_work}, {.work = claim_when_ready, .index = 1}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < 2; index++) blorp_scope_start(&race.scope, &branches[index].task, branch_entry, &branches[index]);
    assert(blorp_race_wait(&race) == 1 && branches[1].won && !branches[0].won && serving.returned);
    struct blorp_task *const self = blorp_task_current();
    if (self == NULL || !blorp_task_virtual_time(self, &ended)) ended = -1;
}
/* Both serves against claim_when_ready, which wins: on the claim's win, the race cancels both, which must return. */
static void race_two_serves(void *argument) {
    (void)argument;
    struct branch branches[3] = {
        {.work = serve}, {.work = serve_other, .index = 1}, {.work = claim_when_ready, .index = 2}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < 3; index++) blorp_scope_start(&race.scope, &branches[index].task, branch_entry, &branches[index]);
    assert(blorp_race_wait(&race) == 2 && branches[2].won && serving.returned && other.returned);
}
/* No fiber or wait is left, and every place under the ceiling is free, with no acceptor queued for one. */
static int all_idle(void) {
    return blorp_task_current() == NULL && atomic_load(&blorp_fibers_live) == 0 && blorp_scheduler.live == 0 &&
           blorp_scheduler.jobs == 0 && atomic_load(&blorp_poller.waiter_count) == 0 &&
           atomic_load(&blorp_scheduler.poller_waits) == 0 && blorp_scheduler.timers.count == 0 &&
           blorp_scheduler.places == 0 && blorp_tcp_places.live == 0 && blorp_tcp_places.waiting.head == NULL &&
           blorp_tcp_places.waiting.tail == NULL;
}
static int served_all(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 6 && serving.served.live == 0;
    pthread_mutex_unlock(&probe_lock);
    return done;
}
static int served_one(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 1;
    pthread_mutex_unlock(&probe_lock);
    return done;
}
static int accepted_once(void) { return atomic_load(&accept_calls) >= 1; }

/* ---- cases ---------------------------------------------------------------------------------------------------- */

/* Six clients wait in the backlog, and limit 2 admits two at a time: each handler sleeps a second, so they begin at
 * 0, 0, 1, 1, 2 and 2 s, and never more than two are live. Under simulate, where a sleep takes no real time; once the
 * backlog is empty, accept fails with EMFILE, whose backoff sleeps, so the clock moves on to the claim. */
static int admission(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 2;
    for (int index = 0; index < 6; index++) serving.served.sleeps[index] = SECOND;
    int clients[6];
    for (int index = 0; index < 6; index++) clients[index] = connected(&address, length);
    for (int index = 0; index < 6; index++) injected[index] = 0;
    injected_count = 6;
    then = EMFILE;
    ready = served_all;
    poll_every = 100 * MILLISECOND;
    blorp_simulate(0, race_serve, NULL);
    const struct served *const served = &serving.served;
    assert(served->most_live == 2 && served->cancelled == 0);
    for (int index = 0; index < 6; index++) {
        assert(served->began[index] == index / 2 * SECOND && strcmp(served->addresses[index], "127.0.0.1") == 0);
        int found = 0;
        for (int client = 0; client < 6; client++) found += served->ports[index] == local_port(clients[client]);
        assert(found == 1);
    }
    for (int index = 0; index < 6; index++) assert(close(clients[index]) == 0);
    assert(close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* Each class of accept's errors (section 3, rule 4), under simulate, read from when each accept came: the errors to
 * try again at once come at the same time; the rest back off from 5 ms, doubling to 1 s; and the backoff starts again
 * from 5 ms after a connection is served. */
static const int AGAIN_AT_ONCE[] = {
    EINTR, ECONNABORTED, EPROTO, ENETDOWN, ENOPROTOOPT, EHOSTDOWN, EHOSTUNREACH, EOPNOTSUPP, ENETUNREACH,
#ifdef ENONET
    ENONET,
#endif
};
static const int BACK_OFF[] = {EMFILE, EMFILE, EMFILE, EMFILE, EMFILE, EMFILE, EMFILE, EMFILE, EMFILE,
                               EMFILE, ENFILE, ENOBUFS, ENOMEM, EPERM,  EIO};
static int injected_spent(void) { return accept_calls > injected_count + 1; }
static int accept_errors(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 1;
    const int client = connected(&address, length);
    const int again = (int)(sizeof AGAIN_AT_ONCE / sizeof *AGAIN_AT_ONCE);
    const int back_off = (int)(sizeof BACK_OFF / sizeof *BACK_OFF);
    for (int index = 0; index < again; index++) injected[injected_count++] = AGAIN_AT_ONCE[index];
    for (int index = 0; index < back_off; index++) injected[injected_count++] = BACK_OFF[index];
    injected[injected_count++] = 0; /* the client's connection, served */
    then = EMFILE;
    ready = injected_spent;
    /* A claim asked at each turn would keep a turn ready, and the virtual clock moves only when none is. */
    poll_every = MILLISECOND;
    blorp_simulate(0, race_serve, NULL);
    /* The gap after each injected call, then after the served one, then after the first EMFILE that follows. */
    int64_t expected[MOST_CALLS];
    int gaps = 0;
    for (int index = 0; index < again; index++) expected[gaps++] = 0;
    int64_t step = 5 * MILLISECOND;
    for (int index = 0; index < back_off; index++) {
        expected[gaps++] = step;
        step = step > SECOND / 2 ? SECOND : 2 * step;
    }
    expected[gaps++] = 0;
    expected[gaps++] = 5 * MILLISECOND;
    assert(accept_calls > gaps);
    for (int gap = 0; gap < gaps; gap++) assert(accept_times[gap + 1] - accept_times[gap] == expected[gap]);
    assert(serving.served.count == 1 && serving.served.ports[0] == local_port(client));
    assert(close(client) == 0 && close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* EBADF, EINVAL and ENOTSOCK mean the descriptor is not a listening socket, which serve's always is: the native stops
 * the program, naming the errno. */
static int accept_fault(int number) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    injected[0] = number;
    injected_count = 1;
    blorp_tcp_accept_each(serving.listener, 1, handle, &serving.served);
    return 1;
}

/* A cancel while the acceptor waits for the listener ends the wait, through the poller's cancel, and serve returns
 * having accepted nothing more (rule 5). On the real scheduler, where the wait uses the poller. */
static int cancel_while_waiting(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 4;
    ready = accepted_once;
    poll_every = 0;
    race_serve(NULL);
    assert(accept_calls == 1 && serving.served.count == 0);
    assert(close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A cancel while the acceptor waits for admission leaves that wait, as it leaves a join, and cancels the handler,
 * whose sleep ends; the handler's end wakes the acceptor, which accepts nothing more. The second client is still in
 * the backlog once serve returns, at the cancel's virtual 0.1 s. */
static int cancel_while_admitting(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 1;
    serving.served.sleeps[0] = LONG_SLEEP * SECOND;
    const int clients[2] = {connected(&address, length), connected(&address, length)};
    ready = served_one;
    poll_every = 100 * MILLISECOND;
    blorp_simulate(0, race_serve, NULL);
    assert(ended == 100 * MILLISECOND && accept_calls == 1);
    assert(serving.served.count == 1 && serving.served.cancelled == 1 && serving.served.live == 0);
    assert(still_pending(serving.listener));
    assert(close(clients[0]) == 0 && close(clients[1]) == 0 && close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* Called in a task already cancelled, serve returns at once and accepts nothing (rule 1): the branch yields, so a
 * deadline of 0 decides its race first, and the client is still in the backlog. */
static void yield_then_serve(struct branch *self) {
    blorp_task_sleep(&self->task, 0);
    assert(self->task.cancelled);
    serve(self);
}
static int already_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 1;
    const int client = connected(&address, length);
    const int64_t at_once = 0;
    struct branch branch = {.work = yield_then_serve};
    struct blorp_race race;
    blorp_race_open(&race, &at_once);
    blorp_scope_start(&race.scope, &branch.task, branch_entry, &branch);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT && serving.returned);
    assert(accept_calls == 0 && serving.served.count == 0 && still_pending(serving.listener));
    assert(close(client) == 0 && close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A client that resets before its accept leaves serve serving the next. macOS accepts the reset connection, and then
 * refuses TCP_NODELAY with EINVAL, so it is closed unserved; Linux serves it, and its read finds the reset. Either
 * way the next client, which sent 'b', is served. Under simulate. */
static int64_t next_port;
static int served_next(void) {
    pthread_mutex_lock(&probe_lock);
    int found = 0;
    for (int index = 0; index < serving.served.count; index++)
        if (serving.served.ports[index] == next_port) found = 1;
    pthread_mutex_unlock(&probe_lock);
    return found;
}
static int reset_before_accept(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 1;
    reset(connected(&address, length));
    const int next = connected(&address, length);
    assert(send(next, "b", 1, 0) == 1);
    next_port = local_port(next);
    ready = served_next;
    poll_every = 0;
    blorp_simulate(0, race_serve, NULL);
    const struct served *const served = &serving.served;
    assert(served->count >= 1 && served->ports[served->count - 1] == next_port);
    assert(served->first_bytes[served->count - 1] == 'b');
    assert(close(next) == 0 && close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A handler reads its peer's address from its descriptor as inet_ntop writes it, which IpAddress reads, and its port:
 * over IPv4 and over IPv6. On the real scheduler. */
static int peer_addresses(void) {
    alarm(ALARM_SECONDS);
    const int families[2] = {AF_INET, AF_INET6};
    const char *const texts[2] = {"127.0.0.1", "::1"};
    for (int index = 0; index < 2; index++) {
        union blorp_tcp_address address;
        socklen_t length;
        memset(&serving, 0, sizeof serving);
        accept_calls = 0;
        serving.listener = listening(families[index], &address, &length);
        serving.limit = 1;
        const int client = connected(&address, length);
        ready = served_one;
        poll_every = 0;
        race_serve(NULL);
        assert(serving.served.count == 1 && strcmp(serving.served.addresses[0], texts[index]) == 0);
        assert(serving.served.ports[0] == local_port(client));
        assert(close(client) == 0 && close(serving.listener) == 0);
    }
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* ---- the connection ceiling ---------------------------------------------------------------------------------- */

/* Readings with every limit left out, which a case fills in. */
static struct blorp_ceiling_readings unread(void) {
    return (struct blorp_ceiling_readings){
        .descriptors = BLORP_CEILING_UNCOUNTED,
        .descriptors_most = BLORP_CEILING_NO_LIMIT,
        .mappings = BLORP_CEILING_UNCOUNTED,
        .mappings_most = BLORP_CEILING_NO_LIMIT,
    };
}
static const struct blorp_ceiling_share NO_SHARE = {0, 0};
/* The ceiling `readings` give, with nothing set aside. */
static int64_t ceiling_of(struct blorp_ceiling_readings readings) { return blorp_connection_ceiling_of(readings, NO_SHARE); }

/* Each term from fixed readings (Landing 8: 1 descriptor and on Linux 2 mappings per connection, 0 helper threads):
 * what is left of a limit, over what one connection holds of it, less the reserve of 128. A count that could not be
 * read counts as none in use, so its term is still a bound; a limit that could not be read leaves its term out, as an
 * unlimited limit does, and with every term out there is no ceiling. */
static int ceiling_terms(void) {
    struct blorp_ceiling_readings macos = unread();
    macos.descriptors = 100;
    macos.descriptors_most = 1000;
    assert(ceiling_of(macos) == 900 / BLORP_CONNECTION_DESCRIPTORS - 128);

    struct blorp_ceiling_readings linux = unread();
    linux.mappings = 200;
    linux.mappings_most = 4200;
    assert(ceiling_of(linux) == 4000 / BLORP_CONNECTION_MAPPINGS - 128);
    linux.descriptors = 50;
    linux.descriptors_most = 1050;
    assert(ceiling_of(linux) == 1000 / BLORP_CONNECTION_DESCRIPTORS - 128);

    struct blorp_ceiling_readings unreadable = linux;
    unreadable.descriptors = BLORP_CEILING_UNCOUNTED;
    unreadable.mappings = BLORP_CEILING_UNCOUNTED;
    assert(ceiling_of(unreadable) == 1050 / BLORP_CONNECTION_DESCRIPTORS - 128);
    unreadable.descriptors_most = BLORP_CEILING_NO_LIMIT;
    assert(ceiling_of(unreadable) == 4200 / BLORP_CONNECTION_MAPPINGS - 128);
    unreadable.mappings_most = BLORP_CEILING_NO_LIMIT;
    assert(ceiling_of(unreadable) == BLORP_CEILING_NO_LIMIT && ceiling_of(unread()) == BLORP_CEILING_NO_LIMIT);
    return blorp_memory_finish(0);
}

/* The reserve is 128 connections' worth, and the ceiling is at least 1: with as much left as 130 connections hold
 * it is 2, at 129 or 128 or none it is 1, and so it is when more is in use than the limit allows. */
static int ceiling_reserve_and_floor(void) {
    struct blorp_ceiling_readings readings = unread();
    readings.descriptors = 10;
    const int64_t worth[] = {130, 129, 128, 0};
    const int64_t ceilings[] = {2, 1, 1, 1};
    for (int index = 0; index < 4; index++) {
        readings.descriptors_most = 10 + worth[index] * BLORP_CONNECTION_DESCRIPTORS;
        assert(ceiling_of(readings) == ceilings[index]);
    }
    readings.descriptors_most = 5;
    assert(ceiling_of(readings) == 1);
    return blorp_memory_finish(0);
}

/* What each kind of capped helper sets aside: a lookup's 256 helpers each holding a pipe (512 descriptors) and on
 * Linux a stack and guard (512 mappings); and on macOS a certificate check's 256 helpers holding 512 descriptors. */
static int ceiling_share(void) {
    const struct blorp_ceiling_share none = blorp_ceiling_share_of(0, 0, 0);
    const struct blorp_ceiling_share lookups = blorp_ceiling_share_of(1, 0, 0);
    const struct blorp_ceiling_share checks = blorp_ceiling_share_of(0, 1, 0);
    const struct blorp_ceiling_share both = blorp_ceiling_share_of(1, 1, 0);
    const struct blorp_ceiling_share carriers = blorp_ceiling_share_of(0, 0, 3);
    assert(none.descriptors == 0 && none.mappings == 0);
#if defined(__APPLE__)
    assert(lookups.descriptors == 512 && lookups.mappings == 0);
    assert(checks.descriptors == 512 && checks.mappings == 0);
    assert(both.descriptors == 1024 && both.mappings == 0);
    assert(carriers.descriptors == 0 && carriers.mappings == 0);
#else
    assert(lookups.descriptors == 512 && lookups.mappings == 512);
    assert(checks.descriptors == 0 && checks.mappings == 0);
    assert(both.descriptors == 512 && both.mappings == 512);
    assert(carriers.descriptors == 0 && carriers.mappings == 6);
#endif
    struct blorp_ceiling_readings readings = unread();
    readings.descriptors = 7;
    readings.descriptors_most = 7 + 138 * BLORP_CONNECTION_DESCRIPTORS + lookups.descriptors;
    assert(blorp_connection_ceiling_of(readings, lookups) == 10 && ceiling_of(readings) == 10 + 512);
    readings = unread();
    readings.mappings = 100;
    readings.mappings_most = 100 + 138 * BLORP_CONNECTION_MAPPINGS + lookups.mappings;
    assert(blorp_connection_ceiling_of(readings, lookups) == 10);
#if !defined(__APPLE__)
    assert(ceiling_of(readings) == 10 + 256);
#endif
    return blorp_memory_finish(0);
}

/* The readers, on this machine: each count it can read is in use now, each limit is above it, and the ceiling taken
 * from them, at least 1, is the same at every call. */
static int ceiling_readings(void) {
    const struct blorp_ceiling_readings readings = blorp_ceiling_read();
    assert(readings.descriptors >= 1);
    assert(readings.descriptors_most != BLORP_CEILING_NO_LIMIT && readings.descriptors_most > readings.descriptors);
#if !defined(__APPLE__)
    assert(readings.mappings >= 1 && readings.mappings_most > readings.mappings);
#endif
    const int64_t ceiling = blorp_connection_ceiling();
    assert(ceiling >= 1 && blorp_connection_ceiling() == ceiling);
    return blorp_memory_finish(0);
}

#if defined(__linux__)
/* A file of `text` at `path`. */
static void write_text(const char *path, const char *text) {
    FILE *const file = fopen(path, "w");
    assert(file != NULL && fputs(text, file) >= 0 && fclose(file) == 0);
}
static void in_directory(char *path, size_t size, const char *directory, const char *name) {
    assert(snprintf(path, size, "%s/%s", directory, name) < (int)size);
}
/* The Linux readers, from fixed files in a directory of the case's own: counts, limits, lines and entries. */
static int ceiling_linux_files(void) {
    char root[] = "/tmp/blorp_ceiling_XXXXXX";
    assert(mkdtemp(root) != NULL);
    char path[512];
    assert(blorp_ceiling_parse_count("  12\n") == 12 && blorp_ceiling_parse_count("12") == 12);
    assert(blorp_ceiling_parse_count("max\n") == BLORP_CEILING_UNCOUNTED && blorp_ceiling_parse_count("12x") == BLORP_CEILING_UNCOUNTED);
    assert(blorp_ceiling_parse_count("9223372036854775807") == BLORP_CEILING_UNCOUNTED);
    in_directory(path, sizeof path, root, "count");
    write_text(path, "4096\n");
    assert(blorp_ceiling_read_count(path) == 4096 && blorp_ceiling_read_limit(path) == 4096);
    write_text(path, "max\n");
    assert(blorp_ceiling_read_limit(path) == BLORP_CEILING_NO_LIMIT);
    write_text(path, "one\ntwo\nthree\n");
    assert(blorp_ceiling_count_lines(path) == 3 && blorp_ceiling_count_entries(root) == 1);
    assert(unlink(path) == 0);
    assert(blorp_ceiling_read_count(path) == BLORP_CEILING_UNCOUNTED && blorp_ceiling_read_limit(path) == BLORP_CEILING_NO_LIMIT);
    assert(blorp_ceiling_count_lines(path) == BLORP_CEILING_UNCOUNTED && blorp_ceiling_count_entries(path) == BLORP_CEILING_UNCOUNTED);
    assert(rmdir(root) == 0);
    return blorp_memory_finish(0);
}
#endif

/* Takes the ceiling as `ceiling`: the descriptors left are then just what that many connections and the reserve
 * hold, and on any machine the suite runs on every other term is larger. Nothing opens a descriptor between the
 * reading here and the ceiling's own. */
static void take_ceiling(int64_t ceiling) {
    const struct blorp_ceiling_readings readings = blorp_ceiling_read();
    descriptors_most = (rlim_t)(readings.descriptors + (ceiling + BLORP_CONNECTION_RESERVE) * BLORP_CONNECTION_DESCRIPTORS);
    assert(blorp_connection_ceiling() == ceiling);
}
/* Whether the client's connection was closed unserved: its read finds the end at once. */
static int closed_unserved(int client) {
    char byte;
    return recv(client, &byte, 1, 0) == 0;
}
static int served_fifo(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 3 && other.served.count == 1 && live_across == 0;
    pthread_mutex_unlock(&probe_lock);
    return done;
}
static int served_after_cancel(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 2 && serving.served.live == 0 && atomic_load(&other.returned);
    pthread_mutex_unlock(&probe_lock);
    return done;
}
static int served_after_failures(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 1 && serving.served.live == 0;
    pthread_mutex_unlock(&probe_lock);
    return done;
}

/* Two serves under a ceiling of 2 take turns for places, first come, first served, and never run more than 2
 * handlers between them. The first serve's two handlers, which sleep 1 s and 2 s, take both places at 0; it queues
 * with its third connection, and the second serve, which begins at 0.1 s, queues behind it. The first handler's end
 * at 1 s passes its place to the first serve, whose third handler holds it until 3 s, and the second's at 2 s passes
 * its place to the second serve. Under simulate. */
static int ceiling_fifo(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address, other_address;
    socklen_t length, other_length;
    serving.listener = listening(AF_INET, &address, &length);
    other.listener = listening(AF_INET, &other_address, &other_length);
    serving.limit = other.limit = 4;
    serving.served.sleeps[0] = SECOND;
    serving.served.sleeps[1] = 2 * SECOND;
    serving.served.sleeps[2] = 2 * SECOND;
    int clients[4];
    for (int index = 0; index < 3; index++) clients[index] = connected(&address, length);
    clients[3] = connected(&other_address, other_length);
    injected_count = 4;
    then = EMFILE;
    other_delay = 100 * MILLISECOND;
    ready = served_fifo;
    poll_every = 100 * MILLISECOND;
    take_ceiling(2);
    blorp_simulate(0, race_two_serves, NULL);
    assert(most_live_across == 2);
    assert(serving.served.began[0] == 0 && serving.served.began[1] == 0 && serving.served.began[2] == SECOND);
    assert(other.served.began[0] == 2 * SECOND && other.served.ports[0] == local_port(clients[3]));
    for (int index = 0; index < 4; index++) assert(close(clients[index]) == 0);
    assert(close(serving.listener) == 0 && close(other.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A cancel ends a serve's wait in the queue for a place, and the queue goes on without it. Under a ceiling of 1, the
 * first serve's handler holds the place until 2 s; the second serve, which begins at 0.1 s, queues with the
 * connection it accepted until its own race cancels it at 0.5 s, when it closes that connection unserved
 * and returns. The first handler's end then frees the place, which the first serve's next connection takes at 2 s.
 * Under simulate. */
static int ceiling_cancel_while_queued(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address, other_address;
    socklen_t length, other_length;
    serving.listener = listening(AF_INET, &address, &length);
    other.listener = listening(AF_INET, &other_address, &other_length);
    serving.limit = 1;
    other.limit = 1;
    serving.served.sleeps[0] = 2 * SECOND;
    const int clients[2] = {connected(&address, length), connected(&address, length)};
    const int queued = connected(&other_address, other_length);
    injected_count = 3;
    then = EMFILE;
    other_delay = 100 * MILLISECOND;
    other_cancel_at = 500 * MILLISECOND;
    ready = served_after_cancel;
    poll_every = 100 * MILLISECOND;
    take_ceiling(1);
    blorp_simulate(0, race_two_serves, NULL);
    assert(other.served.count == 0 && closed_unserved(queued));
    assert(serving.served.began[0] == 0 && serving.served.began[1] == 2 * SECOND && most_live_across == 1);
    assert(close(clients[0]) == 0 && close(clients[1]) == 0 && close(queued) == 0);
    assert(close(serving.listener) == 0 && close(other.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A handler's end and a cancel of the serve waiting for its place come in one instant on the simulated clock, in the
 * order that `seed` draws. Under a ceiling of 1, the first serve's first handler holds the place until 1 s; the second
 * serve, from 0.1 s, queues with a connection it accepted, and the first serve, its next accept put off by injected
 * errors until 0.155 s, queues behind it. At 1 s the first handler ends, and the second serve's race cancels it. When
 * the end comes first (`queued` 1 when the cancel comes), its place passes to the second serve, whose wait the cancel
 * then finds ended: the serve gives the place on to the first serve, and closes its connection unserved. When the
 * cancel comes first (`queued` 2), it ends the second serve's wait, and the handler's end passes the place over that
 * waiter, still in the queue, to the first serve. Either way the first serve's second connection is served at 1 s.
 * Each seed below draws one order, which the case checks, so a change to the draws fails rather than covering one
 * order twice. */
enum { CANCEL_AFTER_PASS_SEED = 1, CANCEL_BEFORE_PASS_SEED = 0 };
static int place_meets_cancel(int64_t seed, int queued) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address, other_address;
    socklen_t length, other_length;
    serving.listener = listening(AF_INET, &address, &length);
    other.listener = listening(AF_INET, &other_address, &other_length);
    serving.limit = 2;
    other.limit = 1;
    serving.served.sleeps[0] = SECOND;
    const int clients[2] = {connected(&address, length), connected(&address, length)};
    const int cancelled = connected(&other_address, other_length);
    /* The first serve's accepts back off from just after the first until 0.155 s, by 5, 10, 20, 40 and 80 ms; the
     * second serve's first accept, at 0.1 s, comes between. */
    for (int call = 1; call <= 5; call++) injected[call] = EMFILE;
    injected_count = 8;
    then = EMFILE;
    other_delay = 100 * MILLISECOND;
    other_cancel_at = SECOND;
    ready = served_after_cancel;
    poll_every = 100 * MILLISECOND;
    take_ceiling(1);
    blorp_simulate(seed, race_two_serves, NULL);
    assert(accept_times[6] == 100 * MILLISECOND && accept_times[7] == 155 * MILLISECOND);
    assert(queued_at_cancel == queued && other.served.count == 0 && closed_unserved(cancelled));
    assert(serving.served.began[0] == 0 && serving.served.began[1] == SECOND && most_live_across == 1);
    assert(close(clients[0]) == 0 && close(clients[1]) == 0 && close(cancelled) == 0);
    assert(close(serving.listener) == 0 && close(other.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* A handler whose fiber cannot be made, because its stack's mmap fails and then its guard's mprotect, closes its
 * connection unserved, gives up its place, and backs off as for ENOMEM, 5 ms and then 10 ms, while serve goes on:
 * under a ceiling of 1, the third connection is served at once after the second backoff. The guard's failure gives
 * its mapping back, and the failed starts leave the scope's children and the scheduler's live tasks as they were, or
 * serve could not return and nothing would be idle at the end. Under simulate. */
static int unmade_handler_fiber(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 2;
    int clients[3];
    for (int index = 0; index < 3; index++) clients[index] = connected(&address, length);
    injected_count = 3;
    then = EMFILE;
    fiber_failures[0] = MAP_FAILURE;
    fiber_failures[1] = GUARD_FAILURE;
    ready = served_after_failures;
    poll_every = MILLISECOND;
    take_ceiling(1);
    unmapped = 0;
    blorp_simulate(0, race_serve, NULL);
    assert(accept_times[1] - accept_times[0] == 5 * MILLISECOND && accept_times[2] - accept_times[1] == 10 * MILLISECOND);
    assert(serving.served.ports[0] == local_port(clients[2]) && serving.served.began[0] == 15 * MILLISECOND);
    assert(closed_unserved(clients[0]) && closed_unserved(clients[1]) && unmapped == 1);
    for (int index = 0; index < 3; index++) assert(close(clients[index]) == 0);
    assert(close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* ---- a serve under simulate in a handler, while the suspended serve holds every place --------------------------- */

/* The inner serve, in a simulate that the outer serve's handler runs, races a claim that wins once its acceptor has
 * made `inner_calls_to_claim` accept calls in all, polled every millisecond of its clock. */
static int inner_listener, inner_calls_to_claim;
static atomic_int inner_returned;
static struct served inner_served;
static void serve_inner(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(inner_listener, 1, handle, &inner_served);
    atomic_store(&inner_returned, 1);
}
static void claim_after_calls(struct branch *self) {
    while (atomic_load(&accept_calls) < inner_calls_to_claim) blorp_task_sleep(&self->task, MILLISECOND);
}
static void race_inner(void *argument) {
    (void)argument;
    struct branch branches[2] = {{.work = serve_inner}, {.work = claim_after_calls, .index = 1}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < 2; index++) blorp_scope_start(&race.scope, &branches[index].task, branch_entry, &branches[index]);
    assert(blorp_race_wait(&race) == 1 && atomic_load(&inner_returned));
}
static void simulate_inner(void *job, int64_t descriptor) {
    struct served *const served = job;
    pthread_mutex_lock(&probe_lock);
    served->count++;
    pthread_mutex_unlock(&probe_lock);
    blorp_simulate(0, race_inner, NULL);
    assert(close((int)descriptor) == 0);
}
static void serve_outer(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(serving.listener, 1, simulate_inner, &serving.served);
    atomic_store(&serving.returned, 1);
}
static int served_inner_simulation(void) {
    pthread_mutex_lock(&probe_lock);
    const int done = serving.served.count == 1 && atomic_load(&inner_returned);
    pthread_mutex_unlock(&probe_lock);
    return done;
}
/* A client that connects to the inner listener once its acceptor has found the backlog empty, and 50 ms of real time
 * later, after noting the empty accepts by then. */
struct late_client {
    union blorp_tcp_address address;
    socklen_t length;
    int empty_accepts_seen;
    int client;
};
static void *connect_once_waiting(void *argument) {
    struct late_client *const late = argument;
    const struct timespec pause = {0, 1000000}, waiting = {0, 50000000};
    while (atomic_load(&empty_accepts) == 0) assert(nanosleep(&pause, NULL) == 0);
    assert(nanosleep(&waiting, NULL) == 0);
    late->empty_accepts_seen = atomic_load(&empty_accepts);
    late->client = connected(&late->address, late->length);
    return NULL;
}

/* A serve in a simulate that a handler runs, while the suspended scheduler holds every place, has no place to wait
 * for: under a ceiling of 1, the outer handler's, which nothing frees until the simulate returns. So the inner serve
 * closes each connection unserved and backs off, as for a fiber it cannot make, and goes on. Its backoffs take no
 * time on the simulated clock, yet it backs off once per connection and otherwise waits on its empty listener: in 50
 * ms of real time after its backlog runs out it accepts nothing more, and the next connection, which a thread makes
 * then, is accepted and shed in turn. Accepts after the inner serve's fail with EMFILE, so the outer clock moves on to
 * its claim. */
static int serve_under_suspended_places(void) {
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    serving.limit = 1;
    struct late_client late = {.client = -1};
    inner_listener = listening(AF_INET, &late.address, &late.length);
    const int outer_client = connected(&address, length);
    const int inner_clients[2] = {connected(&late.address, late.length), connected(&late.address, late.length)};
    /* The outer connection, the two inner ones, the empty backlog, and the late one. */
    injected_count = 5;
    then = EMFILE;
    inner_calls_to_claim = 5;
    ready = served_inner_simulation;
    poll_every = 10 * MILLISECOND;
    take_ceiling(1);
    pthread_t thread;
    assert(pthread_create(&thread, NULL, connect_once_waiting, &late) == 0);
    serve_work = serve_outer;
    blorp_simulate(0, race_serve, NULL);
    assert(pthread_join(thread, NULL) == 0);
    assert(late.empty_accepts_seen == 1 && atomic_load(&empty_accepts) == 1 && inner_served.count == 0);
    assert(accept_times[1] == 0 && accept_times[2] == 5 * MILLISECOND && accept_times[3] == 15 * MILLISECOND &&
           accept_times[4] == 15 * MILLISECOND);
    assert(closed_unserved(inner_clients[0]) && closed_unserved(inner_clients[1]) && closed_unserved(late.client));
    assert(close(outer_client) == 0 && close(inner_clients[0]) == 0 && close(inner_clients[1]) == 0 &&
           close(late.client) == 0);
    assert(close(serving.listener) == 0 && close(inner_listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

/* L7c multi-carrier serve stress: 32 concurrent loopback clients served under BLORP_THREADS=4 with limit 16. */
enum { MULTI_SERVE_CLIENTS = 32 };
static atomic_int multi_served_count;
static atomic_int multi_served_live;
static atomic_int multi_served_max_live;
static void multi_handle(void *job, int64_t descriptor) {
    (void)job;
    struct blorp_task *const self = blorp_task_current();
    struct blorp_string *address = NULL;
    int64_t port = 0, error = 0;
    assert(blorp_tcp_peer_address(descriptor, &address, &error) == BLORP_FS_SUCCEEDED);
    assert(blorp_tcp_peer_port(descriptor, &port, &error) == BLORP_FS_SUCCEEDED);
    blorp_string_release(address);
    const int now_live = atomic_fetch_add(&multi_served_live, 1) + 1;
    int prev = atomic_load(&multi_served_max_live);
    while (now_live > prev && !atomic_compare_exchange_weak(&multi_served_max_live, &prev, now_live)) {}
    char byte = 0;
    for (;;) {
        const ssize_t got = recv((int)descriptor, &byte, 1, 0);
        if (got == 1) break;
        assert(got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR));
        if (errno != EINTR) assert(blorp_poller_wait(self, (int)descriptor, BLORP_POLL_READ, NULL, 1) == BLORP_POLLER_READY);
    }
    assert(byte == 'x');
    blorp_task_sleep(self, 2 * MILLISECOND);
    atomic_fetch_sub(&multi_served_live, 1);
    atomic_fetch_add(&multi_served_count, 1);
    assert(close((int)descriptor) == 0);
}
static int multi_served_done(void) {
    return atomic_load(&multi_served_count) == MULTI_SERVE_CLIENTS && atomic_load(&multi_served_live) == 0;
}
static void serve_multi(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(serving.listener, 16, multi_handle, NULL);
    atomic_store(&serving.returned, 1);
}
static int multi_carrier_serve(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    union blorp_tcp_address address;
    socklen_t length;
    serving.listener = listening(AF_INET, &address, &length);
    int clients[MULTI_SERVE_CLIENTS];
    for (int index = 0; index < MULTI_SERVE_CLIENTS; index++) {
        clients[index] = connected(&address, length);
        assert(send(clients[index], "x", 1, 0) == 1);
    }
    serve_work = serve_multi;
    ready = multi_served_done;
    poll_every = MILLISECOND;
    race_serve(NULL);
    assert(atomic_load(&multi_served_count) == MULTI_SERVE_CLIENTS);
    assert(atomic_load(&multi_served_max_live) <= 16);
    for (int index = 0; index < MULTI_SERVE_CLIENTS; index++) assert(close(clients[index]) == 0);
    assert(close(serving.listener) == 0 && all_idle());
    return blorp_memory_finish(0);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    /* As a program that calls serve starts its pool, before any job. */
    blorp_blocking_start();
    if (argc != 2) return 2;
    const char *const mode = argv[1];
    if (strcmp(mode, "admission") == 0) return admission();
    if (strcmp(mode, "accept_errors") == 0) return accept_errors();
    if (strcmp(mode, "cancel_while_waiting") == 0) return cancel_while_waiting();
    if (strcmp(mode, "cancel_while_admitting") == 0) return cancel_while_admitting();
    if (strcmp(mode, "already_cancelled") == 0) return already_cancelled();
    if (strcmp(mode, "reset_before_accept") == 0) return reset_before_accept();
    if (strcmp(mode, "peer_addresses") == 0) return peer_addresses();
    if (strcmp(mode, "fault_ebadf") == 0) return accept_fault(EBADF);
    if (strcmp(mode, "fault_einval") == 0) return accept_fault(EINVAL);
    if (strcmp(mode, "fault_enotsock") == 0) return accept_fault(ENOTSOCK);
    if (strcmp(mode, "ceiling_terms") == 0) return ceiling_terms();
    if (strcmp(mode, "ceiling_reserve_and_floor") == 0) return ceiling_reserve_and_floor();
    if (strcmp(mode, "ceiling_share") == 0) return ceiling_share();
    if (strcmp(mode, "ceiling_readings") == 0) return ceiling_readings();
    if (strcmp(mode, "ceiling_fifo") == 0) return ceiling_fifo();
    if (strcmp(mode, "ceiling_cancel_while_queued") == 0) return ceiling_cancel_while_queued();
    if (strcmp(mode, "unmade_handler_fiber") == 0) return unmade_handler_fiber();
    if (strcmp(mode, "cancel_after_place_passed") == 0) return place_meets_cancel(CANCEL_AFTER_PASS_SEED, 1);
    if (strcmp(mode, "place_skips_cancelled_waiter") == 0) return place_meets_cancel(CANCEL_BEFORE_PASS_SEED, 2);
    if (strcmp(mode, "serve_under_suspended_places") == 0) return serve_under_suspended_places();
    if (strcmp(mode, "multi_carrier_serve") == 0) return multi_carrier_serve();
#if defined(__linux__)
    if (strcmp(mode, "ceiling_linux_files") == 0) return ceiling_linux_files();
#endif
    return 2;
}
