/* The driver of termination's e2e cases (test/test_compile/platform/termination.test.brp), and of `blorp run`'s interrupted link
 * and the time limit of `blorp test` (test/test_e2e/main/cli.test.brp). It starts PROGRAM with its ARGUMENTs, in a process group of its own, with standard input
 * and output on pipes, its own standard error, no signal blocked, and SIGTERM, SIGINT and SIGQUIT at their defaults, whatever
 * this driver inherited. Then it takes each of STEPS, a comma-separated list that may be empty, in turn:
 *
 *   ignore  only first: the program starts with SIGINT ignored, as a shell starts a background job;
 *   alarm   only first: the program starts with SIGALRM ignored and blocked;
 *   read    reads a line the program writes, and prints it;
 *   line    writes a line to the program's standard input;
 *   TERM    sends the program SIGTERM;
 *   INT     sends the program SIGINT;
 *   group   sends SIGINT to the program's process group, as Ctrl-C on its terminal would.
 *
 * Then it closes the program's standard input, prints the rest of what the program writes, and prints how it ended:
 * `exit N` or `signal N`. It exits 0, or writes what went wrong to standard error and exits DRIVER_FAILED.
 *
 *   signals STEPS PROGRAM [ARGUMENT ...]
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { DRIVER_FAILED = 99, ALARM_SECONDS = 30, LINE_MOST = 256 };

/* The program's process group, from its start to its end: the alarm's handler reads it. */
static volatile sig_atomic_t program_group = 0;

static void fail(const char *what) {
    fprintf(stderr, "signals: %s: %s\n", what, strerror(errno));
    if (program_group > 0) (void)kill(-(pid_t)program_group, SIGKILL);
    _exit(DRIVER_FAILED);
}

/* Ends the run, and the program's process group with it, so a program that never ends fails its case. */
static void on_alarm(int number) {
    (void)number;
    static const char message[] = "signals: timed out\n";
    const ssize_t written = write(STDERR_FILENO, message, sizeof message - 1);
    (void)written;
    if (program_group > 0) (void)kill(-(pid_t)program_group, SIGKILL);
    _exit(DRIVER_FAILED);
}

/* In the child, before its exec: the dispositions and mask the program starts with. */
static void start_program(int ignore_interrupts, int refuse_alarms, char **arguments) {
    sigset_t blocked;
    if (setpgid(0, 0) != 0 || sigemptyset(&blocked) != 0) _exit(DRIVER_FAILED);
    if (refuse_alarms && (sigaddset(&blocked, SIGALRM) != 0 || signal(SIGALRM, SIG_IGN) == SIG_ERR)) _exit(DRIVER_FAILED);
    if (sigprocmask(SIG_SETMASK, &blocked, NULL) != 0) _exit(DRIVER_FAILED);
    if (signal(SIGTERM, SIG_DFL) == SIG_ERR || signal(SIGPIPE, SIG_DFL) == SIG_ERR) _exit(DRIVER_FAILED);
    if (signal(SIGQUIT, SIG_DFL) == SIG_ERR) _exit(DRIVER_FAILED);
    if (signal(SIGINT, ignore_interrupts ? SIG_IGN : SIG_DFL) == SIG_ERR) _exit(DRIVER_FAILED);
    execv(arguments[0], arguments);
    _exit(DRIVER_FAILED);
}

static void send_signal(pid_t to, int number) {
    if (kill(to, number) != 0) fail("kill");
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "signals: usage: signals STEPS PROGRAM [ARGUMENT ...]\n");
        return DRIVER_FAILED;
    }
    struct sigaction alarm_action;
    memset(&alarm_action, 0, sizeof alarm_action);
    alarm_action.sa_handler = on_alarm;
    if (sigaction(SIGALRM, &alarm_action, NULL) != 0) fail("sigaction SIGALRM");
    alarm(ALARM_SECONDS);
    /* A program that has gone makes a write of its line fail with EPIPE, which fail reports, rather than end us. */
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) fail("ignore SIGPIPE");

    char steps[LINE_MOST];
    if (strlen(argv[1]) >= sizeof steps) {
        errno = E2BIG;
        fail("steps");
    }
    strcpy(steps, argv[1]);
    char *step = strtok(steps, ",");
    const int ignore_interrupts = step != NULL && strcmp(step, "ignore") == 0;
    const int refuse_alarms = step != NULL && strcmp(step, "alarm") == 0;
    if (ignore_interrupts || refuse_alarms) step = strtok(NULL, ",");

    /* `started` closes as the program execs, so reading its end waits until the program leads its group. Only the child
     * calls setpgid: when the parent did too, Darwin returned EPERM to whichever lost the race, about once in 4,000. */
    int input[2], output[2], started[2];
    if (pipe(input) != 0 || pipe(output) != 0 || pipe(started) != 0) fail("pipe");
    if (fcntl(started[1], F_SETFD, FD_CLOEXEC) != 0) fail("fcntl");
    const pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        if (dup2(input[0], STDIN_FILENO) < 0 || dup2(output[1], STDOUT_FILENO) < 0) _exit(DRIVER_FAILED);
        close(input[0]);
        close(input[1]);
        close(output[0]);
        close(output[1]);
        close(started[0]);
        start_program(ignore_interrupts, refuse_alarms, argv + 2);
    }
    if (close(input[0]) != 0 || close(output[1]) != 0 || close(started[1]) != 0) fail("close");
    program_group = (sig_atomic_t)child;
    char none;
    if (read(started[0], &none, 1) != 0) fail("wait for the program to start");
    FILE *const from_program = fdopen(output[0], "r");
    if (from_program == NULL) fail("fdopen");

    char line[LINE_MOST];
    for (; step != NULL; step = strtok(NULL, ",")) {
        if (strcmp(step, "read") == 0) {
            if (fgets(line, sizeof line, from_program) == NULL) fail("read a line the program writes");
            fputs(line, stdout);
        } else if (strcmp(step, "line") == 0) {
            if (write(input[1], "go\n", 3) != 3) fail("write a line to the program");
        } else if (strcmp(step, "TERM") == 0) {
            send_signal(child, SIGTERM);
        } else if (strcmp(step, "INT") == 0) {
            send_signal(child, SIGINT);
        } else if (strcmp(step, "group") == 0) {
            send_signal(-child, SIGINT);
        } else {
            fprintf(stderr, "signals: unknown step %s\n", step);
            (void)kill(-child, SIGKILL);
            return DRIVER_FAILED;
        }
    }

    if (close(input[1]) != 0) fail("close the program's standard input");
    while (fgets(line, sizeof line, from_program) != NULL) fputs(line, stdout);
    if (ferror(from_program)) fail("read the rest of what the program writes");
    int status = 0;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    program_group = 0;
    if (WIFSIGNALED(status)) {
        printf("signal %d\n", WTERMSIG(status));
    } else {
        printf("exit %d\n", WEXITSTATUS(status));
    }
    return 0;
}
