/* Native probe of the console natives and print, and of their blocking jobs, built with
 * the unmodified production fragments, the pool's included, and the List[UInt8] layout a
 * program that uses them emits. Each case is one argument, after which comes a directory
 * the case may use; a case that passes returns 0 and prints nothing on standard output.
 *
 * A case supplies standard input by putting bytes in a file or pipe on
 * descriptor 0 before any read, and takes standard output (or error) to a file or
 * pipe on descriptor 1 (or 2). Each case is its own process, so stdio's buffers
 * start empty. A case that must see a process end forks it. */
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
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* The whole-lines case yields to the other threads inside print, between its text and its
 * LF, where a print that is not one locked operation tears. */
static int yield_before_newline = 0;
static size_t probe_fwrite(const void *bytes, size_t size, size_t count, FILE *stream);
#define fwrite probe_fwrite
#include "console_runtime.c"
#undef fwrite
#include "carrier_harness.h"
#include "job_harness.h"

static size_t probe_fwrite(const void *bytes, size_t size, size_t count, FILE *stream) {
    if (yield_before_newline && size == 1 && count == 1 && *(const char *)bytes == '\n') {
        (void)sched_yield();
    }
    return fwrite(bytes, size, count, stream);
}

typedef struct blorp_l_0_b *bytes_list;

/* The reader and writer give up after this long, so a missing flush or a
 * missing retry fails the case instead of hanging it. */
enum { ALARM_SECONDS = 10, POLL_MILLISECONDS = 300, BUFFER_STEP = 65536 };

/* A shell of the List the natives borrow: `length` bytes, which the caller drops. */
static bytes_list bytes_of(const void *bytes, size_t length) {
    bytes_list result = blorp_memory_allocate(sizeof *result + length);
    assert(result != NULL);
    atomic_init(&result->references, 1);
    result->length = (int64_t)length;
    result->capacity = length;
    if (length > 0) {
        memcpy(result->values, bytes, length);
    }
    return result;
}

/* Descriptor 0 becomes a file holding exactly these bytes. */
static void feed(const void *bytes, size_t length) {
    FILE *file = tmpfile();
    assert(file != NULL);
    assert(length == 0 || fwrite(bytes, 1, length, file) == length);
    assert(fflush(file) == 0);
    assert(lseek(fileno(file), 0, SEEK_SET) == 0);
    assert(dup2(fileno(file), STDIN_FILENO) == STDIN_FILENO);
    fclose(file);
}

static void feed_text(const char *text) {
    feed(text, strlen(text));
}

/* The next line read must be exactly these bytes, or empty at end of input. */
static void expect_line(const void *expected, size_t length) {
    bytes_list line = NULL;
    int64_t error = -1;
    assert(blorp_console_read_line(&line, &error) == BLORP_FS_SUCCEEDED);
    assert(line->length == (int64_t)length);
    assert(length == 0 || memcmp(line->values, expected, length) == 0);
    blorp_list_drop_0_b(line);
}

static void expect_line_text(const char *expected) {
    expect_line(expected, strlen(expected));
}

static void expect_exact(int64_t count, const void *expected, size_t length) {
    bytes_list bytes = NULL;
    int64_t error = -1;
    assert(blorp_console_read_exact(count, &bytes, &error) == BLORP_FS_SUCCEEDED);
    assert(bytes->length == (int64_t)length);
    assert(length == 0 || memcmp(bytes->values, expected, length) == 0);
    blorp_list_drop_0_b(bytes);
}

static void expect_exact_text(int64_t count, const char *expected) {
    expect_exact(count, expected, strlen(expected));
}

static int line_lf(void) {
    feed_text("one\ntwo\n");
    expect_line_text("one\n");
    expect_line_text("two\n");
    expect_line_text("");
    return 0;
}

/* The CR stays: landing 8's library strips a CR before the LF, not this native. */
static int line_crlf(void) {
    feed_text("ab\r\ncd\r\n");
    expect_line_text("ab\r\n");
    expect_line_text("cd\r\n");
    return 0;
}

static int line_empty(void) {
    feed_text("\n\nx\n");
    expect_line_text("\n");
    expect_line_text("\n");
    expect_line_text("x\n");
    expect_line_text("");
    return 0;
}

static int line_last_without_lf(void) {
    feed_text("first\nlast");
    expect_line_text("first\n");
    expect_line_text("last");
    expect_line_text("");
    return 0;
}

static int line_end_of_input(void) {
    feed_text("");
    expect_line_text("");
    expect_line_text("");
    return 0;
}

static int line_lone_cr(void) {
    feed_text("a\rb\nc\r");
    expect_line_text("a\rb\n");
    expect_line_text("c\r");
    expect_line_text("");
    return 0;
}

/* Bytes that are not UTF-8, a NUL and a long line (many growths) arrive unchanged. */
static int line_raw_bytes(void) {
    static const unsigned char odd[] = {0xff, 0xc0, 0x00, 0x80, 0xed, 0xa0, 0x80, '\n'};
    feed(odd, sizeof odd);
    expect_line(odd, sizeof odd);
    static unsigned char long_line[1000];
    memset(long_line, 'x', sizeof long_line);
    long_line[sizeof long_line - 1] = '\n';
    feed(long_line, sizeof long_line);
    expect_line(long_line, sizeof long_line);
    return 0;
}

/* Standard input that is a directory fails with the IsADirectory code. */
static int read_directory(const char *directory) {
    const int descriptor = open(directory, O_RDONLY);
    assert(descriptor >= 0);
    assert(dup2(descriptor, STDIN_FILENO) == STDIN_FILENO);
    close(descriptor);
    bytes_list bytes = NULL;
    int64_t error = -1;
    assert(blorp_console_read_line(&bytes, &error) == BLORP_FS_FAILED);
    assert(error == BLORP_FS_IS_A_DIRECTORY);
    error = -1;
    assert(blorp_console_read_exact(1, &bytes, &error) == BLORP_FS_FAILED);
    assert(error == BLORP_FS_IS_A_DIRECTORY);
    return 0;
}

static int exact_counts(void) {
    feed_text("abcdef");
    expect_exact_text(3, "abc");
    expect_exact_text(3, "def");
    expect_exact_text(1, "");
    return 0;
}

static int exact_short(void) {
    feed_text("ab");
    expect_exact_text(5, "ab");
    expect_exact_text(5, "");
    return 0;
}

/* A count of zero or less reads nothing, so the input is still there. */
static int exact_non_positive(void) {
    feed_text("xyz\n");
    expect_exact_text(0, "");
    expect_exact_text(-5, "");
    expect_exact(INT64_MIN, "", 0);
    expect_line_text("xyz\n");
    return 0;
}

/* Nonpositive reads preserve both buffered output and stdin's sticky EOF flag.
 * The backing descriptor observes a flush independently of stdout's stdio state. */
static int exact_preserves_streams(int64_t count) {
    feed_text("");
    assert(getc(stdin) == EOF);
    assert(feof(stdin));
    FILE *sink = tmpfile();
    assert(sink != NULL);
    assert(dup2(fileno(sink), STDOUT_FILENO) == STDOUT_FILENO);
    static char output_buffer[BUFSIZ];
    assert(setvbuf(stdout, output_buffer, _IOFBF, sizeof output_buffer) == 0);
    assert(fputs("printed\n", stdout) >= 0);
    struct stat status;
    assert(fstat(fileno(sink), &status) == 0);
    assert(status.st_size == 0);
    expect_exact_text(count, "");
    assert(fstat(fileno(sink), &status) == 0);
    assert(status.st_size == 0);
    assert(feof(stdin));
    fclose(sink);
    return 0;
}

/* The count is never reserved: ASan refuses a terabyte, so only what arrived is held. */
static int exact_huge_count(void) {
    feed_text("hello");
    expect_exact_text((int64_t)1 << 40, "hello");
    expect_exact(INT64_MAX, "", 0);
    return 0;
}

/* Inputs around the growth step arrive whole, from one read and from several. */
static int exact_growth(void) {
    static unsigned char input[3 * BUFFER_STEP + 1];
    for (size_t index = 0; index < sizeof input; index++) {
        input[index] = (unsigned char)(index * 7 + index / 251);
    }
    static const size_t counts[] = {BUFFER_STEP - 1, BUFFER_STEP, BUFFER_STEP + 1, 2 * BUFFER_STEP, sizeof input};
    for (size_t index = 0; index < sizeof counts / sizeof counts[0]; index++) {
        feed(input, sizeof input);
        expect_exact((int64_t)counts[index], input, counts[index]);
        expect_exact((int64_t)sizeof input, input + counts[index], sizeof input - counts[index]);
    }
    return 0;
}

static int exact_raw_bytes(void) {
    static const unsigned char odd[] = {0xff, 0x00, 0xfe, '\n', 0xc3};
    feed(odd, sizeof odd);
    expect_exact((int64_t)sizeof odd, odd, sizeof odd);
    return 0;
}

/* One stdio buffer serves both reads: the header lines, then exactly the body. */
static int shared_buffer(void) {
    feed_text("Content-Length: 2\r\n\r\n{}");
    expect_line_text("Content-Length: 2\r\n");
    expect_line_text("\r\n");
    expect_exact_text(2, "{}");
    expect_exact_text(1, "");
    return 0;
}

/* An end of input does not hide input that arrives later, as a terminal's ^D. */
static int input_after_end(void) {
    feed_text("a\n");
    expect_line_text("a\n");
    expect_line_text("");
    assert(pwrite(STDIN_FILENO, "b\n", 2, 2) == 2);
    expect_line_text("b\n");
    return 0;
}

/* Descriptor `target` becomes a pipe whose reader has gone. */
static void close_reader(int target) {
    int ends[2];
    assert(pipe(ends) == 0);
    close(ends[0]);
    assert(dup2(ends[1], target) == target);
    close(ends[1]);
}

/* A failed operation took no SIGPIPE: none is pending and the process lives. */
static void expect_no_pending_sigpipe(void) {
    sigset_t pending;
    assert(sigpending(&pending) == 0);
    assert(sigismember(&pending, SIGPIPE) == 0);
}

/* Callers must store the call's result before passing `error`: C leaves argument order
 * unspecified, and GCC on x86_64 reads `error` before the other argument's call sets it. */
static void expect_closed_reader(uint8_t result, int64_t error) {
    assert(result == BLORP_FS_FAILED);
    assert(error == -(int64_t)EPIPE);
    expect_no_pending_sigpipe();
}

/* Standard output buffers, so only a write larger than its buffer reaches the pipe. */
static int closed_write(void) {
    close_reader(STDOUT_FILENO);
    static unsigned char large[1 << 20];
    bytes_list data = bytes_of(large, sizeof large);
    int64_t error = -1;
    const uint8_t result = blorp_console_write(data, &error);
    expect_closed_reader(result, error);
    blorp_list_drop_0_b(data);
    return 0;
}

static int closed_flush(void) {
    close_reader(STDOUT_FILENO);
    bytes_list data = bytes_of("small", 5);
    int64_t error = -1;
    assert(blorp_console_write(data, &error) == BLORP_FS_SUCCEEDED);
    const uint8_t result = blorp_console_flush(&error);
    expect_closed_reader(result, error);
    blorp_list_drop_0_b(data);
    return 0;
}

/* Standard error is unbuffered. It is put back, since the harness reads its report. */
static int closed_write_error(void) {
    const int saved = dup(STDERR_FILENO);
    assert(saved >= 0);
    close_reader(STDERR_FILENO);
    bytes_list data = bytes_of("x", 1);
    int64_t error = -1;
    const uint8_t result = blorp_console_write_error(data, &error);
    assert(dup2(saved, STDERR_FILENO) == STDERR_FILENO);
    close(saved);
    clearerr(stderr);
    expect_closed_reader(result, error);
    blorp_list_drop_0_b(data);
    return 0;
}

/* print to a closed pipe whose buffer overflows, and an empty print on unbuffered
 * stdout (where the LF write itself hits EPIPE), both drop output without SIGPIPE. */
static int closed_print(void) {
    close_reader(STDOUT_FILENO);
    static char large[1 << 20];
    memset(large, 'x', sizeof large);
    struct blorp_string *text = blorp_string_from_bytes(large, (int64_t)sizeof large);
    assert(blorp_string_print(text) == (uint8_t)0);
    expect_no_pending_sigpipe();
    assert(setvbuf(stdout, NULL, _IONBF, 0) == 0);
    struct blorp_string *empty = blorp_string_from_bytes("", 0);
    assert(blorp_string_print(empty) == (uint8_t)0);
    expect_no_pending_sigpipe();
    blorp_string_release(empty);
    blorp_string_release(text);
    return 0;
}

/* print_error to a closed pipe drops both non-empty and empty lines without SIGPIPE. */
static int closed_print_error(void) {
    const int saved = dup(STDERR_FILENO);
    assert(saved >= 0);
    close_reader(STDERR_FILENO);
    struct blorp_string *text = blorp_string_from_bytes("x", 1);
    struct blorp_string *empty = blorp_string_from_bytes("", 0);
    const uint8_t first = blorp_string_print_error(text);
    const uint8_t second = blorp_string_print_error(empty);
    assert(dup2(saved, STDERR_FILENO) == STDERR_FILENO);
    close(saved);
    clearerr(stderr);
    assert(first == (uint8_t)0);
    assert(second == (uint8_t)0);
    expect_no_pending_sigpipe();
    blorp_string_release(empty);
    blorp_string_release(text);
    return 0;
}

/* A child that only called print, with its reader gone, must exit 0: print must arm
 * the guarded stdout close so stdio's exit flush does not raise SIGPIPE. */
static int closed_print_exit(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close_reader(STDOUT_FILENO);
        static char output_buffer[BUFSIZ];
        assert(setvbuf(stdout, output_buffer, _IOFBF, sizeof output_buffer) == 0);
        struct blorp_string *text = blorp_string_from_bytes("printed", 7);
        assert(blorp_string_print(text) == (uint8_t)0);
        blorp_string_release(text);
        exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* A child that only called print_error (including an empty line), with stderr closed,
 * must exit 0: nothing may remain buffered in stderr for libc's exit flush. */
static int closed_print_error_exit(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close_reader(STDERR_FILENO);
        struct blorp_string *text = blorp_string_from_bytes("x", 1);
        struct blorp_string *empty = blorp_string_from_bytes("", 0);
        assert(blorp_string_print_error(text) == (uint8_t)0);
        assert(blorp_string_print_error(empty) == (uint8_t)0);
        blorp_string_release(empty);
        blorp_string_release(text);
        exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* macOS delivers a pipe write's SIGPIPE to any thread that leaves it unblocked, so a
 * program with a second thread (a pool worker, an audio device's thread) must survive
 * a closed reader. The sleeper is that thread: started, SIGPIPE explicitly
 * unblocked, waiting. Before an exit, the main thread asks it to answer: a SIGPIPE
 * pending on it acts first, so the child cannot exit before the signal has been taken. */
struct sleeper {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    int started;
    int asked;
    int answered;
};
static struct sleeper *checked_sleeper;
/* The sleeper answers from user space, where a SIGPIPE pending on it acts first. */
static void sleeper_check_in(void) {
    struct sleeper *sleeper = checked_sleeper;
    pthread_mutex_lock(&sleeper->lock);
    sleeper->asked = 1;
    pthread_cond_broadcast(&sleeper->changed);
    while (!sleeper->answered) {
        pthread_cond_wait(&sleeper->changed, &sleeper->lock);
    }
    pthread_mutex_unlock(&sleeper->lock);
}

static void *sleeper_wait_forever(void *argument) {
    struct sleeper *sleeper = argument;
    sigset_t pipe_only;
    assert(sigemptyset(&pipe_only) == 0 && sigaddset(&pipe_only, SIGPIPE) == 0);
    assert(pthread_sigmask(SIG_UNBLOCK, &pipe_only, NULL) == 0);
    pthread_mutex_lock(&sleeper->lock);
    sleeper->started = 1;
    pthread_cond_broadcast(&sleeper->changed);
    for (;;) {
        pthread_cond_wait(&sleeper->changed, &sleeper->lock);
        if (sleeper->asked && !sleeper->answered) {
            sleeper->answered = 1;
            pthread_cond_broadcast(&sleeper->changed);
        }
    }
    return NULL;
}

static void start_sleeper(struct sleeper *sleeper) {
    pthread_t thread;
    assert(pthread_mutex_init(&sleeper->lock, NULL) == 0);
    assert(pthread_cond_init(&sleeper->changed, NULL) == 0);
    sleeper->started = 0;
    sleeper->asked = 0;
    sleeper->answered = 0;
    checked_sleeper = sleeper;
    assert(pthread_create(&thread, NULL, sleeper_wait_forever, sleeper) == 0);
    assert(pthread_detach(thread) == 0);
    pthread_mutex_lock(&sleeper->lock);
    while (!sleeper->started) {
        pthread_cond_wait(&sleeper->changed, &sleeper->lock);
    }
    pthread_mutex_unlock(&sleeper->lock);
}

/* Exit statuses a SIGPIPE case's child reports, so a failing log says which check failed. */
#define CHILD_NOT_CAUGHT_STATUS 42
#define CHILD_NOT_IGNORED_STATUS 43
#define CHILD_NOT_DEFAULT_STATUS 44
#define CHILD_EXEC_FAILED_STATUS 127

/* A harness or CI runner may start us with SIGPIPE ignored (GitHub's Linux runners do),
 * so a case that needs the default sets it first, in its forked child. */
static void start_with_default_sigpipe(void) {
    assert(signal(SIGPIPE, SIG_DFL) != SIG_ERR);
}

/* The parent's check: names the case, and reports a signal death or the exit status. */
static void expect_child_exits_zero(pid_t child, const char *name) {
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "%s: child killed by signal %d\n", name, WTERMSIG(status));
    } else if (WEXITSTATUS(status) != 0) {
        fprintf(stderr, "%s: child exit status %d\n", name, WEXITSTATUS(status));
    }
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    blorp_list_drop_0_b(bytes_of("done", 4));
}

/* A child with a second thread prints into a closed stdout and exits 0. The check-in is
 * registered before the print, so it runs after the stdout close at exit. */
static int closed_print_exit_beside_thread(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        start_with_default_sigpipe();
        close_reader(STDOUT_FILENO);
        static struct sleeper sleeper;
        start_sleeper(&sleeper);
        assert(atexit(sleeper_check_in) == 0);
        struct blorp_string *text = blorp_string_from_bytes("printed", 7);
        assert(blorp_string_print(text) == (uint8_t)0);
        blorp_string_release(text);
        exit(0);
    }
    expect_child_exits_zero(child, "closed_print_exit_beside_thread");
    return 0;
}

/* The same for print_error and stderr. */
static int closed_print_error_exit_beside_thread(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        start_with_default_sigpipe();
        close_reader(STDERR_FILENO);
        struct sleeper sleeper;
        start_sleeper(&sleeper);
        struct blorp_string *text = blorp_string_from_bytes("x", 1);
        assert(blorp_string_print_error(text) == (uint8_t)0);
        blorp_string_release(text);
        sleeper_check_in();
        exit(0);
    }
    expect_child_exits_zero(child, "closed_print_error_exit_beside_thread");
    return 0;
}

/* An inherited SIG_IGN already keeps the program alive, so the guard leaves it. */
static int sigpipe_ignored_stays_ignored(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        assert(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
        close_reader(STDOUT_FILENO);
        struct blorp_string *text = blorp_string_from_bytes("printed", 7);
        assert(blorp_string_print(text) == (uint8_t)0);
        blorp_string_release(text);
        struct sigaction current;
        assert(sigaction(SIGPIPE, NULL, &current) == 0);
        exit(current.sa_handler == SIG_IGN ? 0 : CHILD_NOT_IGNORED_STATUS);
    }
    expect_child_exits_zero(child, "sigpipe_ignored_stays_ignored");
    return 0;
}

/* Exits 0 when SIGPIPE has its default disposition. The case below launches it after a
 * guarded write: exec resets a caught signal, so a launched program starts as today. */
static int sigpipe_disposition_default(void) {
    struct sigaction current;
    assert(sigaction(SIGPIPE, NULL, &current) == 0);
    return (current.sa_flags & SA_SIGINFO) == 0 && current.sa_handler == SIG_DFL
               ? 0
               : CHILD_NOT_DEFAULT_STATUS;
}

static int sigpipe_default_after_exec(const char *program, const char *directory) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        start_with_default_sigpipe();
        close_reader(STDOUT_FILENO);
        struct blorp_string *text = blorp_string_from_bytes("printed", 7);
        assert(blorp_string_print(text) == (uint8_t)0);
        blorp_string_release(text);
        /* The handler is what exec resets, so prove it was installed first. */
        struct sigaction caught;
        assert(sigaction(SIGPIPE, NULL, &caught) == 0);
        if (caught.sa_handler == SIG_DFL || caught.sa_handler == SIG_IGN) {
            _exit(CHILD_NOT_CAUGHT_STATUS);
        }
        execl(program, program, "sigpipe_disposition_default", directory, (char *)NULL);
        _exit(CHILD_EXEC_FAILED_STATUS);
    }
    expect_child_exits_zero(child, "sigpipe_default_after_exec");
    return 0;
}

/* A child writes, with buffered print output before it, and exits with its reader
 * gone. It must exit 0: stdio's own flush at exit would raise SIGPIPE. */
static int closed_exit(void) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close_reader(STDOUT_FILENO);
        assert(fputs("printed\n", stdout) >= 0);
        bytes_list data = bytes_of("written", 7);
        int64_t error = -1;
        assert(blorp_console_write(data, &error) == BLORP_FS_SUCCEEDED);
        blorp_list_drop_0_b(data);
        exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    /* The accounting report must show allocations, and the forked child made them, not this process. */
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* A child that printed, then only flushed (or only read, which flushes first) with
 * its reader gone, must also exit with its status: the failed flush keeps the buffer,
 * and stdio's own flush at exit would raise SIGPIPE. */
static int closed_exit_without_write(int read_instead) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close_reader(STDOUT_FILENO);
        assert(fputs("printed\n", stdout) >= 0);
        int64_t error = -1;
        if (read_instead) {
            feed_text("x\n");
            expect_line_text("x\n");
        } else {
            assert(blorp_console_flush(&error) == BLORP_FS_FAILED);
        }
        exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* A fresh child only reads exactly count bytes after print-style output. Even
 * when the count skips reading and flushing, shutdown must guard that output. */
static int closed_exact_exit(int64_t count) {
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        feed_text("");
        close_reader(STDOUT_FILENO);
        static char output_buffer[BUFSIZ];
        assert(setvbuf(stdout, output_buffer, _IOFBF, sizeof output_buffer) == 0);
        assert(fputs("printed\n", stdout) >= 0);
        expect_exact_text(count, "");
        exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* print-style fwrite and the console write share one buffer, so their order holds. */
static int output_order(void) {
    FILE *sink = tmpfile();
    assert(sink != NULL);
    assert(dup2(fileno(sink), STDOUT_FILENO) == STDOUT_FILENO);
    int64_t error = -1;
    bytes_list second = bytes_of("B", 1);
    bytes_list fourth = bytes_of("D", 1);
    assert(fwrite("A", 1, 1, stdout) == 1);
    assert(blorp_console_write(second, &error) == BLORP_FS_SUCCEEDED);
    assert(fwrite("C", 1, 1, stdout) == 1);
    assert(blorp_console_write(fourth, &error) == BLORP_FS_SUCCEEDED);
    assert(blorp_console_flush(&error) == BLORP_FS_SUCCEEDED);
    char seen[8] = {0};
    assert(pread(fileno(sink), seen, sizeof seen, 0) == 4);
    assert(memcmp(seen, "ABCD", 4) == 0);
    blorp_list_drop_0_b(second);
    blorp_list_drop_0_b(fourth);
    fclose(sink);
    return 0;
}

/* Each of LINE_THREADS threads prints a line of its own, prints it again with print_error,
 * and writes a second line of its own with the console's write, LINES_PER_THREAD times. Every
 * line arrives whole: print and print_error hold their stream from the text to the LF, and
 * the console's write is one fwrite, which the stream's own lock keeps whole. */
enum { LINE_THREADS = 4, LINES_PER_THREAD = 10000, LINE_TEXT = 48, LINE_KINDS = 2 * LINE_THREADS };

struct line_writer {
    struct blorp_string *printed;
    bytes_list written;
};

static void *write_lines(void *argument) {
    const struct line_writer *writer = argument;
    for (int index = 0; index < LINES_PER_THREAD; index++) {
        int64_t error = -1;
        assert(blorp_string_print(writer->printed) == (uint8_t)0);
        assert(blorp_string_print_error(writer->printed) == (uint8_t)0);
        assert(blorp_console_write(writer->written, &error) == BLORP_FS_SUCCEEDED);
    }
    return NULL;
}

/* Every line of the file on `descriptor` is one of the first `kinds` lines, each `each` times. */
static void expect_whole_lines(int descriptor, char lines[][LINE_TEXT], int kinds, int each) {
    struct stat status;
    assert(fstat(descriptor, &status) == 0);
    char *text = malloc((size_t)status.st_size + 1);
    assert(text != NULL);
    assert(pread(descriptor, text, (size_t)status.st_size, 0) == status.st_size);
    text[status.st_size] = '\0';
    int counts[LINE_KINDS] = {0};
    for (char *line = text; *line != '\0';) {
        char *end = strchr(line, '\n');
        assert(end != NULL);
        *end = '\0';
        int kind = 0;
        while (kind < kinds && strcmp(line, lines[kind]) != 0) {
            kind++;
        }
        assert(kind < kinds);
        counts[kind]++;
        line = end + 1;
    }
    for (int kind = 0; kind < kinds; kind++) {
        assert(counts[kind] == each);
    }
    free(text);
}

static int whole_lines(void) {
    FILE *out = tmpfile();
    FILE *errors = tmpfile();
    assert(out != NULL && errors != NULL);
    const int saved_error = dup(STDERR_FILENO);
    assert(saved_error >= 0);
    assert(dup2(fileno(out), STDOUT_FILENO) == STDOUT_FILENO);
    assert(dup2(fileno(errors), STDERR_FILENO) == STDERR_FILENO);
    /* The printed lines, then the written ones, each without its LF. */
    char lines[LINE_KINDS][LINE_TEXT];
    struct line_writer writers[LINE_THREADS];
    for (int index = 0; index < LINE_THREADS; index++) {
        const int printed = snprintf(lines[index], LINE_TEXT, "thread %d printed this line", index);
        const int written = snprintf(lines[LINE_THREADS + index], LINE_TEXT, "thread %d wrote this line\n", index);
        assert(printed > 0 && printed < LINE_TEXT && written > 0 && written < LINE_TEXT);
        writers[index].printed = blorp_string_from_bytes(lines[index], printed);
        writers[index].written = bytes_of(lines[LINE_THREADS + index], (size_t)written);
        lines[LINE_THREADS + index][written - 1] = '\0';
    }
    pthread_t threads[LINE_THREADS];
    yield_before_newline = 1;
    for (int index = 0; index < LINE_THREADS; index++) {
        assert(pthread_create(&threads[index], NULL, write_lines, &writers[index]) == 0);
    }
    for (int index = 0; index < LINE_THREADS; index++) {
        assert(pthread_join(threads[index], NULL) == 0);
    }
    yield_before_newline = 0;
    assert(fflush(stdout) == 0);
    assert(dup2(saved_error, STDERR_FILENO) == STDERR_FILENO);
    close(saved_error);
    clearerr(stderr);
    expect_whole_lines(fileno(out), lines, LINE_KINDS, LINES_PER_THREAD);
    expect_whole_lines(fileno(errors), lines, LINE_THREADS, LINES_PER_THREAD);
    for (int index = 0; index < LINE_THREADS; index++) {
        blorp_string_release(writers[index].printed);
        blorp_list_drop_0_b(writers[index].written);
    }
    fclose(errors);
    fclose(out);
    return 0;
}

/* A reader that answers only once it has seen the prompt, so the read must flush
 * standard output before it waits. */
static int flush_before_read(void) {
    int prompt[2], answer[2];
    assert(pipe(prompt) == 0 && pipe(answer) == 0);
    assert(fflush(NULL) == 0);
    const pid_t reader = fork();
    assert(reader >= 0);
    if (reader == 0) {
        close(prompt[1]);
        close(answer[0]);
        alarm(ALARM_SECONDS);
        char seen[16];
        size_t length = 0;
        while (length < 6) {
            const ssize_t received = read(prompt[0], seen + length, sizeof seen - length);
            if (received <= 0) {
                _exit(1);
            }
            length += (size_t)received;
        }
        _exit(memcmp(seen, "prompt", 6) == 0 && write(answer[1], "answer\n", 7) == 7 ? 0 : 1);
    }
    close(prompt[0]);
    close(answer[1]);
    assert(dup2(prompt[1], STDOUT_FILENO) == STDOUT_FILENO);
    assert(dup2(answer[0], STDIN_FILENO) == STDIN_FILENO);
    close(prompt[1]);
    close(answer[0]);
    alarm(ALARM_SECONDS);
    bytes_list data = bytes_of("prompt", 6);
    int64_t error = -1;
    assert(blorp_console_write(data, &error) == BLORP_FS_SUCCEEDED);
    expect_line_text("answer\n");
    alarm(0);
    blorp_list_drop_0_b(data);
    int status = 0;
    assert(waitpid(reader, &status, 0) == reader);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return 0;
}

static void on_alarm(int signal_number) {
    (void)signal_number;
}

/* A signal that interrupts a blocked read is retried, and the line still arrives.
 * The handler is installed without SA_RESTART, so the read returns EINTR. */
static int interrupted_read(void) {
    int input[2];
    assert(pipe(input) == 0);
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_alarm;
    assert(sigemptyset(&action.sa_mask) == 0);
    assert(sigaction(SIGALRM, &action, NULL) == 0);
    assert(fflush(NULL) == 0);
    const pid_t writer = fork();
    assert(writer >= 0);
    if (writer == 0) {
        close(input[0]);
        poll(NULL, 0, POLL_MILLISECONDS);
        _exit(write(input[1], "late\nmore", 9) == 9 ? 0 : 1);
    }
    close(input[1]);
    assert(dup2(input[0], STDIN_FILENO) == STDIN_FILENO);
    close(input[0]);
    const struct itimerval soon = {{0, 20000}, {0, 20000}};
    assert(setitimer(ITIMER_REAL, &soon, NULL) == 0);
    expect_line_text("late\n");
    expect_exact_text(4, "more");
    const struct itimerval never = {{0, 0}, {0, 0}};
    assert(setitimer(ITIMER_REAL, &never, NULL) == 0);
    int status = 0;
    assert(waitpid(writer, &status, 0) == writer);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return 0;
}

/* ---- standard input as the runtime owns it ---- */

/* Descriptor 0 becomes a pipe's read end, and its write end is returned. `watch` keeps
 * the read end too, on which FIONREAD counts the bytes no reader has taken. */
static int pipe_input(int *watch) {
    int ends[2];
    assert(pipe(ends) == 0);
    assert(dup2(ends[0], STDIN_FILENO) == STDIN_FILENO);
    *watch = ends[0];
    return ends[1];
}

/* A blocking write to a pipe or terminal is whole unless a signal interrupts it, and these cases catch none. */
static void send_bytes(int writer, const void *bytes, size_t length) {
    assert(write(writer, bytes, length) == (ssize_t)length);
}

static void send_text(int writer, const char *text) {
    send_bytes(writer, text, strlen(text));
}

/* Returns once a reader has taken every byte written to the pipe `watch` reads. */
static void until_taken(int watch) {
    for (int unread = 1; unread > 0; sched_yield()) {
        assert(ioctl(watch, FIONREAD, &unread) == 0);
    }
}

/* The read end of a cancel pipe that is readable already. */
static int readable_cancel(void) {
    int ends[2];
    assert(pipe(ends) == 0);
    assert(write(ends[1], "", 1) == 1);
    return ends[0];
}

static void expect_line_cancellable(int cancel, const char *expected) {
    bytes_list line = NULL;
    int64_t error = -1;
    assert(blorp_console_read_line_cancellable(&line, &error, cancel) == BLORP_FS_SUCCEEDED);
    assert(line->length == (int64_t)strlen(expected));
    assert(memcmp(line->values, expected, strlen(expected)) == 0);
    blorp_list_drop_0_b(line);
}

/* Cancellable reads, each on a thread of its own or in place, which must end as the end of input. */
enum { PARTIAL_COUNT = 10 };
static void *line_until_cancelled(void *cancel) {
    expect_line_cancellable((int)(intptr_t)cancel, "");
    return NULL;
}
static void *exact_until_cancelled(void *cancel) {
    bytes_list bytes = NULL;
    int64_t error = -1;
    assert(blorp_console_read_exact_cancellable(PARTIAL_COUNT, &bytes, &error, (int)(intptr_t)cancel) == BLORP_FS_SUCCEEDED);
    assert(bytes->length == 0);
    blorp_list_drop_0_b(bytes);
    return NULL;
}

/* Starts `read` on a thread, sends it `length` bytes, cancels it once it has taken them
 * all, and waits for it to end. */
static void cancel_after(void *(*read)(void *), int writer, int watch, const void *bytes, size_t length) {
    int cancel[2];
    assert(pipe(cancel) == 0);
    pthread_t reader;
    assert(pthread_create(&reader, NULL, read, (void *)(intptr_t)cancel[0]) == 0);
    send_bytes(writer, bytes, length);
    until_taken(watch);
    assert(write(cancel[1], "", 1) == 1);
    assert(pthread_join(reader, NULL) == 0);
}

/* One write's chunk: each read takes its line, and the rest waits for the next. */
static int pending_rest(void) {
    int watch;
    const int writer = pipe_input(&watch);
    send_text(writer, "a\nb\nc");
    close(writer);
    expect_line_text("a\n");
    expect_line_text("b\n");
    expect_line_text("c");
    expect_line_text("");
    return 0;
}

/* An empty pipe that the parent made O_NONBLOCK, with a line written POLL_MILLISECONDS later: the read waits
 * for it, where a read through stdio failed at once with EAGAIN. */
static int nonblocking_input(void) {
    int watch;
    const int writer = pipe_input(&watch);
    assert(fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK) == 0);
    assert(fflush(NULL) == 0);
    const pid_t late = fork();
    assert(late >= 0);
    if (late == 0) {
        poll(NULL, 0, POLL_MILLISECONDS);
        _exit(write(writer, "late\n", 5) == 5 ? 0 : 1);
    }
    close(writer);
    alarm(ALARM_SECONDS);
    expect_line_text("late\n");
    int status = 0;
    assert(waitpid(late, &status, 0) == late && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return 0;
}

/* With the writer open and nothing written, a cancel ends both reads at once. */
static int cancel_while_waiting(void) {
    int watch;
    const int writer = pipe_input(&watch);
    const int cancel = readable_cancel();
    alarm(ALARM_SECONDS);
    expect_line_cancellable(cancel, "");
    (void)exact_until_cancelled((void *)(intptr_t)cancel);
    close(writer);
    return 0;
}

/* A cancelled read gives back what it took, and the next read continues from it. */
static int cancel_keeps_partial(void) {
    int watch;
    const int writer = pipe_input(&watch);
    alarm(ALARM_SECONDS);
    cancel_after(line_until_cancelled, writer, watch, "par", 3);
    send_text(writer, "tial\n");
    expect_line_text("partial\n");
    cancel_after(exact_until_cancelled, writer, watch, "abcd", 4);
    send_text(writer, "efghij");
    expect_exact_text(PARTIAL_COUNT, "abcdefghij");
    return 0;
}

/* The cancel is seen only once a read needs the descriptor, so a line in the buffer wins. */
static int pending_line_beats_cancel(void) {
    int watch;
    const int writer = pipe_input(&watch);
    send_text(writer, "w\nx\ny");
    expect_line_text("w\n");
    const int cancel = readable_cancel();
    alarm(ALARM_SECONDS);
    expect_line_cancellable(cancel, "x\n");
    expect_line_cancellable(cancel, "");
    close(writer);
    expect_line_text("y");
    return 0;
}

/* A partial larger than the buffer's step goes back whole. */
enum { GROWN_PARTIAL = 200000 };
static int cancel_partial_grows(void) {
    static unsigned char line[GROWN_PARTIAL + 1];
    memset(line, 'z', GROWN_PARTIAL);
    line[GROWN_PARTIAL] = '\n';
    int watch;
    const int writer = pipe_input(&watch);
    alarm(ALARM_SECONDS);
    cancel_after(line_until_cancelled, writer, watch, line, GROWN_PARTIAL);
    send_text(writer, "\n");
    expect_line(line, sizeof line);
    return 0;
}

/* A terminal holding a partial canonical line is not readable, so a cancel reaches the
 * read waiting on it. The reader has POLL_MILLISECONDS to reach its wait: a cancel that
 * comes before then passes without testing the terminal, never wrongly. */
static int terminal_cancel(void) {
    const int terminal = posix_openpt(O_RDWR | O_NOCTTY);
    assert(terminal >= 0 && grantpt(terminal) == 0 && unlockpt(terminal) == 0);
    const int user = open(ptsname(terminal), O_RDWR | O_NOCTTY);
    assert(user >= 0 && dup2(user, STDIN_FILENO) == STDIN_FILENO);
    close(user);
    send_text(terminal, "par");
    int cancel[2];
    assert(pipe(cancel) == 0);
    alarm(ALARM_SECONDS);
    pthread_t reader;
    assert(pthread_create(&reader, NULL, line_until_cancelled, (void *)(intptr_t)cancel[0]) == 0);
    poll(NULL, 0, POLL_MILLISECONDS);
    assert(write(cancel[1], "", 1) == 1);
    assert(pthread_join(reader, NULL) == 0);
    send_text(terminal, "tial\n");
    expect_line_text("partial\n");
    return 0;
}

/* Two threads read lines in place from 2N lines of WHOLE_LINE bytes, each one letter, which
 * arrive in writes of random sizes: every line comes back whole, and exactly once. */
enum { READERS = 2, LINES_PER_READER = 8, WHOLE_LINE = 100000, ALL_LINES = READERS * LINES_PER_READER };
enum { WRITE_MASK = 8191, WRITE_JITTER_MASK = 1023 };
static unsigned char whole_input[ALL_LINES][WHOLE_LINE + 1];
static atomic_int lines_seen[ALL_LINES];
static void *read_whole_lines(void *argument) {
    (void)argument;
    for (int index = 0; index < LINES_PER_READER; index++) {
        bytes_list line = NULL;
        int64_t error = -1;
        assert(blorp_console_read_line(&line, &error) == BLORP_FS_SUCCEEDED);
        const int letter = line->values[0] - 'a';
        assert(letter >= 0 && letter < ALL_LINES && line->length == WHOLE_LINE + 1);
        assert(memcmp(line->values, whole_input[letter], WHOLE_LINE + 1) == 0);
        atomic_fetch_add(&lines_seen[letter], 1);
        blorp_list_drop_0_b(line);
    }
    return NULL;
}
static int whole_reads(void) {
    for (int index = 0; index < ALL_LINES; index++) {
        memset(whole_input[index], 'a' + index, WHOLE_LINE);
        whole_input[index][WHOLE_LINE] = '\n';
    }
    int watch;
    const int writer = pipe_input(&watch);
    alarm(ALARM_SECONDS);
    pthread_t readers[READERS];
    for (int index = 0; index < READERS; index++) {
        assert(pthread_create(&readers[index], NULL, read_whole_lines, NULL) == 0);
    }
    uint64_t random = RANDOM_SEED;
    for (size_t sent = 0, size; sent < sizeof whole_input; sent += size) {
        size = 1 + (size_t)(next_random(&random) & WRITE_MASK);
        if (size > sizeof whole_input - sent) {
            size = sizeof whole_input - sent;
        }
        send_bytes(writer, (const unsigned char *)whole_input + sent, size);
        jitter(&random, WRITE_JITTER_MASK);
    }
    close(writer);
    for (int index = 0; index < READERS; index++) {
        assert(pthread_join(readers[index], NULL) == 0);
    }
    for (int index = 0; index < ALL_LINES; index++) {
        assert(atomic_load(&lines_seen[index]) == 1);
    }
    return 0;
}

/* The file on `descriptor` holds exactly `expected`. */
static void expect_file_text(int descriptor, const char *expected) {
    char seen[256] = {0};
    assert(pread(descriptor, seen, sizeof seen, 0) == (ssize_t)strlen(expected));
    assert(memcmp(seen, expected, strlen(expected)) == 0);
}

/* A child whose in-place read holds the line lock, waiting for the rest of "par", starts
 * a cancellable read: the program must stop with the refusal, before its alarm. */
static const char LOCK_REFUSAL[] = "error: console invariant broken: a cancellable console read found the line lock "
                                   "held: console admission runs one console user's job at a time\n";
static void *hold_line_lock(void *argument) {
    (void)argument;
    bytes_list line = NULL;
    int64_t error = -1;
    (void)blorp_console_read_line(&line, &error);
    return NULL;
}
static int line_lock_refusal(void) {
    FILE *errors = tmpfile();
    assert(errors != NULL && fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        alarm(ALARM_SECONDS);
        assert(dup2(fileno(errors), STDERR_FILENO) == STDERR_FILENO);
        int watch;
        const int writer = pipe_input(&watch);
        pthread_t holder;
        assert(pthread_create(&holder, NULL, hold_line_lock, NULL) == 0);
        send_text(writer, "par");
        until_taken(watch);
        int cancel[2];
        assert(pipe(cancel) == 0);
        bytes_list line = NULL;
        int64_t error = -1;
        (void)blorp_console_read_line_cancellable(&line, &error, cancel[0]);
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    expect_file_text(fileno(errors), LOCK_REFUSAL);
    fclose(errors);
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* ---- streams that only the readiness wait watches whole ---- */

/* The FIFO a case's standard input reads, in `directory`. */
static const char *stdin_fifo(const char *directory) {
    static char path[1024];
    const int length = snprintf(path, sizeof path, "%s/stdin-%ld.fifo", directory, (long)getpid());
    assert(length > 0 && (size_t)length < sizeof path);
    return path;
}

/* Descriptor 0 becomes a FIFO made in `directory` and opened blocking, as a shell's `< fifo` opens it, so the open
 * returns once a writer comes. The writer is a child that writes `text` and then closes it: at once when `hold` is
 * NULL, and otherwise once the parent closes hold[1], passing on what the parent writes there. Returns the child. */
static pid_t fifo_input(const char *directory, const char *text, const int *hold) {
    const char *const path = stdin_fifo(directory);
    (void)unlink(path);
    assert(mkfifo(path, 0600) == 0);
    assert(fflush(NULL) == 0);
    const pid_t writer = fork();
    assert(writer >= 0);
    if (writer == 0) {
        alarm(ALARM_SECONDS);
        const int output = open(path, O_WRONLY);
        if (output < 0 || write(output, text, strlen(text)) != (ssize_t)strlen(text)) {
            _exit(1);
        }
        if (hold != NULL) {
            close(hold[1]);
            char byte;
            while (read(hold[0], &byte, 1) > 0 && write(output, &byte, 1) == 1) {
            }
        }
        _exit(0);
    }
    if (hold != NULL) {
        close(hold[0]);
    }
    const int input = open(path, O_RDONLY);
    assert(input >= 0 && dup2(input, STDIN_FILENO) == STDIN_FILENO);
    close(input);
    return writer;
}

static void expect_child_exit(pid_t child) {
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

/* A FIFO whose writer writes and closes: the reads see the end once the writer has gone, which macOS's poll never
 * reports. Both reads refill through one wait, so the end read_line sees is read_exact's too. */
static int fifo_stdin_end(const char *directory) {
    alarm(ALARM_SECONDS);
    const pid_t writer = fifo_input(directory, "a\nb\n", NULL);
    expect_exact_text(2, "a\n");
    expect_line_text("b\n");
    expect_line_text("");
    expect_exact_text(2, "");
    expect_child_exit(writer);
    return 0;
}

/* A FIFO whose writer holds it open and writes nothing: a cancel ends both reads with the end of input, but is no
 * end, so what the writer then sends is read. */
static int fifo_stdin_cancel(const char *directory) {
    alarm(ALARM_SECONDS);
    int hold[2];
    assert(pipe(hold) == 0);
    const pid_t writer = fifo_input(directory, "", hold);
    const int cancel = readable_cancel();
    expect_line_cancellable(cancel, "");
    (void)exact_until_cancelled((void *)(intptr_t)cancel);
    send_text(hold[1], "late\n");
    expect_line_text("late\n");
    close(hold[1]);
    expect_child_exit(writer);
    return 0;
}

/* A FIFO's end is final: once a read has returned it, every later read returns the end at once, and a second writer's
 * bytes go unread. Main's runtime waits on macOS, where select reports the end only once, and reads "b\n" on Linux. */
static int fifo_end_is_final(const char *directory) {
    alarm(ALARM_SECONDS);
    const pid_t writer = fifo_input(directory, "a\n", NULL);
    expect_line_text("a\n");
    expect_line_text("");
    expect_child_exit(writer);
    expect_line_text("");
    expect_exact_text(2, "");
    const int second = open(stdin_fifo(directory), O_WRONLY | O_NONBLOCK);
    assert(second >= 0);
    send_text(second, "b\n");
    close(second);
    expect_line_text("");
    return 0;
}

/* Input and the cancel are both readable when the read needs the descriptor: the cancel wins, and the input stays in
 * the pipe for the next read. */
static int cancel_beats_ready_input(void) {
    int watch;
    const int writer = pipe_input(&watch);
    send_text(writer, "in\n");
    const int cancel = readable_cancel();
    alarm(ALARM_SECONDS);
    expect_line_cancellable(cancel, "");
    (void)exact_until_cancelled((void *)(intptr_t)cancel);
    expect_line_text("in\n");
    close(writer);
    return 0;
}

/* A child whose controlling terminal is a fresh pty reads /dev/tty opened blocking, which macOS's poll cannot watch.
 * The reader has POLL_MILLISECONDS to reach its wait, as in terminal_cancel; a cancel ends it, and then a line from
 * the master is read. */
static int devtty_cancel(void) {
    const int terminal = posix_openpt(O_RDWR | O_NOCTTY);
    assert(terminal >= 0 && grantpt(terminal) == 0 && unlockpt(terminal) == 0);
    int waiting[2];
    assert(pipe(waiting) == 0);
    assert(fflush(NULL) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        alarm(ALARM_SECONDS);
        close(waiting[0]);
        assert(setsid() >= 0);
        const int user = open(ptsname(terminal), O_RDWR | O_NOCTTY);
        assert(user >= 0 && ioctl(user, TIOCSCTTY, 0) == 0);
        close(terminal);
        /* No echo: a session leader's exit waits for its terminal's output to drain, which only a read of the master
         * would do. */
        struct termios modes;
        assert(tcgetattr(user, &modes) == 0);
        modes.c_lflag &= ~(tcflag_t)ECHO;
        assert(tcsetattr(user, TCSANOW, &modes) == 0);
        const int tty = open("/dev/tty", O_RDONLY);
        assert(tty >= 0 && dup2(tty, STDIN_FILENO) == STDIN_FILENO);
        close(tty);
        close(user);
        int cancel[2];
        assert(pipe(cancel) == 0);
        pthread_t reader;
        assert(pthread_create(&reader, NULL, line_until_cancelled, (void *)(intptr_t)cancel[0]) == 0);
        poll(NULL, 0, POLL_MILLISECONDS);
        assert(write(cancel[1], "", 1) == 1);
        assert(pthread_join(reader, NULL) == 0);
        assert(write(waiting[1], "", 1) == 1);
        expect_line_text("line\n");
        _exit(0);
    }
    close(waiting[1]);
    alarm(ALARM_SECONDS);
    char byte;
    assert(read(waiting[0], &byte, 1) == 1);
    send_text(terminal, "line\n");
    expect_child_exit(child);
    close(terminal);
    /* The accounting report must show allocations, and the forked child made them, not this process. */
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

/* A cancel above FD_SETSIZE, which macOS's wait must size its set for, ends a read waiting on an open pipe. */
enum { HIGH_DESCRIPTOR = 1500 };
static int high_cancel_descriptor(void) {
    struct rlimit limit;
    assert(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur <= HIGH_DESCRIPTOR) {
        limit.rlim_cur = HIGH_DESCRIPTOR + 1;
        assert(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    int watch;
    const int writer = pipe_input(&watch);
    assert(dup2(readable_cancel(), HIGH_DESCRIPTOR) == HIGH_DESCRIPTOR);
    alarm(ALARM_SECONDS);
    expect_line_cancellable(HIGH_DESCRIPTOR, "");
    close(writer);
    return 0;
}

/* ---- the console's blocking jobs ---- */

/* A read_line job, as native_jobs.brp generates one: its body is the cancellable read, given its helper's cancel. The
 * generated jobs run on a fiber are system_job_suite's. */
struct read_line_job {
    struct blorp_blocking_job job; /* first, so that the job's run finds the rest */
    bytes_list line;
    int64_t error;
    uint8_t succeeded;
};
static void read_line_run(struct blorp_blocking_job *job, int cancel) {
    struct read_line_job *const self = (struct read_line_job *)job;
    self->succeeded = blorp_console_read_line_cancellable(&self->line, &self->error, cancel);
}

/* A read_line job waiting on a pipe holding "par" is signalled, ends its wait with the end
 * of input, and leaves "par" for the next reader. */
static struct read_line_job waiting_read;
static void wait_for_line(struct task *task) {
    waiting_read.job = (struct blorp_blocking_job){.run = read_line_run, .kind = BLORP_JOB_CANCELLABLE};
    run_job(task->fiber, &waiting_read.job);
    assert(waiting_read.succeeded == BLORP_FS_SUCCEEDED && waiting_read.line->length == 0);
    blorp_list_drop_0_b(waiting_read.line);
}
static void *cancel_waiting_read(void *watch) {
    until_taken((int)(intptr_t)watch);
    assert(blorp_blocking_cancel(&waiting_read.job) == BLORP_CANCEL_SIGNALLED);
    return NULL;
}
static int job_cancel_reaches_read(void) {
    int watch;
    const int writer = pipe_input(&watch);
    send_text(writer, "par");
    blorp_blocking_start();
    use_carriers(1);
    spawn(0, wait_for_line);
    pthread_t canceller;
    assert(pthread_create(&canceller, NULL, cancel_waiting_read, (void *)(intptr_t)watch) == 0);
    run_carriers();
    assert(pthread_join(canceller, NULL) == 0);
    send_text(writer, "tial\n");
    alarm(ALARM_SECONDS);
    expect_line_text("partial\n");
    return 0;
}

/* read_input discard returns Typed bytes in FIFO order ahead of later pending bytes (ringing wake), restores Resumed
 * and Resized flags, replaces the reply with NothingYet without leaking, and a pre-cancelled read_input leaves
 * pending bytes and event flags untouched. */
static int read_input_discard_returns_typed_and_events(void) {
    assert(blorp_process_pipe(blorp_terminal.wake) == 0);
    for (int end = 0; end < 2; end++) {
        const int flags = fcntl(blorp_terminal.wake[end], F_GETFL);
        assert(flags >= 0 && fcntl(blorp_terminal.wake[end], F_SETFL, flags | O_NONBLOCK) == 0);
    }
    /* Seed `pending` with later bytes "cd\n" by reading line 1 of "first\ncd\n". */
    feed_text("first\ncd\n");
    expect_line_text("first\n");
    /* Discard Typed("ab"): must prepend "ab" ahead of "cd\n", ring wake, and return NothingYet. */
    bytes_list reply = bytes_of("ab\0", 3);
    reply->values[2] = BLORP_TERMINAL_TYPED;
    blorp_terminal_read_input_discard(&reply);
    assert(reply->length == 1 && reply->values[0] == BLORP_TERMINAL_NOTHING_YET);
    blorp_list_drop_0_b(reply);
    assert(blorp_terminal_drain_wake() == 1);
    /* Pre-cancelled read_input must leave pending bytes and flags untouched. */
    int cancel[2];
    assert(pipe(cancel) == 0 && write(cancel[1], "c", 1) == 1);
    atomic_store(&blorp_terminal.resumed_pending, 1);
    atomic_store(&blorp_terminal.resized_pending, 1);
    bytes_list cancelled_reply = NULL;
    int64_t error = 0;
    assert(blorp_terminal_read_input_cancellable(1000000000, &cancelled_reply, &error, cancel[0]) == BLORP_FS_SUCCEEDED);
    assert(cancelled_reply->length == 1 && cancelled_reply->values[0] == BLORP_TERMINAL_NOTHING_YET);
    assert(atomic_load(&blorp_terminal.resumed_pending) == 1 && atomic_load(&blorp_terminal.resized_pending) == 1);
    blorp_list_drop_0_b(cancelled_reply);
    assert(close(cancel[0]) == 0 && close(cancel[1]) == 0);
    atomic_store(&blorp_terminal.resumed_pending, 0);
    atomic_store(&blorp_terminal.resized_pending, 0);
    /* Reading next line must receive "abcd\n" in exact FIFO order. */
    expect_line_text("abcd\n");
    /* Discard Resumed and Resized: each restores its pending flag and rings wake. */
    const uint8_t resumed_byte = BLORP_TERMINAL_RESUMED;
    bytes_list resumed = bytes_of(&resumed_byte, 1);
    blorp_terminal_read_input_discard(&resumed);
    assert(resumed->length == 1 && resumed->values[0] == BLORP_TERMINAL_NOTHING_YET);
    assert(atomic_load(&blorp_terminal.resumed_pending) == 1 && blorp_terminal_drain_wake() == 1);
    blorp_list_drop_0_b(resumed);
    atomic_store(&blorp_terminal.resumed_pending, 0);
    const uint8_t resized_byte = BLORP_TERMINAL_RESIZED;
    bytes_list resized = bytes_of(&resized_byte, 1);
    blorp_terminal_read_input_discard(&resized);
    assert(resized->length == 1 && resized->values[0] == BLORP_TERMINAL_NOTHING_YET);
    assert(atomic_load(&blorp_terminal.resized_pending) == 1 && blorp_terminal_drain_wake() == 1);
    blorp_list_drop_0_b(resized);
    atomic_store(&blorp_terminal.resized_pending, 0);
    (void)blorp_process_close(&blorp_terminal.wake[0]);
    (void)blorp_process_close(&blorp_terminal.wake[1]);
    return 0;
}

/* What the launched half of closed_standards exits with, naming the check that failed. */
enum reopened_failure {
    REOPENED_PASSED,
    REOPENED_OPEN,
    REOPENED_PRINT,
    REOPENED_PRINTED_INTO_FILE,
    REOPENED_READ,
    REOPENED_READ_FILE,
};

/* The launched half of closed_standards, started with some of descriptors 0 to 2 closed.
 * Each file is the first the program has open, so it takes the lowest descriptor free.
 * Standard input, unless it was closed, holds the line "given". */
static enum reopened_failure standards_reopened(const char *directory, int has_input) {
    char written[4096];
    char secret[4096];
    assert(snprintf(written, sizeof written, "%s/written", directory) < (int)sizeof written);
    assert(snprintf(secret, sizeof secret, "%s/secret", directory) < (int)sizeof secret);

    int file = open(written, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (file < 0) {
        return REOPENED_OPEN;
    }
    if (blorp_console_write_stream(stdout, "printed", 7) != 0 ||
        blorp_console_flush_stream(stdout) != 0 ||
        blorp_console_write_stream(stderr, "diagnostic", 10) != 0) {
        return REOPENED_PRINT;
    }
    struct stat status;
    if (fstat(file, &status) != 0 || status.st_size != 0) {
        return REOPENED_PRINTED_INTO_FILE;
    }
    close(file);

    file = open(secret, O_RDONLY);
    if (file < 0) {
        return REOPENED_OPEN;
    }
    bytes_list line = NULL;
    int64_t error = -1;
    if (blorp_console_read_line(&line, &error) != BLORP_FS_SUCCEEDED) {
        return REOPENED_READ;
    }
    const char *expected = has_input ? "given\n" : "";
    if (line->length != (int64_t)strlen(expected) ||
        memcmp(line->values, expected, strlen(expected)) != 0) {
        return REOPENED_READ_FILE;
    }
    blorp_list_drop_0_b(line);
    close(file);
    return REOPENED_PASSED;
}

/* A program started with standard input, output or error closed, in any combination,
 * opens /dev/null there before main. */
static int closed_standards(const char *executable, const char *directory) {
    char secret[4096];
    assert(snprintf(secret, sizeof secret, "%s/secret", directory) < (int)sizeof secret);
    FILE *file = fopen(secret, "w");
    assert(file != NULL);
    assert(fputs("SECRET\n", file) >= 0);
    assert(fclose(file) == 0);

    /* Bit n of `closed` closes descriptor n. */
    for (int closed = 0; closed < 8; closed++) {
        const int has_input = (closed & 1) == 0;
        assert(fflush(NULL) == 0);
        const pid_t child = fork();
        assert(child >= 0);
        if (child == 0) {
            feed_text("given\n");
            const int sink = open("/dev/null", O_WRONLY);
            assert(sink > STDERR_FILENO);
            assert(dup2(sink, STDOUT_FILENO) == STDOUT_FILENO);
            assert(dup2(sink, STDERR_FILENO) == STDERR_FILENO);
            close(sink);
            for (int standard = STDIN_FILENO; standard <= STDERR_FILENO; standard++) {
                if (closed & (1 << standard)) {
                    close(standard);
                }
            }
            execl(executable, executable,
                  has_input ? "standards_reopened_with_input" : "standards_reopened_without_input",
                  directory, (char *)NULL);
            _exit(127);
        }
        int status = 0;
        assert(waitpid(child, &status, 0) == child);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != REOPENED_PASSED) {
            fprintf(stderr, "closed mask %d: %s %d\n", closed,
                    WIFEXITED(status) ? "failed check" : "killed by signal",
                    WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status));
            return 1;
        }
    }
    /* The accounting report must show allocations, and the children's are their own. */
    blorp_list_drop_0_b(bytes_of("done", 4));
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    if (strcmp(argv[1], "sigpipe_disposition_default") == 0) {
        /* The launched half of sigpipe_default_after_exec: no accounting report. */
        return sigpipe_disposition_default();
    }
    if (strcmp(argv[1], "standards_reopened_with_input") == 0) {
        blorp_memory_start();
        return standards_reopened(argv[2], 1);
    }
    if (strcmp(argv[1], "standards_reopened_without_input") == 0) {
        blorp_memory_start();
        return standards_reopened(argv[2], 0);
    }
    blorp_memory_start();
    const char *name = argv[1];
    int failed = 1;
    if (strcmp(name, "line_lf") == 0) {
        failed = line_lf();
    } else if (strcmp(name, "line_crlf") == 0) {
        failed = line_crlf();
    } else if (strcmp(name, "line_empty") == 0) {
        failed = line_empty();
    } else if (strcmp(name, "line_last_without_lf") == 0) {
        failed = line_last_without_lf();
    } else if (strcmp(name, "line_end_of_input") == 0) {
        failed = line_end_of_input();
    } else if (strcmp(name, "line_lone_cr") == 0) {
        failed = line_lone_cr();
    } else if (strcmp(name, "line_raw_bytes") == 0) {
        failed = line_raw_bytes();
    } else if (strcmp(name, "read_directory") == 0) {
        failed = read_directory(argv[2]);
    } else if (strcmp(name, "exact_counts") == 0) {
        failed = exact_counts();
    } else if (strcmp(name, "exact_short") == 0) {
        failed = exact_short();
    } else if (strcmp(name, "exact_non_positive") == 0) {
        failed = exact_non_positive();
    } else if (strcmp(name, "exact_zero_preserves_streams") == 0) {
        failed = exact_preserves_streams(0);
    } else if (strcmp(name, "exact_negative_preserves_streams") == 0) {
        failed = exact_preserves_streams(-1);
    } else if (strcmp(name, "exact_minimum_preserves_streams") == 0) {
        failed = exact_preserves_streams(INT64_MIN);
    } else if (strcmp(name, "exact_huge_count") == 0) {
        failed = exact_huge_count();
    } else if (strcmp(name, "exact_growth") == 0) {
        failed = exact_growth();
    } else if (strcmp(name, "exact_raw_bytes") == 0) {
        failed = exact_raw_bytes();
    } else if (strcmp(name, "shared_buffer") == 0) {
        failed = shared_buffer();
    } else if (strcmp(name, "input_after_end") == 0) {
        failed = input_after_end();
    } else if (strcmp(name, "closed_write") == 0) {
        failed = closed_write();
    } else if (strcmp(name, "closed_flush") == 0) {
        failed = closed_flush();
    } else if (strcmp(name, "closed_write_error") == 0) {
        failed = closed_write_error();
    } else if (strcmp(name, "closed_print") == 0) {
        failed = closed_print();
    } else if (strcmp(name, "closed_print_error") == 0) {
        failed = closed_print_error();
    } else if (strcmp(name, "closed_print_exit") == 0) {
        failed = closed_print_exit();
    } else if (strcmp(name, "closed_print_error_exit") == 0) {
        failed = closed_print_error_exit();
    } else if (strcmp(name, "closed_print_exit_beside_thread") == 0) {
        failed = closed_print_exit_beside_thread();
    } else if (strcmp(name, "closed_print_error_exit_beside_thread") == 0) {
        failed = closed_print_error_exit_beside_thread();
    } else if (strcmp(name, "sigpipe_ignored_stays_ignored") == 0) {
        failed = sigpipe_ignored_stays_ignored();
    } else if (strcmp(name, "sigpipe_default_after_exec") == 0) {
        failed = sigpipe_default_after_exec(argv[0], argv[2]);
    } else if (strcmp(name, "closed_standards") == 0) {
        failed = closed_standards(argv[0], argv[2]);
    } else if (strcmp(name, "closed_exit") == 0) {
        failed = closed_exit();
    } else if (strcmp(name, "closed_flush_exit") == 0) {
        failed = closed_exit_without_write(0);
    } else if (strcmp(name, "closed_read_exit") == 0) {
        failed = closed_exit_without_write(1);
    } else if (strcmp(name, "closed_exact_zero_exit") == 0) {
        failed = closed_exact_exit(0);
    } else if (strcmp(name, "closed_exact_negative_exit") == 0) {
        failed = closed_exact_exit(-1);
    } else if (strcmp(name, "closed_exact_minimum_exit") == 0) {
        failed = closed_exact_exit(INT64_MIN);
    } else if (strcmp(name, "closed_exact_positive_exit") == 0) {
        failed = closed_exact_exit(1);
    } else if (strcmp(name, "output_order") == 0) {
        failed = output_order();
    } else if (strcmp(name, "whole_lines") == 0) {
        failed = whole_lines();
    } else if (strcmp(name, "flush_before_read") == 0) {
        failed = flush_before_read();
    } else if (strcmp(name, "interrupted_read") == 0) {
        failed = interrupted_read();
    } else if (strcmp(name, "pending_rest") == 0) {
        failed = pending_rest();
    } else if (strcmp(name, "nonblocking_input") == 0) {
        failed = nonblocking_input();
    } else if (strcmp(name, "cancel_while_waiting") == 0) {
        failed = cancel_while_waiting();
    } else if (strcmp(name, "cancel_keeps_partial") == 0) {
        failed = cancel_keeps_partial();
    } else if (strcmp(name, "pending_line_beats_cancel") == 0) {
        failed = pending_line_beats_cancel();
    } else if (strcmp(name, "cancel_partial_grows") == 0) {
        failed = cancel_partial_grows();
    } else if (strcmp(name, "terminal_cancel") == 0) {
        failed = terminal_cancel();
    } else if (strcmp(name, "whole_reads") == 0) {
        failed = whole_reads();
    } else if (strcmp(name, "line_lock_refusal") == 0) {
        failed = line_lock_refusal();
    } else if (strcmp(name, "fifo_stdin_end") == 0) {
        failed = fifo_stdin_end(argv[2]);
    } else if (strcmp(name, "fifo_stdin_cancel") == 0) {
        failed = fifo_stdin_cancel(argv[2]);
    } else if (strcmp(name, "fifo_end_is_final") == 0) {
        failed = fifo_end_is_final(argv[2]);
    } else if (strcmp(name, "cancel_beats_ready_input") == 0) {
        failed = cancel_beats_ready_input();
    } else if (strcmp(name, "devtty_cancel") == 0) {
        failed = devtty_cancel();
    } else if (strcmp(name, "high_cancel_descriptor") == 0) {
        failed = high_cancel_descriptor();
    } else if (strcmp(name, "job_cancel_reaches_read") == 0) {
        failed = job_cancel_reaches_read();
    } else if (strcmp(name, "read_input_discard_returns_typed_and_events") == 0) {
        failed = read_input_discard_returns_typed_and_events();
    }
    return blorp_memory_finish(failed);
}
