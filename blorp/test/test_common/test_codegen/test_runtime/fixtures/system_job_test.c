/* The system job table's run table (FIBERS_PLAN.md, "S2 results"), adapted from spike S2's driver: each case calls
 * generated `_call`s, which run the native in place off a fiber and as the task's job on one. The suite writes
 * system_job_runtime.c: every native's fragment, the scheduler, every generated job and scheduler call, and
 * probe_bytes and probe_strings, the byte and String list types.
 *   system_job_test cases                     lists the cases
 *   system_job_test run CASE inplace|job DIR  prints the case's result, which must be the same in both modes, in a DIR
 *                                             of its own; on a fiber each case runs at least one job on a helper
 *   system_job_test scheduler_calls           checks sleep's and elapsed()'s calls, which ask their task's scheduler
 *   system_job_test start_failures            checks that each tcp poller call without a poller and a judging of a
 *                                             server without a helper report OutOfResources
 *   system_job_test withdrawn_connect         checks that a parked connect a cancel ends fails with Cancelled
 *   system_job_test withdrawn_receive         checks that a parked receive a cancel ends reports Cancelled
 *   system_job_test cancelled_connect_and_receive
 *                                             checks that a cancelled task's receive and connect each end Cancelled
 *                                             on the poller with zero blocking helpers
 *   system_job_test withdrawn_judging         checks that a judging of a server a cancel withdraws fails with Cancelled
 *   system_job_test cancelled_send            checks that a cancel does not reach a parked send, which completes
 *   system_job_test cancelled_discard_input   checks that a cancel does not reach a parked discard_input, which drains
 *                                             to EOF and completes
 *   system_job_test admission_wait_cancelled  checks that console reads a cancel stops waiting for admission take nothing
 *   system_job_test withdrawn_read_line, withdrawn_read_exact, withdrawn_read_input
 *                                             check that a console read a cancel withdraws gives no input
 *   system_job_test withdrawn_termination_wait checks that a termination wait a cancel withdraws returns
 *   system_job_test termination_fork_before_exec checks that a child forked before its exec dies by SIGTERM, unrecorded
 * Every thread the runtime starts is a helper, counted as it starts. While `fail_starts` is set none starts, and while
 * `cancel_at_start` is set the next start first cancels its helper's job. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macro below, so that it rewrites the runtime's calls and not this header's declaration. */
#include <pthread.h>
#include <stdatomic.h>
#include <errno.h>
#if defined(__APPLE__)
#include <sys/event.h>
#else
#include <sys/epoll.h>
#endif
static atomic_int helpers_started, fail_starts, cancel_at_start, fail_poller_init;
static void cancel_handed(void *helper);
static void *blorp_carrier_worker(void *argument);
static int counted_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument) {
    /* Worker carrier threads belong to the fiber scheduler, not the blocking/DNS/TLS helper pools. */
    if (routine == blorp_carrier_worker) return pthread_create(thread, attributes, routine, argument);
    if (atomic_load(&fail_starts)) return EAGAIN;
    if (atomic_exchange(&cancel_at_start, 0)) cancel_handed(argument);
    atomic_fetch_add(&helpers_started, 1);
    return pthread_create(thread, attributes, routine, argument);
}
#if defined(__APPLE__)
static int probe_kqueue(void) {
    if (atomic_load(&fail_poller_init)) {
        errno = EMFILE;
        return -1;
    }
    return kqueue();
}
#define kqueue probe_kqueue
#else
static int probe_epoll_create1(int flags) {
    if (atomic_load(&fail_poller_init)) {
        errno = EMFILE;
        return -1;
    }
    return epoll_create1(flags);
}
#define epoll_create1 probe_epoll_create1
#endif
#define pthread_create counted_pthread_create
#include "system_job_runtime.c"
#undef pthread_create
#if defined(__APPLE__)
#undef kqueue
#else
#undef epoll_create1
#endif
#include <assert.h>
#include <poll.h>
#include <stdarg.h>
#include <sys/stat.h>
#if defined(__linux__)
#include <linux/sockios.h>
#include <sys/ioctl.h>
#endif

/* ---- values ---------------------------------------------------------------------------------------------------- */

static probe_bytes bytes_of(const void *data, size_t length) {
    probe_bytes result = blorp_memory_allocate(sizeof *result + length);
    assert(result != NULL);
    atomic_init(&result->references, 1);
    result->length = (int64_t)length;
    result->capacity = length;
    if (length > 0) memcpy(result->values, data, length);
    return result;
}
static struct blorp_string *text_of(const char *text) { return blorp_string_from_bytes(text, (int64_t)strlen(text)); }
static struct blorp_string *path_in(const char *directory, const char *name) {
    char buffer[1024];
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    return text_of(buffer);
}

static char summary[8192];
static size_t summary_length;
static void note(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    summary_length += (size_t)vsnprintf(summary + summary_length, sizeof summary - summary_length, format, arguments);
    va_end(arguments);
}
/* Text on one line: a byte outside printable ASCII is its hex escape. */
static void note_text(const char *text, size_t length) {
    for (size_t index = 0; index < length; index++) {
        const unsigned char byte = (unsigned char)text[index];
        if (byte < 0x20 || byte > 0x7e) note("\\x%02x", byte);
        else note("%c", byte);
    }
}
static void note_bytes(probe_bytes value) {
    note("bytes[");
    for (int64_t index = 0; index < value->length; index++) note("%02x", value->values[index]);
    note("]");
}
static void note_strings(probe_strings value) {
    note("strings[");
    for (int64_t index = 0; index < value->length; index++) {
        if (index > 0) note("|");
        note_text(value->values[index]->bytes, (size_t)value->values[index]->length);
    }
    note("]");
}
static void note_status(uint8_t ok, int64_t error) {
    if (ok) note("ok");
    else note("err=%lld", (long long)error);
}
/* A file's text, or that it is absent, read with stdio so that a write's effect is seen without the natives. */
static void note_file(const char *directory, const char *name) {
    char buffer[1024];
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    FILE *file = fopen(buffer, "rb");
    if (file == NULL) {
        note(" %s:absent", name);
        return;
    }
    char text[256];
    const size_t length = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    note(" %s:[", name);
    note_text(text, length);
    note("]");
}
static void note_exists(const char *directory, const char *name) {
    char buffer[1024];
    struct stat status;
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    note(" %s:%s", name, stat(buffer, &status) == 0 ? (S_ISDIR(status.st_mode) ? "dir" : "file") : "absent");
}

/* ---- fixtures: plain stdio, so that the natives under test make no part of them ------------------------------------ */

static void make_file(const char *directory, const char *name, const char *text) {
    char buffer[1024];
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    FILE *file = fopen(buffer, "wb");
    assert(file != NULL);
    fputs(text, file);
    fclose(file);
}
static void make_directory(const char *directory, const char *name) {
    char buffer[1024];
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    assert(mkdir(buffer, 0777) == 0);
}
static void prepare(const char *directory) {
    make_file(directory, "r.txt", "alpha\nbeta\ngamma");
    make_file(directory, "old.txt", "old");
    make_file(directory, "gone.txt", "gone");
    make_directory(directory, "list");
    make_file(directory, "list/a", "1");
    make_file(directory, "list/b", "2");
    make_directory(directory, "emptied");
    make_directory(directory, "tree");
    make_directory(directory, "tree/sub");
    make_file(directory, "tree/sub/f", "x");
    make_directory(directory, "parent");
}
/* Descriptor `target` becomes a file of the directory holding `text`, or an empty one to write to. */
static void redirect_from(int target, const char *directory, const char *name, const char *text) {
    char buffer[1024];
    snprintf(buffer, sizeof buffer, "%s/%s", directory, name);
    FILE *file = fopen(buffer, "w+b");
    assert(file != NULL);
    fputs(text, file);
    fflush(file);
    assert(fseek(file, 0, SEEK_SET) == 0);
    assert(dup2(fileno(file), target) == target);
    fclose(file);
}

/* ---- the cases -------------------------------------------------------------------------------------------------- */

#define CASE(name) static void case_##name(const char *directory)

CASE(current_directory) {
    (void)directory;
    struct blorp_string *value = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_system_current_directory_call(&value, &error);
    note_status(ok, error);
    if (ok) {
        char expected[1024];
        assert(getcwd(expected, sizeof expected) != NULL);
        note(" matches_getcwd=%d", (int64_t)strlen(expected) == value->length && memcmp(expected, value->bytes, (size_t)value->length) == 0);
        blorp_string_release(value);
    }
}
CASE(process_find_program) {
    (void)directory;
    struct blorp_string *name = text_of("sh"), *value = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_process_find_program_call(name, &value, &error);
    note_status(ok, error);
    if (ok) {
        note(" ");
        note_text(value->bytes, (size_t)value->length);
        blorp_string_release(value);
    }
    blorp_string_release(name);
}
static probe_strings empty_strings(void) {
    probe_strings result = blorp_memory_allocate(sizeof *result);
    assert(result != NULL);
    atomic_init(&result->references, 1);
    result->length = 0;
    result->capacity = 0;
    return result;
}
static probe_strings one_string(const char *text) {
    probe_strings result = blorp_memory_allocate(sizeof *result + sizeof *result->values);
    assert(result != NULL);
    atomic_init(&result->references, 1);
    result->length = 1;
    result->capacity = 1;
    result->values[0] = text_of(text);
    return result;
}
CASE(process_capture_command) {
    (void)directory;
    struct blorp_string *sh = text_of("sh"), *program = NULL;
    int64_t error = 0;
    assert(blorp_process_find_program(sh, &program, &error));
    probe_strings arguments = blorp_memory_allocate(sizeof *arguments + 2 * sizeof *arguments->values);
    assert(arguments != NULL);
    atomic_init(&arguments->references, 1);
    arguments->length = 2;
    arguments->capacity = 2;
    arguments->values[0] = text_of("-c");
    arguments->values[1] = text_of("cat");
    probe_strings empty = empty_strings();
    probe_strings input = one_string("hello-capture-command");
    probe_strings captured = NULL;
    const uint8_t ok = blorp_process_capture_command_call(program, arguments, empty, empty, input, &captured, &error);
    note_status(ok, error);
    if (ok) {
        note(" ");
        note_strings(captured);
        blorp_list_drop_0_s(captured);
    }
    blorp_list_drop_0_s(input);
    blorp_list_drop_0_s(empty);
    blorp_list_drop_0_s(arguments);
    blorp_string_release(program);
    blorp_string_release(sh);
}
CASE(fs_read_text) {
    struct blorp_string *path = path_in(directory, "r.txt"), *missing = path_in(directory, "none.txt"), *value = NULL;
    int64_t error = 0;
    uint8_t ok = blorp_fs_read_text_call(path, &value, &error);
    note_status(ok, error);
    if (ok) {
        note(" ");
        note_text(value->bytes, (size_t)value->length);
        blorp_string_release(value);
    }
    ok = blorp_fs_read_text_call(missing, &value, &error);
    note(" missing:");
    note_status(ok, error);
    blorp_string_release(path);
    blorp_string_release(missing);
}
CASE(fs_read_bytes) {
    struct blorp_string *path = path_in(directory, "r.txt");
    probe_bytes value = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_fs_read_bytes_call(path, &value, &error);
    note_status(ok, error);
    if (ok) {
        note_bytes(value);
        blorp_list_drop_0_b(value);
    }
    blorp_string_release(path);
}
CASE(fs_write) {
    struct blorp_string *text_path = path_in(directory, "w.txt"), *bytes_path = path_in(directory, "w.bin"), *text = text_of("written\n");
    probe_bytes data = bytes_of("\x01\x02\x03", 3);
    int64_t error = 0;
    note_status(blorp_fs_write_text_call(text_path, text, &error), error);
    note_status(blorp_fs_write_bytes_call(bytes_path, data, &error), error);
    note_status(blorp_fs_append_text_call(text_path, text, &error), error);
    note_status(blorp_fs_append_bytes_call(bytes_path, data, &error), error);
    note_file(directory, "w.txt");
    note_file(directory, "w.bin");
    blorp_list_drop_0_b(data);
    blorp_string_release(text);
    blorp_string_release(text_path);
    blorp_string_release(bytes_path);
}
CASE(fs_entry_kind) {
    const char *const names[] = {"r.txt", "list", "none"};
    for (int index = 0; index < 3; index++) {
        struct blorp_string *path = path_in(directory, names[index]);
        int64_t kind = -1, error = 0;
        const uint8_t ok = blorp_fs_entry_kind_call(path, &kind, &error);
        note(" %s:", names[index]);
        note_status(ok, error);
        if (ok) note("/kind=%lld", (long long)kind);
        blorp_string_release(path);
    }
}
CASE(fs_list_directory) {
    struct blorp_string *path = path_in(directory, "list");
    probe_strings value = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_fs_list_directory_call(path, &value, &error);
    note_status(ok, error);
    if (ok) {
        note_strings(value);
        blorp_list_drop_0_s(value);
    }
    blorp_string_release(path);
}
/* Each changes the tree, which is then noted. */
CASE(fs_change_tree) {
    struct blorp_string *made = path_in(directory, "made"), *nested = path_in(directory, "x/y/z"),
                        *gone = path_in(directory, "gone.txt"), *emptied = path_in(directory, "emptied"),
                        *old = path_in(directory, "old.txt"), *renamed = path_in(directory, "new.txt"),
                        *tree = path_in(directory, "tree");
    int64_t error = 0;
    note_status(blorp_fs_create_directory_call(made, &error), error);
    note_status(blorp_fs_create_directories_call(nested, &error), error);
    note_status(blorp_fs_remove_file_call(gone, &error), error);
    note_status(blorp_fs_remove_directory_call(emptied, &error), error);
    note_status(blorp_fs_rename_call(old, renamed, &error), error);
    note_status(blorp_fs_remove_directory_tree_call(tree, &error), error);
    const char *const names[] = {"made", "x/y/z", "gone.txt", "emptied", "old.txt", "new.txt", "tree"};
    for (size_t index = 0; index < sizeof names / sizeof names[0]; index++) note_exists(directory, names[index]);
    struct blorp_string *const paths[] = {made, nested, gone, emptied, old, renamed, tree};
    for (size_t index = 0; index < sizeof paths / sizeof paths[0]; index++) blorp_string_release(paths[index]);
}
CASE(fs_create_temporary_directory) {
    struct blorp_string *parent = path_in(directory, "parent"), *prefix = text_of("tmp-"), *value = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_fs_create_temporary_directory_call(parent, prefix, &value, &error);
    note_status(ok, error);
    if (ok) {
        struct stat status;
        note(" under_parent=%d exists=%d", strstr(value->bytes, "/parent/tmp-") != NULL,
             stat(value->bytes, &status) == 0 && S_ISDIR(status.st_mode));
        blorp_string_release(value);
    }
    blorp_string_release(parent);
    blorp_string_release(prefix);
}
CASE(fs_reader) {
    struct blorp_string *path = path_in(directory, "r.txt"), *carried = text_of("");
    int64_t descriptor = -1, error = 0;
    uint8_t ok = blorp_fs_open_read_call(path, &descriptor, &error);
    note("open:");
    note_status(ok, error);
    if (ok) {
        probe_strings lines = NULL;
        ok = blorp_fs_next_lines_call(descriptor, carried, &lines, &error);
        note(" lines:");
        note_status(ok, error);
        if (ok) {
            note_strings(lines);
            blorp_list_drop_0_s(lines);
        }
        probe_bytes bytes = NULL;
        ok = blorp_fs_read_chunk_call(descriptor, &bytes, &error);
        note(" chunk:");
        note_status(ok, error);
        if (ok) {
            note_bytes(bytes);
            blorp_list_drop_0_b(bytes);
        }
        note(" close:");
        note_status(blorp_fs_close_call(descriptor, &error), error);
    }
    blorp_string_release(path);
    blorp_string_release(carried);
}
CASE(fs_writer) {
    struct blorp_string *path = path_in(directory, "wr.txt"), *discarded = path_in(directory, "wd.txt");
    probe_bytes data = bytes_of("streamed", 8);
    int64_t handle = -1, error = 0;
    uint8_t ok = blorp_fs_writer_begin_call(path, &handle, &error);
    note("begin:");
    note_status(ok, error);
    if (ok) {
        note(" write:");
        note_status(blorp_fs_writer_write_all_call(handle, data, &error), error);
        note(" finish:");
        note_status(blorp_fs_writer_finish_call(handle, &error), error);
    }
    ok = blorp_fs_writer_begin_call(discarded, &handle, &error);
    if (ok) {
        note(" discard:");
        note_status(blorp_fs_writer_discard_call(handle, &error), error);
    }
    note_file(directory, "wr.txt");
    note_exists(directory, "wd.txt");
    blorp_list_drop_0_b(data);
    blorp_string_release(path);
    blorp_string_release(discarded);
}
/* Standard output and error go to files of the directory, then back, so that the strict report reaches the suite. */
CASE(console_write) {
    const int saved_output = dup(STDOUT_FILENO), saved_error = dup(STDERR_FILENO);
    assert(saved_output >= 0 && saved_error >= 0);
    redirect_from(STDOUT_FILENO, directory, "out.txt", "");
    redirect_from(STDERR_FILENO, directory, "err.txt", "");
    probe_bytes out = bytes_of("to out\n", 7), err = bytes_of("to err\n", 7);
    struct blorp_string *line = text_of("printed");
    int64_t error = 0;
    note("write:");
    note_status(blorp_console_write_call(out, &error), error);
    note(" write_error:");
    note_status(blorp_console_write_error_call(err, &error), error);
    (void)blorp_string_print_call(line);
    (void)blorp_string_print_error_call(line);
    note(" flush:");
    note_status(blorp_console_flush_call(&error), error);
    assert(dup2(saved_output, STDOUT_FILENO) == STDOUT_FILENO && dup2(saved_error, STDERR_FILENO) == STDERR_FILENO);
    close(saved_output);
    close(saved_error);
    note_file(directory, "out.txt");
    note_file(directory, "err.txt");
    blorp_string_release(line);
    blorp_list_drop_0_b(out);
    blorp_list_drop_0_b(err);
}
CASE(console_read_line) {
    redirect_from(STDIN_FILENO, directory, "in.txt", "one\ntwo\nlast");
    for (int read = 0; read < 4; read++) {
        probe_bytes line = NULL;
        int64_t error = 0;
        const uint8_t ok = blorp_console_read_line_call(&line, &error);
        note(" ");
        note_status(ok, error);
        if (ok) {
            note_bytes(line);
            blorp_list_drop_0_b(line);
        }
    }
}
/* Then the terminal's read of standard input that is not a terminal. */
CASE(console_read_exact) {
    redirect_from(STDIN_FILENO, directory, "in.txt", "abcdefgh");
    const int64_t counts[] = {3, 10, 1};
    for (int read = 0; read < 3; read++) {
        probe_bytes bytes = NULL;
        int64_t error = 0;
        const uint8_t ok = blorp_console_read_exact_call(counts[read], &bytes, &error);
        note(" ");
        note_status(ok, error);
        if (ok) {
            note_bytes(bytes);
            blorp_list_drop_0_b(bytes);
        }
    }
    probe_bytes reply = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_terminal_read_input_call(0, &reply, &error);
    note(" terminal:");
    note_status(ok, error);
    if (ok) {
        note_bytes(reply);
        blorp_list_drop_0_b(reply);
    }
}

/* A loopback listener, the port it chose, and a connection to it made in place; the peer's end is accepted with
 * plain sockets, and blocking. */
static const int64_t SECOND = 1000000000;
static const int64_t QUIET_NANOSECONDS = 10000000;
/* The deadline of a call that another task is to cancel. It bounds a hang, as the probe's own run limit does, and is
 * not part of any case: a call whose own deadline ran out first would return before the cancel that it is there to
 * meet, and on a machine so loaded that the canceller waited a second for a turn, it did. Ten seconds is a margin, and
 * no more: the canceller only has to run before it ends. */
static const int64_t CANCEL_WAIT_DEADLINE = 10 * SECOND;
static int64_t tcp_listener(struct blorp_string *loopback, int64_t *port) {
    int64_t listener = -1, error = 0;
    assert(blorp_tcp_listen(loopback, 0, &listener, &error) && blorp_tcp_local_port(listener, port, &error));
    return listener;
}
static int tcp_accept(int64_t listener) {
    struct pollfd waiting = {(int)listener, POLLIN, 0};
    assert(poll(&waiting, 1, 5000) == 1);
    const int peer = accept((int)listener, NULL, NULL);
    assert(peer >= 0 && fcntl(peer, F_SETFL, fcntl(peer, F_GETFL) & ~O_NONBLOCK) == 0);
    return peer;
}
static void note_reply(uint8_t ok, probe_bytes reply, int64_t error) {
    note_status(ok, error);
    if (ok) {
        note_bytes(reply);
        blorp_list_drop_0_b(reply);
    }
}
/* A connect, a quiet receive that waits, a send, an answer and the peer's end received, and a discard. */
CASE(tcp) {
    (void)directory;
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, connection = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    note("connect:");
    note_status(blorp_tcp_connect_call(loopback, port, SECOND, &connection, &error), error);
    const int peer = tcp_accept(listener);
    probe_bytes reply = NULL, ping = bytes_of("ping", 4);
    note(" quiet:");
    uint8_t ok = blorp_tcp_receive_call(connection, QUIET_NANOSECONDS, &reply, &error);
    note_reply(ok, reply, error);
    note(" send:");
    note_status(blorp_tcp_send_call(connection, ping, SECOND, &error), error);
    char heard[4];
    assert(recv(peer, heard, sizeof heard, MSG_WAITALL) == 4 && send(peer, "pong", 4, 0) == 4 && shutdown(peer, SHUT_WR) == 0);
    note(" answer:");
    ok = blorp_tcp_receive_call(connection, SECOND, &reply, &error);
    note_reply(ok, reply, error);
    note(" end:");
    ok = blorp_tcp_receive_call(connection, SECOND, &reply, &error);
    note_reply(ok, reply, error);
    note(" finish:");
    note_status(blorp_tcp_finish_sending(connection, &error), error);
    note(" discard:");
    note_status(blorp_tcp_discard_input_call(connection, SECOND, &error), error);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_list_drop_0_b(ping);
    blorp_string_release(loopback);
}

struct case_entry {
    const char *name;
    void (*run)(const char *directory);
};
#define ENTRY(name) {#name, case_##name}
static const struct case_entry cases[] = {
    ENTRY(current_directory), ENTRY(process_find_program), ENTRY(process_capture_command), ENTRY(fs_read_text),
    ENTRY(fs_read_bytes), ENTRY(fs_write), ENTRY(fs_entry_kind), ENTRY(fs_list_directory), ENTRY(fs_change_tree),
    ENTRY(fs_create_temporary_directory), ENTRY(fs_reader), ENTRY(fs_writer), ENTRY(console_write),
    ENTRY(console_read_line), ENTRY(console_read_exact), ENTRY(tcp)};

/* ---- on a fiber ------------------------------------------------------------------------------------------------- */

struct run {
    const struct case_entry *entry;
    const char *directory;
};
static void run_case(void *argument) {
    const struct run *const run = argument;
    run->entry->run(run->directory);
}

/* ---- the scheduler's calls ------------------------------------------------------------------------------------- */

/* SLEEPERS fibers each sleep a millisecond on the real clock and start no helper. Under simulate a sleep takes exactly
 * its virtual time, which elapsed() reads, and the run far less real time. */
enum { SLEEPERS = 1000, NANOSECONDS_PER_MILLISECOND = 1000000 };
static void sleep_for(int64_t nanoseconds) {
    int64_t error = 0;
    assert(blorp_clock_sleep_call(nanoseconds, &error) == BLORP_FS_SUCCEEDED);
}
static void sleep_a_millisecond(void *argument) {
    (void)argument;
    sleep_for(NANOSECONDS_PER_MILLISECOND);
}
static void sleep_then_read(void *argument) {
    (void)argument;
    int64_t elapsed = 0, error = 0;
    sleep_for(5 * SECOND);
    assert(blorp_clock_elapsed_call(&elapsed, &error) == BLORP_FS_SUCCEEDED && elapsed == 5 * SECOND);
}
static int scheduler_calls(void) {
    static struct blorp_task tasks[SLEEPERS];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < SLEEPERS; index++) blorp_scope_start(&scope, &tasks[index], sleep_a_millisecond, NULL);
    blorp_scope_wait(&scope);
    assert(atomic_load(&helpers_started) == 0);
    const int64_t began = blorp_clock_now();
    blorp_simulate(0, sleep_then_read, NULL);
    assert(blorp_clock_now() - began < SECOND);
    return blorp_memory_finish(0);
}

/* ---- network ops without a poller or helper (NETWORKING_PLAN.md, section 6; Landing 8) ----------------------------- */

/* A listen(1) socket with a full backlog so a nonblocking connect hits EINPROGRESS and parks on the poller. */
enum { MOST_FILLERS = 8, PENDING_MILLISECONDS = 100 };
static int fillers[MOST_FILLERS], filler_count;
static int full_listener(int64_t *port) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t length = sizeof address;
    assert(listener >= 0 && bind(listener, (struct sockaddr *)&address, length) == 0 && listen(listener, 1) == 0);
    assert(getsockname(listener, (struct sockaddr *)&address, &length) == 0);
    *port = ntohs(address.sin_port);
    for (filler_count = 0; filler_count < MOST_FILLERS;) {
        const int filler = socket(AF_INET, SOCK_STREAM, 0);
        assert(filler >= 0 && fcntl(filler, F_SETFL, O_NONBLOCK) == 0);
        fillers[filler_count++] = filler;
        assert(connect(filler, (struct sockaddr *)&address, length) == 0 || errno == EINPROGRESS);
        struct pollfd done = {filler, POLLOUT, 0};
        if (poll(&done, 1, PENDING_MILLISECONDS) == 0) return listener;
    }
    assert(!"no connect waited behind the full backlog");
    return -1;
}
static void close_full(int listener) {
    for (int index = 0; index < filler_count; index++) assert(close(fillers[index]) == 0);
    assert(close(listener) == 0);
}
/* Sends from `fd` until it would block; returns the bytes taken. */
static size_t send_until_blocked(int fd, size_t chunk_length) {
    uint8_t chunk[4096];
    memset(chunk, 0x41, sizeof chunk);
    assert(chunk_length <= sizeof chunk);
    size_t total = 0;
    for (;;) {
        const ssize_t wrote = send(fd, chunk, chunk_length, BLORP_TCP_SEND_FLAGS);
        if (wrote > 0) {
            total += (size_t)wrote;
            continue;
        }
        if (wrote < 0 && errno == EINTR) continue;
        assert(wrote < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
        return total;
    }
}
#if defined(__linux__)
/* Fixed buffer sizes for a filled connection: setting either locks Linux's automatic tuning, so the buffers cannot
 * grow while a test waits for a send to park. Small, so that filling is quick. */
enum { PINNED_BUFFER_BYTES = 65536, SETTLE_MILLISECONDS = 5, SETTLE_DEADLINE_MILLISECONDS = 10000 };
/* Waits until every byte sent from `fd` is acknowledged, so that no ACK can still free send-buffer space. Fails the
 * test after a deadline instead of waiting forever. */
static void wait_until_acknowledged(int fd) {
    for (int waited = 0; waited < SETTLE_DEADLINE_MILLISECONDS; waited += SETTLE_MILLISECONDS) {
        int queued = 0, unsent = 0;
        assert(ioctl(fd, SIOCOUTQ, &queued) == 0 && ioctl(fd, SIOCOUTQNSD, &unsent) == 0);
        if (queued == unsent) return;
        usleep(SETTLE_MILLISECONDS * 1000);
    }
    assert(!"sent bytes were never acknowledged");
}
#endif
/* Leaves `fd` unable to take even one more byte until `peer` reads, and returns the bytes queued. On Linux a send then
 * parks for certain: the peer's window is closed and the send buffer is full. Elsewhere it parks in practice, trusting
 * the first EAGAIN as before. */
static size_t fill_send_buffer(int fd, int peer) {
#if defined(__linux__)
    const int pinned = PINNED_BUFFER_BYTES;
    assert(setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &pinned, sizeof pinned) == 0);
    assert(setsockopt(peer, SOL_SOCKET, SO_RCVBUF, &pinned, sizeof pinned) == 0);
#else
    /* Other platforms keep their default buffers. On macOS, pinning both made the send after the fill complete instead
     * of parking (system_job_suite failed 3 of 3 runs); the cause is not diagnosed. */
    (void)peer;
#endif
    size_t total = send_until_blocked(fd, 4096);
    /* Top up past SO_SNDLOWAT (2048 B on macOS) so even a small subsequent send() hits EAGAIN. */
    total += send_until_blocked(fd, 1);
#if defined(__linux__)
    /* EAGAIN alone is not stable on Linux: an ACK for data in flight frees send-buffer space. Settle until a send
     * blocks with nothing in flight; then no ACK can arrive, because the peer's window is closed. */
    for (;;) {
        wait_until_acknowledged(fd);
        const size_t more = send_until_blocked(fd, 1);
        if (more == 0) break;
        total += more;
    }
#endif
    return total;
}

/* The verification of a claim with no parts: a call whose job never runs does not look at them. */
#define JUDGE_NOTHING(error) blorp_certificates_verify_server_call(NULL, NULL, 0, NULL, NULL, SECOND, error)
/* With poller init failing (EMFILE) and no helper able to start, each TCP op that must wait fails softly with
 * OutOfResources and certificate verification fails with BLORP_CERT_OUT_OF_RESOURCES. Once cleared, TCP runs on the
 * poller with zero blocking helper threads started. */
static void network_jobs_without_helpers(void *argument) {
    (void)argument;
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, full_port = 0, connection = -1, refused = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    assert(blorp_tcp_connect(loopback, port, SECOND, &connection, &error));
    const int peer = tcp_accept(listener);
    const int full = full_listener(&full_port);
    probe_bytes reply = NULL, data = bytes_of("data", 4);
    atomic_store(&fail_poller_init, 1);
    atomic_store(&fail_starts, 1);
    assert(!blorp_tcp_connect_call(loopback, full_port, SECOND, &refused, &error) && error == BLORP_TCP_OUT_OF_RESOURCES);
    error = 0;
    (void)fill_send_buffer((int)connection, peer);
    assert(!blorp_tcp_send_call(connection, data, SECOND, &error) && error == BLORP_TCP_OUT_OF_RESOURCES);
    error = 0;
    assert(!blorp_tcp_discard_input_call(connection, SECOND, &error) && error == BLORP_TCP_OUT_OF_RESOURCES);
    error = 0;
    assert(!blorp_tcp_receive_call(connection, QUIET_NANOSECONDS, &reply, &error) && error == BLORP_TCP_OUT_OF_RESOURCES);
    error = 0;
    assert(!JUDGE_NOTHING(&error) && error == BLORP_CERT_OUT_OF_RESOURCES);
    atomic_store(&fail_poller_init, 0);
    atomic_store(&fail_starts, 0);
    assert(atomic_load(&helpers_started) == 0);
    assert(!blorp_tcp_receive_call(connection, QUIET_NANOSECONDS, &reply, &error) && error == BLORP_TCP_NOTHING_YET);
    assert(atomic_load(&helpers_started) == 0);
    blorp_list_drop_0_b(data);
    close_full(full);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_string_release(loopback);
}

/* ---- network jobs a cancel withdraws / cancels on the poller ----------------------------------------------------- */

/* As a canceller that reaches a job between its hand-off and its helper's taking it: cancels the job `argument`, a
 * helper whose thread is about to start, holds, and if the cancel withdrew it, ends its wait and passes on the console
 * admission its task held, as the scheduler's walk does. The helper then starts with no job, and idles. */
static atomic_int handed_cancel = -1;
static void cancel_handed(void *argument) {
    struct blorp_helper *const helper = argument;
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    struct blorp_blocking_job *const job = helper->handed;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    assert(job != NULL);
    const enum blorp_blocking_cancel result = blorp_blocking_cancel(job);
    atomic_store(&handed_cancel, (int)result);
    if (result != BLORP_CANCEL_WITHDRAWN) return;
    assert(blorp_wait_end(job->waiter, job->generation, BLORP_BLOCKING_CANCELLED) == BLORP_WAIT_WOKEN);
    struct blorp_task *const submitter = blorp_task_current();
    blorp_admission_release_holder(submitter);
}
struct poller_cancel_state {
    struct blorp_string *loopback;
    int64_t port;
    int64_t connection;
    int64_t error;
    uint8_t ok;
};
static void parked_connect_branch(void *argument) {
    struct poller_cancel_state *const state = argument;
    int64_t connection = -1;
    state->ok = blorp_tcp_connect_call(state->loopback, state->port, CANCEL_WAIT_DEADLINE, &connection, &state->error);
}
static void withdrawn_connect(void *argument) {
    (void)argument;
    int64_t full_port = 0;
    const int full = full_listener(&full_port);
    struct blorp_string *loopback = text_of("127.0.0.1");
    struct poller_cancel_state state = {.loopback = loopback, .port = full_port};
    struct blorp_race race;
    struct blorp_task branch;
    const int64_t timeout = 15 * 1000000;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &branch, parked_connect_branch, &state);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
    assert(!state.ok && state.error == BLORP_TCP_CANCELLED);
    assert(atomic_load(&helpers_started) == 0);
    close_full(full);
    blorp_string_release(loopback);
}
/* In a task already cancelled, receive looks once and reports Cancelled, and connect yields and fails with Cancelled,
 * both without starting any blocking helper. */
static void cancelled_connect_and_receive(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    assert(self != NULL && self->cancelled);
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, connection = -1, cancelled_connection = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    assert(blorp_tcp_connect(loopback, port, SECOND, &connection, &error));
    const int peer = tcp_accept(listener);
    probe_bytes reply = NULL;
    assert(!blorp_tcp_receive_call(connection, SECOND, &reply, &error) && error == BLORP_TCP_RECEIVE_CANCELLED);
    assert(atomic_load(&helpers_started) == 0);
    assert(!blorp_tcp_connect_call(loopback, port, SECOND, &cancelled_connection, &error) && error == BLORP_TCP_CANCELLED);
    assert(atomic_load(&helpers_started) == 0);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_string_release(loopback);
}
static void parked_receive_branch(void *argument) {
    struct poller_cancel_state *const state = argument;
    probe_bytes reply = NULL;
    state->ok = blorp_tcp_receive_call(state->connection, CANCEL_WAIT_DEADLINE, &reply, &state->error);
}
/* The peer sends nothing, so cancelling the parked poller receive reports Cancelled with zero helpers. */
static void withdrawn_receive(void *argument) {
    (void)argument;
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, connection = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    assert(blorp_tcp_connect(loopback, port, SECOND, &connection, &error));
    const int peer = tcp_accept(listener);
    struct poller_cancel_state state = {.connection = connection};
    struct blorp_race race;
    struct blorp_task branch;
    const int64_t timeout = 15 * 1000000;
    blorp_race_open(&race, &timeout);
    blorp_scope_start(&race.scope, &branch, parked_receive_branch, &state);
    assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
    assert(!state.ok && state.error == BLORP_TCP_RECEIVE_CANCELLED);
    assert(atomic_load(&helpers_started) == 0);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_string_release(loopback);
}
static void withdrawn_judging(void *argument) {
    (void)argument;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(!JUDGE_NOTHING(&error) && error == BLORP_CERT_CANCELLED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
}
static void withdrawn_read_text(void *argument) {
    (void)argument;
    struct blorp_string *path = text_of("/dev/null");
    struct blorp_string *text = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_fs_read_text_call(path, &text, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(text->length == 0);
    blorp_string_release(text);
    blorp_string_release(path);
}
static void withdrawn_read_bytes(void *argument) {
    (void)argument;
    struct blorp_string *path = text_of("/dev/null");
    probe_bytes bytes = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_fs_read_bytes_call(path, &bytes, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    blorp_string_release(path);
}
static void withdrawn_read_chunk(void *argument) {
    (void)argument;
    int pipe_fds[2];
    assert(pipe(pipe_fds) == 0);
    probe_bytes bytes = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_fs_read_chunk_call(pipe_fds[0], &bytes, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    assert(close(pipe_fds[0]) == 0 && close(pipe_fds[1]) == 0);
}
static void withdrawn_next_lines_with(const char *carried_text) {
    int pipe_fds[2];
    assert(pipe(pipe_fds) == 0);
    struct blorp_string *carried = text_of(carried_text);
    probe_strings lines = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_fs_next_lines_call(pipe_fds[0], carried, &lines, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    if (carried_text[0] != '\0') {
        assert(lines->length == 1 && lines->values[0]->length == (int64_t)strlen(carried_text) &&
               memcmp(lines->values[0]->bytes, carried_text, strlen(carried_text)) == 0);
    } else {
        assert(lines->length == 0);
    }
    blorp_list_drop_0_s(lines);
    blorp_string_release(carried);
    assert(close(pipe_fds[0]) == 0 && close(pipe_fds[1]) == 0);
}
static void withdrawn_next_lines_carried(void *argument) {
    (void)argument;
    withdrawn_next_lines_with("partial-line");
}
static void withdrawn_next_lines_empty(void *argument) {
    (void)argument;
    withdrawn_next_lines_with("");
}
static void withdrawn_capture_command(void *argument) {
    (void)argument;
    struct blorp_string *program = text_of("/bin/sh");
    probe_strings empty = empty_strings();
    probe_strings captured = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_process_capture_command_call(program, empty, empty, empty, empty, &captured, &error) == BLORP_PROCESS_OK);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(captured->length == 3 && strcmp(captured->values[0]->bytes, "512") == 0 &&
           captured->values[1]->length == 0 && captured->values[2]->length == 0);
    blorp_list_drop_0_s(captured);
    blorp_list_drop_0_s(empty);
    blorp_string_release(program);
}
static void withdrawn_run(void *argument) {
    (void)argument;
    struct blorp_string *program = text_of("/bin/sh");
    probe_strings empty = empty_strings();
    int64_t ended = -1, error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_process_run_call(program, empty, empty, empty, &ended, &error) == BLORP_PROCESS_OK);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(ended == blorp_process_exit(BLORP_PROCESS_CANCELLED, 0));
    blorp_list_drop_0_s(empty);
    blorp_string_release(program);
}
/* Admission is free, so unlike admission_wait_cancelled's reads, each of these has its job handed and withdrawn. */
static void withdrawn_read_line(void *argument) {
    (void)argument;
    probe_bytes line = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_console_read_line_call(&line, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(line->length == 0);
    blorp_list_drop_0_b(line);
}
static void withdrawn_read_exact(void *argument) {
    (void)argument;
    probe_bytes bytes = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_console_read_exact_call(3, &bytes, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(bytes->length == 0);
    blorp_list_drop_0_b(bytes);
}
static void withdrawn_read_input(void *argument) {
    (void)argument;
    probe_bytes input = NULL;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_terminal_read_input_call(SECOND, &input, &error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
    assert(input->length == 1 && input->values[0] == BLORP_TERMINAL_NOTHING_YET);
    blorp_list_drop_0_b(input);
}
/* Without blorp_termination_start the wait has no pipe, so a body that ran would fail with EBADF. */
static void withdrawn_termination_wait(void *argument) {
    (void)argument;
    int64_t error = 0;
    atomic_store(&cancel_at_start, 1);
    assert(blorp_termination_wait_call(&error) == BLORP_FS_SUCCEEDED);
    assert(atomic_load(&handed_cancel) == BLORP_CANCEL_WITHDRAWN);
}

/* ---- termination's handler in a child forked before its exec (NETWORKING_PLAN.md, section 4) ------------------- */

/* The child inherits the handler, the record and the pipe. Its SIGTERM must end it by the default action, and must
   neither be recorded nor write the pipe that wakes the parent's wait. */
static int termination_fork_before_exec(void) {
    blorp_termination_start();
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        (void)raise(SIGTERM);
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    char byte = 0;
    assert(atomic_load(&blorp_termination_record) == 0);
    assert(read(blorp_termination_pipe[0], &byte, 1) < 0 && errno == EAGAIN);
    return blorp_memory_finish(0);
}

static void launch_when_cancelled_starts_no_helper(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    assert(self != NULL);
    atomic_store(&self->cancelled, 1);
    struct blorp_string *program = text_of("/bin/sh");
    probe_strings empty = empty_strings();
    probe_strings captured = NULL;
    int64_t ended = -1, error = 0;
    assert(blorp_process_capture_command_call(program, empty, empty, empty, empty, &captured, &error) == BLORP_PROCESS_OK);
    assert(captured->length == 3 && strcmp(captured->values[0]->bytes, "512") == 0 &&
           captured->values[1]->length == 0 && captured->values[2]->length == 0);
    assert(blorp_process_run_call(program, empty, empty, empty, &ended, &error) == BLORP_PROCESS_OK);
    assert(ended == blorp_process_exit(BLORP_PROCESS_CANCELLED, 0));
    assert(atomic_load(&helpers_started) == 0);
    blorp_list_drop_0_s(captured);
    blorp_list_drop_0_s(empty);
    blorp_string_release(program);
}

/* A send runs to its end (FIBERS_PLAN.md, "Cancellation"): even when parked in the poller and cancelled by a race,
 * it ignores cancellation, resumes once the peer drains, and delivers every byte with zero blocking helpers. */
struct cancelled_send_state {
    int64_t connection;
    int peer;
    size_t filled;
    probe_bytes ping;
    uint8_t ok;
    int64_t error;
};
static void cancelled_send_branch(void *argument) {
    struct cancelled_send_state *const state = argument;
    state->ok = blorp_tcp_send_call(state->connection, state->ping, CANCEL_WAIT_DEADLINE, &state->error);
    assert(blorp_task_cancelled() == 1);
}
static void cancelled_send_canceller(void *argument) {
    struct cancelled_send_state *const state = argument;
    struct blorp_task *const self = blorp_task_current();
    while (atomic_load(&blorp_poller.waiter_count) == 0) blorp_task_sleep(self, 1000000);
    assert(blorp_race_claim(self, 1) == 1);
    /* Drain the filled buffer so the non-cancellable send resumes and delivers "ping". */
    uint8_t chunk[4096];
    size_t drained = 0;
    while (drained < state->filled) {
        const size_t want = state->filled - drained < sizeof chunk ? state->filled - drained : sizeof chunk;
        const ssize_t got = recv(state->peer, chunk, want, 0);
        assert(got > 0);
        drained += (size_t)got;
    }
}
static void cancelled_send(void *argument) {
    (void)argument;
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, connection = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    assert(blorp_tcp_connect(loopback, port, SECOND, &connection, &error));
    const int peer = tcp_accept(listener);
    probe_bytes ping = bytes_of("ping", 4);
    struct cancelled_send_state state = {
        .connection = connection,
        .peer = peer,
        .filled = fill_send_buffer((int)connection, peer),
        .ping = ping
    };
    struct blorp_race race;
    struct blorp_task b0, b1;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &b0, cancelled_send_branch, &state);
    blorp_scope_start(&race.scope, &b1, cancelled_send_canceller, &state);
    assert(blorp_race_wait(&race) == 1);
    assert(state.ok == BLORP_FS_SUCCEEDED && atomic_load(&helpers_started) == 0);
    char heard[4];
    assert(recv(peer, heard, sizeof heard, MSG_WAITALL) == 4 && memcmp(heard, "ping", 4) == 0);
    blorp_list_drop_0_b(ping);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_string_release(loopback);
}

/* discard_input runs non-cancellably to EOF: even when parked in the poller and cancelled by a race, it ignores
 * cancellation, drains bytes sent after the cancel, and completes on SHUT_WR with zero blocking helpers. */
struct cancelled_discard_state {
    int64_t connection;
    int peer;
    uint8_t ok;
    int64_t error;
};
static void cancelled_discard_branch(void *argument) {
    struct cancelled_discard_state *const state = argument;
    state->ok = blorp_tcp_discard_input_call(state->connection, CANCEL_WAIT_DEADLINE, &state->error);
    assert(blorp_task_cancelled() == 1);
}
static void cancelled_discard_canceller(void *argument) {
    struct cancelled_discard_state *const state = argument;
    struct blorp_task *const self = blorp_task_current();
    while (atomic_load(&blorp_poller.waiter_count) == 0) blorp_task_sleep(self, 1000000);
    assert(blorp_race_claim(self, 1) == 1);
    assert(send(state->peer, "trailing", 8, 0) == 8 && shutdown(state->peer, SHUT_WR) == 0);
}
static void cancelled_discard_input(void *argument) {
    (void)argument;
    struct blorp_string *loopback = text_of("127.0.0.1");
    int64_t port = 0, connection = -1, error = 0;
    const int64_t listener = tcp_listener(loopback, &port);
    assert(blorp_tcp_connect(loopback, port, SECOND, &connection, &error));
    const int peer = tcp_accept(listener);
    struct cancelled_discard_state state = {.connection = connection, .peer = peer};
    struct blorp_race race;
    struct blorp_task b0, b1;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &b0, cancelled_discard_branch, &state);
    blorp_scope_start(&race.scope, &b1, cancelled_discard_canceller, &state);
    assert(blorp_race_wait(&race) == 1);
    assert(state.ok == BLORP_FS_SUCCEEDED && atomic_load(&helpers_started) == 0);
    assert(blorp_tcp_close(connection, &error) && blorp_tcp_close(listener, &error) && close(peer) == 0);
    blorp_string_release(loopback);
}

/* ---- console reads whose wait for admission a cancel ends (FIBERS_PLAN.md, "Natives in a cancelled task") -------- */

/* Standard input is a pipe the canceller writes. The holder's read_line waits on it, holding admission, while a
 * read_line, a read_exact and a read_input wait behind it as branches of a race, whose last branch then decides it.
 * Each read gets what a cancel during it would give, at once and without reading: no bytes, or read_input's NothingYet.
 * The holder then reads the first line written. Once its read returns, the cancelled read_line reads again, with
 * admission free, and gets the second line, which the cancelled reads left in the console's buffer (decision 6). */
enum { READ_LINE, READ_EXACT, READ_INPUT, CANCELLER, CONSOLE_BRANCHES }; /* the readers first, so CANCELLER counts them */
/* The case's own bound, well inside the suite's: a cancel that never ends a wait for admission would idle for good. */
enum { CONSOLE_ALARM_SECONDS = 10 };
static const char WRITTEN[] = "first\nsecond\n";
static int input_writer;
struct console_branch {
    struct blorp_task task;
    int which;
    uint8_t ok;
    probe_bytes reply;
    probe_bytes buffered; /* the cancelled read_line's second read */
};
static atomic_int holder_read;
static void read_holding_admission(void *argument) {
    struct console_branch *const self = argument;
    int64_t error = 0;
    self->ok = blorp_console_read_line_call(&self->reply, &error);
    atomic_store(&holder_read, 1);
}
static void console_branch(void *argument) {
    struct console_branch *const self = argument;
    int64_t error = 0;
    if (self->which == READ_LINE) self->ok = blorp_console_read_line_call(&self->reply, &error);
    if (self->which == READ_EXACT) self->ok = blorp_console_read_exact_call(3, &self->reply, &error);
    if (self->which == READ_INPUT) self->ok = blorp_terminal_read_input_call(SECOND, &self->reply, &error);
    while (self->which == READ_LINE && !atomic_load(&holder_read)) blorp_task_sleep(&self->task, 0);
    if (self->which == READ_LINE) assert(blorp_console_read_line_call(&self->buffered, &error));
    if (self->which != CANCELLER) {
        assert(!blorp_race_claim(&self->task, self->which));
        return;
    }
    size_t waiting = 0;
    blorp_kernel_lock(&blorp_admission.lock);
    for (const struct blorp_task *task = blorp_admission.waiting.head; task != NULL; task = task->next) waiting++;
    blorp_kernel_unlock(&blorp_admission.lock);
    assert(waiting == CANCELLER && blorp_race_claim(&self->task, self->which));
    assert(write(input_writer, WRITTEN, strlen(WRITTEN)) == (ssize_t)strlen(WRITTEN));
}
static void race_console_reads(void *argument) {
    struct console_branch *const branches = argument;
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    for (int index = 0; index < CONSOLE_BRANCHES; index++)
        blorp_scope_start(&race.scope, &branches[index].task, console_branch, &branches[index]);
    assert(blorp_race_wait(&race) == CANCELLER);
}
static int admission_wait_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(CONSOLE_ALARM_SECONDS);
    int input[2];
    assert(pipe(input) == 0 && dup2(input[0], STDIN_FILENO) == STDIN_FILENO && close(input[0]) == 0);
    input_writer = input[1];
    struct console_branch holder = {.which = READ_LINE}, branches[CONSOLE_BRANCHES];
    for (int index = 0; index < CONSOLE_BRANCHES; index++) branches[index] = (struct console_branch){.which = index};
    struct blorp_task racing;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder.task, read_holding_admission, &holder);
    blorp_scope_start(&scope, &racing, race_console_reads, branches);
    blorp_scope_wait(&scope);
    assert(holder.ok && holder.reply->length == 6 && memcmp(holder.reply->values, "first\n", 6) == 0);
    assert(branches[READ_LINE].ok && branches[READ_LINE].reply->length == 0);
    const probe_bytes line = branches[READ_LINE].buffered;
    assert(line->length == 7 && memcmp(line->values, "second\n", 7) == 0);
    assert(branches[READ_EXACT].ok && branches[READ_EXACT].reply->length == 0);
    assert(branches[READ_INPUT].ok && branches[READ_INPUT].reply->length == 1);
    assert(branches[READ_INPUT].reply->values[0] == BLORP_TERMINAL_NOTHING_YET);
    blorp_list_drop_0_b(line);
    blorp_list_drop_0_b(holder.reply);
    for (int index = 0; index < CANCELLER; index++) blorp_list_drop_0_b(branches[index].reply);
    assert(close(input_writer) == 0);
    return blorp_memory_finish(0);
}

struct discard_branch {
    struct blorp_task task;
    int reader;
    uint8_t ok;
    probe_bytes reply;
};
static int discard_writer;
static void discard_branch_run(void *argument) {
    struct discard_branch *const self = argument;
    if (self->reader) {
        int64_t error = 0;
        self->ok = blorp_terminal_read_input_call(SECOND, &self->reply, &error);
        assert(!blorp_race_claim(&self->task, 0));
        return;
    }
    assert(write(discard_writer, "hello", 5) == 5);
    for (;;) {
        blorp_kernel_lock(&blorp_inbox.lock);
        const int completed = blorp_scheduler.pending_inbox.head != NULL;
        blorp_kernel_unlock(&blorp_inbox.lock);
        if (completed) break;
        struct timespec pause = {.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&pause, NULL);
    }
    assert(blorp_race_claim(&self->task, 1));
}
static int read_input_completed_then_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(CONSOLE_ALARM_SECONDS);
    int input[2];
    assert(pipe(input) == 0 && dup2(input[0], STDIN_FILENO) == STDIN_FILENO && close(input[0]) == 0);
    discard_writer = input[1];
    struct discard_branch branches[2] = {{.reader = 1}, {.reader = 0}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &branches[0].task, discard_branch_run, &branches[0]);
    blorp_scope_start(&race.scope, &branches[1].task, discard_branch_run, &branches[1]);
    assert(blorp_race_wait(&race) == 1);
    assert(branches[0].ok == BLORP_FS_SUCCEEDED && branches[0].reply->length == 1);
    assert(branches[0].reply->values[0] == BLORP_TERMINAL_NOTHING_YET);
    blorp_list_drop_0_b(branches[0].reply);
    probe_bytes recovered = NULL;
    int64_t error = 0;
    assert(blorp_terminal_read_input(0, &recovered, &error) == BLORP_FS_SUCCEEDED);
    assert(recovered->length == 6 && memcmp(recovered->values, "hello", 5) == 0);
    assert(recovered->values[5] == BLORP_TERMINAL_TYPED);
    blorp_list_drop_0_b(recovered);
    assert(close(discard_writer) == 0);
    return blorp_memory_finish(0);
}

struct discard_order_waiter {
    struct blorp_task task;
    uint8_t ok;
    probe_bytes line;
};
static void discard_order_read_line(void *argument) {
    struct discard_order_waiter *const self = argument;
    /* Wait until the raced read_input holds console admission so read_line queues behind it. */
    while (blorp_admission.holder == NULL) blorp_task_sleep(&self->task, 0);
    int64_t error = 0;
    self->ok = blorp_console_read_line_call(&self->line, &error);
}
struct discard_order_race {
    struct discard_branch branches[2];
    struct discard_order_waiter *waiter;
};
static void discard_order_reader(void *argument) {
    struct discard_branch *const self = argument;
    int64_t error = 0;
    self->ok = blorp_terminal_read_input_call(SECOND, &self->reply, &error);
    assert(!blorp_race_claim(&self->task, 0));
}
static void discard_order_canceller(void *argument) {
    struct discard_order_race *const state = argument;
    /* Wait until the sibling read_line task has queued for admission behind our read_input. */
    for (;;) {
        blorp_kernel_lock(&blorp_admission.lock);
        const int queued = blorp_admission.waiting.head != NULL;
        blorp_kernel_unlock(&blorp_admission.lock);
        if (queued) break;
        blorp_task_sleep(&state->branches[1].task, 0);
    }
    assert(atomic_load(&blorp_admission.holder) == &state->branches[0].task);
    blorp_task_lock(&state->branches[0].task);
    const enum blorp_task_wait reader_wait = state->branches[0].task.wait;
    blorp_task_unlock(&state->branches[0].task);
    assert(reader_wait == BLORP_TASK_WAIT_INPUT_JOB);
    blorp_kernel_lock(&blorp_admission.lock);
    assert(blorp_admission.waiting.head == &state->waiter->task);
    blorp_kernel_unlock(&blorp_admission.lock);
    /* Feed "ab\n", wait until read_input's helper completes with Typed("ab\n") and enters the inbox,
     * then feed "cd\n" and win the race (cancelling read_input before it resumes). Admission must stay
     * held until read_input discards "ab\n" back to pending so the waiting read_line gets "ab\n" first. */
    assert(write(discard_writer, "ab\n", 3) == 3);
    for (;;) {
        blorp_kernel_lock(&blorp_inbox.lock);
        const int completed = blorp_scheduler.pending_inbox.head == &state->branches[0].task;
        blorp_kernel_unlock(&blorp_inbox.lock);
        if (completed) break;
        struct timespec pause = {.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&pause, NULL);
    }
    assert(atomic_load(&blorp_admission.holder) == &state->branches[0].task);
    blorp_kernel_lock(&blorp_admission.lock);
    assert(blorp_admission.waiting.head == &state->waiter->task);
    blorp_kernel_unlock(&blorp_admission.lock);
    assert(write(discard_writer, "cd\n", 3) == 3);
    assert(blorp_race_claim(&state->branches[1].task, 1));
}
static void discard_order_run_race(void *argument) {
    struct discard_order_race *const state = argument;
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &state->branches[0].task, discard_order_reader, &state->branches[0]);
    blorp_scope_start(&race.scope, &state->branches[1].task, discard_order_canceller, state);
    assert(blorp_race_wait(&race) == 1);
}
static int read_input_discard_preserves_order_for_waiting_read_line(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(CONSOLE_ALARM_SECONDS);
    int input[2];
    assert(pipe(input) == 0 && dup2(input[0], STDIN_FILENO) == STDIN_FILENO && close(input[0]) == 0);
    discard_writer = input[1];
    struct discard_order_waiter waiter = {0};
    struct discard_order_race racing = {.branches = {{.reader = 1}, {.reader = 0}}, .waiter = &waiter};
    struct blorp_task race_task;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &race_task, discard_order_run_race, &racing);
    blorp_scope_start(&scope, &waiter.task, discard_order_read_line, &waiter);
    blorp_scope_wait(&scope);
    assert(racing.branches[0].ok == BLORP_FS_SUCCEEDED && racing.branches[0].reply->length == 1);
    assert(racing.branches[0].reply->values[0] == BLORP_TERMINAL_NOTHING_YET);
    assert(waiter.ok == BLORP_FS_SUCCEEDED && waiter.line->length == 3 && memcmp(waiter.line->values, "ab\n", 3) == 0);
    probe_bytes second_line = NULL;
    int64_t error = 0;
    assert(blorp_console_read_line(&second_line, &error) == BLORP_FS_SUCCEEDED);
    assert(second_line->length == 3 && memcmp(second_line->values, "cd\n", 3) == 0);
    blorp_list_drop_0_b(racing.branches[0].reply);
    blorp_list_drop_0_b(waiter.line);
    blorp_list_drop_0_b(second_line);
    assert(close(discard_writer) == 0);
    return blorp_memory_finish(0);
}

/* Runs `body` as a task, and then the strict leak check. */
static int on_a_fiber(void (*body)(void *argument)) {
    struct blorp_task task;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &task, body, NULL);
    blorp_scope_wait(&scope);
    return blorp_memory_finish(0);
}
/* As on_a_fiber, in a scope cancelled before the task starts, so the task starts cancelled. */
static int on_a_cancelled_fiber(void (*body)(void *argument)) {
    struct blorp_task task;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_cancel(&scope);
    blorp_scope_start(&scope, &task, body, NULL);
    blorp_scope_wait(&scope);
    return blorp_memory_finish(0);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    blorp_blocking_start();
    if (argc == 2 && strcmp(argv[1], "scheduler_calls") == 0) return scheduler_calls();
    if (argc == 2 && strcmp(argv[1], "start_failures") == 0) return on_a_fiber(network_jobs_without_helpers);
    if (argc == 2 && strcmp(argv[1], "withdrawn_connect") == 0) return on_a_fiber(withdrawn_connect);
    if (argc == 2 && strcmp(argv[1], "withdrawn_receive") == 0) return on_a_fiber(withdrawn_receive);
    if (argc == 2 && strcmp(argv[1], "cancelled_connect_and_receive") == 0)
        return on_a_cancelled_fiber(cancelled_connect_and_receive);
    if (argc == 2 && strcmp(argv[1], "withdrawn_judging") == 0) return on_a_fiber(withdrawn_judging);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_text") == 0) return on_a_fiber(withdrawn_read_text);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_bytes") == 0) return on_a_fiber(withdrawn_read_bytes);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_chunk") == 0) return on_a_fiber(withdrawn_read_chunk);
    if (argc == 2 && strcmp(argv[1], "withdrawn_next_lines_carried") == 0) return on_a_fiber(withdrawn_next_lines_carried);
    if (argc == 2 && strcmp(argv[1], "withdrawn_next_lines_empty") == 0) return on_a_fiber(withdrawn_next_lines_empty);
    if (argc == 2 && strcmp(argv[1], "withdrawn_capture_command") == 0) return on_a_fiber(withdrawn_capture_command);
    if (argc == 2 && strcmp(argv[1], "withdrawn_run") == 0) return on_a_fiber(withdrawn_run);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_line") == 0) return on_a_fiber(withdrawn_read_line);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_exact") == 0) return on_a_fiber(withdrawn_read_exact);
    if (argc == 2 && strcmp(argv[1], "withdrawn_read_input") == 0) return on_a_fiber(withdrawn_read_input);
    if (argc == 2 && strcmp(argv[1], "withdrawn_termination_wait") == 0) return on_a_fiber(withdrawn_termination_wait);
    if (argc == 2 && strcmp(argv[1], "termination_fork_before_exec") == 0) return termination_fork_before_exec();
    if (argc == 2 && strcmp(argv[1], "launch_when_cancelled_starts_no_helper") == 0)
        return on_a_fiber(launch_when_cancelled_starts_no_helper);
    if (argc == 2 && strcmp(argv[1], "cancelled_send") == 0) return on_a_fiber(cancelled_send);
    if (argc == 2 && strcmp(argv[1], "cancelled_discard_input") == 0) return on_a_fiber(cancelled_discard_input);
    if (argc == 2 && strcmp(argv[1], "admission_wait_cancelled") == 0) return admission_wait_cancelled();
    if (argc == 2 && strcmp(argv[1], "read_input_completed_then_cancelled") == 0)
        return read_input_completed_then_cancelled();
    if (argc == 2 && strcmp(argv[1], "read_input_discard_preserves_order_for_waiting_read_line") == 0)
        return read_input_discard_preserves_order_for_waiting_read_line();
    if (argc == 2 && strcmp(argv[1], "cases") == 0) {
        for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) printf("%s\n", cases[index].name);
        return 0;
    }
    if (argc != 5 || strcmp(argv[1], "run") != 0) return 2;
    const int on_fiber = strcmp(argv[3], "job") == 0;
    struct run run = {NULL, argv[4]};
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++)
        if (strcmp(cases[index].name, argv[2]) == 0) run.entry = &cases[index];
    if (run.entry == NULL) return 2;
    prepare(run.directory);
    if (on_fiber) {
        struct blorp_task task;
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &task, run_case, &run);
        blorp_scope_wait(&scope);
        if (strcmp(argv[2], "tcp") == 0) assert(atomic_load(&helpers_started) == 0);
        else assert(atomic_load(&helpers_started) > 0);
    } else {
        run_case(&run);
        assert(atomic_load(&helpers_started) == 0);
    }
    printf("%s\n", summary);
    return blorp_memory_finish(0);
}
