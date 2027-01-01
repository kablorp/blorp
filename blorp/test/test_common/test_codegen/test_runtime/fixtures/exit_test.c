/* S3's exit cases (FIBERS_PLAN.md, "S3 results", "Tests for 5c2"): a program with fibers ends as today's does. Printers
 * on fibers print through print's generated job while a subject ends the program with fault or exit_interrupted, in place
 * on its fiber or as its job, or the program returns. Each case runs in a child of this probe, whose alarm() bounds it,
 * and the probe checks how the child ended, its stdout and stderr, and a pty's settings after it. The suite writes
 * exit_runtime.c, the system job suite's runtime: every native's fragment, the scheduler and every generated job.
 *   exit_test cases          lists each case and what it checks
 *   exit_test CASE           runs CASE
 *   exit_test every_but CASE... runs every case but those named, stopping at the first that fails
 * A run that passes exits 0 and prints nothing; one that fails says how each case ended. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* ---- the cases ---------------------------------------------------------------------------------------------------- */

enum subject_wait { WAIT_NONE, WAIT_MID_LINE, WAIT_BLOCKED, WAIT_FLUSH_GATE };   /* what the subject waits for before its end */
enum end { END_NONE, END_FAULT_IN_PLACE, END_FAULT_JOB, END_EXIT_INTERRUPTED_JOB };
enum output { TO_PIPE, TO_UNREAD_PIPE, TO_CLOSED_PIPE, TO_PTY };       /* standard output; standard error is a pipe */
enum terminal { NO_TERMINAL, RAW_MODE, REPORTS_LEFT, REPORTS_AT_EXIT }; /* entered on main; how a scope with reports ends */
struct exit_case {
    const char *name, *checks;
    int printers, lines, width;   /* the printers' fibers, the lines each prints, and each line's bytes */
    enum subject_wait wait;
    enum end end;
    enum output output;
    enum terminal terminal;
    int sigint_blocked, tail_stall;
    int signal, status;           /* the child's end: the signal that ends it, or 0 and its exit status */
};
/* The status a child returns with, once exit_interrupted has returned because SIGINT was blocked. */
enum { RETURNED_STATUS = 130, CLOSED_STATUS = 7 };
static const struct exit_case cases[] = {
    {"fault_in_place_mid_print", "fault on a fiber, while printers are mid-line, ends by SIGABRT with its defect line",
     4, 40, 100, WAIT_MID_LINE, END_FAULT_IN_PLACE, TO_PIPE, NO_TERMINAL, 0, 0, SIGABRT, 0},
    {"fault_job_mid_print", "fault as a job, while printers are mid-line, ends by SIGABRT with its defect line",
     4, 40, 100, WAIT_MID_LINE, END_FAULT_JOB, TO_PIPE, NO_TERMINAL, 0, 0, SIGABRT, 0},
    {"fault_beside_blocked_print", "fault beside a print blocked on a full pipe ends by SIGABRT, since it never flushes",
     2, 400, 4096, WAIT_BLOCKED, END_FAULT_IN_PLACE, TO_UNREAD_PIPE, NO_TERMINAL, 0, 0, SIGABRT, 0},
    {"exit_interrupted_job_mid_print", "exit_interrupted as a job, while printers are mid-line, ends by SIGINT, every line whole",
     4, 40, 100, WAIT_MID_LINE, END_EXIT_INTERRUPTED_JOB, TO_PIPE, NO_TERMINAL, 0, 0, SIGINT, 0},
    {"exit_interrupted_sigint_blocked_job", "exit_interrupted as a job with SIGINT blocked on main returns, as on main",
     4, 40, 100, WAIT_MID_LINE, END_EXIT_INTERRUPTED_JOB, TO_PIPE, NO_TERMINAL, 1, 0, 0, RETURNED_STATUS},
    {"exit_interrupted_terminal_held_job", "exit_interrupted as a job inside raw mode ends by SIGINT with the pty cooked",
     4, 40, 100, WAIT_MID_LINE, END_EXIT_INTERRUPTED_JOB, TO_PTY, RAW_MODE, 0, 0, SIGINT, 0},
    {"exit_interrupted_whole_lines", "a print that starts once exit_interrupted's flush is done cannot cut its line",
     1, 0, 100, WAIT_FLUSH_GATE, END_EXIT_INTERRUPTED_JOB, TO_PIPE, NO_TERMINAL, 0, 0, SIGINT, 0},
    {"normal_exit_helpers_idle", "a normal exit after many print jobs finds every helper idle and prints every line",
     8, 200, 60, WAIT_NONE, END_NONE, TO_PIPE, NO_TERMINAL, 0, 0, 0, 0},
    {"normal_exit_tail_stalled", "a helper stalled after the last completion's unlock does not delay or change the exit",
     4, 50, 60, WAIT_NONE, END_NONE, TO_PIPE, NO_TERMINAL, 0, 1, 0, 0},
    {"normal_exit_closed_stdout", "print jobs to a pipe whose reader has gone leave the program its own status",
     4, 50, 100, WAIT_NONE, END_NONE, TO_CLOSED_PIPE, NO_TERMINAL, 0, 0, 0, CLOSED_STATUS},
    {"report_drain_leave", "a scope's leave drains reports and gives the terminal back on main, with no fiber live",
     4, 20, 60, WAIT_NONE, END_NONE, TO_PTY, REPORTS_LEFT, 0, 0, 0, 0},
    {"report_drain_at_exit", "exit() inside a scope gives the terminal back on main, with no fiber live and no drain",
     4, 20, 60, WAIT_NONE, END_NONE, TO_PTY, REPORTS_AT_EXIT, 0, 0, 0, 0},
};
enum { CASE_COUNT = sizeof cases / sizeof cases[0], MAX_PRINTERS = 8, SUBJECT_LINES = 5 };
static const struct exit_case *the_case;
static pthread_t main_thread;
static int has_reports(void) { return the_case->terminal == REPORTS_LEFT || the_case->terminal == REPORTS_AT_EXIT; }
enum {
    ALARM_SECONDS = 10, BLOCKED_ALARM_SECONDS = 4, /* the child's alarm: a blocked print's or a stalled tail's case hangs if it goes wrong */
    MID_LINE_MS = 5,         /* a printer's stall between the halves of each line, when the subject waits for mid-line */
    BLOCKED_MS = 200,        /* how long a printer's write must have waited before the subject takes it as blocked */
    GATE_MS = 300,           /* how long exit_interrupted's flush waits for the racing print's half line */
    RACER_WAIT_MS = 5000,    /* how long the racing print waits after its half line: past the child's end */
    PRINTERS_WAIT_MS = 3000, /* how long the subject waits for a printer to reach its state */
    NOT_REACHED_EXIT = 90, FAULT_RETURNED_EXIT = 92
};
#define DEFECT "blorp: process runtime defect: exit test fault\n"
/* The leave escapes of a scope with mouse clicks and focus reports, which the pty's output must end with. */
#define REPORTS_LEAVE "\x1b[?1004l\x1b[?1006l\x1b[?1000l\x1b[?7h\x1b[?1049l\x1b[?25h"

/* ---- what the runtime's calls pass through ------------------------------------------------------------------------ */

static long long now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
static void sleep_ms(int milliseconds) {
    struct timespec left = {milliseconds / 1000, (long)(milliseconds % 1000) * 1000000L};
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {}
}
/* A line on stderr by write(2), so that a report never waits on stdio's locks. */
static void say(const char *format, ...) {
    char line[512];
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    if (length > 0) (void)!write(STDERR_FILENO, line, (size_t)length < sizeof line ? (size_t)length : sizeof line - 1);
}
/* A printer's line ('p', or 'q' for the racing print) writes half, then, with the subject waiting for mid-line, stalls
 * before the rest; the racing print flushes its half and waits past the child's end. With the tail stall armed, the
 * subject's last line ('s') waits for the carrier to sleep, so that its completion notifies it. */
static atomic_int printers_in_write, flushed, half_written, racer_locking, helpers_started, cooked, drains, tail_stalled;
static atomic_llong write_entered_ms;
static pthread_mutex_t *_Atomic tail_mutex;
static void await_carrier_asleep(void);
static size_t probe_fwrite(const void *bytes, size_t size, size_t count, FILE *stream) {
    const char tag = stream == stdout && size == 1 && count > 1 ? ((const char *)bytes)[0] : 0;
    if (tag == 's' && atomic_load(&tail_mutex) != NULL) await_carrier_asleep();
    if (tag != 'p' && tag != 'q') return fwrite(bytes, size, count, stream);
    atomic_store(&write_entered_ms, now_ms());
    atomic_fetch_add(&printers_in_write, 1);
    size_t written = fwrite(bytes, 1, count / 2, stream);
    if (tag == 'q') {
        fflush(stream);
        atomic_store(&half_written, 1);
        sleep_ms(RACER_WAIT_MS);
    } else if (the_case->wait == WAIT_MID_LINE) {
        sleep_ms(MID_LINE_MS);
    }
    written += fwrite((const char *)bytes + count / 2, 1, count - count / 2, stream);
    atomic_fetch_sub(&printers_in_write, 1);
    return written;
}
/* The flush gate: once exit_interrupted's flush of stdout is done, the racing print may start, and the flush returns
 * once that print's half line is out, or after GATE_MS. By then the racing print must have written its half line or
 * reached stdout's lock, the one lock of stdout once the gate is open, or the case did not race. */
static int probe_fflush(FILE *stream) {
    const int result = fflush(stream);
    if (stream == stdout && the_case->wait == WAIT_FLUSH_GATE && !atomic_exchange(&flushed, 1)) {
        for (const long long until = now_ms() + GATE_MS; !atomic_load(&half_written) && now_ms() < until;) sleep_ms(1);
        if (!atomic_load(&half_written) && !atomic_load(&racer_locking)) say("the racing print never reached stdout's lock\n");
    }
    return result;
}
static void probe_flockfile(FILE *stream) {
    if (stream == stdout && atomic_load(&flushed)) atomic_store(&racer_locking, 1);
    flockfile(stream);
}
static int probe_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument) {
    atomic_fetch_add(&helpers_started, 1);
    return pthread_create(thread, attributes, routine, argument);
}
/* Armed with the carrier's idle mutex before the last job: the helper whose completion's notify unlocks it stalls
 * there, in its tail, after the waiter is queued and the helper is back on the idle list. It records the stall before the
 * unlock, which lets the carrier run on to the exit before the helper runs again. The stall never ends: an exit that waits
 * for the helper hangs until the alarm, where a limit on the case's time would also fail on a host that pauses. */
static int probe_pthread_mutex_unlock(pthread_mutex_t *mutex) {
    pthread_mutex_t *armed = atomic_load(&tail_mutex);
    const int stalls = armed == mutex && !pthread_equal(pthread_self(), main_thread) && atomic_compare_exchange_strong(&tail_mutex, &armed, NULL);
    if (stalls) atomic_store(&tail_stalled, 1);
    const int result = pthread_mutex_unlock(mutex);
    while (stalls) pause();
    return result;
}
/* A terminal give-back's settings, and the leave's report drain, which in a scope with reports must run on main with no
 * fiber live. Defined after the runtime, whose scheduler they read. */
static int probe_tcsetattr(int descriptor, int when, const struct termios *settings);
#ifdef __APPLE__
static int probe_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout);
#define select probe_select
#else
static int probe_poll(struct pollfd *descriptors, nfds_t count, int timeout);
#define poll probe_poll
#endif
#define fwrite probe_fwrite
#define fflush probe_fflush
#define flockfile probe_flockfile
#define pthread_create probe_pthread_create
#define pthread_mutex_unlock probe_pthread_mutex_unlock
#define tcsetattr probe_tcsetattr
#include "exit_runtime.c"
#undef fwrite
#undef fflush
#undef flockfile
#undef pthread_create
#undef pthread_mutex_unlock
#undef tcsetattr
#undef select
#undef poll

/* The carrier counts itself a sleeper, then looks at the epoch once more, holding the mutex until it waits. So a count
 * read without the mutex may be of a carrier that will find the epoch moved, and go on to the exit with no notify. */
static void await_carrier_asleep(void) {
    for (const long long until = now_ms() + PRINTERS_WAIT_MS;; sleep_ms(1)) {
        pthread_mutex_lock(&blorp_inbox.idle.sleep);
        const int asleep = atomic_load(&blorp_inbox.idle.sleepers) != 0;
        pthread_mutex_unlock(&blorp_inbox.idle.sleep);
        if (asleep) return;
        if (now_ms() >= until) break;
    }
    say("the carrier never slept\n");
    _exit(NOT_REACHED_EXIT);
}
static void note_exit_step(const char *step, atomic_int *count) {
    atomic_fetch_add(count, 1);
    if (has_reports() && (!pthread_equal(pthread_self(), main_thread) || atomic_load(&blorp_fibers_live) != 0))
        say("%s ran off main or with fibers live\n", step);
}
static int probe_tcsetattr(int descriptor, int when, const struct termios *settings) {
    if ((settings->c_lflag & ICANON) != 0) note_exit_step("the give-back", &cooked);
    return tcsetattr(descriptor, when, settings);
}
#ifdef __APPLE__
static int probe_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout) {
    if (timeout != NULL && timeout->tv_usec == BLORP_TERMINAL_REPORT_DRAIN_MS * 1000) note_exit_step("the report drain", &drains);
    return select(count, readable, writable, failed, timeout);
}
#else
static int probe_poll(struct pollfd *descriptors, nfds_t count, int timeout) {
    if (count == 1 && descriptors[0].fd == STDIN_FILENO && timeout == BLORP_TERMINAL_REPORT_DRAIN_MS) note_exit_step("the report drain", &drains);
    return poll(descriptors, count, timeout);
}
#endif

/* ---- the child ---------------------------------------------------------------------------------------------------- */

/* On a fiber: lets the carrier run the others once before continuing. */
static void yield(void) {
    blorp_task_yield(blorp_task_running_get());
}
/* "<tag><who> <seq> " padded with dots to the case's width; print adds the newline. */
static void print_line(char tag, int who, int seq) {
    char line[8192];
    int length = snprintf(line, sizeof line, "%c%d %d ", tag, who, seq);
    while (length < the_case->width) line[length++] = '.';
    struct blorp_string *const text = blorp_string_from_bytes(line, length);
    (void)blorp_string_print_call(text);
    blorp_string_release(text);
}
static atomic_int printers_done;
static void printer(void *argument) {
    const int who = (int)(intptr_t)argument;
    if (who == 0 && the_case->wait == WAIT_FLUSH_GATE) {
        while (!atomic_load(&flushed)) yield();
        print_line('q', 0, 0);
        return;
    }
    for (int seq = 0; seq < the_case->lines; seq++) print_line('p', who, seq);
    atomic_fetch_add(&printers_done, 1);
}
static void wait_for_printers(void) {
    for (const long long until = now_ms() + PRINTERS_WAIT_MS; now_ms() < until; yield()) {
        const int inside = atomic_load(&printers_in_write) > 0;
        if (the_case->wait == WAIT_MID_LINE && inside) return;
        if (inside && now_ms() - atomic_load(&write_entered_ms) > BLOCKED_MS) return;
    }
    say("no printer reached the state the subject waits for\n");
    _exit(NOT_REACHED_EXIT);
}
/* Once no job is left: whether every helper has finished its last job's tail, and so waits for another. One still in its
 * tail could take the tail stall meant for the last job, and be handed that job too, which would then never run. */
static int helpers_past_tails(void) {
    int past = 1;
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    for (struct blorp_helper *helper = blorp_blocking_pool.idle; helper != NULL; helper = helper->next_idle)
        past = past && atomic_load(&helper->idle.sleepers) != 0;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return past;
}
static void subject(void *argument) {
    (void)argument;
    const int lines = the_case->wait == WAIT_BLOCKED ? 0 : SUBJECT_LINES;
    for (int seq = 0; seq < lines; seq++) {
        /* The tail stall is armed for the program's last job: this line, once every printer and every helper is done. */
        if (the_case->tail_stall && seq == lines - 1) {
            while (atomic_load(&printers_done) < the_case->printers || !helpers_past_tails()) yield();
            atomic_store(&tail_mutex, &blorp_inbox.idle.sleep);
        }
        print_line('s', 0, seq);
    }
    if (the_case->wait == WAIT_MID_LINE || the_case->wait == WAIT_BLOCKED) wait_for_printers();
    int64_t error = 0;
    struct blorp_string *const message = blorp_string_from_bytes("exit test fault", 15);
    if (the_case->end == END_FAULT_IN_PLACE) (void)blorp_process_fault(message, &error);
    if (the_case->end == END_FAULT_JOB) (void)blorp_process_fault_call(message, &error);
    if (the_case->end == END_FAULT_IN_PLACE || the_case->end == END_FAULT_JOB) {
        say("fault returned\n");
        _exit(FAULT_RETURNED_EXIT);
    }
    blorp_string_release(message);
    if (the_case->end != END_EXIT_INTERRUPTED_JOB) return;
    (void)blorp_process_exit_interrupted_call(&error);
    char line[64];
    const int length = snprintf(line, sizeof line, "r0 returned %lld", (long long)error);
    struct blorp_string *const text = blorp_string_from_bytes(line, length);
    (void)blorp_string_print_call(text);
    blorp_string_release(text);
}
/* Registered first, so it runs last: after the terminal's exit handler and stdout's close. Every helper started must be
 * on the idle list or, once its idle wait gave up, the retired one, none handed a job, and nothing queued; a tail stall
 * must have begun; and the exit steps of a scope with reports must have run, the drain only on a leave. */
static void check_at_exit(void) {
    int idle = 0, handed = 0, retired = 0;
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    for (const struct blorp_helper *helper = blorp_blocking_pool.idle; helper != NULL; helper = helper->next_idle) {
        idle++;
        handed += helper->handed != NULL;
    }
    for (const struct blorp_helper *helper = blorp_blocking_pool.retired; helper != NULL; helper = helper->next_idle) retired++;
    const int queued = blorp_blocking_pool.queued != NULL;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    const int carriers = blorp_carrier_count_get();
    const int worker_carriers = carriers > 1 ? carriers - 1 : 0;
    const int started_helpers = atomic_load(&helpers_started) - worker_carriers;
    if (idle + retired != started_helpers || handed != 0 || queued)
        say("at exit: %d helpers, %d idle, %d retired, %d handed a job, %d queued\n", started_helpers, idle,
            retired, handed, queued);
    if (the_case->tail_stall && !atomic_load(&tail_stalled)) say("at exit: no helper was stalled in its tail\n");
    if (has_reports() && (atomic_load(&cooked) == 0 || (atomic_load(&drains) != 0) != (the_case->terminal == REPORTS_LEFT)))
        say("at exit: %d give-backs and %d report drains\n", atomic_load(&cooked), atomic_load(&drains));
}
static int child_main(void) {
    if (the_case->tail_stall) setenv("BLORP_THREADS", "1", 1);
    alarm(the_case->wait == WAIT_BLOCKED ? BLOCKED_ALARM_SECONDS : ALARM_SECONDS);
    main_thread = pthread_self();
    if (the_case->sigint_blocked) {
        sigset_t interrupt;
        sigemptyset(&interrupt);
        sigaddset(&interrupt, SIGINT);
        pthread_sigmask(SIG_BLOCK, &interrupt, NULL);
    }
    blorp_memory_start();
    blorp_blocking_start();
    atexit(check_at_exit);
    int64_t error = 0;
    const int modes = BLORP_TERMINAL_MODE_MOUSE_CLICKS | BLORP_TERMINAL_MODE_FOCUS;
    const uint8_t entered = the_case->terminal == RAW_MODE ? blorp_terminal_enter_raw_mode(&error)
                            : has_reports() ? blorp_terminal_enter_screen_modes(modes, &error) : BLORP_FS_SUCCEEDED;
    if (entered != BLORP_FS_SUCCEEDED) {
        say("terminal entry failed: %lld\n", (long long)error);
        return NOT_REACHED_EXIT;
    }
    struct blorp_scope scope;
    struct blorp_task tasks[MAX_PRINTERS + 1];
    blorp_scope_open(&scope);
    for (int who = 0; who < the_case->printers; who++) blorp_scope_start(&scope, &tasks[who], printer, (void *)(intptr_t)who);
    blorp_scope_start(&scope, &tasks[the_case->printers], subject, NULL);
    blorp_scope_wait(&scope);
    if (the_case->terminal == REPORTS_AT_EXIT) exit(the_case->status);
    if (the_case->terminal == REPORTS_LEFT) (void)blorp_terminal_leave(&error);
    return blorp_memory_finish(the_case->status);
}

/* ---- the parent ------------------------------------------------------------------------------------------------- */

enum { OUTPUT_CAPACITY = 1 << 20, POLL_MS = 10 };
struct run {
    int status;
    long long elapsed_ms;
    char out[OUTPUT_CAPACITY], err[OUTPUT_CAPACITY];
    size_t out_length, err_length;
    struct termios before, after;
};
static struct run run;
/* Reads what `descriptor`, which does not block, holds now. */
static void take(int descriptor, char *buffer, size_t *length) {
    char chunk[4096];
    ssize_t got;
    while (descriptor >= 0 && (got = read(descriptor, chunk, sizeof chunk)) > 0) {
        const size_t kept = (size_t)got < OUTPUT_CAPACITY - *length ? (size_t)got : OUTPUT_CAPACITY - *length;
        memcpy(buffer + *length, chunk, kept);
        *length += kept;
    }
}
static int private_end(int descriptor) {
    (void)fcntl(descriptor, F_SETFL, fcntl(descriptor, F_GETFL) | O_NONBLOCK);
    (void)fcntl(descriptor, F_SETFD, FD_CLOEXEC);
    return descriptor;
}
/* Runs the case in a child, collecting its output until it ends; an unread pipe is read only after its end. */
static void run_child(void) {
    int out[2] = {-1, -1}, err[2], terminal = -1;
    if (the_case->output == TO_PTY) {
        terminal = posix_openpt(O_RDWR | O_NOCTTY);
        if (terminal < 0 || grantpt(terminal) != 0 || unlockpt(terminal) != 0) abort();
        out[1] = open(ptsname(terminal), O_RDWR | O_NOCTTY);
        out[0] = private_end(terminal);
        if (out[1] < 0 || tcgetattr(out[1], &run.before) != 0) abort();
    } else if (pipe(out) != 0) {
        abort();
    }
    if (pipe(err) != 0) abort();
    if (the_case->output == TO_CLOSED_PIPE) {
        (void)close(out[0]);
        out[0] = -1;
    }
    const long long started = now_ms();
    const pid_t child = fork();
    if (child == 0) {
        /* The pty is standard input and output, not the controlling terminal, so job control is off, as in S3. */
        if (terminal >= 0 && dup2(out[1], STDIN_FILENO) < 0) _exit(NOT_REACHED_EXIT);
        if (dup2(out[1], STDOUT_FILENO) < 0 || dup2(err[1], STDERR_FILENO) < 0) _exit(NOT_REACHED_EXIT);
        exit(child_main());
    }
    (void)close(err[1]);
    const int unread = the_case->output == TO_UNREAD_PIPE;
    if (out[0] >= 0) (void)private_end(out[0]);
    (void)private_end(err[0]);
    if (terminal < 0) (void)close(out[1]);
    for (pid_t waited = 0; waited != child;) {
        struct pollfd ready[2] = {{unread ? -1 : out[0], POLLIN, 0}, {err[0], POLLIN, 0}};
        (void)poll(ready, 2, POLL_MS);
        take(unread ? -1 : out[0], run.out, &run.out_length);
        take(err[0], run.err, &run.err_length);
        waited = waitpid(child, &run.status, WNOHANG);
        if (waited < 0 && errno != EINTR) abort();
    }
    run.elapsed_ms = now_ms() - started;
    take(out[0], run.out, &run.out_length);
    take(err[0], run.err, &run.err_length);
    if (terminal >= 0 && tcgetattr(out[1], &run.after) != 0) abort();
}
/* Drops a pty's carriage returns and escape sequences, keeping the lines. */
static void plain_lines(void) {
    size_t kept = 0;
    for (size_t at = 0; at < run.out_length; at++) {
        if (run.out[at] == '\x1b' && at + 1 < run.out_length && run.out[at + 1] == '[') {
            for (at += 2; at < run.out_length && !(run.out[at] >= '@' && run.out[at] <= '~'); at++) {}
        } else if (run.out[at] != '\r') {
            run.out[kept++] = run.out[at];
        }
    }
    run.out_length = kept;
}
/* The digits at `*at`, then a space; -1 if there are none. */
static int number_at(const char *line, size_t length, size_t *at) {
    int value = 0;
    const size_t start = *at;
    while (*at < length && line[*at] >= '0' && line[*at] <= '9' && value < 1000000) value = value * 10 + (line[(*at)++] - '0');
    if (*at == start || *at >= length || line[(*at)++] != ' ') return -1;
    return value;
}
/* What the child printed is whole: each line one a printer, the racing print or the subject wrote, each writer's in
 * order with none missing before its last, and no cut line at the end. With `complete`, every line is out; with
 * `returned`, the subject's line saying exit_interrupted returned. */
static const char *lines_problem(int complete, int returned) {
    int next[MAX_PRINTERS + 2] = {0}, said_returned = 0;
    size_t start = 0;
    for (size_t at = 0; at < run.out_length; at++) {
        if (run.out[at] != '\n') continue;
        const char *const line = run.out + start;
        const size_t length = at - start;
        start = at + 1;
        if (length == strlen("r0 returned 0") && memcmp(line, "r0 returned 0", length) == 0) {
            said_returned++;
            continue;
        }
        size_t used = 1;
        const int who = number_at(line, length, &used), seq = number_at(line, length, &used);
        const int writer = line[0] == 'p' ? who : line[0] == 'q' ? MAX_PRINTERS : line[0] == 's' ? MAX_PRINTERS + 1 : -1;
        if (writer < 0 || who < 0 || who >= MAX_PRINTERS || seq != next[writer]++ || (int)length != the_case->width) return "a line out of form or order";
        for (; used < length; used++)
            if (line[used] != '.') return "a line out of form";
    }
    if (start != run.out_length) return "a cut line at the end";
    if (said_returned != returned) return "the subject's returned line missing, or unexpected";
    if (next[MAX_PRINTERS + 1] != SUBJECT_LINES) return "the subject's lines missing";
    for (int who = 0; complete && who < the_case->printers; who++)
        if (next[who] != the_case->lines) return "a printer's lines missing";
    return NULL;
}
static int cooked_again(void) {
    const tcflag_t local = ICANON | ECHO | IEXTEN, input = IXON | ICRNL;
    return (run.after.c_lflag & local) == (run.before.c_lflag & local) && (run.after.c_iflag & input) == (run.before.c_iflag & input) &&
           run.after.c_cc[VMIN] == run.before.c_cc[VMIN] && run.after.c_cc[VTIME] == run.before.c_cc[VTIME];
}
/* Checks the case's run; on a difference, says what it expected and how the child ended. */
static int check_run(void) {
    const int fault = the_case->end == END_FAULT_IN_PLACE || the_case->end == END_FAULT_JOB;
    const int ended = the_case->signal != 0 ? WIFSIGNALED(run.status) && WTERMSIG(run.status) == the_case->signal
                                            : WIFEXITED(run.status) && WEXITSTATUS(run.status) == the_case->status;
    const char *const expected_stderr = fault ? DEFECT : "";
    const int stderr_as_expected = run.err_length == strlen(expected_stderr) && memcmp(run.err, expected_stderr, run.err_length) == 0;
    if (the_case->output == TO_PTY) {
        const size_t leave = strlen(REPORTS_LEAVE);
        if (has_reports() && (run.out_length < leave || memcmp(run.out + run.out_length - leave, REPORTS_LEAVE, leave) != 0)) {
            say("%s: the terminal's output does not end with the leave escapes\n", the_case->name);
            return 1;
        }
        plain_lines();
    }
    const char *problem = !ended ? "a different end" : !stderr_as_expected ? "a different stderr" : NULL;
    if (problem == NULL && !fault && the_case->output != TO_CLOSED_PIPE)
        problem = lines_problem(the_case->signal == 0, the_case->end == END_EXIT_INTERRUPTED_JOB && the_case->signal == 0);
    if (problem == NULL && the_case->output == TO_PTY && !cooked_again()) problem = "the pty left raw";
    if (problem == NULL) return 0;
    say("%s: %s; expected %s %d, got %s %d after %lld ms, stderr [%.*s], %zu bytes of stdout ending [%.*s]\n",
        the_case->name, problem, the_case->signal != 0 ? "signal" : "exit", the_case->signal != 0 ? the_case->signal : the_case->status,
        WIFSIGNALED(run.status) ? "signal" : "exit", WIFSIGNALED(run.status) ? WTERMSIG(run.status) : WEXITSTATUS(run.status),
        run.elapsed_ms, (int)(run.err_length < 300 ? run.err_length : 300), run.err, run.out_length,
        (int)(run.out_length < 120 ? run.out_length : 120), run.out + (run.out_length < 120 ? 0 : run.out_length - 120));
    return 1;
}
static int run_case(const struct exit_case *exit_case) {
    the_case = exit_case;
    memset(&run, 0, sizeof run);
    run_child();
    return check_run();
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "cases") == 0) {
        for (int index = 0; index < CASE_COUNT; index++) printf("%s\t%s\n", cases[index].name, cases[index].checks);
        return 0;
    }
    const int every_but = argc >= 3 && strcmp(argv[1], "every_but") == 0;
    if (argc != 2 && !every_but) return 2;
    int found = 0, failed = 0;
    for (int index = 0; index < CASE_COUNT && !failed; index++) {
        int named = 0;
        for (int argument = every_but ? 2 : 1; argument < argc; argument++) named |= strcmp(cases[index].name, argv[argument]) == 0;
        if (named == every_but) continue;
        found++;
        failed = run_case(&cases[index]);
    }
    return found == 0 ? 2 : failed;
}
