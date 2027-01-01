/* The clients of serve's e2e case (test/test_compile/network.brp). It starts the server program with its standard
 * input and error on pipes, reads the `port N` line the server writes to standard error, and checks in turn:
 *
 *   echo       20 clients connect at once and each sends a line, and each gets its own line back;
 *   peer       a client that sends `peer` gets back its own address and port, as the server recorded them;
 *   admission  two clients hold the server's two handlers without sending, and a third that sends gets no reply until
 *              one of the two has sent and been answered;
 *   reset      with both handlers held, a client connects and resets, waiting in the backlog, and a client behind it is
 *              still served once the two are answered.
 *
 * Then it writes a line to the server's standard input, which ends the other branch of the server's first: block and
 * so cancels its serve, and requires that the server returns 0. It copies whatever else the server writes to standard
 * error to its own, for the e2e case to check: nothing, or a strict run's leak report. It prints one line per check and
 * exits 0, or writes what went wrong to standard error and exits CLIENTS_FAILED, so a run passes only when the server
 * did what it should.
 *
 *   clients SERVER [ARGUMENTS...]
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { CLIENTS_FAILED = 99, ALARM_SECONDS = 30, ECHO_CLIENTS = 20, LINE_MOST = 64, PORT_LINE_MOST = 32 };
/* How long a client that admission holds back must see no reply. A server that ignored its limit would answer within
 * milliseconds, so a slow machine can only make this pass when it should fail, never fail when it should pass. */
enum { HELD_BACK_MS = 500 };

static pid_t server = -1;

static void fail(const char *what) {
    fprintf(stderr, "clients: %s: %s\n", what, strerror(errno));
    if (server > 0) kill(server, SIGKILL);
    exit(CLIENTS_FAILED);
}
static void fail_because(const char *what) {
    fprintf(stderr, "clients: %s\n", what);
    if (server > 0) kill(server, SIGKILL);
    exit(CLIENTS_FAILED);
}

static struct sockaddr_in address;

/* A client whose connect has completed: the server has accepted it or it waits in the backlog. */
static int connected(void) {
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    if (client < 0) fail("socket");
    if (connect(client, (const struct sockaddr *)&address, sizeof address) != 0) fail("connect");
    return client;
}
static void send_line(int client, const char *line) {
    const size_t length = strlen(line);
    if (send(client, line, length, 0) != (ssize_t)length) fail("send");
}
/* Reads to the server's close, and requires exactly `line`. */
static void expect_reply(int client, const char *line) {
    char reply[LINE_MOST];
    size_t held = 0;
    for (;;) {
        if (held == sizeof reply) fail_because("a reply longer than any line sent");
        const ssize_t got = recv(client, reply + held, sizeof reply - held, 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("recv");
        if (got == 0) break;
        held += (size_t)got;
    }
    if (held != strlen(line) || memcmp(reply, line, held) != 0) {
        fprintf(stderr, "clients: expected the reply %s", line);
        fail_because("got another reply");
    }
    if (close(client) != 0) fail("close");
}
/* Whether nothing arrives on `client` for `milliseconds`. */
static int quiet_for(int client, int milliseconds) {
    struct pollfd wait = {client, POLLIN, 0};
    int found;
    while ((found = poll(&wait, 1, milliseconds)) < 0 && errno == EINTR) {}
    if (found < 0) fail("poll");
    return found == 0;
}

/* The server answers `peer` with the address and port it recorded for the client: this socket's own. */
static void peer_check(void) {
    const int client = connected();
    struct sockaddr_in local;
    socklen_t length = sizeof local;
    if (getsockname(client, (struct sockaddr *)&local, &length) != 0) fail("getsockname");
    char line[LINE_MOST];
    snprintf(line, sizeof line, "127.0.0.1 %d\n", ntohs(local.sin_port));
    send_line(client, "peer\n");
    expect_reply(client, line);
    printf("peer: a client got back its own address and port\n");
}

static void echo_check(void) {
    int clients[ECHO_CLIENTS];
    char lines[ECHO_CLIENTS][LINE_MOST];
    for (int index = 0; index < ECHO_CLIENTS; index++) clients[index] = connected();
    for (int index = 0; index < ECHO_CLIENTS; index++) {
        snprintf(lines[index], sizeof lines[index], "hi %d\n", index);
        send_line(clients[index], lines[index]);
    }
    for (int index = 0; index < ECHO_CLIENTS; index++) expect_reply(clients[index], lines[index]);
    printf("echo: %d clients each got their own line back\n", ECHO_CLIENTS);
}

/* The backlog is first in, first out, so the third client waits behind the two held, however soon the server accepts. */
static void admission_check(void) {
    const int first = connected(), second = connected(), third = connected();
    send_line(third, "third\n");
    if (!quiet_for(third, HELD_BACK_MS)) fail_because("a third client was answered while two held both handlers");
    send_line(first, "first\n");
    expect_reply(first, "first\n");
    expect_reply(third, "third\n");
    send_line(second, "second\n");
    expect_reply(second, "second\n");
    printf("admission: a third client waited until one of two held handlers had ended\n");
}

static void reset_check(void) {
    const int first = connected(), second = connected(), resetting = connected();
    const struct linger abrupt = {1, 0};
    if (setsockopt(resetting, SOL_SOCKET, SO_LINGER, &abrupt, sizeof abrupt) != 0) fail("SO_LINGER");
    if (close(resetting) != 0) fail("close");
    const int next = connected();
    send_line(next, "next\n");
    send_line(first, "first\n");
    expect_reply(first, "first\n");
    send_line(second, "second\n");
    expect_reply(second, "second\n");
    expect_reply(next, "next\n");
    printf("reset: a client that reset before its accept left the server serving the next\n");
}

/* Writes the line that ends the server's other first: branch, and closes its standard input. */
static void send_stop(int input) {
    if (write(input, "stop\n", 5) != 5) fail("write the server's stop line");
    if (close(input) != 0) fail("close the server's standard input");
}

/* Copies the rest of the server's standard error to ours, until the server closes it. */
static void copy_rest(int errors) {
    char buffer[LINE_MOST];
    for (;;) {
        const ssize_t got = read(errors, buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read the server's standard error");
        if (got == 0) return;
        if (fwrite(buffer, 1, (size_t)got, stderr) != (size_t)got) fail("copy the server's standard error");
    }
}

/* The server's first line on standard error, `port N`, read a byte at a time so nothing after it is taken. */
static int read_port(int errors) {
    char line[PORT_LINE_MOST];
    size_t held = 0;
    for (;;) {
        if (held == sizeof line - 1) fail_because("the server's first line is not a port");
        const ssize_t got = read(errors, line + held, 1);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read the server's port");
        if (got == 0) fail_because("the server ended before writing its port");
        if (line[held] == '\n') break;
        held++;
    }
    line[held] = '\0';
    int port = 0;
    if (sscanf(line, "port %d", &port) != 1 || port < 1 || port > 65535) fail_because("the server's first line is not a port");
    return port;
}

int main(int argc, char **argv) {
    alarm(ALARM_SECONDS);
    if (argc < 2) {
        fprintf(stderr, "clients: usage: clients SERVER [ARGUMENTS...]\n");
        return CLIENTS_FAILED;
    }
    /* A server that has gone makes the stop line's write fail with EPIPE, which fail reports, rather than end us. */
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) fail("ignore SIGPIPE");
    int input[2], errors[2];
    if (pipe(input) != 0 || pipe(errors) != 0) fail("pipe");
    server = fork();
    if (server < 0) fail("fork");
    if (server == 0) {
        if (dup2(input[0], STDIN_FILENO) < 0 || dup2(errors[1], STDERR_FILENO) < 0) _exit(CLIENTS_FAILED);
        close(input[0]);
        close(input[1]);
        close(errors[0]);
        close(errors[1]);
        execv(argv[1], argv + 1);
        _exit(CLIENTS_FAILED);
    }
    if (close(input[0]) != 0 || close(errors[1]) != 0) fail("close");

    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)read_port(errors[0]));
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) fail("inet_pton");

    echo_check();
    peer_check();
    admission_check();
    reset_check();

    send_stop(input[1]);
    copy_rest(errors[0]);
    int status = 0;
    while (waitpid(server, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    server = -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fail_because("the server did not return 0 once its serve was cancelled");
    printf("the server returned once its serve was cancelled\n");
    return 0;
}
