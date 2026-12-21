/* Native probe of the tcp natives' bodies on loopback (NETWORKING_PLAN.md, section 2): receive's reads around its
 * wait, connect's cancel and deadline, send's one deadline across partial writes, the listener's options, and the
 * errors each reports. It is built with the unmodified production fragments and the byte List a program that calls
 * them emits; the suite writes them as tcp_runtime.c, with probe_bytes as the List type. Each case is the one
 * argument; a case that passes returns the strict leak check's status and prints nothing on standard output. A
 * case's peer is plain sockets, so the natives under test make no part of it. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <sys/socket.h>
static int fail_recv_after_countdown = 0;
static int fail_recv_errno = 0;
static ssize_t probe_recv(int descriptor, void *buffer, size_t count, int flags) {
    if (fail_recv_after_countdown > 0 && --fail_recv_after_countdown == 0) {
        errno = fail_recv_errno;
        return -1;
    }
    return recv(descriptor, buffer, count, flags);
}
#define recv probe_recv
#include "tcp_runtime.c"
#undef recv
#include <pthread.h>
#include <stdatomic.h>
#include <sys/resource.h>

#define require(condition)                                                                    \
    do {                                                                                      \
        if (!(condition)) {                                                                   \
            fprintf(stderr, "tcp_test: line %d: %s does not hold\n", __LINE__, #condition); \
            exit(1);                                                                          \
        }                                                                                     \
    } while (0)

enum { CASE_ALARM_SECONDS = 30, MAX_DESCRIPTOR = 1024 };
static const int64_t MILLISECOND = 1000000;

static struct blorp_string *text_of(const char *text) { return blorp_string_from_bytes(text, (int64_t)strlen(text)); }
static int open_descriptors(void) {
    int count = 0;
    for (int descriptor = 0; descriptor < MAX_DESCRIPTOR; descriptor++) count += fcntl(descriptor, F_GETFD) >= 0;
    return count;
}
static int64_t since(int64_t start) { return blorp_clock_now() - start; }

/* A listener on loopback's port the system chooses, through the native, and that port. */
static int64_t listening(int64_t *port) {
    struct blorp_string *const loopback = text_of("127.0.0.1");
    int64_t listener = -1, error = 0;
    require(blorp_tcp_listen(loopback, 0, &listener, &error) == BLORP_FS_SUCCEEDED);
    require(blorp_tcp_local_port(listener, port, &error) == BLORP_FS_SUCCEEDED && *port > 0);
    blorp_string_release(loopback);
    return listener;
}
/* A connection through the natives, and the peer's end of it, accepted with plain sockets once the listener holds it,
 * and blocking, which a macOS accept from a nonblocking listener is not. */
static int64_t connected(int64_t *listener, int *peer) {
    int64_t port = 0, connection = -1, error = 0;
    *listener = listening(&port);
    struct blorp_string *const loopback = text_of("127.0.0.1");
    require(blorp_tcp_connect(loopback, port, 1000 * MILLISECOND, &connection, &error) == BLORP_FS_SUCCEEDED);
    blorp_string_release(loopback);
    struct pollfd waiting = {(int)*listener, POLLIN, 0};
    require(poll(&waiting, 1, 5000) == 1);
    *peer = accept((int)*listener, NULL, NULL);
    require(*peer >= 0 && fcntl(*peer, F_SETFL, fcntl(*peer, F_GETFL) & ~O_NONBLOCK) == 0);
    return connection;
}
static void close_all(int64_t listener, int64_t connection, int peer) {
    int64_t error = 0;
    require(blorp_tcp_close(connection, &error) == BLORP_FS_SUCCEEDED);
    require(blorp_tcp_close(listener, &error) == BLORP_FS_SUCCEEDED);
    if (peer >= 0) require(close(peer) == 0);
}
/* What a receive found: BYTES, which must be `expected`, or the code it failed with. No code is 0. */
enum { BYTES = 0 };
static int64_t receive_with(int64_t connection, int64_t nanoseconds, blorp_tcp_receive_wait wait, const char *expected) {
    probe_bytes reply = NULL;
    int64_t error = 0;
    if (blorp_tcp_receive_with(connection, nanoseconds, &reply, &error, wait) == BLORP_FS_FAILED) return error;
    require((size_t)reply->length == strlen(expected) && memcmp(reply->values, expected, strlen(expected)) == 0);
    blorp_list_drop_0_b(reply);
    return BYTES;
}
static int64_t received(int64_t connection, int64_t nanoseconds, const char *expected) {
    return receive_with(connection, nanoseconds, blorp_tcp_receive_wait_here, expected);
}

/* ---- receive ---------------------------------------------------------------------------------------------------- */

/* A cancel that comes with bytes, as a cancelled task's does when the peer has just sent: the wait sees the cancel
 * win, and the bytes come first. Then, with nothing buffered, the cancel is Cancelled, never the end of input. */
static int cancel_peer = -1, cancel_pipe[2] = {-1, -1};
static int send_then_cancel(int descriptor, const int64_t *deadline, enum blorp_readiness *readiness, int64_t *error) {
    (void)error;
    if (cancel_peer >= 0) {
        require(send(cancel_peer, "late", 4, 0) == 4);
        cancel_peer = -1;
        struct pollfd arrived = {descriptor, POLLIN, 0};
        require(poll(&arrived, 1, 5000) == 1);
        require(write(cancel_pipe[1], "", 1) == 1);
    }
    *readiness = blorp_wait_socket(descriptor, POLLIN, cancel_pipe[0], deadline);
    require(*readiness == BLORP_READINESS_CANCELLED);
    return 1;
}
static void receive_delivers_bytes_before_cancelled(void) {
    int64_t listener;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    require(pipe(cancel_pipe) == 0);
    cancel_peer = peer;
    require(receive_with(connection, 5000 * MILLISECOND, send_then_cancel, "late") == BYTES);
    require(receive_with(connection, 5000 * MILLISECOND, send_then_cancel, "") == BLORP_TCP_RECEIVE_CANCELLED);
    close_all(listener, connection, peer);
    require(close(cancel_pipe[0]) == 0 && close(cancel_pipe[1]) == 0);
}
/* Nothing within the timeout is NothingYet, after the whole timeout. */
static void receive_nothing_yet_at_its_deadline(void) {
    int64_t listener;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    const int64_t start = blorp_clock_now();
    require(received(connection, 30 * MILLISECOND, "") == BLORP_TCP_NOTHING_YET);
    require(since(start) >= 30 * MILLISECOND);
    close_all(listener, connection, peer);
}
/* Bytes sent before a FIN come first, then the end of input; a reset peer is Reset. */
static void receive_end_of_input_and_reset(void) {
    int64_t listener;
    int peer;
    int64_t connection = connected(&listener, &peer);
    require(send(peer, "ab", 2, 0) == 2 && shutdown(peer, SHUT_WR) == 0);
    require(received(connection, 5000 * MILLISECOND, "ab") == BYTES);
    require(received(connection, 5000 * MILLISECOND, "") == BLORP_TCP_END_OF_INPUT);
    close_all(listener, connection, peer);
    connection = connected(&listener, &peer);
    const struct linger abort_on_close = {1, 0};
    require(setsockopt(peer, SOL_SOCKET, SO_LINGER, &abort_on_close, sizeof abort_on_close) == 0 && close(peer) == 0);
    require(received(connection, 5000 * MILLISECOND, "") == BLORP_TCP_RESET);
    close_all(listener, connection, -1);
}

/* Boundary and drain coverage for blorp_tcp_look's stack-buffer fast path:
 * 1) exact BLORP_TCP_STACK_BUFFER bytes (no extra drain needed),
 * 2) 16 KiB payload draining past the stack buffer via FIONREAD in one reply,
 * 3) 80 KiB payload exceeding BLORP_TCP_RECEIVE_MOST (each reply stays <= 64 KiB),
 * 4) a hard error on the second drain recv reports Reset and leaks nothing. */
enum { LARGE_RECEIVE_BYTES = 16384, OVER_CAP_RECEIVE_BYTES = 81920 };
struct chunk_writer_args {
    int peer;
    const uint8_t *data;
    size_t length;
};
static void *write_and_finish(void *raw) {
    const struct chunk_writer_args *const args = (const struct chunk_writer_args *)raw;
    size_t sent = 0;
    while (sent < args->length) {
        const ssize_t n = send(args->peer, args->data + sent, args->length - sent, 0);
        require(n > 0);
        sent += (size_t)n;
    }
    require(shutdown(args->peer, SHUT_WR) == 0);
    return NULL;
}
static void fill_pattern(uint8_t *buffer, size_t length) {
    for (size_t i = 0; i < length; i++) buffer[i] = (uint8_t)((i * 37u + 11u) & 0xffu);
}
static int wait_buffered_at_least(int64_t connection, int want) {
    int held = 0;
    for (int spin = 0; spin < 200; spin++) {
        require(ioctl((int)connection, FIONREAD, &held) == 0);
        if (held >= want) break;
        const struct timespec pause = {0, 1000000};
        nanosleep(&pause, NULL);
    }
    return held;
}
static void receive_large_chunk_past_stack_buffer(void) {
    /* 1) Exact 4 KiB stack-buffer boundary: got == sizeof stack, FIONREAD == 0. */
    {
        int64_t listener;
        int peer;
        const int64_t connection = connected(&listener, &peer);
        uint8_t payload[BLORP_TCP_STACK_BUFFER];
        fill_pattern(payload, sizeof payload);
        struct chunk_writer_args args = {peer, payload, sizeof payload};
        write_and_finish(&args);
        require(wait_buffered_at_least(connection, BLORP_TCP_STACK_BUFFER) == BLORP_TCP_STACK_BUFFER);
        probe_bytes reply = NULL;
        int64_t error = 0;
        require(blorp_tcp_receive(connection, 5000 * MILLISECOND, &reply, &error) == BLORP_FS_SUCCEEDED);
        require(reply->length == BLORP_TCP_STACK_BUFFER);
        require(memcmp(reply->values, payload, sizeof payload) == 0);
        blorp_list_drop_0_b(reply);
        require(received(connection, 5000 * MILLISECOND, "") == BLORP_TCP_END_OF_INPUT);
        close_all(listener, connection, peer);
    }
    /* 2) 16 KiB payload: drains past stack buffer via FIONREAD in one reply. */
    {
        int64_t listener;
        int peer;
        const int64_t connection = connected(&listener, &peer);
        uint8_t payload[LARGE_RECEIVE_BYTES];
        fill_pattern(payload, sizeof payload);
        struct chunk_writer_args args = {peer, payload, sizeof payload};
        write_and_finish(&args);
        require(wait_buffered_at_least(connection, BLORP_TCP_STACK_BUFFER + 1) > BLORP_TCP_STACK_BUFFER);
        size_t got_total = 0;
        int saw_past_stack = 0;
        while (got_total < sizeof payload) {
            probe_bytes reply = NULL;
            int64_t error = 0;
            require(blorp_tcp_receive(connection, 5000 * MILLISECOND, &reply, &error) == BLORP_FS_SUCCEEDED);
            require(reply->length > 0 && reply->length <= BLORP_TCP_RECEIVE_MOST);
            require(got_total + (size_t)reply->length <= sizeof payload);
            if (reply->length > BLORP_TCP_STACK_BUFFER) saw_past_stack = 1;
            require(memcmp(reply->values, payload + got_total, (size_t)reply->length) == 0);
            got_total += (size_t)reply->length;
            blorp_list_drop_0_b(reply);
        }
        require(saw_past_stack);
        require(received(connection, 5000 * MILLISECOND, "") == BLORP_TCP_END_OF_INPUT);
        close_all(listener, connection, peer);
    }
    /* 3) 80 KiB payload (> 64 KiB cap): every reply stays <= BLORP_TCP_RECEIVE_MOST. */
    {
        int64_t listener;
        int peer;
        const int64_t connection = connected(&listener, &peer);
        uint8_t *const payload = malloc(OVER_CAP_RECEIVE_BYTES);
        require(payload != NULL);
        fill_pattern(payload, OVER_CAP_RECEIVE_BYTES);
        struct chunk_writer_args args = {peer, payload, OVER_CAP_RECEIVE_BYTES};
        pthread_t writer;
        require(pthread_create(&writer, NULL, write_and_finish, &args) == 0);
        require(wait_buffered_at_least(connection, BLORP_TCP_STACK_BUFFER + 1) > BLORP_TCP_STACK_BUFFER);
        size_t got_total = 0;
        int saw_past_stack = 0;
        while (got_total < OVER_CAP_RECEIVE_BYTES) {
            probe_bytes reply = NULL;
            int64_t error = 0;
            require(blorp_tcp_receive(connection, 5000 * MILLISECOND, &reply, &error) == BLORP_FS_SUCCEEDED);
            require(reply->length > 0 && reply->length <= BLORP_TCP_RECEIVE_MOST);
            require(got_total + (size_t)reply->length <= OVER_CAP_RECEIVE_BYTES);
            if (reply->length > BLORP_TCP_STACK_BUFFER) saw_past_stack = 1;
            require(memcmp(reply->values, payload + got_total, (size_t)reply->length) == 0);
            got_total += (size_t)reply->length;
            blorp_list_drop_0_b(reply);
        }
        require(saw_past_stack);
        require(pthread_join(writer, NULL) == 0);
        require(received(connection, 5000 * MILLISECOND, "") == BLORP_TCP_END_OF_INPUT);
        free(payload);
        close_all(listener, connection, peer);
    }
    /* 4) Hard error on the second drain recv reports Reset and frees the reply root. */
    {
        int64_t listener;
        int peer;
        const int64_t connection = connected(&listener, &peer);
        uint8_t payload[LARGE_RECEIVE_BYTES];
        fill_pattern(payload, sizeof payload);
        struct chunk_writer_args args = {peer, payload, sizeof payload};
        write_and_finish(&args);
        require(wait_buffered_at_least(connection, BLORP_TCP_STACK_BUFFER + 1) > BLORP_TCP_STACK_BUFFER);
        probe_bytes reply = NULL;
        int64_t error = 0;
        fail_recv_errno = ECONNRESET;
        fail_recv_after_countdown = 2;
        require(blorp_tcp_receive(connection, 5000 * MILLISECOND, &reply, &error) == BLORP_FS_FAILED);
        require(fail_recv_after_countdown == 0 && error == BLORP_TCP_RESET);
        close_all(listener, connection, peer);
    }
}

/* A socket and a cancel above FD_SETSIZE, where select watches only with a set sized for them: receive's wait polls,
 * and ends at bytes, the peer's end, its reset, the cancel and the deadline, as console_test.c's high_cancel_descriptor
 * checks the readable wait's. Each wait first makes its peer's move. */
enum { HIGH_DESCRIPTOR = 1500, HIGH_CANCEL = HIGH_DESCRIPTOR + 1 };
enum peer_move { NO_MOVE, SEND_BYTES, SEND_FIN, RESET, CANCEL };
static enum peer_move next_move;
static int high_peer = -1, cancel_writer = -1;
static int move_then_wait(int descriptor, const int64_t *deadline, enum blorp_readiness *readiness, int64_t *error) {
    (void)error;
    const struct linger abort_on_close = {1, 0};
    if (next_move == SEND_BYTES) require(send(high_peer, "hi", 2, 0) == 2);
    if (next_move == SEND_FIN) require(shutdown(high_peer, SHUT_WR) == 0);
    if (next_move == RESET) require(setsockopt(high_peer, SOL_SOCKET, SO_LINGER, &abort_on_close, sizeof abort_on_close) == 0 && close(high_peer) == 0);
    if (next_move == CANCEL) require(write(cancel_writer, "", 1) == 1);
    next_move = NO_MOVE;
    *readiness = blorp_wait_socket(descriptor, POLLIN, HIGH_CANCEL, deadline);
    require(*readiness != BLORP_READINESS_UNKNOWN);
    return 1;
}
/* A connection whose socket is HIGH_DESCRIPTOR. */
static int64_t high_connection(int64_t *listener) {
    const int64_t connection = connected(listener, &high_peer);
    require(dup2((int)connection, HIGH_DESCRIPTOR) == HIGH_DESCRIPTOR && close((int)connection) == 0);
    return HIGH_DESCRIPTOR;
}
static int64_t receive_after(enum peer_move move, int64_t connection, int64_t nanoseconds, const char *expected) {
    next_move = move;
    return receive_with(connection, nanoseconds, move_then_wait, expected);
}
static void receive_above_fd_setsize(void) {
    struct rlimit limit;
    require(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur <= HIGH_CANCEL) {
        limit.rlim_cur = HIGH_CANCEL + 1;
        require(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    int cancel[2];
    require(pipe(cancel) == 0 && dup2(cancel[0], HIGH_CANCEL) == HIGH_CANCEL && close(cancel[0]) == 0);
    cancel_writer = cancel[1];
    int64_t listener;
    int64_t connection = high_connection(&listener);
    require(receive_after(NO_MOVE, connection, 30 * MILLISECOND, "") == BLORP_TCP_NOTHING_YET);
    require(receive_after(CANCEL, connection, 5000 * MILLISECOND, "") == BLORP_TCP_RECEIVE_CANCELLED);
    char drained;
    require(read(HIGH_CANCEL, &drained, 1) == 1);
    require(receive_after(SEND_BYTES, connection, 5000 * MILLISECOND, "hi") == BYTES);
    require(receive_after(SEND_FIN, connection, 5000 * MILLISECOND, "") == BLORP_TCP_END_OF_INPUT);
    close_all(listener, connection, high_peer);
    connection = high_connection(&listener);
    require(receive_after(RESET, connection, 5000 * MILLISECOND, "") == BLORP_TCP_RESET);
    close_all(listener, connection, -1);
    require(close(HIGH_CANCEL) == 0 && close(cancel_writer) == 0);
}

/* ---- connect ---------------------------------------------------------------------------------------------------- */

/* A listener whose backlog is full, so that a connect to it waits: macOS and Linux both drop its SYN. Plain sockets
 * make it, since the native listens with SOMAXCONN. Each filler is connected or waiting. */
enum { MOST_FILLERS = 8, PENDING_MILLISECONDS = 100 };
static int fillers[MOST_FILLERS], filler_count;
static int full_listener(int64_t *port) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t length = sizeof address;
    require(bind(listener, (struct sockaddr *)&address, length) == 0 && listen(listener, 1) == 0);
    require(getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    *port = ntohs(address.sin_port);
    for (filler_count = 0; filler_count < MOST_FILLERS;) {
        const int filler = socket(AF_INET, SOCK_STREAM, 0);
        require(filler >= 0 && fcntl(filler, F_SETFL, O_NONBLOCK) == 0);
        fillers[filler_count++] = filler;
        require(connect(filler, (struct sockaddr *)&address, length) == 0 || errno == EINPROGRESS);
        struct pollfd done = {filler, POLLOUT, 0};
        if (poll(&done, 1, PENDING_MILLISECONDS) == 0) return listener;
    }
    require(!"no connect waited behind the full backlog");
    return -1;
}
static void close_full(int listener) {
    for (int index = 0; index < filler_count; index++) require(close(fillers[index]) == 0);
    require(close(listener) == 0);
}
/* A cancel ends a waiting connect at once, and its deadline ends it after the timeout; either closes its socket. */
static void connect_cancelled_and_timed_out(void) {
    int64_t port;
    const int listener = full_listener(&port);
    const int before = open_descriptors();
    struct blorp_string *const loopback = text_of("127.0.0.1");
    int64_t connection = -1, error = 0;
    int cancel[2];
    require(pipe(cancel) == 0 && write(cancel[1], "", 1) == 1);
    int64_t start = blorp_clock_now();
    require(blorp_tcp_connect_body(loopback, port, 10000 * MILLISECOND, &connection, &error, cancel[0]) == BLORP_FS_FAILED);
    require(error == BLORP_TCP_CANCELLED && since(start) < 5000 * MILLISECOND);
    require(close(cancel[0]) == 0 && close(cancel[1]) == 0 && open_descriptors() == before);
    start = blorp_clock_now();
    require(blorp_tcp_connect(loopback, port, 50 * MILLISECOND, &connection, &error) == BLORP_FS_FAILED);
    require(error == BLORP_TCP_TIMED_OUT && since(start) >= 50 * MILLISECOND && open_descriptors() == before);
    blorp_string_release(loopback);
    close_full(listener);
}
/* A closed port refuses. */
static void connect_refused(void) {
    int64_t port, error = 0, connection = -1;
    const int64_t listener = listening(&port);
    require(blorp_tcp_close(listener, &error) == BLORP_FS_SUCCEEDED);
    struct blorp_string *const loopback = text_of("127.0.0.1");
    require(blorp_tcp_connect(loopback, port, 1000 * MILLISECOND, &connection, &error) == BLORP_FS_FAILED);
    require(error == BLORP_TCP_REFUSED);
    blorp_string_release(loopback);
}
/* Spurious READY wakes while connect() is still in progress (SO_ERROR == 0, getpeername == ENOTCONN) retry until
 * real readiness or the deadline, never returning a half-connected socket, and stop at once if the deadline passed. */
static int spurious_ready_then_timeout(int descriptor, const int64_t *deadline, void *context,
                                       enum blorp_readiness *readiness, int64_t *error) {
    (void)descriptor;
    (void)deadline;
    (void)error;
    int *const calls = context;
    (*calls)++;
    *readiness = *calls <= 2 ? BLORP_READINESS_READY : BLORP_READINESS_TIMED_OUT;
    return 1;
}
static void connect_spurious_readiness_retries(void) {
    int64_t port = 0, connection = -1, error = 0;
    const int listener = full_listener(&port);
    const int before = open_descriptors();
    struct blorp_string *const loopback = text_of("127.0.0.1");
    int calls = 0;
    require(blorp_tcp_connect_with(loopback, port, 5000 * MILLISECOND, &connection, &error,
                                   spurious_ready_then_timeout, &calls) == BLORP_FS_FAILED);
    require(calls == 3 && error == BLORP_TCP_TIMED_OUT && open_descriptors() == before);
    calls = 0;
    error = 0;
    require(blorp_tcp_connect_with(loopback, port, 0, &connection, &error,
                                   spurious_ready_then_timeout, &calls) == BLORP_FS_FAILED);
    require(calls == 1 && error == BLORP_TCP_TIMED_OUT && open_descriptors() == before);
    blorp_string_release(loopback);
    close_full(listener);
}

/* ---- send ------------------------------------------------------------------------------------------------------- */

enum { SENT_BYTES = 64 << 20, SEND_TIMEOUT_MILLISECONDS = 300, SLOW_READ_BYTES = 64 << 10, SLOW_READ_MILLISECONDS = 100 };
enum { SLOW_READER_SECONDS = 6 };
static probe_bytes many_bytes(void) {
    probe_bytes data = blorp_memory_allocate(sizeof *data + SENT_BYTES);
    require(data != NULL);
    atomic_init(&data->references, 1);
    data->length = data->capacity = SENT_BYTES;
    memset(data->values, 'x', SENT_BYTES);
    return data;
}
/* A peer that reads in steps, each well within the timeout, until the send ends or SLOW_READER_SECONDS pass: so each
 * wait of a send ends, and only a deadline that holds across them ends the send within its timeout. A deadline that
 * restarts at each wait sends instead until the reader stops, or sends everything. Each step reads all that has
 * arrived, which makes the sender writable again however large the platform's buffers have grown: on Linux, reading
 * a fixed amount a step did not. */
static atomic_int stop_reading;
static void *read_slowly(void *argument) {
    const int peer = *(int *)argument;
    static char bytes[SLOW_READ_BYTES];
    const int64_t start = blorp_clock_now();
    while (!atomic_load(&stop_reading) && since(start) < (int64_t)SLOW_READER_SECONDS * 1000 * MILLISECOND) {
        while (recv(peer, bytes, sizeof bytes, MSG_DONTWAIT) > 0) continue;
        const struct timespec pause = {0, (long)(SLOW_READ_MILLISECONDS * MILLISECOND)};
        nanosleep(&pause, NULL);
    }
    return NULL;
}
static void send_times_out(int slow_reader) {
    int64_t listener;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    pthread_t reader;
    if (slow_reader) require(pthread_create(&reader, NULL, read_slowly, &peer) == 0);
    probe_bytes data = many_bytes();
    int64_t error = 0;
    const int64_t start = blorp_clock_now();
    require(blorp_tcp_send(connection, data, SEND_TIMEOUT_MILLISECONDS * MILLISECOND, &error) == BLORP_FS_FAILED);
    require(error == BLORP_TCP_TIMED_OUT);
    require(since(start) >= SEND_TIMEOUT_MILLISECONDS * MILLISECOND && since(start) < 3000 * MILLISECOND);
    atomic_store(&stop_reading, 1);
    if (slow_reader) require(pthread_join(reader, NULL) == 0);
    blorp_list_drop_0_b(data);
    close_all(listener, connection, peer);
}
static void send_to_a_peer_that_never_reads(void) { send_times_out(0); }
static void send_deadline_spans_partial_writes(void) { send_times_out(1); }
/* A send to a peer that has gone is Reset, and never SIGPIPE, which would end this probe. */
static void send_after_the_peer_has_gone(void) {
    int64_t listener;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    const struct linger abort_on_close = {1, 0};
    require(setsockopt(peer, SOL_SOCKET, SO_LINGER, &abort_on_close, sizeof abort_on_close) == 0 && close(peer) == 0);
    probe_bytes data = many_bytes();
    int64_t error = 0;
    uint8_t sent = BLORP_FS_SUCCEEDED;
    for (int attempt = 0; attempt < 3 && sent == BLORP_FS_SUCCEEDED; attempt++)
        sent = blorp_tcp_send(connection, data, 1000 * MILLISECOND, &error);
    require(sent == BLORP_FS_FAILED && error == BLORP_TCP_RESET);
    blorp_list_drop_0_b(data);
    close_all(listener, connection, -1);
}

/* ---- sockets and listeners -------------------------------------------------------------------------------------- */

/* Every socket is above stderr, close-on-exec and nonblocking from its creation, even with stdin closed; a connected
 * one has TCP_NODELAY. A second listener on the same port is AddressInUse, an address of no interface here is
 * AddressNotAvailable, and an IPv6 listener takes no IPv4 connection. */
static void sockets_and_listeners(void) {
    require(close(STDIN_FILENO) == 0);
    int64_t listener, port = 0, other = -1, error = 0;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    const int64_t sockets[] = {listener, connection};
    for (int index = 0; index < 2; index++) {
        require(sockets[index] > STDERR_FILENO && (fcntl((int)sockets[index], F_GETFD) & FD_CLOEXEC) != 0);
        require((fcntl((int)sockets[index], F_GETFL) & O_NONBLOCK) != 0);
    }
    int on = 0;
    socklen_t size = sizeof on;
    require(getsockopt((int)connection, IPPROTO_TCP, TCP_NODELAY, &on, &size) == 0 && on != 0);
    require(blorp_tcp_local_port(listener, &port, &error) == BLORP_FS_SUCCEEDED);
    struct blorp_string *const loopback = text_of("127.0.0.1"), *const elsewhere = text_of("192.0.2.1"),
                              *const any_ipv6 = text_of("::"), *const loopback_ipv6 = text_of("::1");
    require(blorp_tcp_listen(loopback, port, &other, &error) == BLORP_FS_FAILED && error == BLORP_TCP_ADDRESS_IN_USE);
    require(blorp_tcp_listen(elsewhere, 0, &other, &error) == BLORP_FS_FAILED && error == BLORP_TCP_ADDRESS_NOT_AVAILABLE);
    int64_t ipv6 = -1, ipv6_port = 0, refused = -1;
    require(blorp_tcp_listen(any_ipv6, 0, &ipv6, &error) == BLORP_FS_SUCCEEDED);
    on = 0;
    require(getsockopt((int)ipv6, IPPROTO_IPV6, IPV6_V6ONLY, &on, &size) == 0 && on != 0);
    require(blorp_tcp_local_port(ipv6, &ipv6_port, &error) == BLORP_FS_SUCCEEDED);
    require(blorp_tcp_connect(loopback, ipv6_port, 1000 * MILLISECOND, &refused, &error) == BLORP_FS_FAILED);
    require(error == BLORP_TCP_REFUSED);
    require(blorp_tcp_close(ipv6, &error) == BLORP_FS_SUCCEEDED);
    struct blorp_string *const strings[] = {loopback, elsewhere, any_ipv6, loopback_ipv6};
    for (int index = 0; index < 4; index++) blorp_string_release(strings[index]);
    close_all(listener, connection, peer);
}
/* finish_sending's FIN reaches the peer as its end, and discard_input reads the peer's rest until its FIN, or until its
 * deadline when the peer goes quiet. */
static void finish_and_discard(void) {
    int64_t listener;
    int peer;
    const int64_t connection = connected(&listener, &peer);
    int64_t error = 0;
    char byte;
    require(blorp_tcp_finish_sending(connection, &error) == BLORP_FS_SUCCEEDED && recv(peer, &byte, 1, 0) == 0);
    require(send(peer, "rest", 4, 0) == 4);
    const int64_t start = blorp_clock_now();
    require(blorp_tcp_discard_input(connection, 30 * MILLISECOND, &error) == BLORP_FS_FAILED && error == BLORP_TCP_TIMED_OUT);
    require(since(start) >= 30 * MILLISECOND);
    require(send(peer, "more", 4, 0) == 4 && shutdown(peer, SHUT_WR) == 0);
    require(blorp_tcp_discard_input(connection, 5000 * MILLISECOND, &error) == BLORP_FS_SUCCEEDED);
    close_all(listener, connection, peer);
}

struct case_entry {
    const char *name;
    void (*run)(void);
};
#define ENTRY(name) {#name, name}
static const struct case_entry CASES[] = {
    ENTRY(receive_delivers_bytes_before_cancelled), ENTRY(receive_nothing_yet_at_its_deadline),
    ENTRY(receive_end_of_input_and_reset), ENTRY(receive_large_chunk_past_stack_buffer), ENTRY(receive_above_fd_setsize), ENTRY(connect_cancelled_and_timed_out),
    ENTRY(connect_refused), ENTRY(connect_spurious_readiness_retries),
    ENTRY(send_to_a_peer_that_never_reads), ENTRY(send_deadline_spans_partial_writes), ENTRY(send_after_the_peer_has_gone),
    ENTRY(sockets_and_listeners), ENTRY(finish_and_discard)};

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    alarm(CASE_ALARM_SECONDS);
    blorp_memory_start();
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        if (strcmp(CASES[index].name, argv[1]) == 0) {
            CASES[index].run();
            return blorp_memory_finish(0);
        }
    }
    return 2;
}
