/* The far end of a network e2e case (test/test_compile/network.brp), in C because a Blorp program cannot yet accept a
 * connection. It listens on a loopback port the system chooses, starts the client named after the mode with that port as
 * its last argument, serves it as the mode says, and exits with the client's status. It writes to standard error only
 * when its own side goes wrong, and then exits PEER_FAILED, so a run passes only when both sides did what they should.
 *
 *   peer echo COUNT CLIENT [ARGUMENTS...]  accepts COUNT connections in turn, and sends back each one's bytes after its FIN
 *   peer reset CLIENT [ARGUMENTS...]       accepts one connection, reads the client's first byte, and resets it
 *   peer vanish CLIENT [ARGUMENTS...]      accepts one connection and closes it at once, so the client's sends find it gone
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { PEER_FAILED = 99, ALARM_SECONDS = 30, READ_STEP = 1 << 16 };
enum mode { ECHO, RESET, VANISH };

static void fail(const char *what) {
    fprintf(stderr, "peer: %s: %s\n", what, strerror(errno));
    exit(PEER_FAILED);
}

static int accept_one(int listener) {
    const int connection = accept(listener, NULL, NULL);
    if (connection < 0) fail("accept");
    return connection;
}

/* Reads the connection to its FIN, then writes every byte back and closes it. */
static void echo(int connection) {
    size_t held = 0, capacity = READ_STEP;
    char *bytes = malloc(capacity);
    if (bytes == NULL) fail("malloc");
    for (;;) {
        if (capacity - held < READ_STEP) {
            capacity *= 2;
            char *grown = realloc(bytes, capacity);
            if (grown == NULL) fail("realloc");
            bytes = grown;
        }
        const ssize_t got = read(connection, bytes + held, READ_STEP);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read");
        if (got == 0) break;
        held += (size_t)got;
    }
    for (size_t written = 0; written < held;) {
        const ssize_t put = write(connection, bytes + written, held - written);
        if (put < 0 && errno == EINTR) continue;
        if (put < 0) fail("write");
        written += (size_t)put;
    }
    free(bytes);
    if (close(connection) != 0) fail("close");
}

/* Resets the connection (SO_LINGER 0) once the client's first byte arrives. The client sends it after its connect has
 * returned, so the reset reaches a receive. A reset at once could reach the client while its connect was completing,
 * and then the connect would fail with ECONNRESET instead. */
static void reset(int connection) {
    char first;
    ssize_t got;
    while ((got = read(connection, &first, 1)) < 0 && errno == EINTR) {}
    if (got < 0) fail("read");
    if (got == 0) {
        fprintf(stderr, "peer: the client closed before sending its byte\n");
        exit(PEER_FAILED);
    }
    const struct linger abrupt = {1, 0};
    if (setsockopt(connection, SOL_SOCKET, SO_LINGER, &abrupt, sizeof abrupt) != 0) fail("SO_LINGER");
    if (close(connection) != 0) fail("close");
}

int main(int argc, char **argv) {
    alarm(ALARM_SECONDS);
    /* A client that the peer's writes outlive is the client's failure, not a signal here. */
    signal(SIGPIPE, SIG_IGN);
    enum mode mode = ECHO;
    if (argc >= 2 && strcmp(argv[1], "reset") == 0) mode = RESET;
    else if (argc >= 2 && strcmp(argv[1], "vanish") == 0) mode = VANISH;
    else if (argc < 2 || strcmp(argv[1], "echo") != 0) argc = 0;
    const int first_client_argument = mode == ECHO ? 3 : 2;
    const int connections = mode == ECHO && argc > 2 ? atoi(argv[2]) : 1;
    if (argc <= first_client_argument || connections < 1) {
        fprintf(stderr, "peer: usage: peer echo COUNT CLIENT [ARGUMENTS...] | peer reset|vanish CLIENT [ARGUMENTS...]\n");
        return PEER_FAILED;
    }

    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) fail("socket");
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) fail("inet_pton");
    socklen_t length = sizeof address;
    if (bind(listener, (struct sockaddr *)&address, sizeof address) != 0) fail("bind");
    if (listen(listener, 8) != 0) fail("listen");
    if (getsockname(listener, (struct sockaddr *)&address, &length) != 0) fail("getsockname");
    char port[8];
    snprintf(port, sizeof port, "%d", ntohs(address.sin_port));

    const int client_arguments = argc - first_client_argument;
    char **client = calloc((size_t)client_arguments + 2, sizeof *client);
    if (client == NULL) fail("calloc");
    memcpy(client, argv + first_client_argument, (size_t)client_arguments * sizeof *client);
    client[client_arguments] = port;
    const pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        close(listener);
        signal(SIGPIPE, SIG_DFL);
        execv(client[0], client);
        fail("execv");
    }
    free(client);

    for (int served = 0; served < connections; served++) {
        const int connection = accept_one(listener);
        switch (mode) {
        case ECHO: echo(connection); break;
        case RESET: reset(connection); break;
        case VANISH:
            if (close(connection) != 0) fail("close");
            break;
        }
    }
    if (close(listener) != 0) fail("close");

    int status = 0;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "peer: the client ended with signal %d\n", WTERMSIG(status));
        return PEER_FAILED;
    }
    return WEXITSTATUS(status);
}
