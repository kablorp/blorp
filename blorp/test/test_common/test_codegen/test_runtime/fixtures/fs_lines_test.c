/* Native probe of fs.open_read, fs.next_lines and fs.close, built with the
 * unmodified production fragments and the List[String] layout a program that
 * reads lines emits. Each case is one argument; a case that passes returns 0
 * and prints nothing.
 *
 * The system calls in the included runtime text are renamed to recording
 * wrappers (D6). Each wrapper appends the call to one event log and either
 * passes it through or returns an injected failure. The read wrapper can also
 * shorten a read, as a pipe or a FIFO may, so a case can split a line or a
 * character wherever it likes. The readiness wait's select, or poll, is
 * recorded too, and an injected failure makes the wait unknown. Nothing in the
 * production text changes. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
/* Every header the runtime text includes comes first, so the renaming macros
 * below rewrite only the runtime's calls and never a header's declarations. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* The memory runtime's optional headers, under its own conditions. */
#if defined(__APPLE__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<mach-o/dyld.h>)
#include <execinfo.h>
#include <mach-o/dyld.h>
#endif
#elif defined(__linux__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<link.h>) && __has_include(<sys/auxv.h>)
#include <execinfo.h>
#include <link.h>
#include <sys/auxv.h>
#endif
#endif

static int recording_open(const char *path, int flags, ...);
static ssize_t recording_read(int descriptor, void *bytes, size_t count);
static int recording_fstat(int descriptor, struct stat *status);
static int recording_close(int descriptor);
static int recording_pipe(int ends[2]);
#define pipe recording_pipe
#ifdef __APPLE__
static int recording_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout);
#define select recording_select
#else
static int recording_poll(struct pollfd *descriptors, nfds_t count, int timeout);
#define poll recording_poll
#endif
#define open recording_open
#define read recording_read
#define fstat recording_fstat
#define close recording_close
#include "fs_lines_runtime.c"
#undef open
#undef read
#undef fstat
#undef close
#undef pipe
#undef select
#undef poll
/* The pool, the fibers a job's waiter parks on and the read jobs, kept out of the renaming above: the pool's own calls
 * are not the runtime's. */
#include "fs_lines_pool.c"
#include "carrier_harness.h"
#include "job_harness.h"

/* The List[String] layout of the included runtime text. */
typedef struct blorp_l_0_s lines_t;

enum call { OPEN_CALL, READ_CALL, FSTAT_CALL, CLOSE_CALL, WAIT_CALL, PIPE_CALL, CALL_KINDS };

enum { EVENT_CAPACITY = 1024, PATH_BYTES = 1024, LIMIT_CAPACITY = 8 };

/* A read-to-end stops after this many calls, so a broken end of file fails the
 * case instead of hanging it. */
enum { CALL_LIMIT = 64 };

/* The bound of an alarm. A forked writer that could block arms one, so that a
 * broken case leaves none behind, and a case that arms one fails rather than
 * hangs. */
enum { ALARM_SECONDS = 10 };

/* One call as the runtime made it. `requested` is read's count and `result`
 * the call's return value. */
struct event {
    enum call call;
    int descriptor;
    size_t requested;
    long result;
    int error;
};

static struct event events[EVENT_CAPACITY];
/* Atomic, since the readers that end FIFOs together record from several threads. */
static atomic_int event_count;

/* Fails the calls of one kind: the first `skip` pass, and the next
 * `failures` fail with `error`. */
struct injection {
    int skip;
    int failures;
    int error;
};

static struct injection injections[CALL_KINDS];
/* The next reads pass at most these many bytes, one limit per read, in order,
 * as a pipe that holds fewer bytes than were asked for. */
static size_t read_limits[LIMIT_CAPACITY];
static int read_limit_count = 0;
/* After the next read that succeeds, one byte is written here, so a writer
 * that waits on it knows the reader has taken what was sent. */
static int signal_after_read = -1;

static void record(enum call call, int descriptor, size_t requested, long result, int error) {
    assert(event_count < EVENT_CAPACITY);
    events[event_count++] = (struct event){call, descriptor, requested, result, error};
}

/* The errno to inject into this call, or 0 to pass it through. */
static int injected_error(enum call call) {
    struct injection *injection = &injections[call];
    if (injection->failures == 0) return 0;
    if (injection->skip > 0) {
        injection->skip--;
        return 0;
    }
    injection->failures--;
    return injection->error;
}

static void inject(enum call call, int skip, int failures, int error) {
    injections[call] = (struct injection){skip, failures, error};
}

/* A wrapper's errno: the injected one, the real call's on failure, or 0. */
static int outcome_error(int injected, int failed) {
    if (injected != 0) return injected;
    return failed ? errno : 0;
}

/* The runtime opens only for reading, so open takes no mode here. */
static int recording_open(const char *path, int flags, ...) {
    assert((flags & O_CREAT) == 0);
    const int injected = injected_error(OPEN_CALL);
    const int result = injected != 0 ? -1 : open(path, flags);
    const int error = outcome_error(injected, result < 0);
    record(OPEN_CALL, result, 0, result, error);
    if (result < 0) errno = error;
    return result;
}

static ssize_t recording_read(int descriptor, void *bytes, size_t count) {
    const int injected = injected_error(READ_CALL);
    size_t request = count;
    if (injected == 0 && read_limit_count > 0) {
        if (read_limits[0] < request) request = read_limits[0];
        read_limit_count--;
        memmove(read_limits, read_limits + 1, (size_t)read_limit_count * sizeof read_limits[0]);
    }
    const ssize_t result = injected != 0 ? -1 : read(descriptor, bytes, request);
    const int error = outcome_error(injected, result < 0);
    record(READ_CALL, descriptor, count, (long)result, error);
    if (result >= 0 && signal_after_read >= 0) {
        const char go = 1;
        assert(write(signal_after_read, &go, 1) == 1);
        signal_after_read = -1;
    }
    if (result < 0) errno = error;
    return result;
}

/* Called when a read classifies its descriptor, which a job's body does on the helper: where a case looks at the pool
 * while the job holds what it holds then. */
static void (*on_classify)(void);

static int recording_fstat(int descriptor, struct stat *status) {
    if (on_classify != NULL) on_classify();
    const int injected = injected_error(FSTAT_CALL);
    const int result = injected != 0 ? -1 : fstat(descriptor, status);
    const int error = outcome_error(injected, result < 0);
    record(FSTAT_CALL, descriptor, 0, result, error);
    if (result < 0) errno = error;
    return result;
}

#ifdef __APPLE__
static int recording_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout) {
    const int injected = injected_error(WAIT_CALL);
    const int result = injected != 0 ? -1 : select(count, readable, writable, failed, timeout);
#else
static int recording_poll(struct pollfd *descriptors, nfds_t count, int timeout) {
    const int injected = injected_error(WAIT_CALL);
    const int result = injected != 0 ? -1 : poll(descriptors, count, timeout);
#endif
    const int error = outcome_error(injected, result < 0);
    record(WAIT_CALL, -1, 0, result, error);
    if (result < 0) errno = error;
    return result;
}

/* The ended pipe's pipe(), which a case can fail. */
static int recording_pipe(int ends[2]) {
    const int injected = injected_error(PIPE_CALL);
    if (injected == 0) return pipe(ends);
    errno = injected;
    return -1;
}

/* An injected failure still releases the descriptor, as Linux's close does. */
static int recording_close(int descriptor) {
    const int injected = injected_error(CLOSE_CALL);
    int result = close(descriptor);
    const int error = outcome_error(injected, result < 0);
    if (injected != 0) result = -1;
    record(CLOSE_CALL, descriptor, 0, result, error);
    if (result < 0) errno = error;
    return result;
}

/* Clears the log, every injection and every read limit. */
static void begin(void) {
    event_count = 0;
    memset(injections, 0, sizeof injections);
    read_limit_count = 0;
    signal_after_read = -1;
}

static void limit_reads(const size_t *limits, int count) {
    assert(count <= LIMIT_CAPACITY);
    memcpy(read_limits, limits, (size_t)count * sizeof limits[0]);
    read_limit_count = count;
}

static int count_events(enum call call) {
    int count = 0;
    for (int index = 0; index < event_count; index++) {
        if (events[index].call == call) count++;
    }
    return count;
}

/* The `ordinal`th read in the log, counting from 0. */
static const struct event *read_event(int ordinal) {
    for (int index = 0; index < event_count; index++) {
        if (events[index].call != READ_CALL) continue;
        if (ordinal == 0) return &events[index];
        ordinal--;
    }
    assert(!"no such read");
    return NULL;
}

/* The number the next open would return, outside the log. */
static int lowest_free_descriptor(void) {
    const int probe = open("/dev/null", O_RDONLY);
    assert(probe >= 0);
    assert(close(probe) == 0);
    return probe;
}

/* Every descriptor an open in the log returned is closed exactly once before
 * that number is returned again, and nothing else is closed. */
static void expect_each_descriptor_closed_once(void) {
    int opens = 0;
    int closes = 0;
    for (int index = 0; index < event_count; index++) {
        if (events[index].call == CLOSE_CALL) closes++;
        if (events[index].call != OPEN_CALL || events[index].result < 0) continue;
        opens++;
        const int descriptor = (int)events[index].result;
        int closed = 0;
        for (int later = index + 1; later < event_count; later++) {
            if (events[later].call == OPEN_CALL && events[later].result == descriptor) break;
            if (events[later].call == CLOSE_CALL && events[later].descriptor == descriptor) closed++;
        }
        assert(closed == 1);
    }
    assert(closes == opens);
}

/* Each descriptor opened was closed once, and none is left open. */
static void expect_clean(int free_before) {
    expect_each_descriptor_closed_once();
    assert(lowest_free_descriptor() == free_before);
}

/* Whether the descriptor is still open, asked outside the log. */
static int is_open(int descriptor) {
    return fcntl(descriptor, F_GETFD) != -1;
}

/* "<directory>/<name>" into a caller's PATH_BYTES buffer. */
static void join(char *joined, const char *directory, const char *name) {
    const int length = snprintf(joined, PATH_BYTES, "%s/%s", directory, name);
    assert(length > 0 && length < PATH_BYTES);
}

static void write_file(const char *path, const char *bytes, size_t length) {
    FILE *stream = fopen(path, "wb");
    assert(stream != NULL);
    assert(fwrite(bytes, 1, length, stream) == length);
    assert(fclose(stream) == 0);
}

/* "<directory>/lines-<name>", holding `length` bytes. */
static void case_file(char *path, const char *directory, const char *name, const char *bytes, size_t length) {
    char leaf_name[PATH_BYTES];
    assert(snprintf(leaf_name, sizeof leaf_name, "lines-%s", name) > 0);
    join(path, directory, leaf_name);
    write_file(path, bytes, length);
}

static struct blorp_string *bytes_of(const char *bytes, size_t length) {
    return blorp_string_from_bytes(bytes, (int64_t)length);
}

static struct blorp_string *string_of(const char *text) {
    return bytes_of(text, strlen(text));
}

/* Each operation's code: 0 on success, the failure code otherwise. */
static int64_t outcome(uint8_t succeeded, int64_t error) {
    assert(succeeded == BLORP_FS_SUCCEEDED ? error == 0 : error != 0);
    return error;
}

static int64_t open_string(struct blorp_string *path, int64_t *descriptor) {
    int64_t error = 0;
    *descriptor = -1;
    const uint8_t succeeded = blorp_fs_open_read(path, descriptor, &error);
    blorp_string_release(path);
    assert(succeeded == BLORP_FS_SUCCEEDED ? *descriptor >= 0 : *descriptor == -1);
    return outcome(succeeded, error);
}

static int64_t open_path(const char *path, int64_t *descriptor) {
    return open_string(string_of(path), descriptor);
}

static int64_t open_existing(const char *path) {
    int64_t descriptor = -1;
    assert(open_path(path, &descriptor) == 0);
    return descriptor;
}

/* One next_lines call. On success `*lines` is the batch, which the caller
 * drops; on failure it is untouched, so nothing was published. */
static int64_t next_bytes(int64_t descriptor, const char *carried, size_t carried_length, lines_t **lines) {
    struct blorp_string *given = bytes_of(carried, carried_length);
    int64_t error = 0;
    *lines = NULL;
    const uint8_t succeeded = blorp_fs_next_lines(descriptor, given, lines, &error);
    blorp_string_release(given);
    assert(succeeded == BLORP_FS_SUCCEEDED ? *lines != NULL : *lines == NULL);
    return outcome(succeeded, error);
}

static int64_t next(int64_t descriptor, const char *carried, lines_t **lines) {
    return next_bytes(descriptor, carried, strlen(carried), lines);
}

/* The call is its own statement: C leaves the order of a call's arguments
 * unspecified, and GCC reads `error` before the close that sets it. */
static int64_t close_descriptor(int64_t descriptor) {
    int64_t error = 0;
    const uint8_t succeeded = blorp_fs_close(descriptor, &error);
    return outcome(succeeded, error);
}

/* The batch a call should return. */
enum { BATCH_CAPACITY = 8 };
struct batch {
    int64_t length;
    const char *lines[BATCH_CAPACITY];
};

static void expect_element(const lines_t *lines, int64_t index, const char *expected) {
    assert(index < lines->length);
    const struct blorp_string *line = lines->values[index];
    assert(line->length == (int64_t)strlen(expected));
    assert(memcmp(line->bytes, expected, strlen(expected)) == 0);
}

static void expect_batch(const lines_t *lines, const struct batch *expected) {
    assert(lines->length == expected->length);
    for (int64_t index = 0; index < expected->length; index++) expect_element(lines, index, expected->lines[index]);
}

/* The last element, which the next call is given, copied into `carried`. */
static void carry_last(const lines_t *lines, char *carried, size_t capacity) {
    const struct blorp_string *last = lines->values[lines->length - 1];
    assert((size_t)last->length < capacity);
    memcpy(carried, last->bytes, (size_t)last->length);
    carried[last->length] = '\0';
}

/* Calls next_lines from `carried` until a batch has fewer than two elements, as
 * a fold does, and checks each batch in turn. Fails after CALL_LIMIT calls. */
static void expect_batches(int64_t descriptor, const char *first_carried, const struct batch *expected, int count) {
    char carried[PATH_BYTES];
    assert(strlen(first_carried) < sizeof carried);
    memcpy(carried, first_carried, strlen(first_carried) + 1);
    int calls = 0;
    for (;;) {
        assert(calls < CALL_LIMIT);
        assert(calls < count);
        lines_t *lines = NULL;
        assert(next(descriptor, carried, &lines) == 0);
        expect_batch(lines, &expected[calls]);
        calls++;
        const int64_t length = lines->length;
        if (length >= 2) carry_last(lines, carried, sizeof carried);
        blorp_list_drop_0_s(lines);
        if (length < 2) break;
    }
    assert(calls == count);
}

/* Writes the file, opens it, reads every batch, and closes it once. */
static void expect_file_batches(const char *directory, const char *name, const char *bytes, size_t length,
                                const char *carried, const struct batch *expected, int count) {
    char path[PATH_BYTES];
    case_file(path, directory, name, bytes, length);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    expect_batches(descriptor, carried, expected, count);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
}

/* The three result forms, the CR rule on each side of a call and at end of
 * file, and an empty line. */
static int case_batches(const char *directory) {
    static const struct batch empty[] = {{0, {0}}};
    expect_file_batches(directory, "empty", "", 0, "", empty, 1);
    static const struct batch newline[] = {{2, {"", ""}}, {0, {0}}};
    expect_file_batches(directory, "newline", "\n", 1, "", newline, 2);
    static const struct batch crlf[] = {{2, {"a", "b"}}, {1, {"b"}}};
    expect_file_batches(directory, "crlf", "a\r\nb", 4, "", crlf, 2);
    static const struct batch inner_cr[] = {{2, {"a\rb", ""}}, {0, {0}}};
    expect_file_batches(directory, "inner_cr", "a\rb\n", 4, "", inner_cr, 2);
    static const struct batch final_cr[] = {{1, {"a\r"}}};
    expect_file_batches(directory, "final_cr", "a\r", 2, "", final_cr, 1);
    static const struct batch carried[] = {{2, {"abc", "d"}}, {1, {"d"}}};
    expect_file_batches(directory, "carried", "c\nd", 3, "ab", carried, 2);
    static const struct batch carried_cr[] = {{2, {"a", "b"}}, {1, {"b"}}};
    expect_file_batches(directory, "carried_cr", "\nb", 2, "a\r", carried_cr, 2);
    return 0;
}

/* An invalid lead byte after the last LF needs no completion read: the line is
 * reported at once, and nothing is published. */
static int case_invalid_tail(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "invalid_tail", "x\n\xF8", 3);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 13);
    assert(count_events(READ_CALL) == 1);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* The `index`th short line: its length varies, so lines straddle the blocks
 * at every offset, and every third one ends in CRLF. */
static size_t short_line(size_t index, char *line) {
    const size_t length = 1 + (index * 7) % 23;
    for (size_t position = 0; position < length; position++) line[position] = (char)('a' + (index + position) % 26);
    return length;
}

static int ends_in_crlf(size_t index) {
    return index % 3 == 0;
}

/* A file of short lines larger than three blocks: each call makes exactly one
 * read, of one block, and the lines come back in order. The delivered lines,
 * with one byte for each LF and each removed CR, add up to the file's size. */
static int case_blocks(const char *directory) {
    enum { LINE_COUNT = 30000 };
    size_t size = 0;
    char *bytes = malloc((size_t)LINE_COUNT * 25);
    assert(bytes != NULL);
    for (size_t index = 0; index < LINE_COUNT; index++) {
        size += short_line(index, bytes + size);
        if (ends_in_crlf(index)) bytes[size++] = '\r';
        bytes[size++] = '\n';
    }
    assert(size > 3 * (size_t)BLORP_FS_LINE_BLOCK);
    char path[PATH_BYTES];
    case_file(path, directory, "blocks", bytes, size);
    free(bytes);

    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    char carried[PATH_BYTES] = "";
    size_t delivered = 0;
    size_t next_index = 0;
    int calls = 0;
    for (;;) {
        assert(calls < CALL_LIMIT);
        const int reads_before = count_events(READ_CALL);
        lines_t *lines = NULL;
        assert(next(descriptor, carried, &lines) == 0);
        calls++;
        assert(count_events(READ_CALL) == reads_before + 1);
        assert(read_event(reads_before)->requested == (size_t)BLORP_FS_LINE_BLOCK);
        const int64_t length = lines->length;
        /* Every element but a trailing unfinished line is delivered. */
        const int64_t complete = length >= 2 ? length - 1 : length;
        for (int64_t index = 0; index < complete; index++) {
            char line[32];
            const size_t line_length = short_line(next_index, line);
            line[line_length] = '\0';
            expect_element(lines, index, line);
            delivered += line_length + 1 + (ends_in_crlf(next_index) ? 1 : 0);
            next_index++;
        }
        if (length >= 2) carry_last(lines, carried, sizeof carried);
        blorp_list_drop_0_s(lines);
        if (length < 2) break;
    }
    assert(next_index == LINE_COUNT);
    assert(delivered == size);
    assert(calls > 3);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* `count` copies of `fill`, then `tail`, into a fresh buffer whose length is
 * returned in `*length`. */
static char *filled(size_t count, char fill, const char *tail, size_t *length) {
    const size_t tail_length = strlen(tail);
    char *bytes = malloc(count + tail_length + 1);
    assert(bytes != NULL);
    memset(bytes, fill, count);
    memcpy(bytes + count, tail, tail_length + 1);
    *length = count + tail_length;
    return bytes;
}

/* Reads one batch from `path` with `carried` given, and checks that it holds a
 * first line of `count` copies of `fill` and then exactly `rest`. */
static void expect_long_first(int64_t descriptor, const char *carried, size_t count, char fill,
                              const struct batch *rest) {
    lines_t *lines = NULL;
    assert(next(descriptor, carried, &lines) == 0);
    assert(lines->length == rest->length + 1);
    const struct blorp_string *first = lines->values[0];
    assert(first->length == (int64_t)count);
    for (size_t position = 0; position < count; position++) assert(first->bytes[position] == fill);
    for (int64_t index = 0; index < rest->length; index++) expect_element(lines, index + 1, rest->lines[index]);
    blorp_list_drop_0_s(lines);
}

static void expect_end(int64_t descriptor) {
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 0);
    assert(lines->length == 0);
    blorp_list_drop_0_s(lines);
}

/* An LF as a block's last byte ends the call with that block; an LF as the
 * next block's first byte takes a second read in the same call. A CR as a
 * block's last byte stays on the unfinished line and is removed once the next
 * call reads the LF after it. */
static int case_block_edges(const char *directory) {
    const size_t block = (size_t)BLORP_FS_LINE_BLOCK;
    char path[PATH_BYTES];
    size_t length = 0;

    char *bytes = filled(block - 1, 'a', "\nb\n", &length);
    case_file(path, directory, "edge_last", bytes, length);
    free(bytes);
    int free_before = lowest_free_descriptor();
    begin();
    int64_t descriptor = open_existing(path);
    static const struct batch after_last[] = {{1, {""}}};
    expect_long_first(descriptor, "", block - 1, 'a', &after_last[0]);
    assert(count_events(READ_CALL) == 1);
    static const struct batch then_b[] = {{2, {"b", ""}}, {0, {0}}};
    expect_batches(descriptor, "", then_b, 2);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);

    bytes = filled(block, 'a', "\nb\n", &length);
    case_file(path, directory, "edge_first", bytes, length);
    free(bytes);
    free_before = lowest_free_descriptor();
    begin();
    descriptor = open_existing(path);
    static const struct batch after_first[] = {{2, {"b", ""}}};
    expect_long_first(descriptor, "", block, 'a', &after_first[0]);
    assert(count_events(READ_CALL) == 2);
    expect_end(descriptor);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);

    /* "x\n", then y's up to a CR at the block's last byte, then the LF. */
    bytes = filled(block - 3, 'y', "\r\nz\n", &length);
    char *straddle = malloc(length + 2);
    assert(straddle != NULL);
    memcpy(straddle, "x\n", 2);
    memcpy(straddle + 2, bytes, length);
    free(bytes);
    assert(straddle[block - 1] == '\r' && straddle[block] == '\n');
    case_file(path, directory, "edge_cr", straddle, length + 2);
    free(straddle);
    free_before = lowest_free_descriptor();
    begin();
    descriptor = open_existing(path);
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 0);
    assert(lines->length == 2);
    expect_element(lines, 0, "x");
    const struct blorp_string *unfinished = lines->values[1];
    assert(unfinished->length == (int64_t)(block - 2));
    assert(unfinished->bytes[block - 3] == '\r');
    struct blorp_string *carried = blorp_string_from_bytes(unfinished->bytes, unfinished->length);
    blorp_list_drop_0_s(lines);
    int64_t error = 0;
    assert(blorp_fs_next_lines(descriptor, carried, &lines, &error) == BLORP_FS_SUCCEEDED);
    blorp_string_release(carried);
    assert(lines->length == 3);
    assert(lines->values[0]->length == (int64_t)(block - 3));
    assert(memchr(lines->values[0]->bytes, '\r', block - 3) == NULL);
    expect_element(lines, 1, "z");
    expect_element(lines, 2, "");
    blorp_list_drop_0_s(lines);
    expect_end(descriptor);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* One 3 MiB line: the buffer doubles, so the reads stay at most the line's
 * block count plus two, and the line comes back whole. */
static int case_long_line(const char *directory) {
    const size_t line_length = (size_t)3 << 20;
    size_t length = 0;
    char *bytes = filled(line_length, 'x', "\n", &length);
    char path[PATH_BYTES];
    case_file(path, directory, "long_line", bytes, length);
    free(bytes);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    static const struct batch unfinished[] = {{1, {""}}};
    expect_long_first(descriptor, "", line_length, 'x', &unfinished[0]);
    expect_end(descriptor);
    assert(count_events(READ_CALL) <= (int)(line_length / (size_t)BLORP_FS_LINE_BLOCK) + 2);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* Expects InvalidUtf8 from one call on a file of `bytes`, with the first read
 * limited to `first_limit` bytes (0 for no limit), and `reads` reads in all. The
 * descriptor stays open, and the strict accounting shows the buffer freed. */
static void expect_invalid(const char *directory, const char *name, const char *bytes, size_t length,
                           size_t first_limit, int reads) {
    char path[PATH_BYTES];
    case_file(path, directory, name, bytes, length);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    if (first_limit > 0) limit_reads(&first_limit, 1);
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 13);
    assert(count_events(READ_CALL) == reads);
    assert(count_events(CLOSE_CALL) == 0);
    assert(is_open((int)descriptor));
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
}

/* "a\n", then a character of `width` bytes, then "\n". The first read stops
 * `split` bytes into the character; the character is finished by reads of the
 * missing bytes, each limited by `completion_limits`, and nothing more. */
static void expect_split_character(const char *directory, const char *character, size_t split,
                                   const size_t *completion_limits, int completion_reads) {
    const size_t width = strlen(character);
    char bytes[16];
    memcpy(bytes, "a\n", 2);
    memcpy(bytes + 2, character, width);
    bytes[2 + width] = '\n';
    char path[PATH_BYTES];
    case_file(path, directory, "split", bytes, width + 3);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    size_t limits[LIMIT_CAPACITY];
    limits[0] = 2 + split;
    for (int index = 0; index < completion_reads; index++) limits[index + 1] = completion_limits[index];
    limit_reads(limits, completion_reads + 1);
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 0);
    const struct batch first = {2, {"a", character}};
    expect_batch(lines, &first);
    blorp_list_drop_0_s(lines);
    /* The first read, then only completion reads, which ask for what is missing. */
    assert(count_events(READ_CALL) == 1 + completion_reads);
    size_t missing = width - split;
    for (int index = 0; index < completion_reads; index++) {
        const struct event *completion = read_event(index + 1);
        assert(completion->requested == missing);
        assert(completion->result > 0);
        missing -= (size_t)completion->result;
    }
    assert(missing == 0);
    const struct batch rest[] = {{2, {character, ""}}, {0, {0}}};
    expect_batches(descriptor, character, rest, 2);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
}

/* Every split of a two-, three- and four-byte character, each finished by one
 * read of exactly the missing bytes, and the four-byte one also a byte at a
 * time, as a FIFO may deliver it. End of file, or a byte that cannot continue
 * the character, before it is finished is InvalidUtf8. */
static int case_split_characters(const char *directory) {
    static const char *const characters[] = {"\xC3\xA9", "\xE2\x82\xAC", "\xF0\x9F\x98\x80"};
    static const size_t unlimited[] = {SIZE_MAX};
    for (size_t which = 0; which < sizeof characters / sizeof characters[0]; which++) {
        const size_t width = strlen(characters[which]);
        for (size_t split = 1; split < width; split++) {
            expect_split_character(directory, characters[which], split, unlimited, 1);
        }
    }
    static const size_t one_byte[] = {1, 1, 1};
    expect_split_character(directory, "\xF0\x9F\x98\x80", 1, one_byte, 3);
    expect_split_character(directory, "\xF0\x9F\x98\x80", 2, one_byte, 2);
    /* The completion read finds end of file. */
    expect_invalid(directory, "ends_in_lead", "a\n\xC3", 3, 0, 2);
    /* The completion read brings a byte that is no continuation byte. */
    expect_invalid(directory, "broken_sequence", "a\n\xC3" "b\n", 5, 3, 2);
    return 0;
}

/* One invalid line among many valid ones fails the batch, and so does a final
 * line that ends partway through a character. */
static int case_invalid_lines(const char *directory) {
    enum { LINE_COUNT = 200, INVALID_LINE = 117 };
    char bytes[LINE_COUNT * 8];
    size_t length = 0;
    for (int index = 0; index < LINE_COUNT; index++) {
        const int written = snprintf(bytes + length, sizeof bytes - length, index == INVALID_LINE ? "l%d\xFF\n" : "l%d\n", index);
        assert(written > 0);
        length += (size_t)written;
    }
    expect_invalid(directory, "invalid_among_valid", bytes, length, 0, 1);
    /* No LF at all: the final line is checked at end of file. */
    expect_invalid(directory, "only_lead", "\xC3", 1, 0, 2);
    return 0;
}

/* EINTR once each from open, fstat and read is retried, and the lines are
 * read as if nothing happened. */
static int case_interrupted(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "interrupted", "a\nb\n", 4);
    const int free_before = lowest_free_descriptor();
    begin();
    inject(OPEN_CALL, 0, 1, EINTR);
    inject(FSTAT_CALL, 0, 1, EINTR);
    inject(READ_CALL, 0, 1, EINTR);
    const int64_t descriptor = open_existing(path);
    assert(count_events(OPEN_CALL) == 2 && count_events(FSTAT_CALL) == 2);
    static const struct batch expected[] = {{3, {"a", "b", ""}}, {0, {0}}};
    expect_batches(descriptor, "", expected, 2);
    assert(count_events(READ_CALL) == 3);
    assert(read_event(0)->error == EINTR && read_event(1)->result == 4 && read_event(2)->result == 0);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* EINTR from close is returned, never retried: on Linux the descriptor is
 * already released, and on XNU a retry could close another one. */
static int case_close_interrupted(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "close_interrupted", "a\n", 2);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    inject(CLOSE_CALL, 0, 1, EINTR);
    assert(close_descriptor(descriptor) == -(int64_t)EINTR);
    assert(count_events(CLOSE_CALL) == 1);
    expect_clean(free_before);
    return 0;
}

/* EIO partway through a long line: nothing is published, the buffer is freed,
 * and the descriptor stays open for the caller to close. */
static int case_read_error(const char *directory) {
    size_t length = 0;
    char *bytes = filled((size_t)1 << 20, 'x', "\n", &length);
    char path[PATH_BYTES];
    case_file(path, directory, "read_error", bytes, length);
    free(bytes);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    inject(READ_CALL, 3, 1, EIO);
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == -(int64_t)EIO);
    assert(count_events(READ_CALL) == 4);
    assert(count_events(CLOSE_CALL) == 0);
    assert(is_open((int)descriptor));
    /* ReadError lacks NoSpace, so the OS's own number arrives. */
    inject(READ_CALL, 0, 1, ENOSPC);
    assert(next(descriptor, "", &lines) == -(int64_t)ENOSPC);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    return 0;
}

/* A directory is opened, refused and closed once; a missing path and a path
 * through a file open nothing; a NUL reaches no system call. */
static int case_open_failures(const char *directory) {
    char missing[PATH_BYTES], file[PATH_BYTES], inside_file[PATH_BYTES];
    join(missing, directory, "lines-missing");
    case_file(file, directory, "open_failure_file", "a\n", 2);
    assert(snprintf(inside_file, sizeof inside_file, "%s/child", file) > 0);
    int64_t descriptor = -1;

    const int free_before = lowest_free_descriptor();
    begin();
    assert(open_path(directory, &descriptor) == 5);
    assert(count_events(OPEN_CALL) == 1 && count_events(FSTAT_CALL) == 1 && count_events(CLOSE_CALL) == 1);
    expect_clean(free_before);

    begin();
    assert(open_path(missing, &descriptor) == 1);
    assert(open_path(inside_file, &descriptor) == 4);
    assert(count_events(FSTAT_CALL) == 0 && count_events(CLOSE_CALL) == 0);
    expect_clean(free_before);

    begin();
    char bytes[PATH_BYTES];
    const size_t prefix = strlen(file);
    memcpy(bytes, file, prefix);
    memcpy(bytes + prefix, "\0suffix", 7);
    assert(open_string(bytes_of(bytes, prefix + 7), &descriptor) == 12);
    assert(event_count == 0);
    return 0;
}

/* A file this process may not read is PermissionDenied. Not run as root. */
static int case_permission(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "permission", "a\n", 2);
    assert(chmod(path, 0200) == 0);
    const int free_before = lowest_free_descriptor();
    begin();
    int64_t descriptor = -1;
    assert(open_path(path, &descriptor) == 2);
    expect_clean(free_before);
    assert(chmod(path, 0600) == 0);
    return 0;
}

/* A descriptor outside int's range, or negative, is EBADF's code with no
 * system call, so the cast to int never truncates. */
static int case_descriptor_range(const char *directory) {
    (void)directory;
    static const int64_t refused[] = {-1, INT64_MIN, (int64_t)INT_MAX + 1, INT64_MAX};
    begin();
    for (size_t index = 0; index < sizeof refused / sizeof refused[0]; index++) {
        lines_t *lines = NULL;
        assert(next(refused[index], "", &lines) == -(int64_t)EBADF);
        assert(close_descriptor(refused[index]) == -(int64_t)EBADF);
    }
    assert(event_count == 0);
    return 0;
}

/* A FIFO made at `fifo` in `directory`, with no reader or writer. */
static void make_fifo(const char *directory, const char *name, char *fifo) {
    join(fifo, directory, name);
    (void)unlink(fifo);
    assert(mkfifo(fifo, 0600) == 0);
}

/* The process's ended pipe, made outside the log, as it is once a program has ended a FIFO, so that a case's own
 * descriptors are all the log holds. */
static void make_ended_pipe(void) {
    int failure = 0;
    assert(blorp_fs_ended_pipe(&failure) >= 0);
}

/* A FIFO's writer sends "ab" and waits until the reader has read it, so the
 * reader is then inside the call, waiting for the rest of its line. The
 * writer sends "c\nd" and closes. The first call returns the whole line with
 * no read after the LF, and the second finds end of file. */
static int case_fifo(const char *directory) {
    char fifo[PATH_BYTES];
    make_fifo(directory, "lines.fifo", fifo);
    int go_pipe[2];
    assert(pipe(go_pipe) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        /* Without its copy of the write end, a parent's death is the go
         * pipe's end of file. The alarm ends an open that no reader will
         * ever meet. */
        alarm(ALARM_SECONDS);
        (void)close(go_pipe[1]);
        const int writer = open(fifo, O_WRONLY);
        if (writer < 0) _exit(1);
        if (write(writer, "ab", 2) != 2) _exit(1);
        char go;
        ssize_t received;
        do {
            received = read(go_pipe[0], &go, 1);
        } while (received < 0 && errno == EINTR);
        if (received != 1) _exit(1);
        if (write(writer, "c\nd", 3) != 3) _exit(1);
        (void)close(writer);
        _exit(0);
    }
    assert(close(go_pipe[0]) == 0);
    make_ended_pipe();
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(fifo);
    signal_after_read = go_pipe[1];
    lines_t *lines = NULL;
    assert(next(descriptor, "", &lines) == 0);
    static const struct batch first = {2, {"abc", "d"}};
    expect_batch(lines, &first);
    blorp_list_drop_0_s(lines);
    assert(count_events(READ_CALL) == 2);
    assert(read_event(0)->result == 2 && read_event(1)->result == 3);
    static const struct batch last[] = {{1, {"d"}}};
    expect_batches(descriptor, "d", last, 1);
    assert(count_events(READ_CALL) == 3 && read_event(2)->result == 0);
    assert(count_events(WAIT_CALL) == 3);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    assert(close(go_pipe[1]) == 0);
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return 0;
}


/* ---- streams: a FIFO waits for readiness, a cancel ends a read as its end does, and a FIFO's end is final ---- */

typedef struct blorp_l_0_b bytes_t;
enum { LATE_MS = 300, OPEN_MS = 100, HIGH_DESCRIPTOR = 1500 };

/* A FIFO at `fifo`, in `directory`, with its reader opened as the natives open it and a writer in this process, so that
 * no case blocks. */
static int fifo_pair(const char *directory, const char *name, char *fifo, int *writer) {
    join(fifo, directory, name);
    (void)unlink(fifo);
    assert(mkfifo(fifo, 0600) == 0);
    const int reader = open(fifo, O_RDONLY | O_NONBLOCK);
    *writer = open(fifo, O_WRONLY | O_NONBLOCK);
    assert(reader >= 0 && *writer >= 0);
    return reader;
}

/* A child that waits `delay_ms`, opens the FIFO to write, blocking until a reader has it, writes `text` and closes. */
static pid_t late_writer(const char *fifo, int delay_ms, const char *text) {
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        alarm(ALARM_SECONDS);
        poll(NULL, 0, delay_ms);
        const int writer = open(fifo, O_WRONLY);
        _exit(writer >= 0 && write(writer, text, strlen(text)) == (ssize_t)strlen(text) ? 0 : 1);
    }
    return child;
}

static void expect_child_exit(pid_t child) {
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

/* The source blorp_fs_open_reading gives `path`, whose descriptor it then closes. */
static enum blorp_fs_source source_of(const char *path) {
    struct blorp_string *name = string_of(path);
    int descriptor = -1;
    enum blorp_fs_source source = BLORP_FS_SOURCE_ENDED;
    assert(blorp_fs_open_reading(name, &descriptor, &source) == 0 && close(descriptor) == 0);
    blorp_string_release(name);
    return source;
}

static void expect_text(const char *path, const char *expected) {
    struct blorp_string *name = string_of(path), *text = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_text(name, &text, &error) == BLORP_FS_SUCCEEDED);
    assert(text->length == (int64_t)strlen(expected) && memcmp(text->bytes, expected, strlen(expected)) == 0);
    blorp_string_release(text);
    blorp_string_release(name);
}

/* One read_chunk reading phase, which must give exactly `expected`, empty at the end. */
static void expect_chunk(int descriptor, enum blorp_fs_source source, int cancel, const char *expected) {
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk_reading(descriptor, source, cancel, &bytes, &error) == BLORP_FS_SUCCEEDED);
    assert(bytes->length == (int64_t)strlen(expected) && memcmp(bytes->values, expected, strlen(expected)) == 0);
    blorp_list_drop_0_b(bytes);
}

/* Writes one byte to the descriptor `argument` points to once the FIFO `watched` holds no unread byte. */
static int watched = -1;
static void *write_once_taken(void *argument) {
    for (int unread = 1; unread > 0; sched_yield()) assert(ioctl(watched, FIONREAD, &unread) == 0);
    assert(write(*(const int *)argument, "", 1) == 1);
    return NULL;
}

/* Writes one byte to the descriptor `argument` points to after LATE_MS. */
static void *write_late(void *argument) {
    poll(NULL, 0, LATE_MS);
    assert(write(*(const int *)argument, "h", 1) == 1);
    return NULL;
}

/* A FIFO opened with no writer returns at once, as a FIFO; a regular file is a file, and /dev/null a stream. */
static int case_fifo_open_returns(const char *directory) {
    char fifo[PATH_BYTES], file[PATH_BYTES];
    make_fifo(directory, "no_writer.fifo", fifo);
    case_file(file, directory, "classified", "a", 1);
    alarm(ALARM_SECONDS);
    struct timespec before, after;
    assert(clock_gettime(CLOCK_MONOTONIC, &before) == 0);
    assert(source_of(fifo) == BLORP_FS_SOURCE_FIFO);
    assert(clock_gettime(CLOCK_MONOTONIC, &after) == 0);
    assert((after.tv_sec - before.tv_sec) * 1000 + (after.tv_nsec - before.tv_nsec) / 1000000 < OPEN_MS);
    assert(source_of(file) == BLORP_FS_SOURCE_FILE && source_of("/dev/null") == BLORP_FS_SOURCE_STREAM);
    return 0;
}

/* read_text of a FIFO whose writer comes LATE_MS later waits for it, and gets its text, not the false end. */
static int case_fifo_waits_for_writer(const char *directory) {
    char fifo[PATH_BYTES];
    make_fifo(directory, "late.fifo", fifo);
    alarm(ALARM_SECONDS);
    const pid_t writer = late_writer(fifo, LATE_MS, "late");
    expect_text(fifo, "late");
    expect_child_exit(writer);
    return 0;
}

/* A writer that opens and closes without writing gives "", as before. */
static int case_fifo_empty_writer(const char *directory) {
    char fifo[PATH_BYTES];
    make_fifo(directory, "empty.fifo", fifo);
    alarm(ALARM_SECONDS);
    const pid_t writer = late_writer(fifo, 0, "");
    expect_text(fifo, "");
    expect_child_exit(writer);
    return 0;
}

/* A writer that writes and closes between the two phases, the open and the read, still gives its text. */
static int case_fifo_writer_gone_before_read(const char *directory) {
    char fifo[PATH_BYTES];
    make_fifo(directory, "gone.fifo", fifo);
    alarm(ALARM_SECONDS);
    struct blorp_string *name = string_of(fifo);
    int descriptor = -1;
    enum blorp_fs_source source = BLORP_FS_SOURCE_FILE;
    assert(blorp_fs_open_reading(name, &descriptor, &source) == 0 && source == BLORP_FS_SOURCE_FIFO);
    blorp_string_release(name);
    expect_child_exit(late_writer(fifo, 0, "gone"));
    char *contents = NULL;
    size_t length = 0;
    uint8_t cancelled = 1;
    assert(blorp_fs_read_descriptor(descriptor, source, -1, &contents, &length, &cancelled) == 0);
    assert(length == 4 && memcmp(contents, "gone", 4) == 0 && cancelled == 0);
    blorp_memory_release(contents);
    assert(close(descriptor) == 0);
    return 0;
}

/* A cancel ends each reading phase as the end does, on a FIFO whose writer stays open, and keeps what was read:
 * read_text's and read_bytes', which they share, next_lines' and read_chunk's. A cancel never makes the end final. */
static int case_stream_cancel(const char *directory) {
    char fifo[PATH_BYTES];
    int writer, cancel[2];
    watched = fifo_pair(directory, "cancel.fifo", fifo, &writer);
    assert(pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    pthread_t canceller;
    assert(write(writer, "par", 3) == 3);
    assert(pthread_create(&canceller, NULL, write_once_taken, &cancel[1]) == 0);
    char *contents = NULL;
    size_t length = 0;
    uint8_t cancelled = 0;
    assert(blorp_fs_read_descriptor(watched, BLORP_FS_SOURCE_FIFO, cancel[0], &contents, &length, &cancelled) == 0);
    assert(pthread_join(canceller, NULL) == 0 && length == 3 && memcmp(contents, "par", 3) == 0 && cancelled == 1);
    blorp_memory_release(contents);
    /* The cancel stays readable, so read_chunk's phase ends at once. */
    expect_chunk(watched, BLORP_FS_SOURCE_FIFO, cancel[0], "");
    char byte;
    assert(read(cancel[0], &byte, 1) == 1);
    /* next_lines' bytes come back as its final line. */
    assert(write(writer, "tial", 4) == 4);
    assert(pthread_create(&canceller, NULL, write_once_taken, &cancel[1]) == 0);
    struct blorp_string *carried = string_of("");
    lines_t *lines = NULL;
    int64_t error = 0;
    assert(blorp_fs_next_lines_reading(watched, BLORP_FS_SOURCE_FIFO, cancel[0], carried, &lines, &error) == BLORP_FS_SUCCEEDED);
    assert(pthread_join(canceller, NULL) == 0);
    static const struct batch final = {1, {"tial"}};
    expect_batch(lines, &final);
    blorp_list_drop_0_s(lines);
    blorp_string_release(carried);
    /* The FIFO is still the reader's: what the writer sends next is read. */
    assert(write(writer, "more\n", 5) == 5);
    assert(next(watched, "", &lines) == 0);
    static const struct batch more = {2, {"more", ""}};
    expect_batch(lines, &more);
    blorp_list_drop_0_s(lines);
    assert(close(writer) == 0 && close(watched) == 0);
    return 0;
}

/* An injected EAGAIN after a ready wait waits again, as after another reader drained the FIFO; after a wait that
 * failed, and so is unknown, it is reported. */
static int case_eagain_after_ready(const char *directory) {
    char fifo[PATH_BYTES];
    int writer;
    const int reader = fifo_pair(directory, "eagain.fifo", fifo, &writer);
    assert(write(writer, "xy", 2) == 2);
    alarm(ALARM_SECONDS);
    begin();
    inject(READ_CALL, 0, 1, EAGAIN);
    expect_chunk(reader, BLORP_FS_SOURCE_FIFO, -1, "xy");
    assert(count_events(WAIT_CALL) == 2 && count_events(READ_CALL) == 2);
    assert(write(writer, "z", 1) == 1);
    inject(WAIT_CALL, 0, 1, EINVAL);
    inject(READ_CALL, 0, 1, EAGAIN);
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk_reading(reader, BLORP_FS_SOURCE_FIFO, -1, &bytes, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EAGAIN && bytes == NULL);
    assert(close(writer) == 0 && close(reader) == 0);
    return 0;
}

/* A regular file's reads never wait: read_text, read_bytes, next_lines and read_chunk make no wait, and a FIFO's
 * read makes one. */
static int case_regular_files_never_wait(const char *directory) {
    char path[PATH_BYTES], fifo[PATH_BYTES];
    case_file(path, directory, "never_wait", "a\n", 2);
    begin();
    expect_text(path, "a\n");
    struct blorp_string *name = string_of(path);
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_bytes(name, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 2);
    blorp_list_drop_0_b(bytes);
    blorp_string_release(name);
    const int64_t descriptor = open_existing(path);
    static const struct batch lines[] = {{2, {"a", ""}}, {0, {0}}};
    expect_batches(descriptor, "", lines, 2);
    assert(blorp_fs_read_chunk(descriptor, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    assert(close_descriptor(descriptor) == 0);
    assert(count_events(WAIT_CALL) == 0);
    int writer;
    const int reader = fifo_pair(directory, "one_wait.fifo", fifo, &writer);
    assert(write(writer, "x", 1) == 1);
    expect_chunk(reader, BLORP_FS_SOURCE_FIFO, -1, "x");
    assert(count_events(WAIT_CALL) == 1);
    assert(close(writer) == 0 && close(reader) == 0);
    return 0;
}

/* A FIFO reader's end is final: every later read returns the end at once, with no wait and no read, on both
 * platforms, and the reader has let go of the FIFO, so a second writer's non-blocking open finds no reader. */
static int case_fifo_end_is_final(const char *directory) {
    char fifo[PATH_BYTES];
    int writer;
    const int reader = fifo_pair(directory, "final.fifo", fifo, &writer);
    assert(write(writer, "a\n", 2) == 2 && close(writer) == 0);
    alarm(ALARM_SECONDS);
    static const struct batch first[] = {{2, {"a", ""}}, {0, {0}}};
    expect_batches(reader, "", first, 2);
    begin();
    static const struct batch ended[] = {{0, {0}}};
    expect_batches(reader, "", ended, 1);
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk(reader, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    assert(count_events(WAIT_CALL) == 0 && count_events(READ_CALL) == 0);
    assert(open(fifo, O_WRONLY | O_NONBLOCK) == -1 && errno == ENXIO);
    assert(close(reader) == 0);
    return 0;
}

/* Whether a child that execs a shell finds `descriptor` open on the file `witness` names, which it inherits: the same
 * file, so an emulator's own descriptor of that number does not count. */
static int inherited(int descriptor, int witness) {
    char script[64];
    assert(snprintf(script, sizeof script, "[ /dev/fd/%d -ef /dev/fd/%d ]", descriptor, witness) > 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        const int quiet = open("/dev/null", O_WRONLY);
        if (quiet < 0 || dup2(quiet, STDERR_FILENO) < 0) _exit(126);
        execl("/bin/sh", "sh", "-c", script, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
    return WEXITSTATUS(status) == 0;
}

/* After a FIFO's end the reader's descriptor, now the ended pipe, is close-on-exec, and a child does not inherit it;
 * a dup of it, which is not close-on-exec, is inherited. */
static int case_swap_is_close_on_exec(const char *directory) {
    char fifo[PATH_BYTES];
    int writer;
    const int reader = fifo_pair(directory, "cloexec.fifo", fifo, &writer);
    assert(close(writer) == 0);
    alarm(ALARM_SECONDS);
    expect_chunk(reader, BLORP_FS_SOURCE_FIFO, -1, "");
    assert((fcntl(reader, F_GETFD) & FD_CLOEXEC) != 0);
    const int control = dup(reader);
    assert(control >= 0 && inherited(control, control) && !inherited(reader, control));
    assert(close(control) == 0 && close(reader) == 0);
    return 0;
}

/* A reader's descriptor above FD_SETSIZE, which macOS's wait sizes its set for: a read waits until a writer's byte
 * comes, and a later one until its cancel. */
static int case_high_read_descriptor(const char *directory) {
    struct rlimit limit;
    assert(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur <= HIGH_DESCRIPTOR) {
        limit.rlim_cur = HIGH_DESCRIPTOR + 1;
        assert(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    char fifo[PATH_BYTES];
    int writer, cancel[2];
    const int reader = fifo_pair(directory, "high.fifo", fifo, &writer);
    assert(dup2(reader, HIGH_DESCRIPTOR) == HIGH_DESCRIPTOR && close(reader) == 0 && pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    pthread_t late;
    assert(pthread_create(&late, NULL, write_late, &writer) == 0);
    expect_chunk(HIGH_DESCRIPTOR, BLORP_FS_SOURCE_FIFO, cancel[0], "h");
    assert(pthread_join(late, NULL) == 0 && pthread_create(&late, NULL, write_late, &cancel[1]) == 0);
    expect_chunk(HIGH_DESCRIPTOR, BLORP_FS_SOURCE_FIFO, cancel[0], "");
    assert(pthread_join(late, NULL) == 0);
    assert(close(writer) == 0 && close(HIGH_DESCRIPTOR) == 0);
    return 0;
}

/* Readers on several threads reach their FIFOs' ends together: the process makes one ended pipe, once, and every
 * reader then holds it. */
enum { ENDING_READERS = 4 };
static atomic_int ending;
static void *end_together(void *argument) {
    atomic_fetch_add(&ending, 1);
    while (atomic_load(&ending) < ENDING_READERS) sched_yield();
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk(*(const int *)argument, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    return NULL;
}
static int case_ended_pipe_once(const char *directory) {
    char fifo[PATH_BYTES], name[32];
    int readers[ENDING_READERS], writer;
    pthread_t threads[ENDING_READERS];
    alarm(ALARM_SECONDS);
    for (int index = 0; index < ENDING_READERS; index++) {
        assert(snprintf(name, sizeof name, "ending-%d.fifo", index) > 0);
        readers[index] = fifo_pair(directory, name, fifo, &writer);
        assert(close(writer) == 0 && pthread_create(&threads[index], NULL, end_together, &readers[index]) == 0);
    }
    for (int index = 0; index < ENDING_READERS; index++) {
        assert(pthread_join(threads[index], NULL) == 0);
        struct stat status;
        assert(fstat(readers[index], &status) == 0 && status.st_ino == blorp_fs_ended.inode);
        assert(status.st_dev == blorp_fs_ended.device && close(readers[index]) == 0);
    }
    return 0;
}

/* A failure to make the ended pipe fails that FIFO's end alone, as OtherOs with its errno, and keeps nothing: the
 * next FIFO's end makes the pipe, swaps and is final. */
static int case_ended_pipe_retries(const char *directory) {
    char fifo[PATH_BYTES];
    int writer;
    const int first = fifo_pair(directory, "retry_first.fifo", fifo, &writer);
    assert(close(writer) == 0);
    const int second = fifo_pair(directory, "retry_second.fifo", fifo, &writer);
    assert(close(writer) == 0);
    alarm(ALARM_SECONDS);
    inject(PIPE_CALL, 0, 1, EMFILE);
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk(first, &bytes, &error) == BLORP_FS_FAILED && error == -(int64_t)EMFILE && bytes == NULL);
    expect_chunk(second, BLORP_FS_SOURCE_FIFO, -1, "");
    begin();
    assert(blorp_fs_read_chunk(second, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    assert(count_events(WAIT_CALL) == 0 && count_events(READ_CALL) == 0);
    assert(close(first) == 0 && close(second) == 0);
    return 0;
}

/* A regular file's end is not final: bytes appended after a reader's end are read, by both readers. */
static int case_file_appended_after_end(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "appended", "a\n", 2);
    const int64_t descriptor = open_existing(path);
    static const struct batch first[] = {{2, {"a", ""}}, {0, {0}}};
    expect_batches(descriptor, "", first, 2);
    FILE *stream = fopen(path, "ab");
    assert(stream != NULL && fputs("b\n", stream) >= 0 && fflush(stream) == 0);
    static const struct batch second[] = {{2, {"b", ""}}, {0, {0}}};
    expect_batches(descriptor, "", second, 2);
    assert(fputs("c", stream) >= 0 && fclose(stream) == 0);
    bytes_t *bytes = NULL;
    int64_t error = 0;
    assert(blorp_fs_read_chunk(descriptor, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 1);
    blorp_list_drop_0_b(bytes);
    assert(close_descriptor(descriptor) == 0);
    return 0;
}

/* The reviewed chunk contract is 64 KiB, independent of its runtime constant. */
enum { CHUNK_BYTES = 65536 };

/* Byte chunks use the same recording read wrappers, with no text decoder. */
static int case_chunks(const char *directory) {
    char path[PATH_BYTES];
    const size_t length = (size_t)CHUNK_BYTES * 2 + 1;
    unsigned char *payload = malloc(length);
    assert(payload != NULL);
    for (size_t index = 0; index < length; index++) payload[index] = (unsigned char)index;
    case_file(path, directory, "chunks", (const char *)payload, length);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    const size_t limits[] = {3};
    limit_reads(limits, 1);
    inject(READ_CALL, 0, 1, EINTR);
    size_t used = 0;
    for (int chunk = 0; chunk < 5; chunk++) {
        struct blorp_l_0_b *bytes = NULL;
        int64_t error = 0;
        assert(blorp_fs_read_chunk(descriptor, &bytes, &error) == BLORP_FS_SUCCEEDED && error == 0);
        const size_t expected = chunk == 0 ? 3 : chunk == 1 ? CHUNK_BYTES : chunk == 2 ? CHUNK_BYTES - 2 : 0;
        assert(bytes->length == (int64_t)expected);
        assert(memcmp(bytes->values, payload + used, expected) == 0);
        used += expected;
        blorp_list_drop_0_b(bytes);
        assert(count_events(READ_CALL) == chunk + 2);
    }
    assert(used == length);
    for (int index = 0; index < count_events(READ_CALL); index++) assert(read_event(index)->requested <= CHUNK_BYTES);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    free(payload);
    return 0;
}

static int case_chunk_sizes(const char *directory) {
    char path[PATH_BYTES];
    const size_t sizes[] = {0, 1, CHUNK_BYTES, CHUNK_BYTES + 1};
    char *payload = malloc(CHUNK_BYTES + 1);
    assert(payload != NULL);
    memset(payload, 0xff, CHUNK_BYTES + 1);
    const int free_before = lowest_free_descriptor();
    for (size_t index = 0; index < sizeof sizes / sizeof sizes[0]; index++) {
        case_file(path, directory, "chunk_sizes", payload, sizes[index]);
        begin();
        const int64_t descriptor = open_existing(path);
        size_t used = 0;
        int reads = 0;
        for (;;) {
            struct blorp_l_0_b *bytes = NULL;
            int64_t error = 0;
            assert(blorp_fs_read_chunk(descriptor, &bytes, &error) == BLORP_FS_SUCCEEDED && error == 0);
            reads++;
            assert(reads <= 3);
            const size_t length = (size_t)bytes->length;
            assert(length <= CHUNK_BYTES && used + length <= sizes[index]);
            assert(memcmp(bytes->values, payload + used, length) == 0);
            used += length;
            blorp_list_drop_0_b(bytes);
            if (length == 0) break;
        }
        assert(used == sizes[index]);
        assert(reads == (int)((sizes[index] + CHUNK_BYTES - 1) / CHUNK_BYTES) + 1);
        assert(close_descriptor(descriptor) == 0);
        expect_clean(free_before);
    }
    free(payload);
    return 0;
}

static int case_chunk_failures(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "chunk_failures", "data", 4);
    const int free_before = lowest_free_descriptor();
    begin();
    const int64_t descriptor = open_existing(path);
    struct blorp_l_0_b *bytes = NULL;
    int64_t error = 0;
    inject(READ_CALL, 0, 1, EIO);
    assert(blorp_fs_read_chunk(descriptor, &bytes, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EIO && bytes == NULL);
    assert(count_events(CLOSE_CALL) == 0);
    assert(close_descriptor(descriptor) == 0);
    expect_clean(free_before);
    begin();
    static const int64_t invalid[] = {-1, (int64_t)INT_MAX + 1};
    for (size_t index = 0; index < sizeof invalid / sizeof invalid[0]; index++) {
        error = 0;
        assert(blorp_fs_read_chunk(invalid[index], &bytes, &error) == BLORP_FS_FAILED);
        assert(error == -(int64_t)EBADF && bytes == NULL);
    }
    assert(count_events(READ_CALL) == 0);
    expect_clean(free_before);
    return 0;
}

/* ---- a cancel ends a read at the cut: an incomplete UTF-8 character there is dropped, never InvalidUtf8 ---- */

/* read_text's text from a copy of `bytes`, as read_text and its job body make it. On success the caller releases it. */
static int64_t text_from(const char *bytes, size_t length, uint8_t cancelled, struct blorp_string **text) {
    char *contents = blorp_memory_allocate(length);
    assert(contents != NULL);
    memcpy(contents, bytes, length);
    int64_t error = 0;
    *text = NULL;
    const uint8_t succeeded = blorp_fs_text_from_contents(contents, length, cancelled, text, &error);
    return outcome(succeeded, error);
}

static void expect_cut_text(const char *bytes, size_t length, const char *expected) {
    struct blorp_string *text;
    assert(text_from(bytes, length, 1, &text) == 0);
    assert(text->length == (int64_t)strlen(expected) && memcmp(text->bytes, expected, strlen(expected)) == 0);
    blorp_string_release(text);
}

/* The reproduction: "a" and the first byte of a two-byte character wait in a FIFO whose writer stays open, a cancel
 * ends the read, and the text is "a". */
static int case_cut_text(const char *directory) {
    char fifo[PATH_BYTES];
    int writer, cancel[2];
    watched = fifo_pair(directory, "cut_text.fifo", fifo, &writer);
    assert(pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    assert(write(writer, "a\xC3", 2) == 2);
    pthread_t canceller;
    assert(pthread_create(&canceller, NULL, write_once_taken, &cancel[1]) == 0);
    char *contents = NULL;
    size_t length = 0;
    uint8_t cancelled = 0;
    assert(blorp_fs_read_descriptor(watched, BLORP_FS_SOURCE_FIFO, cancel[0], &contents, &length, &cancelled) == 0);
    assert(pthread_join(canceller, NULL) == 0 && cancelled == 1 && length == 2);
    struct blorp_string *text = NULL;
    int64_t error = 0;
    assert(blorp_fs_text_from_contents(contents, length, cancelled, &text, &error) == BLORP_FS_SUCCEEDED);
    assert(text->length == 1 && text->bytes[0] == 'a');
    blorp_string_release(text);
    return 0;
}

/* A cut just after a whole character keeps it, however many bytes it has; the cut drops only what is incomplete. */
static int case_cut_keeps_whole_characters(void) {
    expect_cut_text("a\xC3\xA9", 3, "a\xC3\xA9");
    expect_cut_text("a\xE2\x82\xAC", 4, "a\xE2\x82\xAC");
    expect_cut_text("a\xF0\x9F\x98\x80", 5, "a\xF0\x9F\x98\x80");
    expect_cut_text("a\xF0\x9F\x98", 4, "a");
    expect_cut_text("\xE2", 1, "");
    expect_cut_text("a\xE0\xA0", 3, "a");
    expect_cut_text("a\xED\x9F", 3, "a");
    expect_cut_text("a\xF4\x8F\xBF", 4, "a");
    return 0;
}

/* Only a cut drops bytes: a real end of file mid-character is InvalidUtf8, and so is a byte that can start no sequence,
 * cut or not. */
static int case_end_keeps_errors(void) {
    struct blorp_string *text;
    assert(text_from("a\xC3", 2, 0, &text) == BLORP_FS_INVALID_UTF8);
    assert(text_from("a\xFF", 2, 1, &text) == BLORP_FS_INVALID_UTF8);
    assert(text_from("a\xC3\xFF", 3, 1, &text) == BLORP_FS_INVALID_UTF8);
    /* A prefix that no continuation could make valid is an error, not a cut. */
    assert(text_from("a\xED\xA0", 3, 1, &text) == BLORP_FS_INVALID_UTF8);
    assert(text_from("a\xE0\x80", 3, 1, &text) == BLORP_FS_INVALID_UTF8);
    assert(text_from("a\xF0\x80", 3, 1, &text) == BLORP_FS_INVALID_UTF8 && text_from("a\xF4\x90", 3, 1, &text) == BLORP_FS_INVALID_UTF8);
    return 0;
}

/* One next_lines reading phase on `watched`, after `bytes` are written to `writer`, ended by a cancel once they are
 * read. The cancel is drained, as the pool does, so that it is ready for the next. */
static lines_t *next_lines_cut(int writer, int cancel[2], const char *bytes) {
    assert(write(writer, bytes, strlen(bytes)) == (ssize_t)strlen(bytes));
    pthread_t canceller;
    assert(pthread_create(&canceller, NULL, write_once_taken, &cancel[1]) == 0);
    struct blorp_string *carried = string_of("");
    lines_t *lines = NULL;
    int64_t error = 0;
    assert(blorp_fs_next_lines_reading(watched, BLORP_FS_SOURCE_FIFO, cancel[0], carried, &lines, &error) == BLORP_FS_SUCCEEDED);
    assert(pthread_join(canceller, NULL) == 0);
    blorp_string_release(carried);
    char byte;
    assert(read(cancel[0], &byte, 1) == 1);
    return lines;
}

/* A cut in the block read ends the call as end of file does, without the incomplete character: the lines so far, the
 * last of them final. A whole character before the cut stays. */
static int case_cut_lines_in_block_read(const char *directory) {
    char fifo[PATH_BYTES];
    int writer, cancel[2];
    watched = fifo_pair(directory, "cut_block.fifo", fifo, &writer);
    assert(pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    lines_t *lines = next_lines_cut(writer, cancel, "a\xC3");
    static const struct batch dropped = {1, {"a"}};
    expect_batch(lines, &dropped);
    blorp_list_drop_0_s(lines);
    lines = next_lines_cut(writer, cancel, "b\xC3\xA9");
    static const struct batch whole = {1, {"b\xC3\xA9"}};
    expect_batch(lines, &whole);
    blorp_list_drop_0_s(lines);
    return 0;
}

/* A cut while the call completes the unfinished line's last character, whose first bytes an LF-bearing read brought,
 * ends it the same way, where it was InvalidUtf8. */
static int case_cut_lines_completing_a_character(const char *directory) {
    char fifo[PATH_BYTES];
    int writer, cancel[2];
    watched = fifo_pair(directory, "cut_completing.fifo", fifo, &writer);
    assert(pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    lines_t *lines = next_lines_cut(writer, cancel, "x\ny\xE2\x82");
    static const struct batch dropped = {2, {"x", "y"}};
    expect_batch(lines, &dropped);
    blorp_list_drop_0_s(lines);
    return 0;
}

/* ---- the file reads as blocking jobs: each body classifies, and only a file's read keeps its place under the cap ---- */

enum body { TEXT_BODY, BYTES_BODY, LINES_BODY, CHUNK_BODY };
static const enum body BODIES[] = {TEXT_BODY, BYTES_BODY, LINES_BODY, CHUNK_BODY};

/* A job that wraps one body as landing 5's generated job will: the pool's job first, then the call's arguments, then
 * its results. */
struct read_job {
    struct blorp_blocking_job job;
    enum body body;
    struct blorp_string *argument; /* a whole-path read's path, or the line next_lines carries */
    int64_t descriptor;            /* a reader's */
    struct blorp_string *text;
    bytes_t *bytes;
    lines_t *lines;
    int64_t error;
    uint8_t succeeded;
};
static struct read_job subject;

static void run_read(struct blorp_blocking_job *job, int cancel) {
    struct read_job *const call = (struct read_job *)job;
    switch (call->body) {
    case TEXT_BODY:
        call->succeeded = blorp_fs_read_text_body(call->argument, &call->text, &call->error, job, cancel);
        break;
    case BYTES_BODY:
        call->succeeded = blorp_fs_read_bytes_body(call->argument, &call->bytes, &call->error, job, cancel);
        break;
    case LINES_BODY:
        call->succeeded = blorp_fs_next_lines_body(call->descriptor, call->argument, &call->lines, &call->error, job, cancel);
        break;
    case CHUNK_BODY:
        call->succeeded = blorp_fs_read_chunk_body(call->descriptor, &call->bytes, &call->error, job, cancel);
        break;
    }
}

/* The whole-path reads take `path`, and the readers `descriptor`; next_lines carries no line. The caller releases
 * `subject.argument`. */
static void start_read(enum body body, const char *path, int64_t descriptor) {
    subject = (struct read_job){.job = {.run = run_read, .kind = BLORP_JOB_FILE_READ},
                                .body = body,
                                .argument = string_of(body == LINES_BODY ? "" : path),
                                .descriptor = descriptor};
}

static void read_on_fiber(struct task *task) {
    run_job(task->fiber, &subject.job);
}

/* Runs `subject` on a fiber through the pool, with `controller`, if any, on a thread beside it. */
static void run_through_pool(void *(*controller)(void *)) {
    blorp_blocking_start();
    use_carriers(1);
    spawn(0, read_on_fiber);
    pthread_t thread;
    if (controller != NULL) assert(pthread_create(&thread, NULL, controller, NULL) == 0);
    run_carriers();
    if (controller != NULL) assert(pthread_join(thread, NULL) == 0);
}

/* How many helpers hold a place under the cap, read under the pool's lock. */
static int places_held(void) {
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    const int held = blorp_blocking_pool.bounded;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return held;
}

static void expect_holding_one_place(void) {
    assert(places_held() == 1);
}

/* The subject's result is exactly `expected`, as every body gives it: the text, the bytes, the one final line, or
 * nothing, which is the end. */
static void expect_read(const char *expected) {
    const size_t length = strlen(expected);
    assert(subject.succeeded == BLORP_FS_SUCCEEDED);
    switch (subject.body) {
    case TEXT_BODY:
        assert(subject.text->length == (int64_t)length && memcmp(subject.text->bytes, expected, length) == 0);
        blorp_string_release(subject.text);
        break;
    case BYTES_BODY:
    case CHUNK_BODY:
        assert(subject.bytes->length == (int64_t)length && memcmp(subject.bytes->values, expected, length) == 0);
        blorp_list_drop_0_b(subject.bytes);
        break;
    case LINES_BODY:
        assert(subject.lines->length == (length == 0 ? 0 : 1));
        if (length > 0) expect_element(subject.lines, 0, expected);
        blorp_list_drop_0_s(subject.lines);
        break;
    }
}

/* A regular file's read keeps its place under the cap from its classification to its end, and never waits or leaves. */
static int case_job_file_stays_bounded(const char *directory) {
    char path[PATH_BYTES];
    case_file(path, directory, "job_file", "file", 4);
    alarm(ALARM_SECONDS);
    for (size_t index = 0; index < sizeof BODIES / sizeof BODIES[0]; index++) {
        begin();
        start_read(BODIES[index], path, open_existing(path));
        on_classify = expect_holding_one_place;
        run_through_pool(NULL);
        on_classify = NULL;
        assert(subject.job.kind == BLORP_JOB_FILE_READ && places_held() == 0 && count_events(WAIT_CALL) == 0);
        expect_read("file");
        blorp_string_release(subject.argument);
        assert(close_descriptor(subject.descriptor) == 0);
    }
    return 0;
}

/* Ends the subject's wait on `watched` once its body has read what the writer sent, which it does after it has left
 * the cap, so that the wait is the cancellable one. */
static void *cancel_uncapped_read(void *unused) {
    (void)unused;
    for (int unread = 1; unread > 0; sched_yield()) assert(ioctl(watched, FIONREAD, &unread) == 0);
    assert(places_held() == 0);
    assert(blorp_blocking_cancel(&subject.job) == BLORP_CANCEL_SIGNALLED);
    return NULL;
}

/* A FIFO's read leaves the cap before its first wait, and a cancel in that wait ends it with what was read. A chunk
 * returns what it read at once, and has left the cap all the same. */
static int case_job_stream_leaves_the_cap(const char *directory) {
    alarm(ALARM_SECONDS);
    for (size_t index = 0; index < sizeof BODIES / sizeof BODIES[0]; index++) {
        char fifo[PATH_BYTES], name[PATH_BYTES];
        int writer;
        assert(snprintf(name, sizeof name, "job_stream_%d.fifo", (int)index) > 0);
        watched = fifo_pair(directory, name, fifo, &writer);
        assert(write(writer, "par", 3) == 3);
        start_read(BODIES[index], fifo, watched);
        run_through_pool(BODIES[index] == CHUNK_BODY ? NULL : cancel_uncapped_read);
        assert(subject.job.kind == BLORP_JOB_CANCELLABLE && places_held() == 0);
        expect_read("par");
        blorp_string_release(subject.argument);
        assert(close(writer) == 0 && close(watched) == 0);
    }
    return 0;
}

/* A whole-path read of a FIFO whose writer comes later, through its body, returns what the writer wrote, and closes
 * the one descriptor it opened. */
static int case_job_whole_path_of_a_fifo(const char *directory) {
    char fifo[PATH_BYTES];
    make_fifo(directory, "job_whole.fifo", fifo);
    alarm(ALARM_SECONDS);
    begin();
    start_read(TEXT_BODY, fifo, -1);
    const pid_t writer = late_writer(fifo, LATE_MS, "late");
    run_through_pool(NULL);
    expect_child_exit(writer);
    assert(subject.job.kind == BLORP_JOB_CANCELLABLE && places_held() == 0);
    expect_read("late");
    blorp_string_release(subject.argument);
    /* The body's close is the pool fragment's, which the log does not see, so the descriptor of the one open, the body's first call, is asked about. */
    assert(count_events(OPEN_CALL) == 1 && !is_open((int)events[0].result));
    return 0;
}

/* A device is a stream: read_text's body of /dev/null leaves the cap, and ends at its end, with no text. */
static int case_job_device_leaves_the_cap(void) {
    alarm(ALARM_SECONDS);
    start_read(TEXT_BODY, "/dev/null", -1);
    run_through_pool(NULL);
    assert(subject.job.kind == BLORP_JOB_CANCELLABLE && places_held() == 0);
    expect_read("");
    blorp_string_release(subject.argument);
    return 0;
}

/* A reader whose FIFO has ended holds the ended pipe, so its body neither leaves the cap nor waits, and returns the
 * end. */
static int case_job_ended_reader_never_uncaps(const char *directory) {
    char fifo[PATH_BYTES];
    int writer;
    watched = fifo_pair(directory, "job_ended.fifo", fifo, &writer);
    assert(close(writer) == 0);
    alarm(ALARM_SECONDS);
    lines_t *ended = NULL;
    assert(next(watched, "", &ended) == 0 && ended->length == 0);
    blorp_list_drop_0_s(ended);
    static const enum body readers[] = {LINES_BODY, CHUNK_BODY};
    for (size_t index = 0; index < sizeof readers / sizeof readers[0]; index++) {
        begin();
        start_read(readers[index], "", watched);
        on_classify = expect_holding_one_place;
        run_through_pool(NULL);
        on_classify = NULL;
        assert(subject.job.kind == BLORP_JOB_FILE_READ && places_held() == 0);
        assert(count_events(WAIT_CALL) == 0 && count_events(READ_CALL) == 0);
        expect_read("");
        blorp_string_release(subject.argument);
    }
    assert(close(watched) == 0);
    return 0;
}

static int child_case(int argc, char **argv) {
    if (argc != 3) return 2;
    const char *name = argv[1];
    const char *directory = argv[2];
    /* One allocation outside the cases, so that the strict accounting always
     * has something to balance. */
    blorp_string_release(string_of(name));
    if (strcmp(name, "chunk_sizes") == 0) return case_chunk_sizes(directory);
    if (strcmp(name, "chunks") == 0) return case_chunks(directory);
    if (strcmp(name, "chunk_failures") == 0) return case_chunk_failures(directory);
    if (strcmp(name, "batches") == 0) return case_batches(directory);
    if (strcmp(name, "invalid_tail") == 0) return case_invalid_tail(directory);
    if (strcmp(name, "blocks") == 0) return case_blocks(directory);
    if (strcmp(name, "block_edges") == 0) return case_block_edges(directory);
    if (strcmp(name, "long_line") == 0) return case_long_line(directory);
    if (strcmp(name, "split_characters") == 0) return case_split_characters(directory);
    if (strcmp(name, "invalid_lines") == 0) return case_invalid_lines(directory);
    if (strcmp(name, "interrupted") == 0) return case_interrupted(directory);
    if (strcmp(name, "close_interrupted") == 0) return case_close_interrupted(directory);
    if (strcmp(name, "read_error") == 0) return case_read_error(directory);
    if (strcmp(name, "open_failures") == 0) return case_open_failures(directory);
    if (strcmp(name, "permission") == 0) return case_permission(directory);
    if (strcmp(name, "descriptor_range") == 0) return case_descriptor_range(directory);
    if (strcmp(name, "fifo") == 0) return case_fifo(directory);
    if (strcmp(name, "fifo_open_returns") == 0) return case_fifo_open_returns(directory);
    if (strcmp(name, "fifo_waits_for_writer") == 0) return case_fifo_waits_for_writer(directory);
    if (strcmp(name, "fifo_empty_writer") == 0) return case_fifo_empty_writer(directory);
    if (strcmp(name, "fifo_writer_gone_before_read") == 0) return case_fifo_writer_gone_before_read(directory);
    if (strcmp(name, "stream_cancel") == 0) return case_stream_cancel(directory);
    if (strcmp(name, "eagain_after_ready") == 0) return case_eagain_after_ready(directory);
    if (strcmp(name, "regular_files_never_wait") == 0) return case_regular_files_never_wait(directory);
    if (strcmp(name, "fifo_end_is_final") == 0) return case_fifo_end_is_final(directory);
    if (strcmp(name, "swap_is_close_on_exec") == 0) return case_swap_is_close_on_exec(directory);
    if (strcmp(name, "high_read_descriptor") == 0) return case_high_read_descriptor(directory);
    if (strcmp(name, "file_appended_after_end") == 0) return case_file_appended_after_end(directory);
    if (strcmp(name, "ended_pipe_once") == 0) return case_ended_pipe_once(directory);
    if (strcmp(name, "ended_pipe_retries") == 0) return case_ended_pipe_retries(directory);
    if (strcmp(name, "cut_text") == 0) return case_cut_text(directory);
    if (strcmp(name, "cut_keeps_whole_characters") == 0) return case_cut_keeps_whole_characters();
    if (strcmp(name, "end_keeps_errors") == 0) return case_end_keeps_errors();
    if (strcmp(name, "cut_lines_in_block_read") == 0) return case_cut_lines_in_block_read(directory);
    if (strcmp(name, "cut_lines_completing_a_character") == 0) return case_cut_lines_completing_a_character(directory);
    if (strcmp(name, "job_file_stays_bounded") == 0) return case_job_file_stays_bounded(directory);
    if (strcmp(name, "job_stream_leaves_the_cap") == 0) return case_job_stream_leaves_the_cap(directory);
    if (strcmp(name, "job_whole_path_of_a_fifo") == 0) return case_job_whole_path_of_a_fifo(directory);
    if (strcmp(name, "job_device_leaves_the_cap") == 0) return case_job_device_leaves_the_cap();
    if (strcmp(name, "job_ended_reader_never_uncaps") == 0) return case_job_ended_reader_never_uncaps(directory);
    return 2;
}

int main(int argc, char **argv) {
    (void)jitter; /* the harness's, for the probes that race; this one does not */
    blorp_memory_start();
    return blorp_memory_finish(child_case(argc, argv));
}
