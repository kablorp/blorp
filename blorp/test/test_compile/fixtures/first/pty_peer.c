/* Portable POSIX PTY peer for lent-resource `first:` E2E tests (test/test_compile/jobs.brp) and
 * termination's terminal cases (test/test_compile/termination.brp).
 * Opens a pseudo-terminal (`posix_openpt`), spawns the Blorp test binary as session leader with the
 * PTY slave on STDIN and a pipe on STDOUT (preserving STDERR for strict leak accounting), waits for
 * the child's "READY\n" handshake inside `with_raw_mode`, injects the mode's input/signal stimulus,
 * releases the child via a FIFO gate, and forwards the child's remaining STDOUT verbatim. The terminate
 * modes send SIGTERM instead, and once more after the child's next line for terminate_twice, and release no
 * gate. A child a signal ended is reported as `signal N` on STDOUT, and the child must leave the terminal's
 * settings as they were before it ran.
 *
 * The quit_on_step mode is for a program that draws on the alternate screen and never prints READY: its
 * STDOUT is the terminal too, read from the controller, and the peer forwards it until a frame shows the
 * first loaded step, then types "q" and releases no gate.
 *
 *   pty_peer MODE GATE_FIFO BINARY BINARY_MODE
 */
#define _POSIX_C_SOURCE 200809L
/* posix_openpt and TIOCSCTTY need these on glibc, matching terminal_test.c. */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

enum { PEER_FAILED = 99, ALARM_SECONDS = 30, POLL_MILLISECONDS = 50 };

static volatile sig_atomic_t child_group = 0;
static const char *gate_path = NULL;

static void say_error(const char *text) {
    size_t length = strlen(text);
    while (length > 0) {
        const ssize_t written = write(STDERR_FILENO, text, length);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return;
        text += (size_t)written;
        length -= (size_t)written;
    }
}

/* Async-signal-safe: called on alarm and parent failure paths. */
static void tear_down(void) {
    const pid_t group = (pid_t)child_group;
    if (group > 0) {
        (void)kill(-group, SIGKILL);
        (void)kill(-group, SIGCONT);
    }
    if (gate_path != NULL) (void)unlink(gate_path);
}

static void on_alarm(int number) {
    (void)number;
    say_error("pty_peer: timed out\n");
    tear_down();
    _exit(PEER_FAILED);
}

static void fail_parent(const char *what, int err) {
    if (err != 0) {
        fprintf(stderr, "pty_peer: %s: %s\n", what, strerror(err));
    } else {
        fprintf(stderr, "pty_peer: %s\n", what);
    }
    fflush(stderr);
    const pid_t group = (pid_t)child_group;
    tear_down();
    if (group > 0) {
        int ignored = 0;
        while (waitpid(group, &ignored, 0) < 0 && errno == EINTR) {}
    }
    _exit(PEER_FAILED);
}

/* Waits for `fd` to have output. Returns 0 once `child` has exited, with its status in `status`. */
static int wait_for_output(int fd, pid_t child, int *status) {
    for (;;) {
        struct pollfd output = {.fd = fd, .events = POLLIN, .revents = 0};
        const int ready = poll(&output, 1, POLL_MILLISECONDS);
        if (ready > 0) return 1;
        if (ready < 0 && errno != EINTR) fail_parent("poll terminal output", errno);
        if (ready == 0 && waitpid(child, status, WNOHANG) == child) return 0;
    }
}

static void fail_child(const char *what) {
    const int err = errno;
    say_error("pty_peer child: ");
    say_error(what);
    say_error(": ");
    say_error(strerror(err));
    say_error("\n");
    _exit(PEER_FAILED);
}

static void write_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    while (len > 0) {
        const ssize_t put = write(fd, p, len);
        if (put < 0 && errno == EINTR) continue;
        if (put < 0) fail_parent("write", errno);
        p += (size_t)put;
        len -= (size_t)put;
    }
}

static void read_line_or_fail(int fd, char *line, size_t capacity, size_t *out_len, const char *eof_msg) {
    size_t used = 0;
    while (used + 1 < capacity) {
        const ssize_t got = read(fd, line + used, 1);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail_parent("read line", errno);
        if (got == 0) fail_parent(eof_msg, 0);
        used++;
        if (line[used - 1] == '\n') break;
    }
    line[used] = '\0';
    if (out_len != NULL) *out_len = used;
}

/* terminal_test.c's comparison: PENDIN and FLUSHO are the line's state, not its settings. */
static int same_settings(const struct termios *left, const struct termios *right) {
    const tcflag_t line_state = PENDIN | FLUSHO;
    return left->c_iflag == right->c_iflag && left->c_oflag == right->c_oflag && left->c_cflag == right->c_cflag &&
           (left->c_lflag & ~line_state) == (right->c_lflag & ~line_state) &&
           memcmp(left->c_cc, right->c_cc, sizeof left->c_cc) == 0;
}

static void release_gate(const char *fifo) {
    int fd;
    while ((fd = open(fifo, O_WRONLY)) < 0 && errno == EINTR) {}
    if (fd < 0) fail_parent("open gate fifo", errno);
    write_all(fd, "go", 2);
    if (close(fd) != 0) fail_parent("close gate fifo", errno);
}

int main(int argc, char **argv) {
    struct sigaction alarm_action;
    memset(&alarm_action, 0, sizeof alarm_action);
    alarm_action.sa_handler = on_alarm;
    if (sigaction(SIGALRM, &alarm_action, NULL) != 0) fail_parent("sigaction SIGALRM", errno);
    alarm(ALARM_SECONDS);
    signal(SIGPIPE, SIG_IGN);
    if (argc != 5) {
        fprintf(stderr, "pty_peer: usage: pty_peer MODE GATE_FIFO BINARY BINARY_MODE\n");
        return PEER_FAILED;
    }
    const char *const mode = argv[1];
    const char *const gate = argv[2];
    const char *const binary = argv[3];
    const char *const binary_mode = argv[4];

    (void)unlink(gate);
    if (mkfifo(gate, 0600) != 0) fail_parent("mkfifo", errno);
    gate_path = gate;

    const int controller = posix_openpt(O_RDWR | O_NOCTTY);
    if (controller < 0) fail_parent("posix_openpt", errno);
    if (grantpt(controller) != 0 || unlockpt(controller) != 0) fail_parent("grantpt/unlockpt", errno);
    const char *const slave_path = ptsname(controller);
    if (slave_path == NULL) fail_parent("ptsname", errno);
    /* The slave's settings before the child runs. macOS gives the controller none until a slave has been open, and
       afterwards the controller reads the slave's, as Linux's does from the start. */
    struct termios before;
    const int observer = open(slave_path, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (observer < 0 || tcgetattr(observer, &before) != 0) fail_parent("the terminal's settings", errno);
    /* The observer is closed here, except in quit_on_step: macOS gives a controller end-of-file while no slave is
       open, so that mode keeps it until the end of the run. */
    const int on_terminal = strcmp(mode, "quit_on_step") == 0;
    if (!on_terminal && close(observer) != 0) fail_parent("close the observer", errno);

    int out_pipe[2];
    if (pipe(out_pipe) != 0) fail_parent("pipe", errno);

    const pid_t child = fork();
    if (child < 0) fail_parent("fork", errno);
    if (child == 0) {
        close(controller);
        close(out_pipe[0]);
        if (setsid() < 0) fail_child("setsid");
        const int slave = open(slave_path, O_RDWR);
        if (slave < 0) fail_child("open slave");
        if (ioctl(slave, TIOCSCTTY, 0) != 0) fail_child("TIOCSCTTY");
        if (dup2(slave, STDIN_FILENO) != STDIN_FILENO) fail_child("dup2 stdin");
        if (dup2(on_terminal ? slave : out_pipe[1], STDOUT_FILENO) != STDOUT_FILENO) fail_child("dup2 stdout");
        if (slave != STDIN_FILENO && slave != STDOUT_FILENO) close(slave);
        if (out_pipe[1] != STDOUT_FILENO) close(out_pipe[1]);
        signal(SIGPIPE, SIG_DFL);
        char *child_argv[] = {(char *)binary, (char *)binary_mode, (char *)gate, NULL};
        execv(binary, child_argv);
        fail_child("execv");
    }
    child_group = (sig_atomic_t)child;
    close(out_pipe[1]);

    if (on_terminal) {
        /* The program's own frames are the handshake: the first loaded step shows the loop is awaiting keys. */
        static const char step_frame[] = "1 of 10 steps";
        char seen[4096];
        size_t used = 0;
        int quit_typed = 0;
        while (!quit_typed) {
            int exited = 0;
            if (!wait_for_output(controller, child, &exited))
                fail_parent("child exited before its first loaded step", 0);
            const ssize_t got = read(controller, seen + used, sizeof seen - used - 1);
            if (got < 0 && errno == EINTR) continue;
            if (got == 0 || (got < 0 && errno == EIO)) fail_parent("child exited before its first loaded step", 0);
            if (got < 0) fail_parent("read terminal output", errno);
            write_all(STDOUT_FILENO, seen + used, (size_t)got);
            used += (size_t)got;
            seen[used] = '\0';
            if (strstr(seen, step_frame) != NULL) {
                write_all(controller, "q", 1);
                quit_typed = 1;
            } else if (used + 1 >= sizeof seen) {
                fail_parent("no loaded step in the first 4 KiB of output", 0);
            }
        }
    } else if (strcmp(mode, "timeout") != 0) {
        char ready[64];
        read_line_or_fail(out_pipe[0], ready, sizeof ready, NULL, "child closed stdout before READY");
        if (strcmp(ready, "READY\n") != 0) {
            fprintf(stderr, "pty_peer: expected READY, got [%s]\n", ready);
            fail_parent("unexpected handshake line", 0);
        }
        if (strcmp(mode, "key") == 0) {
            write_all(controller, "k", 1);
        } else if (strcmp(mode, "two_keys") == 0) {
            write_all(controller, "a", 1);
        } else if (strcmp(mode, "split_arrow") == 0) {
            write_all(controller, "\x1b", 1);
        } else if (strcmp(mode, "resized") == 0) {
            struct winsize ws = {.ws_row = 40, .ws_col = 120};
            if (ioctl(controller, TIOCSWINSZ, &ws) != 0) fail_parent("TIOCSWINSZ", errno);
        } else if (strcmp(mode, "terminate") == 0 || strcmp(mode, "terminate_twice") == 0) {
            if (kill(child, SIGTERM) != 0) fail_parent("SIGTERM", errno);
        } else if (strcmp(mode, "resumed") == 0) {
            if (kill(child, SIGSTOP) != 0) fail_parent("SIGSTOP", errno);
            int stopped = 0;
            while (waitpid(child, &stopped, WUNTRACED) < 0)
                if (errno != EINTR) fail_parent("waitpid WUNTRACED", errno);
            if (!WIFSTOPPED(stopped)) fail_parent("child did not stop on SIGSTOP", 0);
            if (kill(child, SIGCONT) != 0) fail_parent("SIGCONT", errno);
        } else {
            fail_parent("unknown mode", 0);
        }
        if (strncmp(mode, "terminate", strlen("terminate")) != 0) release_gate(gate);
    }

    if (strcmp(mode, "terminate_twice") == 0) {
        char line[128];
        size_t used = 0;
        read_line_or_fail(out_pipe[0], line, sizeof line, &used, "child closed stdout before its line after SIGTERM");
        write_all(STDOUT_FILENO, line, used);
        if (kill(child, SIGTERM) != 0) fail_parent("second SIGTERM", errno);
    }

    if (strcmp(mode, "two_keys") == 0 || strcmp(mode, "split_arrow") == 0) {
        char line[128];
        size_t used = 0;
        read_line_or_fail(out_pipe[0], line, sizeof line, &used, "child closed stdout before first output line");
        write_all(STDOUT_FILENO, line, used);
        if (strcmp(mode, "two_keys") == 0) {
            write_all(controller, "b", 1);
        } else {
            write_all(controller, "[A", 2);
            release_gate(gate);
        }
    }

    char buf[1024];
    int status = 0;
    int reaped = 0;
    for (;;) {
        if (on_terminal) {
            if (!wait_for_output(controller, child, &status)) {
                reaped = 1;
                break;
            }
        }
        const ssize_t got = read(on_terminal ? controller : out_pipe[0], buf, sizeof buf);
        if (got < 0 && errno == EINTR) continue;
        /* Linux reads EIO once every slave is closed: the child's output is over, and waitpid reaps it. */
        if (got < 0 && on_terminal && errno == EIO) break;
        if (got < 0) fail_parent("read stdout", errno);
        if (got == 0) break;
        write_all(STDOUT_FILENO, buf, (size_t)got);
    }
    close(out_pipe[0]);
    while (!reaped && waitpid(child, &status, 0) < 0)
        if (errno != EINTR) fail_parent("waitpid", errno);
    child_group = 0;
    struct termios after;
    if (tcgetattr(controller, &after) != 0) fail_parent("tcgetattr after", errno);
    if (!same_settings(&before, &after)) fail_parent("the child left the terminal's settings changed", 0);
    if (on_terminal) close(observer);
    close(controller);
    (void)unlink(gate);
    gate_path = NULL;
    if (WIFSIGNALED(status)) {
        printf("signal %d\n", WTERMSIG(status));
        return 0;
    }
    return WEXITSTATUS(status);
}
