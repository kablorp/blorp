/* Native probe of the terminal natives: raw mode's and the alternate screen's entry, the leave, read_input, the
 * size, and every restore of the terminal, Ctrl-Z, fg and bg included (TERMINAL_INPUT_PLAN.md, "Tests"). It is
 * built with the unmodified production fragments and the List layouts a program that uses them emits. Each case is
 * one argument, after which comes a directory the case may use; a case that passes returns 0 and prints nothing on
 * standard output.
 *
 * A terminal is a pseudo-terminal from posix_openpt: the case keeps the controller, the side a terminal window
 * holds, and puts the terminal on descriptor 0, and on 1 where the case needs it. Opened with O_NOCTTY it is not
 * the controlling terminal, so job control is off, as the runtime accepts for one. A case that must see a process
 * end forks a child and checks the terminal after the child has gone.
 *
 * A case with job control is a session (lead_the_terminal_session): a minimal shell leads it, with the terminal
 * as its controlling one, runs the program in a group of its own, types at the controller, and checks what a shell
 * sees. The case drains the controller, and tears down every group it started with SIGKILL, then SIGCONT, since a
 * stopped process ignores its own alarm. Every process has an alarm, and the case's tears down before it fails. */
#define _POSIX_C_SOURCE 200809L
/* posix_openpt and TIOCSCTTY need these on glibc, as in process_child.c: the prelude in the included runtime sets
 * them too, but after the headers below have fixed the macros. */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* These calls are renamed around the included runtime, as blorp/AGENTS.md's "The direct C exception" allows
 * (G33). Each wrapper records the call, then passes it through, returns an injected failure, or acts once before
 * passing it through, to make one interleaving deterministic: a stall, which first writes a byte to
 * `stall_notice`, waits for the terminal to be held again or waits for standard input to have a byte, or a flush of
 * the input queue. A handler on any thread
 * may call them, so their state is atomic. */
static int probe_tcsetattr(int descriptor, int action, const struct termios *settings);
static int probe_poll(struct pollfd *descriptors, nfds_t count, int timeout);
static ssize_t probe_read(int descriptor, void *bytes, size_t length);
static int probe_sigaction(int number, const struct sigaction *action, struct sigaction *old);
static pid_t probe_getpid(void);
#define tcsetattr probe_tcsetattr
#define getpid probe_getpid
#define poll probe_poll
#define read probe_read
/* Function-like, so `struct sigaction` keeps its name. */
#define sigaction(number, action, old) probe_sigaction(number, action, old)
/* macOS's readiness wait selects, and Linux's polls. */
#ifdef __APPLE__
static int probe_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout);
#define select probe_select
#endif
#include "terminal_runtime.c"
#undef tcsetattr
#undef poll
#undef read
#undef sigaction
#undef getpid
#ifdef __APPLE__
#undef select
#endif

static atomic_int setting_calls;
/* The next calls fail with EINTR and change nothing. */
static atomic_int setting_interruptions;
/* The next tcsetattr that gives the cooked settings back, or that sets raw ones, stalls first. */
static atomic_int stall_cooked_setting;
static atomic_int stall_raw_setting;
static atomic_int stall_notice = -1;
static atomic_int stall_milliseconds;
/* The runtime's waits on a descriptor: of standard input, which read_input and the line reads make, and of the wake
 * pipe, which an entry makes for a stop in flight. Also the longest sleep one asked for, in milliseconds rounded up.
 * The claim's poll, of no descriptor, is not one. */
static atomic_int input_waits;
static atomic_int wake_ready_waits;
static _Atomic int64_t longest_sleep;
/* The next waits fail with EINTR at once. */
static atomic_int wait_interruptions;
/* On this thread, the next SIG_DFL for SIGTSTP, a stop's default action just before its raise, stalls first: for
 * stall_milliseconds, or, after writing to stall_notice, until an entry waits for the stop in flight, or until a byte
 * arrives on default_stop_waits_for_a_byte, which another thread writes. */
static _Thread_local int stall_default_stop;
static _Thread_local int default_stop_waits_for_an_entry;
static _Thread_local int default_stop_waits_for_a_byte = -1;
/* On this thread, the next re-install of the stop handler, a stop's first act after its continue, stalls first: for
 * stall_milliseconds, or until a byte arrives on reinstall_waits_for_a_byte, which another thread's stall writes. */
static _Thread_local int stall_reinstall;
static _Thread_local int reinstall_waits_for_a_byte = -1;
/* On this thread, the next getpid, a handler's first system call, stalls until a continue has ended a stop:
 * stops_ended has moved past `resume_baseline`. The handler has begun, and is frozen. */
static _Thread_local int getpid_waits_for_a_continue;
/* On this thread, the next poll of a waiting claim stalls until the program holds the terminal again after a continue
 * that ended a stop: stops_ended has moved past `resume_baseline`. */
static _Thread_local int claim_waits_for_a_resume;
static int resume_baseline;
/* On this thread, the next wait of standard input first stalls until standard input has a byte to read. A case sets
 * it just before leaving, so the wait is leave's drain and the byte another thread's in-flight report: then the drain
 * finds the report however late that thread runs. */
static _Thread_local int drain_waits_for_input;
/* The next read of standard input flushes its queue first, as a Ctrl-Z or a give-back can between a ready wait
 * and the read. */
static atomic_int flush_before_read;
/* The bytes the runtime's reads have taken from standard input. */
static atomic_int input_bytes_read;

/* How long a conditional stall waits at most, in milliseconds. */
enum { EVENT_MILLISECONDS_FOR_STALLS = 5000 };

static int take_one(atomic_int *count) {
    int seen = atomic_load(count);
    while (seen > 0 && !atomic_compare_exchange_weak(count, &seen, seen - 1)) {
    }
    return seen > 0;
}

/* Async-signal-safe, as is every stall, since they run inside the handlers. */
static void notify_stall(void) {
    const int notice = atomic_load(&stall_notice);
    if (notice >= 0) {
        const ssize_t written = write(notice, "s", 1);
        (void)written;
    }
}

static void stall(void) {
    notify_stall();
    (void)poll(NULL, 0, atomic_load(&stall_milliseconds));
}

static char hear_within(int descriptor, int milliseconds);

static int probe_tcsetattr(int descriptor, int action, const struct termios *settings) {
    atomic_fetch_add(&setting_calls, 1);
    if (take_one(&setting_interruptions)) {
        errno = EINTR;
        return -1;
    }
    const int raw = (settings->c_lflag & ICANON) == 0;
    if (raw ? atomic_exchange(&stall_raw_setting, 0) : atomic_exchange(&stall_cooked_setting, 0)) {
        stall();
    }
    return tcsetattr(descriptor, action, settings);
}

static void record_sleep(int64_t milliseconds) {
    int64_t longest = atomic_load(&longest_sleep);
    while (milliseconds > longest && !atomic_compare_exchange_weak(&longest_sleep, &longest, milliseconds)) {
    }
}

/* Until standard input has a byte to read, or at most a few seconds. Standard input is a pty's device, which macOS
 * polls, as until_readable relies on: its POLLNVAL, which makes the runtime select there, is /dev/tty's. */
static void until_input_arrives(void) {
    struct pollfd wait = {STDIN_FILENO, POLLIN, 0};
    (void)poll(&wait, 1, EVENT_MILLISECONDS_FOR_STALLS);
}

#ifdef __APPLE__
static int probe_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout) {
    atomic_fetch_add(&input_waits, 1);
    if (timeout != NULL) {
        record_sleep((int64_t)timeout->tv_sec * 1000 + ((int64_t)timeout->tv_usec + 999) / 1000);
    }
    if (take_one(&wait_interruptions)) {
        errno = EINTR;
        return -1;
    }
    if (drain_waits_for_input && readable != NULL && FD_ISSET(STDIN_FILENO, readable)) {
        drain_waits_for_input = 0;
        until_input_arrives();
    }
    return select(count, readable, writable, failed, timeout);
}
#endif

/* Until the program holds the terminal again after a continue past `resume_baseline`, or at most a few seconds. */
static void until_resumed(void) {
    for (int waited = 0; waited < EVENT_MILLISECONDS_FOR_STALLS; waited++) {
        if (atomic_load(&blorp_terminal.phase) == BLORP_TERMINAL_HELD &&
            atomic_load(&blorp_terminal.stops_ended) != resume_baseline) {
            return;
        }
        (void)poll(NULL, 0, 1);
    }
}

/* Until a continue past `resume_baseline` has counted, whoever holds the terminal, or at most a few seconds. */
static void until_continued(void) {
    for (int waited = 0; waited < EVENT_MILLISECONDS_FOR_STALLS; waited++) {
        if (atomic_load(&blorp_terminal.stops_ended) != resume_baseline) {
            return;
        }
        (void)poll(NULL, 0, 1);
    }
}

/* Until a wait of the runtime's, here an entry's, has begun, or at most a few seconds. */
static void until_an_entry_waits(void) {
    for (int waited = 0; waited < EVENT_MILLISECONDS_FOR_STALLS; waited++) {
        if (atomic_load(&input_waits) > 0) {
            return;
        }
        (void)poll(NULL, 0, 1);
    }
}

static int probe_poll(struct pollfd *descriptors, nfds_t count, int timeout) {
    if (count == 0 && claim_waits_for_a_resume) {
        claim_waits_for_a_resume = 0;
        until_resumed();
    }
    if (count > 0) {
        atomic_fetch_add(&input_waits, 1);
        if (timeout >= 0) {
            record_sleep(timeout);
        }
        if (take_one(&wait_interruptions)) {
            errno = EINTR;
            return -1;
        }
        if (drain_waits_for_input && descriptors[0].fd == STDIN_FILENO) {
            drain_waits_for_input = 0;
            until_input_arrives();
        }
    }
    const int result = poll(descriptors, count, timeout);
    if (count == 1 && descriptors[0].fd == blorp_terminal.wake[0] && result > 0) {
        atomic_fetch_add(&wake_ready_waits, 1);
    }
    return result;
}

static pid_t probe_getpid(void) {
    if (getpid_waits_for_a_continue) {
        getpid_waits_for_a_continue = 0;
        until_continued();
    }
    return getpid();
}

static int probe_sigaction(int number, const struct sigaction *action, struct sigaction *old) {
    const int sets_sigtstp = number == SIGTSTP && action != NULL && (action->sa_flags & SA_SIGINFO) == 0;
    if (sets_sigtstp && action->sa_handler == SIG_DFL && stall_default_stop) {
        stall_default_stop = 0;
        stall();
    }
    if (sets_sigtstp && action->sa_handler == SIG_DFL && default_stop_waits_for_an_entry) {
        default_stop_waits_for_an_entry = 0;
        notify_stall();
        until_an_entry_waits();
    }
    if (sets_sigtstp && action->sa_handler == SIG_DFL && default_stop_waits_for_a_byte >= 0) {
        const int notice = default_stop_waits_for_a_byte;
        default_stop_waits_for_a_byte = -1;
        notify_stall();
        (void)hear_within(notice, EVENT_MILLISECONDS_FOR_STALLS);
    }
    if (sets_sigtstp && action->sa_handler == blorp_terminal_on_stop && stall_reinstall) {
        stall_reinstall = 0;
        stall();
    }
    if (sets_sigtstp && action->sa_handler == blorp_terminal_on_stop && reinstall_waits_for_a_byte >= 0) {
        const int notice = reinstall_waits_for_a_byte;
        reinstall_waits_for_a_byte = -1;
        (void)hear_within(notice, EVENT_MILLISECONDS_FOR_STALLS);
    }
    return sigaction(number, action, old);
}

static ssize_t probe_read(int descriptor, void *bytes, size_t length) {
    if (descriptor == STDIN_FILENO && take_one(&flush_before_read)) {
        (void)tcflush(STDIN_FILENO, TCIFLUSH);
    }
    const ssize_t received = read(descriptor, bytes, length);
    if (descriptor == STDIN_FILENO && received > 0) {
        atomic_fetch_add(&input_bytes_read, (int)received);
    }
    return received;
}

typedef struct blorp_l_0_b *bytes_list;
typedef struct blorp_l_0_s *strings_list;

/* The codes the library decodes, as literals, independently of the runtime's enums: an entry's error tags, the
 * reply's tag byte, and run's TerminalHeld, tag 8 with detail 0. */
enum { INPUT_NOT_A_TERMINAL_CODE = 1, IN_USE_CODE = 2, OUTPUT_NOT_A_TERMINAL_CODE = 3, CHILD_RUNNING_CODE = 4 };
enum { TYPED = 0, NOTHING_YET = 1, RESUMED = 2, END_OF_INPUT = 3, RESIZED = 4 };
enum { TERMINAL_HELD_CODE = 8 };
enum {
    MODE_MOUSE_CLICKS = 2,
    MODE_MOUSE_DRAGS = 4,
    MODE_MOUSE_MOTION = 8,
    MODE_PASTE = 16,
    MODE_FOCUS = 32
};
enum { NANOSECONDS_PER_MILLISECOND = 1000000, A_DAY_IN_MILLISECONDS = 86400000 };
/* Every process a case starts ends within these, so a missing restore or wake fails the case instead of hanging
 * it. A session's waits for an event are shorter, so its shell reports first. */
enum { CASE_ALARM_SECONDS = 40, CHILD_ALARM_SECONDS = 20, EVENT_MILLISECONDS = 5000 };
/* xterm's alternate screen, cursor, auto-wrap and modes, as literals, independently of the runtime's escapes. */
#define ENTER_SCREEN "\x1b[?1049h\x1b[?25l\x1b[?7l"
#define LEAVE_SCREEN "\x1b[?7h\x1b[?1049l\x1b[?25h"
#define ENTER_CLICKS "\x1b[?1000h\x1b[?1006h"
#define LEAVE_CLICKS "\x1b[?1006l\x1b[?1000l"
#define ENTER_DRAGS "\x1b[?1002h\x1b[?1006h"
#define LEAVE_DRAGS "\x1b[?1006l\x1b[?1002l"
#define ENTER_MOTION "\x1b[?1003h\x1b[?1006h"
#define LEAVE_MOTION "\x1b[?1006l\x1b[?1003l"
#define ENTER_PASTE "\x1b[?2004h"
#define LEAVE_PASTE "\x1b[?2004l"
#define ENTER_FOCUS "\x1b[?1004h"
#define LEAVE_FOCUS "\x1b[?1004l"
/* A marker a case or its shell writes to the terminal: once the controller has given it back, it has given back
 * everything before it. A key that signals discards output the controller has not read, and so does a session's end
 * on Linux, so a session marks before each and checks what its terminal showed up to the last mark. */
#define MARK "|"

/* ---- failing, and tearing down what a case started ---- */

static const char *probe_program = NULL;
static const char *case_name = "";
static pid_t driver = 0;
enum { GROUP_CAPACITY = 16 };
static atomic_int groups[GROUP_CAPACITY];
static atomic_int group_count;

static void say_error(const char *text) {
    size_t length = strlen(text);
    while (length > 0) {
        const ssize_t written = write(STDERR_FILENO, text, length);
        if (written <= 0) {
            return;
        }
        text += written;
        length -= (size_t)written;
    }
}

/* Async-signal-safe: the alarm's handler calls it. */
static void tear_down(void) {
    const int count = atomic_load(&group_count);
    for (int index = 0; index < count; index++) {
        const pid_t group = (pid_t)atomic_load(&groups[index]);
        (void)kill(-group, SIGKILL);
        (void)kill(-group, SIGCONT);
    }
}

/* Async-signal-safe too. A child of the case reports and exits 1; the case tears down first. */
static void fail(const char *what) {
    say_error("terminal_test: ");
    say_error(case_name);
    say_error(": ");
    say_error(what);
    say_error("\n");
    if (getpid() == driver) {
        tear_down();
    }
    _exit(1);
}

#define REQUIRE(condition, what) \
    do { \
        if (!(condition)) { \
            fail(what); \
        } \
    } while (0)

static void on_case_alarm(int number) {
    (void)number;
    fail("timed out");
}

/* Only the case records a group, and only of a process it or its shell started. */
static void started_group(pid_t group) {
    const int index = atomic_fetch_add(&group_count, 1);
    REQUIRE(index < GROUP_CAPACITY, "too many groups");
    atomic_store(&groups[index], (int)group);
}

/* ---- terminals and their settings ---- */

struct terminal {
    int controller;
    int device;
};

static struct terminal open_terminal(void) {
    const int controller = posix_openpt(O_RDWR | O_NOCTTY);
    REQUIRE(controller >= 0, "posix_openpt");
    REQUIRE(grantpt(controller) == 0 && unlockpt(controller) == 0, "grantpt");
    const char *name = ptsname(controller);
    REQUIRE(name != NULL, "ptsname");
    const int device = open(name, O_RDWR | O_NOCTTY);
    REQUIRE(device >= 0, "open the terminal");
    return (struct terminal){controller, device};
}

static void put_on(int descriptor, int target) {
    REQUIRE(dup2(descriptor, target) == target, "dup2");
}

/* A terminal on standard input, and on standard output when `output`. */
static struct terminal terminal_on_input(int output) {
    const struct terminal terminal = open_terminal();
    put_on(terminal.device, STDIN_FILENO);
    if (output) {
        put_on(terminal.device, STDOUT_FILENO);
    }
    return terminal;
}

static struct termios settings_of(int descriptor) {
    struct termios settings;
    REQUIRE(tcgetattr(descriptor, &settings) == 0, "tcgetattr");
    return settings;
}

/* PENDIN and FLUSHO are the line discipline's state, not settings: macOS sets PENDIN when canonical mode comes
 * back on, so a shell that restores its own settings sees it too. */
static const tcflag_t LINE_STATE = PENDIN | FLUSHO;

static int same_settings(const struct termios *left, const struct termios *right) {
    return left->c_iflag == right->c_iflag && left->c_oflag == right->c_oflag && left->c_cflag == right->c_cflag &&
           (left->c_lflag & ~LINE_STATE) == (right->c_lflag & ~LINE_STATE) &&
           memcmp(left->c_cc, right->c_cc, sizeof left->c_cc) == 0;
}

/* Raw is the settings found with ICANON, ECHO, IEXTEN, IXON and ICRNL off and VMIN and VTIME 0, and nothing else
 * changed: ISIG and OPOST stay. */
static struct termios raw_from(const struct termios *found) {
    struct termios raw = *found;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN);
    raw.c_iflag &= ~(tcflag_t)(IXON | ICRNL);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    return raw;
}

static int is_raw_from(int descriptor, const struct termios *found) {
    const struct termios now = settings_of(descriptor);
    const struct termios raw = raw_from(found);
    return same_settings(&now, &raw);
}

static int is_as(int descriptor, const struct termios *expected) {
    const struct termios now = settings_of(descriptor);
    return same_settings(&now, expected);
}

/* ---- the natives ---- */

/* Raw mode's entry, or the alternate screen's when `screen`. */
static int64_t entry_code(int screen) {
    int64_t error = 0;
    const uint8_t entered =
        screen ? blorp_terminal_enter_alternate_screen(&error) : blorp_terminal_enter_raw_mode(&error);
    return entered == BLORP_FS_SUCCEEDED ? 0 : error;
}

/* The entry of every process a case starts from here on: a case that sets it does so before it starts any. */
static int entering_the_screen = 0;
static int64_t entering_modes = -1;

static int64_t enter_modes_code(int64_t mask) {
    int64_t error = 0;
    const uint8_t entered = blorp_terminal_enter_screen_modes(mask, &error);
    return entered == BLORP_FS_SUCCEEDED ? 0 : error;
}

static int64_t enter_code(void) {
    if (entering_modes >= 0) {
        return enter_modes_code(entering_modes);
    }
    return entry_code(entering_the_screen);
}

static void enter(void) {
    REQUIRE(enter_code() == 0, "raw mode's entry failed");
}

static void leave(void) {
    int64_t error = 0;
    REQUIRE(blorp_terminal_leave(&error) == BLORP_FS_SUCCEEDED, "leave failed");
}

struct input {
    int tag;
    size_t length;
    unsigned char bytes[64];
};

static struct input read_cancellable(int64_t milliseconds, int cancel) {
    bytes_list reply = NULL;
    int64_t error = 0;
    REQUIRE(blorp_terminal_read_input_cancellable(milliseconds * NANOSECONDS_PER_MILLISECOND, &reply, &error, cancel) ==
                BLORP_FS_SUCCEEDED,
            "read_input failed");
    REQUIRE(reply->length >= 1, "read_input sent no tag");
    struct input input = {reply->values[reply->length - 1], (size_t)reply->length - 1, {0}};
    REQUIRE(input.length <= sizeof input.bytes, "read_input sent too much");
    if (input.length > 0) {
        memcpy(input.bytes, reply->values, input.length);
    }
    blorp_list_drop_0_b(reply);
    return input;
}

static struct input read_within(int64_t milliseconds) {
    return read_cancellable(milliseconds, -1);
}

static int typed(const struct input *input, const char *expected) {
    return input->tag == TYPED && input->length == strlen(expected) && memcmp(input->bytes, expected, input->length) == 0;
}

static int64_t milliseconds_now(void) {
    return blorp_clock_now() / NANOSECONDS_PER_MILLISECOND;
}

/* ---- pipes and processes ---- */

static void write_all(int descriptor, const void *bytes, size_t length) {
    const char *from = bytes;
    while (length > 0) {
        const ssize_t written = write(descriptor, from, length);
        REQUIRE(written > 0 || errno == EINTR, "write");
        if (written > 0) {
            from += written;
            length -= (size_t)written;
        }
    }
}

static void say(int descriptor, char byte) {
    write_all(descriptor, &byte, 1);
}

/* What a terminal showed before its last mark is exactly `expected`; a mismatch prints it, with ESC as ^[. */
static void expect_showed(const char *shown, size_t length, const char *expected, const char *what) {
    const size_t wanted = strlen(expected);
    if (length != wanted + 1 || shown[wanted] != MARK[0] || memcmp(shown, expected, wanted) != 0) {
        say_error("terminal_test: the terminal showed: ");
        for (size_t index = 0; index < length; index++) {
            char text[3] = {shown[index], 0, 0};
            if (shown[index] == '\x1b') {
                memcpy(text, "^[", 2);
            }
            say_error(text);
        }
        say_error("\n");
        fail(what);
    }
}

/* Marks `device` and reads the controller up to the mark: Linux passes a pty's output to the controller later, so
 * the read waits for it. */
static void expect_shown(int controller, int device, const char *expected, const char *what) {
    write_all(device, MARK, 1);
    char shown[256];
    size_t length = 0;
    while (length == 0 || shown[length - 1] != MARK[0]) {
        struct pollfd wait = {controller, POLLIN, 0};
        REQUIRE(length < sizeof shown && poll(&wait, 1, EVENT_MILLISECONDS) == 1, what);
        REQUIRE(read(controller, shown + length, 1) == 1, "reading the controller");
        length++;
    }
    expect_showed(shown, length, expected, what);
}

/* The next byte within `milliseconds`, or 0 at a timeout or the end. */
static char hear_within(int descriptor, int milliseconds) {
    struct pollfd wait = {descriptor, POLLIN, 0};
    int found;
    do {
        found = poll(&wait, 1, milliseconds);
    } while (found < 0 && errno == EINTR);
    char byte = 0;
    if (found <= 0) {
        return 0;
    }
    ssize_t received;
    do {
        received = read(descriptor, &byte, 1);
    } while (received < 0 && errno == EINTR);
    return received == 1 ? byte : 0;
}

/* Returns once standard input has a byte to read, as the line discipline, which runs later on Linux, has taken
 * what the controller sent. */
static void until_readable(void) {
    struct pollfd wait = {STDIN_FILENO, POLLIN, 0};
    REQUIRE(poll(&wait, 1, EVENT_MILLISECONDS) == 1, "nothing arrived on standard input");
}

static void no_core_dumps(void) {
    const struct rlimit none = {0, 0};
    REQUIRE(setrlimit(RLIMIT_CORE, &none) == 0, "setrlimit");
}

/* Runs `body` in a child, in a group of its own, so a stray kill(0) or a stop reaches only it, and returns its
 * wait status, a stop included. */
static int status_of_child(void (*body)(void)) {
    REQUIRE(fflush(NULL) == 0, "fflush");
    const pid_t child = fork();
    REQUIRE(child >= 0, "fork");
    if (child == 0) {
        (void)setpgid(0, 0);
        alarm(CHILD_ALARM_SECONDS);
        no_core_dumps();
        body();
        _exit(0);
    }
    (void)setpgid(child, child);
    started_group(child);
    int status = 0;
    REQUIRE(waitpid(child, &status, WUNTRACED) == child, "waitpid");
    return status;
}

static int exited_with(int status, int code) {
    return WIFEXITED(status) && WEXITSTATUS(status) == code;
}

static int ended_by(int status, int number) {
    return WIFSIGNALED(status) && WTERMSIG(status) == number;
}

static int stopped_by(int status, int number) {
    return WIFSTOPPED(status) && WSTOPSIG(status) == number;
}

/* ---- the settings ---- */

/* Raw mode changes exactly G27's flags, a second scope is refused without a change, and leaving puts back exactly
 * the settings the scope found. */
static void raw_flags_and_exact_restore(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    REQUIRE((original.c_lflag & (ICANON | ECHO | IEXTEN)) == (ICANON | ECHO | IEXTEN), "the terminal starts cooked");
    REQUIRE((original.c_iflag & (IXON | ICRNL)) == (IXON | ICRNL), "the terminal starts with IXON and ICRNL");
    enter();
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "raw mode's settings are not exactly G27's");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "leaving did not restore the settings exactly");
}

/* Ctrl-S, Ctrl-O, Ctrl-V and Ctrl-Y are keys, and Enter is 13: IXON, IEXTEN and ICRNL are off. */
static void control_keys_arrive_as_bytes(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    write_all(terminal.controller, "\x13\x0f\x16\x19\r", 5);
    char seen[16];
    size_t length = 0;
    while (length < 5) {
        const struct input input = read_within(1000);
        REQUIRE(input.tag == TYPED && length + input.length <= sizeof seen, "the keys did not arrive");
        memcpy(seen + length, input.bytes, input.length);
        length += input.length;
    }
    REQUIRE(length == 5 && memcmp(seen, "\x13\x0f\x16\x19\r", 5) == 0, "the keys arrived changed");
    leave();
}

/* Output a Ctrl-S stopped before entry flows after it: clearing IXON alone leaves it stopped on macOS. */
static int contains(const char *text, size_t length, const char *part) {
    const size_t wanted = strlen(part);
    for (size_t start = 0; start + wanted <= length; start++) {
        if (memcmp(text + start, part, wanted) == 0) {
            return 1;
        }
    }
    return 0;
}

static void ctrl_s_before_entry_output_flows(void) {
    const struct terminal terminal = terminal_on_input(1);
    /* A marker line, then the Ctrl-S, in one write: the line discipline takes a write's bytes in one pass, so the
     * line is readable only once the Ctrl-S has stopped output. A key after it would start output again, since the
     * terminal has IXANY. */
    write_all(terminal.controller, "x\n\x13", 3);
    until_readable();
    char marker[8];
    REQUIRE(read(STDIN_FILENO, marker, sizeof marker) == 2, "the marker line");
    enter();
    write_all(STDOUT_FILENO, "frame", 5);
    char shown[64];
    size_t length = 0;
    const int64_t deadline = milliseconds_now() + EVENT_MILLISECONDS;
    while (!contains(shown, length, "frame") && milliseconds_now() < deadline) {
        struct pollfd wait = {terminal.controller, POLLIN, 0};
        if (poll(&wait, 1, 100) == 1) {
            const ssize_t received = read(terminal.controller, shown + length, sizeof shown - length);
            REQUIRE(received > 0, "reading the controller");
            length += (size_t)received;
        }
    }
    REQUIRE(contains(shown, length, "frame"), "the frame never reached the terminal");
    leave();
}

/* One scope cannot start inside another, from the phase the claim returned, so an entry while another thread's
 * leave holds the claim waits, then enters. */
static void *leave_slowly(void *notice) {
    (void)notice;
    leave();
    return NULL;
}

static void in_use_from_the_claimed_phase(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    enter();
    REQUIRE(enter_code() == IN_USE_CODE, "a scope inside a scope is not InUse");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "the refused entry changed the terminal");
    int notice[2];
    REQUIRE(pipe(notice) == 0, "pipe");
    atomic_store(&stall_notice, notice[1]);
    atomic_store(&stall_milliseconds, 300);
    atomic_store(&stall_cooked_setting, 1);
    pthread_t leaving;
    REQUIRE(pthread_create(&leaving, NULL, leave_slowly, NULL) == 0, "pthread_create");
    REQUIRE(hear_within(notice[0], EVENT_MILLISECONDS) == 's', "the leave did not stall");
    REQUIRE(enter_code() == 0, "an entry during another thread's leave did not wait for the claim");
    REQUIRE(pthread_join(leaving, NULL) == 0, "pthread_join");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "the second scope is not raw");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "the second scope did not restore");
}

static void input_not_a_terminal(void) {
    int ends[2];
    REQUIRE(pipe(ends) == 0, "pipe");
    put_on(ends[0], STDIN_FILENO);
    REQUIRE(enter_code() == INPUT_NOT_A_TERMINAL_CODE, "a pipe on standard input is not InputNotATerminal");
    leave();
}

/* A terminal that is not the controlling one has no foreground group, so a continue takes it, and leaving
 * restores it. */
static void continue_then_leave_off_the_controlling_terminal(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    enter();
    REQUIRE(raise(SIGCONT) == 0, "raise");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "the continue did not take the terminal");
    struct input input = read_within(1000);
    REQUIRE(input.tag == RESUMED, "the continue did not report Resumed");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "leaving did not restore");
}

static void not_the_controlling_terminal(void) {
    const int status = status_of_child(continue_then_leave_off_the_controlling_terminal);
    REQUIRE(exited_with(status, 0), "off the controlling terminal, the continue or the leave went wrong");
}

/* What read_exact leaves in the console's buffer is read_input's next. */
static void read_exact_then_read_input(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    write_all(terminal.controller, "abcd", 4);
    bytes_list bytes = NULL;
    int64_t error = 0;
    REQUIRE(blorp_console_read_exact(2, &bytes, &error) == BLORP_FS_SUCCEEDED, "read_exact");
    REQUIRE(bytes->length == 2 && memcmp(bytes->values, "ab", 2) == 0, "read_exact took the wrong bytes");
    blorp_list_drop_0_b(bytes);
    const struct input input = read_within(200);
    REQUIRE(typed(&input, "cd"), "read_input did not take what read_exact left");
    leave();
}

static void nothing_yet_no_sooner_than_the_timeout(void) {
    terminal_on_input(0);
    enter();
    const int64_t start = milliseconds_now();
    struct input input = read_within(100);
    REQUIRE(input.tag == NOTHING_YET, "nothing typed is not NothingYet");
    REQUIRE(milliseconds_now() - start >= 100, "NothingYet came before the timeout");
    input = read_within(0);
    REQUIRE(input.tag == NOTHING_YET, "a zero timeout is not NothingYet");
    leave();
}

/* No sleep is longer than a day, so macOS's select, which refuses more than 10^8 seconds, and Linux's poll, which
 * takes an int of milliseconds, both wait. */
static void a_200_year_timeout(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    write_all(terminal.controller, "k", 1);
    atomic_store(&longest_sleep, -1);
    const int64_t two_hundred_years = INT64_C(200) * 365 * 24 * 3600 * 1000;
    const struct input input = read_within(two_hundred_years);
    REQUIRE(typed(&input, "k"), "the key did not arrive");
    const int64_t longest = atomic_load(&longest_sleep);
    REQUIRE(longest > A_DAY_IN_MILLISECONDS - 1000 && longest <= A_DAY_IN_MILLISECONDS, "a sleep was not capped at a day");
    leave();
}

/* A signal waits again for the time that remains: two in a row, which would end the wait twice, give NothingYet
 * after the whole timeout. */
static void an_interrupted_wait_waits_for_the_rest(void) {
    terminal_on_input(0);
    enter();
    atomic_store(&wait_interruptions, 2);
    const int64_t start = milliseconds_now();
    const struct input input = read_within(150);
    REQUIRE(input.tag == NOTHING_YET, "an interrupted wait did not wait again");
    REQUIRE(milliseconds_now() - start >= 150, "an interrupted wait ended before the timeout");
    leave();
}

/* The window closed: macOS reads 0 twice, and Linux gives EIO. */
static void a_closed_controller_is_the_end_of_input(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    REQUIRE(close(terminal.controller) == 0, "close");
    const struct input input = read_within(2000);
    REQUIRE(input.tag == END_OF_INPUT, "a closed controller is not EndOfInput");
    leave();
}

/* A key flushed between a ready wait and the read gives a read of 0, which waits again, so the next key is Typed. */
static void a_flushed_key_waits_for_the_next(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    write_all(terminal.controller, "k", 1);
    until_readable();
    atomic_store(&flush_before_read, 1);
    struct input input = read_within(200);
    REQUIRE(input.tag == NOTHING_YET, "a flushed key is not NothingYet at the timeout");
    write_all(terminal.controller, "n", 1);
    input = read_within(1000);
    REQUIRE(typed(&input, "n"), "the key after a flushed one is not Typed");
    leave();
}

/* A cancel wins in the wait, even with input ready, and consumes nothing. */
static void a_cancel_in_the_wait(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    write_all(terminal.controller, "k", 1);
    until_readable();
    int cancel[2];
    REQUIRE(pipe(cancel) == 0, "pipe");
    say(cancel[1], 'c');
    const int64_t start = milliseconds_now();
    struct input input = read_cancellable(10000, cancel[0]);
    REQUIRE(input.tag == NOTHING_YET, "a cancel in the wait is not NothingYet");
    REQUIRE(milliseconds_now() - start < 1000, "a cancel did not end the wait at once");
    input = read_within(1000);
    REQUIRE(typed(&input, "k"), "a cancelled read consumed the key");
    leave();
}

/* A cancellable read never waits for the line lock: console admission runs one console user's job at a time. */
static const char LOCK_REFUSAL[] = "error: console invariant broken: a cancellable console read found the line lock "
                                   "held: console admission runs one console user's job at a time\n";

static void *hold_line_lock(void *unused) {
    (void)unused;
    bytes_list line = NULL;
    int64_t error = 0;
    (void)blorp_console_read_line(&line, &error);
    return NULL;
}

static int line_lock_errors = -1;

static void cancellable_read_with_the_line_lock_held(void) {
    put_on(line_lock_errors, STDERR_FILENO);
    int input[2];
    REQUIRE(pipe(input) == 0, "pipe");
    put_on(input[0], STDIN_FILENO);
    pthread_t holder;
    REQUIRE(pthread_create(&holder, NULL, hold_line_lock, NULL) == 0, "pthread_create");
    /* The holder's read has taken a partial line, so it holds the lock and waits for the rest. */
    write_all(input[1], "par", 3);
    for (int unread = 1; unread > 0; (void)poll(NULL, 0, 1)) {
        REQUIRE(ioctl(input[0], FIONREAD, &unread) == 0, "FIONREAD");
    }
    int cancel[2];
    REQUIRE(pipe(cancel) == 0, "pipe");
    (void)read_cancellable(1000, cancel[0]);
}

static void a_cancellable_read_refuses_a_held_line_lock(void) {
    FILE *errors = tmpfile();
    REQUIRE(errors != NULL, "tmpfile");
    line_lock_errors = fileno(errors);
    const int status = status_of_child(cancellable_read_with_the_line_lock_held);
    REQUIRE(ended_by(status, SIGABRT), "a cancellable read_input with the line lock held did not stop the program");
    char seen[256] = {0};
    REQUIRE(pread(fileno(errors), seen, sizeof seen - 1, 0) == (ssize_t)strlen(LOCK_REFUSAL) &&
                strcmp(seen, LOCK_REFUSAL) == 0,
            "the refusal's message");
    fclose(errors);
}

/* ---- every restore ---- */

/* The terminal the restore cases' children enter, and its settings before. */
static struct terminal ending_terminal;
static struct termios ending_original;
static void (*ending)(void) = NULL;
static int ending_signal = 0;

/* On the alternate screen, standard output is the terminal too, and a frame waits in stdio's buffer as the child
 * ends. */
static void enter_then_end(void) {
    /* As `blorp test` sets it. The child inherited the handler of this case's own alarm, and a scope leaves a
     * handler that is already there alone. */
    REQUIRE(signal(SIGALRM, SIG_DFL) != SIG_ERR, "signal");
    put_on(ending_terminal.device, STDIN_FILENO);
    if (entering_the_screen) {
        put_on(ending_terminal.device, STDOUT_FILENO);
    }
    enter();
    if (entering_the_screen) {
        REQUIRE(fputs("frame", stdout) >= 0, "fputs");
    }
    ending();
}

/* A child on a fresh terminal enters raw mode, or the alternate screen when the terminal must show `shown`, then
 * ends by `end`; returns its wait status, after checking that the terminal has its settings back, and showed
 * exactly `shown`. */
static int status_after_ending(void (*end)(void), const char *shown, const char *what) {
    ending_terminal = open_terminal();
    ending_original = settings_of(ending_terminal.device);
    ending = end;
    entering_the_screen = shown != NULL;
    const int status = status_of_child(enter_then_end);
    REQUIRE(is_as(ending_terminal.device, &ending_original), what);
    if (shown != NULL) {
        expect_shown(ending_terminal.controller, ending_terminal.device, shown, what);
    }
    REQUIRE(close(ending_terminal.device) == 0 && close(ending_terminal.controller) == 0, "close");
    return status;
}

static void exit_one(void) {
    exit(1);
}

static void exit_in_a_scope(void) {
    const int status = status_after_ending(exit_one, NULL, "exit(1) in a scope left the terminal raw");
    REQUIRE(exited_with(status, 1), "exit(1) in a scope did not exit 1");
}

static void print_before_enter_then_exit(void) {
    put_on(ending_terminal.device, STDIN_FILENO);
    put_on(ending_terminal.device, STDOUT_FILENO);
    static char output_buffer[BUFSIZ];
    REQUIRE(setvbuf(stdout, output_buffer, _IOFBF, sizeof output_buffer) == 0, "setvbuf");
    struct blorp_string *before = blorp_string_from_bytes("before", 6);
    struct blorp_string *frame = blorp_string_from_bytes("frame", 5);
    REQUIRE(blorp_string_print(before) == (uint8_t)0, "print before");
    enter();
    REQUIRE(blorp_string_print(frame) == (uint8_t)0, "print frame");
    blorp_string_release(frame);
    blorp_string_release(before);
    exit(1);
}

/* Calling print before entering the alternate screen arms STDOUT_EXIT_RUNTIME's blorp_stdout_close first;
 * terminal entry registers blorp_terminal_at_exit after it, so exit(1) still flushes the buffered frame
 * before leaving the alternate screen and restores termios. */
static void print_before_screen_exit(void) {
    ending_terminal = open_terminal();
    struct termios adjusted = settings_of(ending_terminal.device);
    adjusted.c_oflag &= ~(tcflag_t)ONLCR;
    REQUIRE(tcsetattr(ending_terminal.device, TCSANOW, &adjusted) == 0, "tcsetattr");
    ending_original = settings_of(ending_terminal.device);
    entering_the_screen = 1;
    const int status = status_of_child(print_before_enter_then_exit);
    entering_the_screen = 0;
    REQUIRE(exited_with(status, 1), "print before the alternate screen did not exit 1");
    REQUIRE(is_as(ending_terminal.device, &ending_original),
            "print before the alternate screen left the terminal raw");
    expect_shown(ending_terminal.controller, ending_terminal.device,
                 "before\n" ENTER_SCREEN "frame\n" LEAVE_SCREEN,
                 "print before the alternate screen lost the frame or exit order");
    REQUIRE(close(ending_terminal.device) == 0 && close(ending_terminal.controller) == 0, "close");
}

static void raise_the_signal(void) {
    (void)raise(ending_signal);
    _exit(99);
}

static void abort_the_program(void) {
    abort();
}

/* SIGABRT is there for abort(), which a fault and a failed allocation call, and which skips the exit handler, and
 * SIGALRM for the time limit of `blorp test`. */
static void each_fatal_signal(void) {
    const int endings[] = {SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGABRT, SIGALRM};
    for (size_t index = 0; index < sizeof endings / sizeof endings[0]; index++) {
        ending_signal = endings[index];
        const int status = status_after_ending(raise_the_signal, NULL, "a fatal signal left the terminal raw");
        REQUIRE(ended_by(status, endings[index]), "a fatal signal did not end the program by itself");
    }
    const int status = status_after_ending(abort_the_program, NULL, "abort() left the terminal raw");
    REQUIRE(ended_by(status, SIGABRT), "abort() did not end the program by SIGABRT");
}

static void ignore_sigterm_then_enter(void) {
    struct sigaction ignore;
    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    REQUIRE(sigemptyset(&ignore.sa_mask) == 0 && sigaction(SIGTERM, &ignore, NULL) == 0, "ignore SIGTERM");
    put_on(ending_terminal.device, STDIN_FILENO);
    enter();
    REQUIRE(raise(SIGTERM) == 0, "raise");
    leave();
}

static void a_parent_ignored_sigterm_stays_ignored(void) {
    ending_terminal = open_terminal();
    ending_original = settings_of(ending_terminal.device);
    const int status = status_of_child(ignore_sigterm_then_enter);
    REQUIRE(exited_with(status, 0), "a SIGTERM the parent left ignored ended the program");
    REQUIRE(is_as(ending_terminal.device, &ending_original), "the terminal was not restored");
}

static void an_interrupted_restore_is_retried(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    enter();
    atomic_store(&setting_calls, 0);
    atomic_store(&setting_interruptions, 1);
    leave();
    REQUIRE(atomic_load(&setting_calls) == 2, "an interrupted restore was not retried");
    REQUIRE(is_as(STDIN_FILENO, &original), "an interrupted restore left the terminal raw");
}

static void call_exit_interrupted(void) {
    int64_t error = 0;
    (void)blorp_process_exit_interrupted(&error);
    _exit(99);
}

static void exit_interrupted_in_a_scope(void) {
    const int status =
        status_after_ending(call_exit_interrupted, NULL, "exit_interrupted in a scope left the terminal raw");
    REQUIRE(ended_by(status, SIGINT), "exit_interrupted did not end the program by SIGINT");
}

/* Thread A's SIGINT holds the claim through a give-back slowed to 300 ms, and thread B's SIGTERM comes during it:
 * B waits for the claim, so A's restore finishes and A's signal ends the program. */
static int race_notice[2];

static void *take_sigterm(void *unused) {
    (void)unused;
    sigset_t interrupt;
    sigemptyset(&interrupt);
    sigaddset(&interrupt, SIGINT);
    (void)pthread_sigmask(SIG_BLOCK, &interrupt, NULL);
    REQUIRE(hear_within(race_notice[0], EVENT_MILLISECONDS) == 's', "the first give-back did not stall");
    (void)pthread_kill(pthread_self(), SIGTERM);
    for (;;) {
        pause();
    }
    /* GCC's -Wreturn-type asks for one after the loop that never ends. */
    return NULL;
}

static void two_fatal_signals(void) {
    pthread_t second;
    REQUIRE(pthread_create(&second, NULL, take_sigterm, NULL) == 0, "pthread_create");
    atomic_store(&stall_notice, race_notice[1]);
    atomic_store(&stall_milliseconds, 300);
    atomic_store(&stall_cooked_setting, 1);
    (void)pthread_kill(pthread_self(), SIGINT);
    for (;;) {
        pause();
    }
}

static void two_fatal_signals_on_two_threads(void) {
    REQUIRE(pipe(race_notice) == 0, "pipe");
    const int status = status_after_ending(two_fatal_signals, NULL, "two fatal signals left the terminal raw");
    REQUIRE(ended_by(status, SIGINT), "the second signal ended the program before the first's restore");
}

/* A forked child's handlers act as the default, so its SIGTERM leaves the parent's terminal raw. */
static void die_by_sigterm(void) {
    (void)raise(SIGTERM);
    _exit(99);
}

static void a_forked_childs_sigterm(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    enter();
    const int status = status_of_child(die_by_sigterm);
    REQUIRE(ended_by(status, SIGTERM), "the forked child's SIGTERM did not end it");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "a forked child's SIGTERM gave the parent's terminal back");
    leave();
}

/* A list of the given Strings, which the caller drops. */
static strings_list strings(int count, const char *const items[]) {
    struct blorp_string *empty = blorp_string_from_bytes("", 0);
    strings_list list = blorp_list_repeat_0_s(empty, count);
    blorp_string_release(empty);
    for (int index = 0; index < count; index++) {
        blorp_string_release(list->values[index]);
        list->values[index] = blorp_string_from_bytes(items[index], (int64_t)strlen(items[index]));
    }
    return list;
}

/* Runs this probe as a child that writes the marker file; returns run's success, with the code. */
static uint8_t run_marker(const char *marker, int64_t *code) {
    const char *const arguments[] = {"write-marker", marker};
    const char *const removed[] = {"BLORP_LEAK_CHECK", "BLORP_MEMORY_STATS"};
    struct blorp_string *program = blorp_string_from_bytes(probe_program, (int64_t)strlen(probe_program));
    strings_list argument_list = strings(2, arguments);
    strings_list none = strings(0, NULL);
    strings_list environment = strings(2, removed);
    const uint8_t succeeded = blorp_process_run(program, argument_list, none, environment, code, code);
    blorp_list_drop_0_s(environment);
    blorp_list_drop_0_s(none);
    blorp_list_drop_0_s(argument_list);
    blorp_string_release(program);
    return succeeded;
}

static void run_in_a_scope(const char *directory) {
    terminal_on_input(0);
    char marker[1024];
    REQUIRE(snprintf(marker, sizeof marker, "%s/terminal-run-marker-%ld", directory, (long)getpid()) < (int)sizeof marker,
            "marker path");
    (void)unlink(marker);
    enter();
    int64_t code = -1;
    REQUIRE(run_marker(marker, &code) == BLORP_PROCESS_ERROR && code == TERMINAL_HELD_CODE, "run in a scope is not TerminalHeld");
    struct stat status;
    REQUIRE(stat(marker, &status) != 0 && errno == ENOENT, "run in a scope started the program");
    leave();
    code = -1;
    REQUIRE(run_marker(marker, &code) == BLORP_PROCESS_OK && code == 0, "run after the scope did not run the program");
    REQUIRE(stat(marker, &status) == 0, "run after the scope wrote no marker");
    REQUIRE(unlink(marker) == 0, "unlink");
}

/* Entry arms every time, so a SIGINT the program set back to its default between two scopes is armed again. */
static void reset_between_scopes(void) {
    leave();
    struct sigaction reset;
    memset(&reset, 0, sizeof reset);
    reset.sa_handler = SIG_DFL;
    REQUIRE(sigemptyset(&reset.sa_mask) == 0 && sigaction(SIGINT, &reset, NULL) == 0, "reset SIGINT");
    enter();
    (void)raise(SIGINT);
    _exit(99);
}

static void rearmed_after_a_reset(void) {
    const int status =
        status_after_ending(reset_between_scopes, NULL, "a SIGINT reset between scopes left the terminal raw");
    REQUIRE(ended_by(status, SIGINT), "the second scope's SIGINT did not end the program");
}

/* ---- the alternate screen ---- */

/* Output printed before the scope stays on the main screen, and a frame printed in it is out before the main screen
 * and the cursor come back: entry and leaving flush first. Leaving restores the settings exactly. */
static void the_screen_around_a_frame(void) {
    const struct terminal terminal = terminal_on_input(1);
    const struct termios original = settings_of(STDIN_FILENO);
    REQUIRE(fputs("before", stdout) >= 0, "fputs");
    REQUIRE(entry_code(1) == 0, "the alternate screen's entry failed");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "the alternate screen's settings are not raw mode's");
    REQUIRE(fputs("frame", stdout) >= 0, "fputs");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "leaving the alternate screen did not restore the settings exactly");
    expect_shown(terminal.controller, terminal.device, "before" ENTER_SCREEN "frame" LEAVE_SCREEN,
                 "the escapes are not around the frame");
}

/* The escapes follow the raw settings and the restart of output, so an earlier Ctrl-S cannot hold them. */
static void ctrl_s_before_the_screen(void) {
    entering_the_screen = 1;
    ctrl_s_before_entry_output_flows();
}

/* A fault's message goes to standard error, here away from the terminal, before its abort(). macOS's abort() flushes
 * stdio first, and glibc's does not, so the frame is out before the fault. */
static void fault_the_program(void) {
    const int quiet = open("/dev/null", O_WRONLY);
    REQUIRE(quiet >= 0 && fflush(stdout) == 0, "open /dev/null");
    put_on(quiet, STDERR_FILENO);
    int64_t error = 0;
    (void)blorp_process_fault(blorp_string_from_bytes("a fault", 7), &error);
}

/* Every ending the runtime controls leaves the screen and shows the cursor, after the frame when the ending flushes
 * stdio, as exit and exit_interrupted do, and with it dropped when a signal's default action ends the program. */
static void each_ending_on_the_screen(void) {
    const char *const dropped = ENTER_SCREEN LEAVE_SCREEN;
    const char *const flushed = ENTER_SCREEN "frame" LEAVE_SCREEN;
    REQUIRE(exited_with(status_after_ending(exit_one, flushed, "exit(1) on the alternate screen"), 1),
            "exit(1) on the alternate screen did not exit 1");
    const struct {
        int number;
        const char *what;
    } endings[] = {{SIGINT, "SIGINT on the alternate screen"},
                   {SIGQUIT, "SIGQUIT on the alternate screen"},
                   {SIGTERM, "SIGTERM on the alternate screen"},
                   {SIGHUP, "SIGHUP on the alternate screen"},
                   {SIGABRT, "SIGABRT on the alternate screen"}};
    for (size_t index = 0; index < sizeof endings / sizeof endings[0]; index++) {
        ending_signal = endings[index].number;
        const int status = status_after_ending(raise_the_signal, dropped, endings[index].what);
        REQUIRE(ended_by(status, endings[index].number), endings[index].what);
    }
    const int faulted = status_after_ending(fault_the_program, flushed, "a fault on the alternate screen");
    REQUIRE(ended_by(faulted, SIGABRT), "a fault on the alternate screen did not end by SIGABRT");
    const int interrupted = status_after_ending(call_exit_interrupted, flushed, "exit_interrupted on the screen");
    REQUIRE(ended_by(interrupted, SIGINT), "exit_interrupted on the alternate screen did not end by SIGINT");
}

/* Neither scope starts inside the other, or inside itself: InUse, with nothing written and nothing changed. */
static void the_screen_in_use_for_each_nesting(void) {
    const struct terminal terminal = terminal_on_input(1);
    const struct termios original = settings_of(STDIN_FILENO);
    REQUIRE(entry_code(0) == 0, "raw mode's entry failed");
    REQUIRE(entry_code(1) == IN_USE_CODE, "the alternate screen inside raw mode is not InUse");
    leave();
    REQUIRE(entry_code(1) == 0, "the alternate screen's entry failed");
    REQUIRE(entry_code(0) == IN_USE_CODE, "raw mode inside the alternate screen is not InUse");
    REQUIRE(entry_code(1) == IN_USE_CODE, "the alternate screen inside itself is not InUse");
    REQUIRE(is_raw_from(STDIN_FILENO, &original), "a refused entry changed the terminal");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "leaving did not restore the settings exactly");
    expect_shown(terminal.controller, terminal.device, ENTER_SCREEN LEAVE_SCREEN,
                 "a refused entry wrote, or a leave did not");
}

/* The alternate screen needs a terminal on standard output too, and raw mode does not. A refusal changes and writes
 * nothing, and a pipe on standard input is InputNotATerminal first. */
static void output_not_a_terminal(void) {
    const struct terminal terminal = terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    int output[2];
    REQUIRE(pipe(output) == 0 && fcntl(output[0], F_SETFL, O_NONBLOCK) == 0, "pipe");
    put_on(output[1], STDOUT_FILENO);
    REQUIRE(entry_code(1) == OUTPUT_NOT_A_TERMINAL_CODE, "a pipe on standard output is not OutputNotATerminal");
    REQUIRE(is_as(STDIN_FILENO, &original), "the refused entry changed the terminal");
    REQUIRE(entry_code(0) == 0, "raw mode refused a pipe on standard output");
    leave();
    char byte;
    REQUIRE(read(output[0], &byte, 1) < 0 && errno == EAGAIN, "the refused entry wrote to standard output");
    expect_shown(terminal.controller, terminal.device, "", "the refused entry wrote to the terminal");
    int input[2];
    REQUIRE(pipe(input) == 0, "pipe");
    put_on(input[0], STDIN_FILENO);
    REQUIRE(entry_code(1) == INPUT_NOT_A_TERMINAL_CODE, "with neither a terminal, entry is not InputNotATerminal");
}

/* ---- the wake pipe ---- */

static struct input woken_input;

static void *read_until_resumed(void *unused) {
    (void)unused;
    woken_input = read_within(10000);
    return NULL;
}

/* A continue on one thread ends another thread's wait, through the wake byte. */
static void resumed_on_another_thread(void) {
    terminal_on_input(0);
    enter();
    atomic_store(&input_waits, 0);
    pthread_t reader;
    REQUIRE(pthread_create(&reader, NULL, read_until_resumed, NULL) == 0, "pthread_create");
    while (atomic_load(&input_waits) == 0) {
        (void)poll(NULL, 0, 1);
    }
    const int64_t start = milliseconds_now();
    REQUIRE(raise(SIGCONT) == 0, "raise");
    REQUIRE(pthread_join(reader, NULL) == 0, "pthread_join");
    REQUIRE(woken_input.tag == RESUMED, "the other thread's wait did not end with Resumed");
    REQUIRE(milliseconds_now() - start < 2000, "the other thread waited on past the continue");
    leave();
}

static void resumed_ends_another_threads_wait(void) {
    const int status = status_of_child(resumed_on_another_thread);
    REQUIRE(exited_with(status, 0), "a continue did not end another thread's wait");
}

/* A continue during one scope, never read, reports nothing in the next. */
static void stale_wake(void) {
    terminal_on_input(0);
    enter();
    REQUIRE(raise(SIGCONT) == 0, "raise");
    leave();
    enter();
    const struct input input = read_within(100);
    REQUIRE(input.tag == NOTHING_YET, "an earlier scope's continue reported Resumed");
    leave();
}

static void a_stale_wake_reports_nothing(void) {
    const int status = status_of_child(stale_wake);
    REQUIRE(exited_with(status, 0), "a stale wake was reported");
}

/* ---- the size ---- */

static void the_size_is_the_windows(void) {
    const struct terminal terminal = open_terminal();
    const struct winsize window = {30, 100, 0, 0};
    REQUIRE(ioctl(terminal.controller, TIOCSWINSZ, &window) == 0, "TIOCSWINSZ");
    put_on(terminal.device, STDOUT_FILENO);
    int64_t size = 0, error = 0;
    REQUIRE(blorp_terminal_size(&size, &error) == BLORP_FS_SUCCEEDED, "the size failed");
    REQUIRE(size == 100 * 65536 + 30, "the size is not columns times 65,536 plus rows");
}

static void the_size_off_a_terminal(void) {
    int output[2];
    REQUIRE(pipe(output) == 0, "pipe");
    put_on(output[1], STDOUT_FILENO);
    int64_t size = 0, error = 0;
    REQUIRE(blorp_terminal_size(&size, &error) == BLORP_FS_FAILED, "the size off a terminal did not fail");
}

/* ---- sessions: a shell, the program in its own group, and the controller ---- */

/* The shell's state: the controller it types at, the settings the session started with, the pipe of group ids
 * it reports to the case for tear-down, the pipe on which the case acknowledges each mark, and the program and its
 * pipes. A session on the alternate screen checks what its terminal showed against `session_shows`. */
static int session_controller = -1;
static int session_marks_read = -1;
static const char *session_shows = NULL;
static struct termios session_original;
static int session_groups = -1;
static pid_t program = 0;
static int program_reports = -1;

static void type_key(char key) {
    write_all(session_controller, &key, 1);
}

static void mark(void) {
    write_all(STDOUT_FILENO, MARK, 1);
    REQUIRE(hear_within(session_marks_read, EVENT_MILLISECONDS) == 'm', "the case did not read the mark");
}

static void report_group(pid_t group) {
    write_all(session_groups, &group, sizeof group);
}

static void as_the_default(int number) {
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = SIG_DFL;
    REQUIRE(sigemptyset(&action.sa_mask) == 0 && sigaction(number, &action, NULL) == 0, "sigaction");
}

static void as_ignored(int number) {
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = SIG_IGN;
    REQUIRE(sigemptyset(&action.sa_mask) == 0 && sigaction(number, &action, NULL) == 0, "sigaction");
}

/* The shell takes the terminal back, or gives it to the program, as fg and a shell's prompt do. */
static void shell_takes_the_terminal(void) {
    REQUIRE(tcsetpgrp(STDIN_FILENO, getpgrp()) == 0, "tcsetpgrp to the shell");
}

static void program_gets_the_terminal(void) {
    REQUIRE(tcsetpgrp(STDIN_FILENO, program) == 0, "tcsetpgrp to the program");
}

/* Starts `body` as the program, in a group of its own, with job-control signals at their defaults, and in the
 * foreground when `foreground`. It starts only once its group exists and has the terminal, so its entry sees
 * which it is in. */
static void start_program(void (*body)(int report), int foreground) {
    int reports[2], go[2];
    REQUIRE(pipe(reports) == 0 && pipe(go) == 0, "pipe");
    program = fork();
    REQUIRE(program >= 0, "fork");
    if (program == 0) {
        (void)setpgid(0, 0);
        alarm(CHILD_ALARM_SECONDS);
        as_the_default(SIGTTOU);
        as_the_default(SIGTTIN);
        as_the_default(SIGTSTP);
        close(reports[0]);
        close(go[1]);
        close(session_controller);
        REQUIRE(hear_within(go[0], EVENT_MILLISECONDS) == 'g', "the program was never started");
        body(reports[1]);
        _exit(0);
    }
    close(reports[1]);
    close(go[0]);
    (void)setpgid(program, program);
    report_group(program);
    if (foreground) {
        program_gets_the_terminal();
    }
    say(go[1], 'g');
    close(go[1]);
    program_reports = reports[0];
}

/* The program's next report, or the next change in its state: a stop, a continue or its end. */
struct event {
    char report;
    int status;
};

static struct event next_event(void) {
    const int64_t deadline = milliseconds_now() + EVENT_MILLISECONDS;
    while (milliseconds_now() < deadline) {
        const char report = hear_within(program_reports, 10);
        if (report != 0) {
            return (struct event){report, 0};
        }
        int status = 0;
        const pid_t changed = waitpid(program, &status, WNOHANG | WUNTRACED | WCONTINUED);
        REQUIRE(changed >= 0, "waitpid");
        if (changed == program) {
            return (struct event){0, status};
        }
    }
    fail("the program neither reported nor changed state in time");
    return (struct event){0, 0};
}

/* The next event but a continue, which waitpid may not report when a stop follows it at once. */
static struct event next_change(void) {
    for (;;) {
        const struct event event = next_event();
        if (event.report != 0 || !WIFCONTINUED(event.status)) {
            return event;
        }
    }
}

static void expect_report(char report, const char *what) {
    const struct event event = next_change();
    REQUIRE(event.report == report, what);
}

static void expect_stop(int number, const char *what) {
    const struct event event = next_change();
    REQUIRE(event.report == 0 && stopped_by(event.status, number), what);
}

/* fg: the terminal to the program, then SIGCONT to its group. */
static void foreground_continue(void) {
    program_gets_the_terminal();
    REQUIRE(kill(-program, SIGCONT) == 0, "SIGCONT");
}

/* The end of every session: SIGTERM restores the terminal and ends the program by itself. */
static void end_the_program(void) {
    REQUIRE(kill(-program, SIGTERM) == 0, "SIGTERM");
    /* For a stopped program, as a shell's kill sends it. It is best effort, since the SIGTERM may have ended the
     * program already, and Darwin refuses a signal to a group of zombies with EPERM. */
    (void)kill(-program, SIGCONT);
    struct event event = next_change();
    while (event.report != 0) {
        event = next_change();
    }
    REQUIRE(ended_by(event.status, SIGTERM), "SIGTERM did not end the program");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the program's end left the terminal changed");
}

/* The program most sessions run: it enters, draws F, says 'e', then reads, and at each Resumed redraws R and says 'r'.
 * Each frame is out before its report. */
static void read_and_report(int report) {
    for (;;) {
        const struct input input = read_within(10000);
        if (input.tag == RESUMED) {
            write_all(STDOUT_FILENO, "R", 1);
            say(report, 'r');
        } else if (input.tag == RESIZED) {
            say(report, 'w');
        }
    }
}

static void reading_program(int report) {
    enter();
    write_all(STDOUT_FILENO, "F", 1);
    say(report, 'e');
    read_and_report(report);
}

static void enter_in_the_foreground(void) {
    start_program(reading_program, 1);
    expect_report('e', "the program did not enter");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the program's entry did not make the terminal raw");
    mark();
}

static void ctrl_z(void) {
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "Ctrl-Z did not stop the program by SIGTSTP");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "Ctrl-Z left the terminal changed");
    shell_takes_the_terminal();
}

static void ctrl_z_then_fg(void) {
    enter_in_the_foreground();
    ctrl_z();
    foreground_continue();
    expect_report('r', "fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not take the terminal");
    end_the_program();
}

/* bg continues the program without the terminal: it stops again by SIGTTOU, having changed nothing, until fg. */
static void ctrl_z_bg_then_fg(void) {
    enter_in_the_foreground();
    ctrl_z();
    REQUIRE(kill(-program, SIGCONT) == 0, "bg");
    expect_stop(SIGTTOU, "bg did not stop the program again by SIGTTOU");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "bg changed the terminal");
    foreground_continue();
    expect_report('r', "fg after bg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg after bg did not take the terminal");
    end_the_program();
}

/* kill(0), not raise, stops a second member of the group, as `tee` in `game | tee log`. */
static void member_waits(void) {
    for (;;) {
        pause();
    }
}

static void bg_with_a_second_group_member(void) {
    enter_in_the_foreground();
    int ready[2];
    REQUIRE(pipe(ready) == 0, "pipe");
    const pid_t member = fork();
    REQUIRE(member >= 0, "fork");
    if (member == 0) {
        (void)setpgid(0, program);
        alarm(CHILD_ALARM_SECONDS);
        as_the_default(SIGTTOU);
        as_the_default(SIGTSTP);
        say(ready[1], 'm');
        member_waits();
    }
    (void)setpgid(member, program);
    /* Until then the member ignores SIGTSTP, as the shell it was forked from does. */
    REQUIRE(hear_within(ready[0], EVENT_MILLISECONDS) == 'm', "the second member did not start");
    ctrl_z();
    int status = 0;
    REQUIRE(waitpid(member, &status, WUNTRACED) == member && stopped_by(status, SIGTSTP), "Ctrl-Z did not stop the member");
    REQUIRE(kill(-program, SIGCONT) == 0, "bg");
    expect_stop(SIGTTOU, "bg did not stop the program again");
    const int64_t deadline = milliseconds_now() + EVENT_MILLISECONDS;
    pid_t changed = 0;
    while (changed == 0 && milliseconds_now() < deadline) {
        changed = waitpid(member, &status, WNOHANG | WUNTRACED);
        if (changed == 0) {
            (void)poll(NULL, 0, 10);
        }
    }
    REQUIRE(changed == member && stopped_by(status, SIGTTOU), "bg did not stop the second member by SIGTTOU");
    REQUIRE(kill(member, SIGKILL) == 0 && waitpid(member, &status, 0) == member, "end the member");
    foreground_continue();
    expect_report('r', "fg did not report Resumed");
    end_the_program();
}

/* `./game &`: entry waits, stopped by SIGTTOU before any change, until fg. */
static void background_start(void) {
    start_program(reading_program, 0);
    expect_stop(SIGTTOU, "an entry in the background did not stop by SIGTTOU");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "an entry in the background changed the terminal");
}

static void background_entry_then_fg(void) {
    background_start();
    foreground_continue();
    expect_report('e', "the program did not enter after fg");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "entry after fg did not make the terminal raw");
    end_the_program();
}

/* Entry reads the settings again after fg, so a change the shell made meanwhile is what leaving restores. */
static void background_entry_settings_changed_then_fg(void) {
    background_start();
    struct termios changed = session_original;
    changed.c_lflag &= ~(tcflag_t)ECHOE;
    changed.c_cc[VERASE] = 0x08;
    REQUIRE(tcsetattr(STDIN_FILENO, TCSANOW, &changed) == 0, "the shell's change");
    foreground_continue();
    expect_report('e', "the program did not enter after fg");
    REQUIRE(is_raw_from(STDIN_FILENO, &changed), "entry after fg did not start from the settings at fg");
    session_original = changed;
    end_the_program();
}

/* `kill %1` of a waiting entry: the wait is outside the claim, with the caller's mask, so SIGTERM acts. */
static void background_entry_then_kill(void) {
    background_start();
    end_the_program();
}

/* SIGSTOP has no handler: the terminal stays raw, the shell puts its settings back, and fg's continue takes it
 * from held. */
static void sigstop_then_fg(void) {
    enter_in_the_foreground();
    REQUIRE(kill(program, SIGSTOP) == 0, "SIGSTOP");
    expect_stop(SIGSTOP, "SIGSTOP did not stop the program");
    shell_takes_the_terminal();
    REQUIRE(tcsetattr(STDIN_FILENO, TCSANOW, &session_original) == 0, "the shell's settings");
    foreground_continue();
    expect_report('r', "fg after SIGSTOP did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg after SIGSTOP did not take the terminal");
    end_the_program();
}

/* A second Ctrl-Z while the first one's give-back is slowed to 300 ms: the program stops once, cooked, and fg makes
 * it raw and reports Resumed with no second stop. session_notice carries the stall's start to the shell. */
static int session_notice[2] = {-1, -1};

static void arm_a_slow_give_back(int notice) {
    atomic_store(&stall_notice, notice);
    atomic_store(&stall_milliseconds, 300);
    atomic_store(&stall_cooked_setting, 1);
}

static void slow_give_back_reader(int report) {
    enter();
    arm_a_slow_give_back(session_notice[1]);
    say(report, 'e');
    read_and_report(report);
}

/* The second Ctrl-Z goes to another thread: it blocks SIGTSTP until the first stop's handler has stalled, so the
 * kernel gives the first Ctrl-Z to the main thread and the second to it, as it may to a pool worker. It blocks SIGCONT
 * throughout, so fg's continue runs on the stopped thread: a continue run on another thread, after the stopped
 * thread's post-stop check has taken the terminal back, takes it again from held and reports a second Resumed
 * (TERMINAL_INPUT_PLAN.md, "The stop path"), which these cases do not test. Its handler waits for the claim, which it
 * takes in one of two orders, each made certain by a stall:
 * - during the stop: the first handler's SIG_DFL, between its release and its raise, is slowed, so the second
 *   claims while the first stop is under way;
 * - after the resume: the second's claim waits until the first stop, after fg, has taken the terminal again. */
static int second_thread_stall[2];
static int second_claim_after_the_resume = 0;
static int second_freezes_at_its_handlers_start = 0;

static void arm_a_slow_default_stop(int notice) {
    atomic_store(&stall_notice, notice);
    atomic_store(&stall_milliseconds, 300);
    stall_default_stop = 1;
}

static void *take_the_second_stop(void *unused) {
    (void)unused;
    REQUIRE(hear_within(second_thread_stall[0], EVENT_MILLISECONDS) == 's', "the first stop's handler did not stall");
    if (second_claim_after_the_resume) {
        resume_baseline = atomic_load(&blorp_terminal.stops_ended);
        claim_waits_for_a_resume = 1;
    }
    if (second_freezes_at_its_handlers_start) {
        resume_baseline = atomic_load(&blorp_terminal.stops_ended);
        getpid_waits_for_a_continue = 1;
        stall_default_stop = 1;
    }
    sigset_t stop;
    sigemptyset(&stop);
    sigaddset(&stop, SIGTSTP);
    REQUIRE(pthread_sigmask(SIG_UNBLOCK, &stop, NULL) == 0, "pthread_sigmask");
    say(session_notice[1], 's');
    for (;;) {
        pause();
    }
    return NULL;
}

/* Starts `second` with SIGTSTP and SIGCONT blocked, so the main thread takes each until `second` unblocks one. */
static void start_a_second_thread(void *(*second)(void *)) {
    REQUIRE(pipe(second_thread_stall) == 0, "pipe");
    sigset_t stop_and_continue, caller;
    sigemptyset(&stop_and_continue);
    sigaddset(&stop_and_continue, SIGTSTP);
    sigaddset(&stop_and_continue, SIGCONT);
    REQUIRE(pthread_sigmask(SIG_BLOCK, &stop_and_continue, &caller) == 0, "pthread_sigmask");
    pthread_t thread;
    REQUIRE(pthread_create(&thread, NULL, second, NULL) == 0, "pthread_create");
    REQUIRE(pthread_sigmask(SIG_SETMASK, &caller, NULL) == 0, "pthread_sigmask");
}

static void reader_with_a_second_thread(int report, void *(*second)(void *), void (*arm)(int notice)) {
    enter();
    start_a_second_thread(second);
    arm(second_thread_stall[1]);
    say(report, 'e');
    read_and_report(report);
}

static void second_claim_during_the_stop(int report) {
    reader_with_a_second_thread(report, take_the_second_stop, arm_a_slow_default_stop);
}

static void second_claim_after_the_resume_reader(int report) {
    second_claim_after_the_resume = 1;
    reader_with_a_second_thread(report, take_the_second_stop, arm_a_slow_give_back);
}

/* Fails when the program changes state, or reports, within `milliseconds`. */
static void expect_quiet(int milliseconds, const char *what) {
    const int64_t deadline = milliseconds_now() + milliseconds;
    while (milliseconds_now() < deadline) {
        REQUIRE(hear_within(program_reports, 10) == 0, what);
        int status = 0;
        REQUIRE(waitpid(program, &status, WNOHANG | WUNTRACED) == 0, what);
    }
}

static void second_ctrl_z_while_the_first_stalls(void (*body)(int report)) {
    REQUIRE(pipe(session_notice) == 0, "pipe");
    start_program(body, 1);
    close(session_notice[1]);
    expect_report('e', "the program did not enter");
    type_key((char)session_original.c_cc[VSUSP]);
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 's', "the first Ctrl-Z's handler did not stall");
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "two Ctrl-Zs did not stop the program by SIGTSTP");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the program stopped with the terminal not cooked");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "fg did not report Resumed: the program stopped again");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not take the terminal");
    expect_quiet(500, "the program stopped, or took the terminal, a second time after fg");
    end_the_program();
}

static void second_ctrl_z_on_one_thread(void) {
    second_ctrl_z_while_the_first_stalls(slow_give_back_reader);
}

static void second_ctrl_z_during_the_stop(void) {
    second_ctrl_z_while_the_first_stalls(second_claim_during_the_stop);
}

static void second_ctrl_z_after_the_resume(void) {
    second_ctrl_z_while_the_first_stalls(second_claim_after_the_resume_reader);
}

/* After fg, the first stop's post-stop check must not take a suspension that a later stop owns (landing A's second
 * review). The second Ctrl-Z reaches the second thread during the first stop's give-back, slowed, and its handler is
 * frozen at its start until fg's continue has counted, so it counts as arriving after that continue: the first
 * stop's suspension has ended, and the second takes it over, and its raise is slowed. The main thread's re-install
 * meanwhile waits for that stall, so its post-stop check then finds the later stop's suspension. Taking the terminal
 * there would stop the program raw at the second raise; that stop is the plan's residual 1, cooked, with no Resumed
 * between the stops. A reader thread reports Resumed, and the main thread blocks SIGCONT once its first stop's handler
 * is done, so each continue runs on the stopped thread. */
static int reader_report = -1;

static void *read_on_a_reader_thread(void *unused) {
    (void)unused;
    read_and_report(reader_report);
    return NULL;
}

static void post_stop_reader(int report) {
    enter();
    REQUIRE(pipe(second_thread_stall) == 0, "pipe");
    reader_report = report;
    second_freezes_at_its_handlers_start = 1;
    sigset_t job_control, caller;
    sigemptyset(&job_control);
    sigaddset(&job_control, SIGTSTP);
    sigaddset(&job_control, SIGCONT);
    REQUIRE(pthread_sigmask(SIG_BLOCK, &job_control, &caller) == 0, "pthread_sigmask");
    pthread_t second, reader;
    REQUIRE(pthread_create(&second, NULL, take_the_second_stop, NULL) == 0, "pthread_create");
    REQUIRE(pthread_create(&reader, NULL, read_on_a_reader_thread, NULL) == 0, "pthread_create");
    REQUIRE(pthread_sigmask(SIG_SETMASK, &caller, NULL) == 0, "pthread_sigmask");
    arm_a_slow_give_back(second_thread_stall[1]);
    reinstall_waits_for_a_byte = second_thread_stall[0];
    /* SIGCONT is unblocked inside the first stop's handler, which unblocks it itself, and blocked after. */
    sigset_t continue_only;
    sigemptyset(&continue_only);
    sigaddset(&continue_only, SIGCONT);
    REQUIRE(pthread_sigmask(SIG_BLOCK, &continue_only, NULL) == 0, "pthread_sigmask");
    say(report, 'e');
    for (;;) {
        pause();
    }
}

static void post_stop_leaves_a_later_stop(void) {
    REQUIRE(pipe(session_notice) == 0, "pipe");
    start_program(post_stop_reader, 1);
    close(session_notice[1]);
    expect_report('e', "the program did not enter");
    type_key((char)session_original.c_cc[VSUSP]);
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 's', "the first Ctrl-Z's give-back did not stall");
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "the first Ctrl-Z did not stop the program");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the first stop left the terminal not cooked");
    shell_takes_the_terminal();
    foreground_continue();
    expect_stop(SIGTSTP, "the second thread's stop did not follow, before any other report");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the second thread's stop left the terminal raw");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "the second fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the second fg did not take the terminal");
    expect_quiet(500, "the program stopped, or took the terminal, again after the second fg");
    end_the_program();
}

/* bg with SIGTTOU ignored leaves the program running, cooked, and a shell's fg of a running job sends no SIGCONT.
 * Ctrl-Z then stops the program, since no stop is under way, and fg takes the terminal raw. */
static void reader_ignoring_sigttou(int report) {
    as_ignored(SIGTTOU);
    enter();
    say(report, 'e');
    read_and_report(report);
}

static void ctrl_z_after_an_ignored_sigttou(void) {
    start_program(reader_ignoring_sigttou, 1);
    expect_report('e', "the program did not enter");
    ctrl_z();
    REQUIRE(kill(-program, SIGCONT) == 0, "bg");
    expect_quiet(300, "bg with SIGTTOU ignored stopped the program, or took the terminal");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "bg changed the terminal");
    program_gets_the_terminal();
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "Ctrl-Z after an ignored SIGTTOU did not stop the program");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the stop left the terminal not cooked");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not take the terminal");
    end_the_program();
}

/* A stop is in flight from its give-back's release to its post-stop claim; meanwhile SIGTSTP may be at SIG_DFL, and
 * nothing but that stop takes its suspension or enters (TERMINAL_INPUT_PLAN.md, "The stop path"). Each case below
 * forces one interleaving in that window and checks that the stop which follows is cooked. */

/* Between a stop's continue and its re-install, SIGTSTP is at SIG_DFL, so a Ctrl-Z another thread takes then stops the
 * program by the default action. The continue leaves the suspension to the stop's post-stop check, so that stop is
 * cooked. The main thread's re-install is slowed to 300 ms, and the second thread unblocks SIGTSTP when it begins. */
static void arm_a_slow_reinstall(int notice) {
    atomic_store(&stall_notice, notice);
    atomic_store(&stall_milliseconds, 300);
    stall_reinstall = 1;
}

static void default_stop_during_the_reinstall_reader(int report) {
    reader_with_a_second_thread(report, take_the_second_stop, arm_a_slow_reinstall);
}

static void ctrl_z_during_the_reinstall(void) {
    REQUIRE(pipe(session_notice) == 0, "pipe");
    start_program(default_stop_during_the_reinstall_reader, 1);
    close(session_notice[1]);
    expect_report('e', "the program did not enter");
    ctrl_z();
    foreground_continue();
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 's', "the stop's re-install did not stall");
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "a Ctrl-Z during the re-install did not stop the program by SIGTSTP");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "a Ctrl-Z during the re-install stopped the program raw");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not take the terminal");
    expect_quiet(500, "the program stopped, or reported, again after fg");
    end_the_program();
}

/* A continue between a give-back and its raise, from SIGSTOP then fg in that instant or a stray SIGCONT, leaves the
 * stop's suspension, so the raise stops the program cooked. The main thread's SIG_DFL before its raise is slowed to
 * 300 ms; the second thread takes the continue the shell sends meanwhile, then blocks SIGCONT again, so fg's continue
 * runs on the stopped thread. */
static void *take_a_stray_continue(void *unused) {
    (void)unused;
    REQUIRE(hear_within(second_thread_stall[0], EVENT_MILLISECONDS) == 's', "the stop's default action did not stall");
    sigset_t all_but_continue;
    sigfillset(&all_but_continue);
    sigdelset(&all_but_continue, SIGCONT);
    say(session_notice[1], 's');
    (void)sigsuspend(&all_but_continue);
    for (;;) {
        pause();
    }
    return NULL;
}

static void stray_continue_reader(int report) {
    reader_with_a_second_thread(report, take_a_stray_continue, arm_a_slow_default_stop);
}

static void continue_before_the_raise(void) {
    REQUIRE(pipe(session_notice) == 0, "pipe");
    start_program(stray_continue_reader, 1);
    close(session_notice[1]);
    expect_report('e', "the program did not enter");
    type_key((char)session_original.c_cc[VSUSP]);
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 's', "the stop's default action did not stall");
    REQUIRE(kill(-program, SIGCONT) == 0, "SIGCONT");
    expect_stop(SIGTSTP, "Ctrl-Z did not stop the program by SIGTSTP");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "a continue before the stop's raise left the stop raw");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not take the terminal");
    expect_quiet(500, "the program stopped, or reported, again after fg");
    end_the_program();
}

/* Two stops in flight: a stray continue ends the first stop's suspension before its raise, and a Ctrl-Z another
 * thread takes then takes it over, stops the program, and after fg reaches its post-stop check first. Only the last stop
 * in flight takes the terminal back, so the first stop's raise stops the program cooked too, and only its fg makes it
 * raw. The main thread's SIG_DFL waits until the second thread's stop has returned; the second thread takes the
 * continue, then the Ctrl-Z, and fg's continue nests in its stop.
 *
 * The shell sends each signal as soon as it hears the second thread, so the second thread unblocks a signal before it
 * says so, and then waits for it to have run. The main thread blocks every signal inside its handler, so the second
 * thread is the only one that can take them. macOS (seen on Darwin 25.6) parks a signal that was generated while every
 * thread blocked it on one thread, and a later unblock on another thread never sees it, so a notice sent just ahead of
 * a sigsuspend, with the signal still blocked, could lose the signal. A handler runs on the second thread's own stack,
 * so its code resumes only after the handler has returned, and stops_ended, which a continue's handler moves, shows
 * that one ran. */
static int second_stop_returned[2];

/* Waits until a continue has counted past `resume_baseline`, then moves `resume_baseline` up to it. `what` is the
 * failure if none did. */
static void until_a_continue_counts(const char *what) {
    until_continued();
    const int ended = atomic_load(&blorp_terminal.stops_ended);
    REQUIRE(ended != resume_baseline, what);
    resume_baseline = ended;
}

static void *take_a_stray_continue_then_a_stop(void *unused) {
    (void)unused;
    REQUIRE(hear_within(second_thread_stall[0], EVENT_MILLISECONDS) == 's', "the stop's default action did not stall");
    sigset_t all_but_continue, all_but_stop, started_with;
    sigfillset(&all_but_continue);
    sigdelset(&all_but_continue, SIGCONT);
    sigfillset(&all_but_stop);
    sigdelset(&all_but_stop, SIGTSTP);
    resume_baseline = atomic_load(&blorp_terminal.stops_ended);
    /* The shell sends each signal the moment it hears us, so unblock it first: see above. */
    REQUIRE(pthread_sigmask(SIG_SETMASK, &all_but_continue, &started_with) == 0, "pthread_sigmask");
    say(session_notice[1], 's');
    until_a_continue_counts("no continue counted on the second thread");
    REQUIRE(pthread_sigmask(SIG_SETMASK, &all_but_stop, NULL) == 0, "pthread_sigmask");
    say(session_notice[1], 'c');
    until_a_continue_counts("the second thread's stop did not return after fg");
    REQUIRE(pthread_sigmask(SIG_SETMASK, &started_with, NULL) == 0, "pthread_sigmask");
    say(second_stop_returned[1], 'd');
    for (;;) {
        pause();
    }
    return NULL;
}

static void arm_a_default_stop_waiting_for_the_second(int notice) {
    atomic_store(&stall_notice, notice);
    default_stop_waits_for_a_byte = second_stop_returned[0];
}

static void two_stops_in_flight_reader(int report) {
    REQUIRE(pipe(second_stop_returned) == 0, "pipe");
    reader_with_a_second_thread(report, take_a_stray_continue_then_a_stop, arm_a_default_stop_waiting_for_the_second);
}

static void two_stops_in_flight(void) {
    REQUIRE(pipe(session_notice) == 0, "pipe");
    start_program(two_stops_in_flight_reader, 1);
    close(session_notice[1]);
    expect_report('e', "the program did not enter");
    type_key((char)session_original.c_cc[VSUSP]);
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 's', "the stop's default action did not stall");
    REQUIRE(kill(-program, SIGCONT) == 0, "SIGCONT");
    REQUIRE(hear_within(session_notice[0], EVENT_MILLISECONDS) == 'c', "the second thread did not take the continue");
    type_key((char)session_original.c_cc[VSUSP]);
    expect_stop(SIGTSTP, "the second thread's Ctrl-Z did not stop the program by SIGTSTP");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the second thread's stop left the terminal not cooked");
    shell_takes_the_terminal();
    foreground_continue();
    expect_stop(SIGTSTP, "the first stop's raise did not follow, before any report");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "the first stop's raise stopped the program raw");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('r', "the last fg did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the last fg did not take the terminal");
    expect_quiet(500, "the program stopped, or reported, again after the last fg");
    end_the_program();
}

/* A leave, then an entry on another thread, while a stop is in flight: the entry waits for that stop's post-stop
 * check, so the stop's raise finds the terminal cooked, and the entry takes it after fg. The main thread's SIG_DFL
 * before its raise waits until the second thread's entry waits. A continue before the Ctrl-Z leaves a wake byte
 * unread, which the waiting entry must drain, not spin on: the wake pipe becomes readable at most once (for the
 * post-stop wake byte), not repeatedly on the stale byte. */
static void *leave_and_enter_during_the_stop(void *unused) {
    (void)unused;
    REQUIRE(hear_within(second_thread_stall[0], EVENT_MILLISECONDS) == 's', "the stop's default action did not stall");
    leave();
    say(reader_report, 'l');
    atomic_store(&wake_ready_waits, 0);
    enter();
    REQUIRE(atomic_load(&wake_ready_waits) <= 1, "the entry waiting for the stop spun");
    say(reader_report, 'e');
    for (;;) {
        pause();
    }
    return NULL;
}

static void arm_a_default_stop_waiting_for_an_entry(int notice) {
    atomic_store(&stall_notice, notice);
    default_stop_waits_for_an_entry = 1;
}

static void leave_and_enter_reader(int report) {
    enter();
    REQUIRE(raise(SIGCONT) == 0, "raise");
    reader_report = report;
    start_a_second_thread(leave_and_enter_during_the_stop);
    arm_a_default_stop_waiting_for_an_entry(second_thread_stall[1]);
    say(report, 'e');
    for (;;) {
        pause();
    }
}

static void leave_and_enter_during_a_stop(void) {
    start_program(leave_and_enter_reader, 1);
    expect_report('e', "the program did not enter");
    type_key((char)session_original.c_cc[VSUSP]);
    expect_report('l', "the second thread did not leave during the stop");
    expect_stop(SIGTSTP, "the stop did not come before the second entry");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "an entry during the stop left the stop raw");
    shell_takes_the_terminal();
    foreground_continue();
    expect_report('e', "the entry waiting for the stop did not enter after fg");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the entry after fg did not take the terminal");
    expect_quiet(500, "the program stopped, or reported, again after fg");
    end_the_program();
}

/* Ctrl-C ends the program by SIGINT, cooked. */
static void ctrl_c(void) {
    enter_in_the_foreground();
    type_key((char)session_original.c_cc[VINTR]);
    const struct event event = next_change();
    REQUIRE(event.report == 0 && ended_by(event.status, SIGINT), "Ctrl-C did not end the program by SIGINT");
    REQUIRE(is_as(STDIN_FILENO, &session_original), "Ctrl-C left the terminal changed");
}

/* As `exec ./game`: the session leader is the program, and its stop is discarded, so the post-stop check takes
 * the terminal back and reports Resumed. */
static void as_the_session_leader(void) {
    as_the_default(SIGTTOU);
    as_the_default(SIGTTIN);
    as_the_default(SIGTSTP);
    enter();
}

static void session_leader_ctrl_z(void) {
    as_the_session_leader();
    type_key((char)session_original.c_cc[VSUSP]);
    const struct input input = read_within(EVENT_MILLISECONDS);
    REQUIRE(input.tag == RESUMED, "the session leader's discarded stop did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the session leader's terminal is not raw again");
    leave();
}

/* A second Ctrl-Z during the post-stop take, which is slowed to 600 ms: SIGTSTP is blocked through the take, so
 * the second stop runs after it, instead of nesting on the claim. */
static int typist_notice[2];

static void *type_on_the_stall(void *unused) {
    (void)unused;
    REQUIRE(hear_within(typist_notice[0], EVENT_MILLISECONDS) == 's', "the post-stop take did not stall");
    type_key((char)session_original.c_cc[VSUSP]);
    return NULL;
}

static void session_leader_second_ctrl_z(void) {
    sigset_t all;
    sigfillset(&all);
    REQUIRE(pipe(typist_notice) == 0, "pipe");
    sigset_t caller;
    (void)pthread_sigmask(SIG_SETMASK, &all, &caller);
    pthread_t typist;
    REQUIRE(pthread_create(&typist, NULL, type_on_the_stall, NULL) == 0, "pthread_create");
    (void)pthread_sigmask(SIG_SETMASK, &caller, NULL);
    as_the_session_leader();
    atomic_store(&stall_notice, typist_notice[1]);
    atomic_store(&stall_milliseconds, 600);
    atomic_store(&stall_raw_setting, 1);
    type_key((char)session_original.c_cc[VSUSP]);
    REQUIRE(pthread_join(typist, NULL) == 0, "pthread_join");
    int resumed = 0;
    for (struct input input = read_within(EVENT_MILLISECONDS); input.tag == RESUMED; input = read_within(1000)) {
        resumed++;
    }
    REQUIRE(resumed >= 1, "the two Ctrl-Zs reported no Resumed");
    REQUIRE(atomic_load(&blorp_terminal.phase) == BLORP_TERMINAL_HELD, "the session leader does not hold the terminal");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "the session leader's terminal is not raw");
    leave();
}

/* The shell: it leads a new session on the terminal, as a login shell does, and ignores the job-control signals,
 * as shells do. The case drains the controller, keeps what it showed, and acknowledges each mark; the shell marks
 * last, before its end hangs the terminal up. */
static void lead_the_terminal_session(void (*scenario)(void)) {
    const struct terminal terminal = open_terminal();
    session_original = settings_of(terminal.device);
    int reported[2], marked[2];
    REQUIRE(pipe(reported) == 0 && pipe(marked) == 0, "pipe");
    REQUIRE(fflush(NULL) == 0, "fflush");
    const pid_t shell = fork();
    REQUIRE(shell >= 0, "fork");
    if (shell == 0) {
        alarm(CHILD_ALARM_SECONDS);
        no_core_dumps();
        close(reported[0]);
        close(marked[1]);
        session_groups = reported[1];
        session_controller = terminal.controller;
        session_marks_read = marked[0];
        REQUIRE(setsid() >= 0 && ioctl(terminal.device, TIOCSCTTY, 0) == 0, "the session's controlling terminal");
        put_on(terminal.device, STDIN_FILENO);
        put_on(terminal.device, STDOUT_FILENO);
        close(terminal.device);
        as_ignored(SIGTTOU);
        as_ignored(SIGTTIN);
        as_ignored(SIGTSTP);
        scenario();
        mark();
        _exit(0);
    }
    close(reported[1]);
    close(marked[0]);
    close(terminal.device);
    started_group(shell);
    REQUIRE(fcntl(reported[0], F_SETFL, O_NONBLOCK) == 0, "fcntl");
    char shown[1024];
    size_t length = 0;
    int status = 0;
    pid_t ended = 0;
    while (ended == 0) {
        struct pollfd waits[2] = {{terminal.controller, POLLIN, 0}, {reported[0], POLLIN, 0}};
        (void)poll(waits, 2, 10);
        char drained[256];
        if ((waits[0].revents & POLLIN) != 0) {
            const ssize_t received = read(terminal.controller, drained, sizeof drained);
            for (ssize_t index = 0; index < received; index++) {
                if (length < sizeof shown) {
                    shown[length++] = drained[index];
                }
                if (drained[index] == MARK[0]) {
                    say(marked[1], 'm');
                }
            }
        }
        pid_t group;
        while (read(reported[0], &group, sizeof group) == (ssize_t)sizeof group) {
            started_group(group);
        }
        ended = waitpid(shell, &status, WNOHANG);
        REQUIRE(ended >= 0, "waitpid");
    }
    tear_down();
    REQUIRE(exited_with(status, 0), "the session failed");
    if (session_shows != NULL) {
        expect_showed(shown, length, session_shows, "the alternate screen's escapes are not around each frame");
    }
}

static void session_ctrl_z_then_fg(void) { lead_the_terminal_session(ctrl_z_then_fg); }
static void session_bg(void) { lead_the_terminal_session(ctrl_z_bg_then_fg); }
static void session_bg_with_a_second_member(void) { lead_the_terminal_session(bg_with_a_second_group_member); }
static void session_background_entry(void) { lead_the_terminal_session(background_entry_then_fg); }
static void session_background_entry_settings_changed(void) {
    lead_the_terminal_session(background_entry_settings_changed_then_fg);
}
static void session_background_entry_killed(void) { lead_the_terminal_session(background_entry_then_kill); }
static void session_sigstop(void) { lead_the_terminal_session(sigstop_then_fg); }
static void session_leader_discarded_stop(void) { lead_the_terminal_session(session_leader_ctrl_z); }
static void session_leader_nested_stop(void) { lead_the_terminal_session(session_leader_second_ctrl_z); }
static void session_second_ctrl_z(void) { lead_the_terminal_session(second_ctrl_z_on_one_thread); }
static void session_second_ctrl_z_during_the_stop(void) { lead_the_terminal_session(second_ctrl_z_during_the_stop); }
static void session_second_ctrl_z_after_the_resume(void) { lead_the_terminal_session(second_ctrl_z_after_the_resume); }
static void session_post_stop_leaves_a_later_stop(void) { lead_the_terminal_session(post_stop_leaves_a_later_stop); }
static void session_ctrl_z_after_an_ignored_sigttou(void) { lead_the_terminal_session(ctrl_z_after_an_ignored_sigttou); }
static void session_ctrl_z_during_the_reinstall(void) { lead_the_terminal_session(ctrl_z_during_the_reinstall); }
static void session_continue_before_the_raise(void) { lead_the_terminal_session(continue_before_the_raise); }
static void session_two_stops_in_flight(void) { lead_the_terminal_session(two_stops_in_flight); }
static void session_leave_and_enter_during_a_stop(void) { lead_the_terminal_session(leave_and_enter_during_a_stop); }

/* The same sessions on the alternate screen, with what the terminal must show: every give-back leaves the screen and
 * every take enters it, but for fg's continue after SIGSTOP, which finds the screen never left. */
static void on_the_screen(void (*scenario)(void), const char *shows) {
    entering_the_screen = 1;
    session_shows = shows;
    lead_the_terminal_session(scenario);
}

static const char STOPPED_AND_CONTINUED[] = ENTER_SCREEN "F" MARK LEAVE_SCREEN ENTER_SCREEN "R" LEAVE_SCREEN;
static void screen_ctrl_z_then_fg(void) { on_the_screen(ctrl_z_then_fg, STOPPED_AND_CONTINUED); }
static void screen_bg(void) { on_the_screen(ctrl_z_bg_then_fg, STOPPED_AND_CONTINUED); }
static void screen_sigstop(void) { on_the_screen(sigstop_then_fg, ENTER_SCREEN "F" MARK "R" LEAVE_SCREEN); }
static void screen_ctrl_c(void) { on_the_screen(ctrl_c, ENTER_SCREEN "F" MARK LEAVE_SCREEN); }
static void screen_background_entry(void) { on_the_screen(background_entry_then_fg, ENTER_SCREEN "F" LEAVE_SCREEN); }

/* ---- screen modes and Resized (TU-E) ---- */

static void screen_modes_enter_and_leave_each_combination(void) {
    const struct {
        int64_t mask;
        const char *expected;
        const char *what;
    } combinations[] = {
        {0, ENTER_SCREEN "frame" LEAVE_SCREEN, "zero mode mask"},
        {MODE_MOUSE_CLICKS, ENTER_SCREEN ENTER_CLICKS "frame" LEAVE_CLICKS LEAVE_SCREEN, "mouse clicks"},
        {MODE_MOUSE_DRAGS, ENTER_SCREEN ENTER_DRAGS "frame" LEAVE_DRAGS LEAVE_SCREEN, "mouse drags"},
        {MODE_MOUSE_MOTION, ENTER_SCREEN ENTER_MOTION "frame" LEAVE_MOTION LEAVE_SCREEN, "mouse motion"},
        {MODE_PASTE, ENTER_SCREEN ENTER_PASTE "frame" LEAVE_PASTE LEAVE_SCREEN, "bracketed paste"},
        {MODE_FOCUS, ENTER_SCREEN ENTER_FOCUS "frame" LEAVE_FOCUS LEAVE_SCREEN, "focus reports"},
        {MODE_MOUSE_MOTION | MODE_PASTE | MODE_FOCUS,
         ENTER_SCREEN ENTER_MOTION ENTER_PASTE ENTER_FOCUS "frame" LEAVE_FOCUS LEAVE_PASTE LEAVE_MOTION LEAVE_SCREEN,
         "all modes together"},
    };
    for (size_t index = 0; index < sizeof combinations / sizeof combinations[0]; index++) {
        const struct terminal terminal = terminal_on_input(1);
        const struct termios original = settings_of(STDIN_FILENO);
        REQUIRE(enter_modes_code(combinations[index].mask) == 0, combinations[index].what);
        REQUIRE(is_raw_from(STDIN_FILENO, &original), "screen modes did not set raw settings");
        REQUIRE(fputs("frame", stdout) >= 0, "fputs");
        leave();
        REQUIRE(is_as(STDIN_FILENO, &original), "leaving screen modes did not restore settings");
        expect_shown(terminal.controller, terminal.device, combinations[index].expected, combinations[index].what);
        REQUIRE(close(terminal.device) == 0 && close(terminal.controller) == 0, "close");
    }
}

#define ENTER_MODES_SAMPLE ENTER_SCREEN ENTER_DRAGS ENTER_PASTE ENTER_FOCUS
#define LEAVE_MODES_SAMPLE LEAVE_FOCUS LEAVE_PASTE LEAVE_DRAGS LEAVE_SCREEN

static void screen_modes_each_ending(void) {
    entering_modes = MODE_MOUSE_DRAGS | MODE_PASTE | MODE_FOCUS;
    const char *const dropped = ENTER_MODES_SAMPLE LEAVE_MODES_SAMPLE;
    const char *const flushed = ENTER_MODES_SAMPLE "frame" LEAVE_MODES_SAMPLE;
    REQUIRE(exited_with(status_after_ending(exit_one, flushed, "exit(1) with screen modes"), 1),
            "exit(1) with screen modes did not exit 1");
    const struct {
        int number;
        const char *what;
    } endings[] = {{SIGINT, "SIGINT with screen modes"},
                   {SIGQUIT, "SIGQUIT with screen modes"},
                   {SIGTERM, "SIGTERM with screen modes"},
                   {SIGHUP, "SIGHUP with screen modes"},
                   {SIGABRT, "SIGABRT with screen modes"}};
    for (size_t index = 0; index < sizeof endings / sizeof endings[0]; index++) {
        ending_signal = endings[index].number;
        const int status = status_after_ending(raise_the_signal, dropped, endings[index].what);
        REQUIRE(ended_by(status, endings[index].number), endings[index].what);
    }
    const int faulted = status_after_ending(fault_the_program, flushed, "a fault with screen modes");
    REQUIRE(ended_by(faulted, SIGABRT), "a fault with screen modes did not end by SIGABRT");
    const int interrupted = status_after_ending(call_exit_interrupted, flushed, "exit_interrupted with screen modes");
    REQUIRE(ended_by(interrupted, SIGINT), "exit_interrupted with screen modes did not end by SIGINT");
    entering_modes = -1;
}

static void screen_modes_ctrl_z_then_fg(void) {
    entering_modes = MODE_MOUSE_DRAGS | MODE_PASTE | MODE_FOCUS;
    on_the_screen(ctrl_z_then_fg,
                  ENTER_MODES_SAMPLE "F" MARK LEAVE_MODES_SAMPLE ENTER_MODES_SAMPLE "R" LEAVE_MODES_SAMPLE);
    entering_modes = -1;
}

static void screen_modes_sigstop(void) {
    entering_modes = MODE_MOUSE_DRAGS | MODE_PASTE | MODE_FOCUS;
    on_the_screen(sigstop_then_fg, ENTER_MODES_SAMPLE "F" MARK "R" LEAVE_MODES_SAMPLE);
    entering_modes = -1;
}

static void screen_modes_output_not_a_terminal(void) {
    const struct terminal terminal = terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    int output[2];
    REQUIRE(pipe(output) == 0 && fcntl(output[0], F_SETFL, O_NONBLOCK) == 0, "pipe");
    put_on(output[1], STDOUT_FILENO);
    REQUIRE(enter_modes_code(MODE_MOUSE_CLICKS | MODE_PASTE) == OUTPUT_NOT_A_TERMINAL_CODE,
            "screen modes on a pipe stdout is not OutputNotATerminal");
    REQUIRE(is_as(STDIN_FILENO, &original), "refused screen modes changed the terminal");
    char byte;
    REQUIRE(read(output[0], &byte, 1) < 0 && errno == EAGAIN, "refused screen modes wrote to stdout");
    expect_shown(terminal.controller, terminal.device, "", "refused screen modes wrote to the terminal");
}

static void two_resizes_in_child(void) {
    terminal_on_input(0);
    enter();
    REQUIRE(raise(SIGWINCH) == 0 && raise(SIGWINCH) == 0, "raise SIGWINCH");
    const struct input first = read_within(EVENT_MILLISECONDS);
    REQUIRE(first.tag == RESIZED && first.length == 0, "two SIGWINCHs did not report Resized");
    const struct input second = read_within(100);
    REQUIRE(second.tag == NOTHING_YET, "two SIGWINCHs reported Resized twice");
    leave();
}

static void two_resizes_report_one_resized(void) {
    const int status = status_of_child(two_resizes_in_child);
    REQUIRE(exited_with(status, 0), "two resizes did not report one Resized");
}

static void resize_on_another_thread(void) {
    terminal_on_input(0);
    enter();
    atomic_store(&input_waits, 0);
    pthread_t reader;
    REQUIRE(pthread_create(&reader, NULL, read_until_resumed, NULL) == 0, "pthread_create");
    while (atomic_load(&input_waits) == 0) {
        (void)poll(NULL, 0, 1);
    }
    const int64_t start = milliseconds_now();
    REQUIRE(raise(SIGWINCH) == 0, "raise SIGWINCH");
    REQUIRE(pthread_join(reader, NULL) == 0, "pthread_join");
    REQUIRE(woken_input.tag == RESIZED && woken_input.length == 0, "SIGWINCH did not wake read_input with Resized");
    REQUIRE(milliseconds_now() - start < 2000, "read_input waited past SIGWINCH");
    leave();
}

static void resize_wakes_another_threads_wait(void) {
    const int status = status_of_child(resize_on_another_thread);
    REQUIRE(exited_with(status, 0), "SIGWINCH did not wake another thread's read_input");
}

static void ctrl_z_resize_then_fg(void) {
    enter_in_the_foreground();
    ctrl_z();
    const struct winsize resized = {40, 120, 0, 0};
    REQUIRE(ioctl(session_controller, TIOCSWINSZ, &resized) == 0, "TIOCSWINSZ");
    REQUIRE(kill(-program, SIGWINCH) == 0, "SIGWINCH");
    foreground_continue();
    expect_report('r', "fg after resize during stop did not report Resumed");
    REQUIRE(is_raw_from(STDIN_FILENO, &session_original), "fg did not make the terminal raw");
    expect_quiet(300, "a resize during a stop reported Resized or another Resumed");
    end_the_program();
}

static void resize_during_stop_reports_only_resumed(void) {
    lead_the_terminal_session(ctrl_z_resize_then_fg);
}

static void stale_resize_in_child(void) {
    terminal_on_input(0);
    enter();
    REQUIRE(raise(SIGWINCH) == 0, "raise SIGWINCH");
    leave();
    enter();
    const struct input input = read_within(100);
    REQUIRE(input.tag == NOTHING_YET, "an earlier scope's resize reported Resized");
    leave();
}

static void stale_resize_reports_nothing(void) {
    const int status = status_of_child(stale_resize_in_child);
    REQUIRE(exited_with(status, 0), "a stale resize was reported");
}

static void bell_without_flag_in_child(void) {
    const struct terminal terminal = terminal_on_input(0);
    enter();
    atomic_store(&input_waits, 0);
    pthread_t reader;
    REQUIRE(pthread_create(&reader, NULL, read_until_resumed, NULL) == 0, "pthread_create");
    while (atomic_load(&input_waits) == 0) {
        (void)poll(NULL, 0, 1);
    }
    /* Ring the doorbell with neither flag set: read_input must drain it and keep waiting. */
    blorp_terminal_wake();
    (void)poll(NULL, 0, 80);
    write_all(terminal.controller, "k", 1);
    REQUIRE(pthread_join(reader, NULL) == 0, "pthread_join");
    REQUIRE(typed(&woken_input, "k"), "a bare wake bell ended read_input instead of waiting for the key");
    leave();
}

static void bell_with_no_flag_keeps_waiting(void) {
    const int status = status_of_child(bell_without_flag_in_child);
    REQUIRE(exited_with(status, 0), "a wake bell with no flag did not keep waiting");
}

static int report_controller = -1;

/* Waits until the controller sees the disable sequence, then sends an in-flight report. */
static const char *report_disable = NULL;
static const char *report_payload = NULL;

static void *send_in_flight_report(void *unused) {
    (void)unused;
    char seen[256];
    size_t length = 0;
    const size_t disable_length = strlen(report_disable);
    while (length < sizeof seen) {
        struct pollfd wait = {report_controller, POLLIN, 0};
        REQUIRE(poll(&wait, 1, EVENT_MILLISECONDS) == 1, "controller did not see mode disable");
        const ssize_t received = read(report_controller, seen + length, 1);
        REQUIRE(received == 1, "read controller");
        length++;
        if (length >= disable_length && memcmp(seen + length - disable_length, report_disable, disable_length) == 0) {
            break;
        }
    }
    write_all(report_controller, report_payload, strlen(report_payload));
    return NULL;
}

static void drain_report_in_child(int64_t mode, const char *disable, const char *payload) {
    const struct terminal terminal = terminal_on_input(1);
    const struct termios original = settings_of(STDIN_FILENO);
    report_controller = terminal.controller;
    report_disable = disable;
    report_payload = payload;
    REQUIRE(enter_modes_code(mode) == 0, "enter report mode");
    pthread_t sender;
    REQUIRE(pthread_create(&sender, NULL, send_in_flight_report, NULL) == 0, "pthread_create");
    /* The report is on standard input before the drain first waits, so the case tests that leave drains it, not how
     * long the drain waits for quiet. The give-back's flush would also discard a report already there, so the drain
     * must be seen to read it. */
    atomic_store(&input_bytes_read, 0);
    drain_waits_for_input = 1;
    leave();
    REQUIRE(pthread_join(sender, NULL) == 0, "pthread_join");
    REQUIRE(atomic_load(&input_bytes_read) == (int)strlen(payload), "leave did not drain the in-flight report");
    REQUIRE(!drain_waits_for_input, "leave's drain did not wait for standard input");
    REQUIRE(is_as(STDIN_FILENO, &original), "leave did not restore settings after draining reports");
    /* Switch off ICANON briefly so even a partial line without '\n' (like an SGR mouse report) is readable. */
    struct termios peek = original;
    peek.c_lflag &= ~(tcflag_t)ICANON;
    peek.c_cc[VMIN] = 0;
    peek.c_cc[VTIME] = 0;
    REQUIRE(tcsetattr(STDIN_FILENO, TCSANOW, &peek) == 0, "tcsetattr peek");
    char leftover[64];
    const ssize_t leaked = read(STDIN_FILENO, leftover, sizeof leftover);
    REQUIRE(leaked == 0 || (leaked < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)),
            "an in-flight report remained in stdin after leave");
    REQUIRE(close(terminal.device) == 0 && close(terminal.controller) == 0, "close");
}

static void mouse_exit_drain_in_child(void) {
    drain_report_in_child(MODE_MOUSE_CLICKS, LEAVE_CLICKS, "\x1b[<0;10;5M");
    drain_report_in_child(MODE_FOCUS, LEAVE_FOCUS, "\x1b[O");
}

static void mouse_exit_drains_in_flight_report(void) {
    const int status = status_of_child(mouse_exit_drain_in_child);
    REQUIRE(exited_with(status, 0), "normal exit with mouse or focus reporting on did not drain in-flight reports");
}

/* While a process.run child is counted by blorp_terminal_begin_run, all three terminal scopes refuse with
 * ChildRunning without changing settings or writing escapes, and enter again once blorp_terminal_end_run runs. */
static void child_running_refuses_all_three_scopes(void) {
    const struct terminal terminal = terminal_on_input(1);
    const struct termios original = settings_of(STDIN_FILENO);
    REQUIRE(blorp_terminal_begin_run() == 1, "begin_run on IDLE failed");
    REQUIRE(entry_code(0) == CHILD_RUNNING_CODE, "raw mode during run was not ChildRunning");
    REQUIRE(entry_code(1) == CHILD_RUNNING_CODE, "alternate screen during run was not ChildRunning");
    REQUIRE(enter_modes_code(MODE_MOUSE_CLICKS | MODE_PASTE) == CHILD_RUNNING_CODE,
            "screen modes during run was not ChildRunning");
    REQUIRE(is_as(STDIN_FILENO, &original), "refused entries changed terminal settings");
    expect_shown(terminal.controller, terminal.device, "", "refused entries wrote to the terminal");
    blorp_terminal_end_run();
    REQUIRE(entry_code(0) == 0, "raw mode failed after end_run");
    leave();
    REQUIRE(entry_code(1) == 0, "alternate screen failed after end_run");
    leave();
    REQUIRE(enter_modes_code(MODE_MOUSE_CLICKS | MODE_PASTE) == 0, "screen modes failed after end_run");
    leave();
    REQUIRE(is_as(STDIN_FILENO, &original), "settings not restored after leaving");
}

/* Two entries waiting on one stop in flight: one enters and the other gets InUse without hanging, even when the
 * first entry drains the wake pipe before the second observes it. */
static void *enter_on_thread(void *result_out) {
    *(int64_t *)result_out = entry_code(0);
    return NULL;
}

static void two_entries_wait_for_one_stop(void) {
    terminal_on_input(0);
    const struct termios original = settings_of(STDIN_FILENO);
    enter();
    leave();
    /* First: two threads both waiting on one stop in flight, woken by one wake byte. */
    atomic_store(&input_waits, 0);
    sigset_t caller;
    REQUIRE(blorp_terminal_claim_blocked(&caller) == BLORP_TERMINAL_IDLE, "expected IDLE");
    blorp_terminal.stopping = 1;
    blorp_terminal_release_blocked(BLORP_TERMINAL_IDLE, &caller);
    int64_t first_code = -1, second_code = -1;
    pthread_t first_thread, second_thread;
    REQUIRE(pthread_create(&first_thread, NULL, enter_on_thread, &first_code) == 0, "pthread_create first");
    REQUIRE(pthread_create(&second_thread, NULL, enter_on_thread, &second_code) == 0, "pthread_create second");
    while (atomic_load(&input_waits) < 2) {
        (void)poll(NULL, 0, 1);
    }
    REQUIRE(blorp_terminal_claim_blocked(&caller) == BLORP_TERMINAL_IDLE, "expected IDLE before wake");
    blorp_terminal.stopping = 0;
    blorp_terminal_wake();
    blorp_terminal_release_blocked(BLORP_TERMINAL_IDLE, &caller);
    REQUIRE(pthread_join(first_thread, NULL) == 0 && pthread_join(second_thread, NULL) == 0, "pthread_join");
    REQUIRE((first_code == 0 && second_code == IN_USE_CODE) || (first_code == IN_USE_CODE && second_code == 0),
            "expected one entry to succeed and the other to receive InUse");
    leave();
    /* Second: lost-wake window where the wake pipe stays empty after another entry takes the terminal. */
    atomic_store(&input_waits, 0);
    REQUIRE(blorp_terminal_claim_blocked(&caller) == BLORP_TERMINAL_IDLE, "expected IDLE for lost-wake");
    blorp_terminal.stopping = 1;
    blorp_terminal_release_blocked(BLORP_TERMINAL_IDLE, &caller);
    int64_t third_code = -1;
    pthread_t third_thread;
    REQUIRE(pthread_create(&third_thread, NULL, enter_on_thread, &third_code) == 0, "pthread_create third");
    while (atomic_load(&input_waits) < 1) {
        (void)poll(NULL, 0, 1);
    }
    REQUIRE(blorp_terminal_claim_blocked(&caller) == BLORP_TERMINAL_IDLE, "expected IDLE before takeover");
    blorp_terminal.stopping = 0;
    (void)blorp_terminal_drain_wake();
    blorp_terminal_release_blocked(BLORP_TERMINAL_HELD, &caller);
    REQUIRE(pthread_join(third_thread, NULL) == 0, "pthread_join third");
    REQUIRE(third_code == IN_USE_CODE, "second waiter did not recheck and observe InUse on empty wake pipe");
    REQUIRE(blorp_terminal_claim_blocked(&caller) == BLORP_TERMINAL_HELD, "expected HELD");
    blorp_terminal_release_blocked(BLORP_TERMINAL_IDLE, &caller);
    REQUIRE(is_as(STDIN_FILENO, &original), "terminal settings changed");
}

/* ---- the cases ---- */

struct terminal_case {
    const char *name;
    void (*run)(void);
};

static const char *case_directory = NULL;
static void run_in_a_scope_here(void) { run_in_a_scope(case_directory); }

static const struct terminal_case CASES[] = {
    {"raw_flags_and_exact_restore", raw_flags_and_exact_restore},
    {"control_keys_arrive_as_bytes", control_keys_arrive_as_bytes},
    {"ctrl_s_before_entry_output_flows", ctrl_s_before_entry_output_flows},
    {"ctrl_s_before_the_screen", ctrl_s_before_the_screen},
    {"in_use_from_the_claimed_phase", in_use_from_the_claimed_phase},
    {"the_screen_in_use_for_each_nesting", the_screen_in_use_for_each_nesting},
    {"input_not_a_terminal", input_not_a_terminal},
    {"output_not_a_terminal", output_not_a_terminal},
    {"not_the_controlling_terminal", not_the_controlling_terminal},
    {"read_exact_then_read_input", read_exact_then_read_input},
    {"nothing_yet_no_sooner_than_the_timeout", nothing_yet_no_sooner_than_the_timeout},
    {"a_200_year_timeout", a_200_year_timeout},
    {"an_interrupted_wait_waits_for_the_rest", an_interrupted_wait_waits_for_the_rest},
    {"a_closed_controller_is_the_end_of_input", a_closed_controller_is_the_end_of_input},
    {"a_flushed_key_waits_for_the_next", a_flushed_key_waits_for_the_next},
    {"a_cancel_in_the_wait", a_cancel_in_the_wait},
    {"a_cancellable_read_refuses_a_held_line_lock", a_cancellable_read_refuses_a_held_line_lock},
    {"exit_in_a_scope", exit_in_a_scope},
    {"each_fatal_signal", each_fatal_signal},
    {"a_parent_ignored_sigterm_stays_ignored", a_parent_ignored_sigterm_stays_ignored},
    {"an_interrupted_restore_is_retried", an_interrupted_restore_is_retried},
    {"exit_interrupted_in_a_scope", exit_interrupted_in_a_scope},
    {"two_fatal_signals_on_two_threads", two_fatal_signals_on_two_threads},
    {"a_forked_childs_sigterm", a_forked_childs_sigterm},
    {"run_in_a_scope", run_in_a_scope_here},
    {"rearmed_after_a_reset", rearmed_after_a_reset},
    {"the_screen_around_a_frame", the_screen_around_a_frame},
    {"each_ending_on_the_screen", each_ending_on_the_screen},
    {"session_ctrl_z_then_fg", session_ctrl_z_then_fg},
    {"session_bg", session_bg},
    {"session_bg_with_a_second_member", session_bg_with_a_second_member},
    {"session_background_entry", session_background_entry},
    {"session_background_entry_settings_changed", session_background_entry_settings_changed},
    {"session_background_entry_killed", session_background_entry_killed},
    {"session_sigstop", session_sigstop},
    {"session_leader_discarded_stop", session_leader_discarded_stop},
    {"session_leader_nested_stop", session_leader_nested_stop},
    {"session_second_ctrl_z", session_second_ctrl_z},
    {"session_second_ctrl_z_during_the_stop", session_second_ctrl_z_during_the_stop},
    {"session_second_ctrl_z_after_the_resume", session_second_ctrl_z_after_the_resume},
    {"session_post_stop_leaves_a_later_stop", session_post_stop_leaves_a_later_stop},
    {"session_ctrl_z_after_an_ignored_sigttou", session_ctrl_z_after_an_ignored_sigttou},
    {"session_ctrl_z_during_the_reinstall", session_ctrl_z_during_the_reinstall},
    {"session_continue_before_the_raise", session_continue_before_the_raise},
    {"session_two_stops_in_flight", session_two_stops_in_flight},
    {"session_leave_and_enter_during_a_stop", session_leave_and_enter_during_a_stop},
    {"screen_ctrl_z_then_fg", screen_ctrl_z_then_fg},
    {"screen_bg", screen_bg},
    {"screen_sigstop", screen_sigstop},
    {"screen_ctrl_c", screen_ctrl_c},
    {"screen_background_entry", screen_background_entry},
    {"resumed_ends_another_threads_wait", resumed_ends_another_threads_wait},
    {"a_stale_wake_reports_nothing", a_stale_wake_reports_nothing},
    {"the_size_is_the_windows", the_size_is_the_windows},
    {"the_size_off_a_terminal", the_size_off_a_terminal},
    {"screen_modes_enter_and_leave_each_combination", screen_modes_enter_and_leave_each_combination},
    {"screen_modes_each_ending", screen_modes_each_ending},
    {"screen_modes_ctrl_z_then_fg", screen_modes_ctrl_z_then_fg},
    {"screen_modes_sigstop", screen_modes_sigstop},
    {"screen_modes_output_not_a_terminal", screen_modes_output_not_a_terminal},
    {"two_resizes_report_one_resized", two_resizes_report_one_resized},
    {"resize_wakes_another_threads_wait", resize_wakes_another_threads_wait},
    {"resize_during_stop_reports_only_resumed", resize_during_stop_reports_only_resumed},
    {"stale_resize_reports_nothing", stale_resize_reports_nothing},
    {"bell_with_no_flag_keeps_waiting", bell_with_no_flag_keeps_waiting},
    {"mouse_exit_drains_in_flight_report", mouse_exit_drains_in_flight_report},
    {"print_before_screen_exit", print_before_screen_exit},
    {"child_running_refuses_all_three_scopes", child_running_refuses_all_three_scopes},
    {"two_entries_wait_for_one_stop", two_entries_wait_for_one_stop},
};

int main(int argc, char **argv) {
    /* The child process.run starts in run_in_a_scope. */
    if (argc == 3 && strcmp(argv[1], "write-marker") == 0) {
        const int marker = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0600);
        return marker >= 0 && close(marker) == 0 ? 0 : 1;
    }
    if (argc != 3) {
        say_error("usage: terminal_test CASE DIRECTORY\n");
        return 2;
    }
    probe_program = argv[0];
    case_name = argv[1];
    case_directory = argv[2];
    driver = getpid();
    /* Every case starts from the default dispositions, whatever started the suite: a script's `make test &` ignores
     * SIGINT and SIGQUIT, and entry rightly leaves an ignored signal ignored. */
    const int defaults[] = {SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGTSTP, SIGCONT, SIGTTOU, SIGTTIN, SIGWINCH};
    for (size_t index = 0; index < sizeof defaults / sizeof defaults[0]; index++) {
        as_the_default(defaults[index]);
    }
    struct sigaction alarm_action;
    memset(&alarm_action, 0, sizeof alarm_action);
    alarm_action.sa_handler = on_case_alarm;
    sigfillset(&alarm_action.sa_mask);
    (void)sigaction(SIGALRM, &alarm_action, NULL);
    alarm(CASE_ALARM_SECONDS);
    blorp_memory_start();
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        if (strcmp(CASES[index].name, case_name) == 0) {
            CASES[index].run();
            alarm(0);
            return blorp_memory_finish(0);
        }
    }
    fail("no such case");
    return 2;
}
