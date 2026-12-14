/* Native probe of TCP_ACCEPT_RUNTIME, serve's native (NETWORKING_PLAN.md, section 3), built with the unmodified
 * production fragments in the order a program that calls serve emits them: admission at the limit, each class of
 * accept's errors, cancellation where the acceptor waits for the listener, for admission and before it starts, a
 * connection reset before its accept, and the peer a handler reads from its descriptor. The suite writes
 * tcp_accept_base_runtime.c, every fragment before the native with the peer natives, and tcp_accept_runtime.c. A
 * case's handler stands in for the job's trampoline and serve's lend, and its clients are plain sockets. Each case is
 * the only argument. A case that passes returns the strict leak check's status and prints only its report; a fault
 * stops the program. */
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "tcp_accept_base_runtime.c"

/* accept, as the native calls it. Each call takes the next of `injected`: an errno it fails with, or 0 for the real
 * accept. Once they are spent, each call fails with `then`, or with 0 calls the real accept. Each call notes when it
 * came on the virtual clock, or -1 on the real scheduler. */
enum { MOST_CALLS = 64 };
static int injected[MOST_CALLS];
static int injected_count, then;
static int accept_calls;
static int64_t accept_times[MOST_CALLS];
static int probe_accept(int listener, struct sockaddr *address, socklen_t *length) {
    const int call = accept_calls++;
    int64_t now = -1;
    if (!blorp_task_virtual_time(blorp_task_current(), &now)) now = -1;
    if (call < MOST_CALLS) accept_times[call] = now;
    const int failure = call < injected_count ? injected[call] : then;
    if (failure != 0) {
        errno = failure;
        return -1;
    }
    return accept(listener, address, length);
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

/* What a case's handlers saw, in the order they began: each one's peer and the first byte it read, the most live at
 * once, and when each began on the virtual clock. Its handlers run on one carrier, so it takes no lock. */
enum { MOST_SERVED = 16 };
struct served {
    int64_t sleep; /* how long each handler sleeps before it closes its connection, or 0 */
    int count, live, most_live, cancelled;
    int64_t began[MOST_SERVED];
    int64_t ports[MOST_SERVED];
    char addresses[MOST_SERVED][INET6_ADDRSTRLEN];
    char first_bytes[MOST_SERVED]; /* 0 when there was none to read */
};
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
    const int index = served->count++;
    assert(self != NULL && index < MOST_SERVED && address->length < INET6_ADDRSTRLEN);
    if (++served->live > served->most_live) served->most_live = served->live;
    if (!blorp_task_virtual_time(self, &served->began[index])) served->began[index] = -1;
    served->ports[index] = port;
    memcpy(served->addresses[index], address->bytes, (size_t)address->length + 1);
    blorp_string_release(address);
    char byte = 0;
    if (recv((int)descriptor, &byte, 1, 0) == 1) served->first_bytes[index] = byte;
    if (served->sleep > 0) blorp_task_sleep(self, served->sleep);
    served->cancelled += blorp_task_cancelled();
    served->live--;
    assert(close((int)descriptor) == 0);
}

/* ---- races of serve against a claim --------------------------------------------------------------------------- */

/* A branch of a race: its work, then its claim. */
struct branch {
    struct blorp_task task;
    void (*work)(struct branch *self);
    int won;
};
static void branch_entry(void *argument) {
    struct branch *const self = argument;
    self->work(self);
    self->won = blorp_race_claim(&self->task);
}
/* One serve: its listener and limit, what its handlers saw, and whether it returned. A case has one. */
static struct {
    int listener;
    int64_t limit;
    struct served served;
    int returned;
} serving;
static void serve(struct branch *self) {
    (void)self;
    blorp_tcp_accept_each(serving.listener, serving.limit, handle, &serving.served);
    serving.returned = 1;
}
/* Claims once `ready` holds: asked at each turn, or with `poll` every so often, on the scheduler's clock. */
static int (*ready)(void);
static int64_t poll_every;
static void claim_when_ready(struct branch *self) {
    while (!ready()) blorp_task_sleep(&self->task, poll_every);
}
/* serve against claim_when_ready, with no deadline. The claim's win cancels serve, which must return. Under simulate,
 * `ended` is when the race's wait returned. */
static int64_t ended;
static void race_serve(void *argument) {
    (void)argument;
    struct branch branches[2] = {{.work = serve}, {.work = claim_when_ready}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < 2; index++) blorp_scope_start(&race.scope, &branches[index].task, branch_entry, &branches[index]);
    assert(blorp_race_wait(&race) == 1 && branches[1].won && !branches[0].won && serving.returned);
    struct blorp_task *const self = blorp_task_current();
    if (self == NULL || !blorp_task_virtual_time(self, &ended)) ended = -1;
}
static int all_idle(void) {
    return blorp_task_current() == NULL && atomic_load(&blorp_fibers_live) == 0 && blorp_scheduler.live == 0 &&
           blorp_scheduler.jobs == 0 && blorp_scheduler.timers.count == 0;
}
static int served_all(void) { return serving.served.count == 6 && serving.served.live == 0; }
static int served_one(void) { return serving.served.count == 1; }
static int accepted_once(void) { return accept_calls >= 1; }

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
    serving.served.sleep = SECOND;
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

/* A cancel while the acceptor waits for the listener ends the wait, through the job's cancel, and serve returns
 * having accepted nothing more (rule 5). On the real scheduler, where the wait's helper polls. */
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
    serving.served.sleep = LONG_SLEEP * SECOND;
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
    for (int index = 0; index < serving.served.count; index++)
        if (serving.served.ports[index] == next_port) return 1;
    return 0;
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
    return 2;
}
