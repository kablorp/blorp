/* Loopback TLS 1.3 peer for public `network/tls` nonce-safety and service tests.
 *
 *   tls_public_peer CLIENT [ARGUMENTS...]
 *
 * Listens on one loopback TLS 1.3 port (plus reports an immediately-closed port
 * for CannotConnect(Refused)), spawns CLIENT with `<tls_port> <closed_port>`, and
 * serves simple newline-delimited commands over TLS 1.3:
 *   PING <tag>\n  -> PONG <tag>\n
 *   ROTATE\n      -> sends RFC 8446 NewSessionTicket + KeyUpdate, then ROTATED\n
 *   BREAK\n       -> sends a corrupted TLS APPLICATION_DATA record (triggers ServerBroke)
 *   EOF\n         -> sends TLS close_notify and closes
 *
 * `tls_server_run` aborts immediately if any client record arrives with a bad MAC
 * or reused nonce, so any nonce-reuse bug on the client crashes the peer. On exit,
 * prints a deterministic summary of observed connections and client alerts.
 */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include "../../../test_common/test_codegen/test_runtime/fixtures/tls_server.h"
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { PEER_FAILED = 99, ALARM_SECONDS = 60, READ_STEP = 1 << 14, MOST_CONNS = 64, BACKLOG = 32 };

static const struct tls_certificate CERT = {
    "trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"localhost", "127.0.0.1", "::1"}, -1, 90
};

struct conn {
    int socket, id, closing;
    size_t bulk_remaining;
    size_t bulk_total;
    struct tls_server server;
};

static int listener = -1;
static int tls_port = 0;
static int closed_port = 0;
static int total_conns = 0;
static int alerts_zero = 0;
static int alerts_bad_mac = 0;
static int alerts_none = 0;
static int alerts_other = 0;
static struct conn *conns[MOST_CONNS];

static void fail(const char *what) {
    fprintf(stderr, "tls_public_peer: %s: %s\n", what, strerror(errno));
    exit(PEER_FAILED);
}

static int open_loopback_port(int keep_listening) {
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof addr;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&addr, len) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) < 0) fail("bind");
    int port = ntohs(addr.sin_port);
    if (keep_listening) {
        if (listen(fd, BACKLOG) < 0) fail("listen");
        if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) fail("fcntl");
        listener = fd;
    } else {
        close(fd);
    }
    return port;
}

static void rotate_server_keys(struct conn *c) {
    static const unsigned char TICKET[] = {
        4, 0, 0, 18,
        0, 0, 1, 0,
        1, 2, 3, 4,
        1, 0x2a,
        0, 4, 't', 'i', 'c', 'k',
        0, 0
    };
    static const unsigned char KEY_UPDATE[] = {24, 0, 0, 1, 0};
    tls_server_record(&c->server, TLS_HANDSHAKE, TICKET, sizeof TICKET);
    tls_server_record(&c->server, TLS_HANDSHAKE, KEY_UPDATE, sizeof KEY_UPDATE);
    unsigned char next_secret[TLS_HASH_BYTES];
    tls_expand(c->server.server.secret, "traffic upd", NULL, 0, next_secret, TLS_HASH_BYTES);
    memcpy(c->server.server.secret, next_secret, TLS_HASH_BYTES);
    tls_expand(c->server.server.secret, "key", NULL, 0, c->server.server.key, sizeof c->server.server.key);
    tls_expand(c->server.server.secret, "iv", NULL, 0, c->server.server.iv, sizeof c->server.server.iv);
    c->server.server.records = 0;
}

static void send_corrupted_record(struct conn *c) {
    /* Valid outer TLS 1.3 APPLICATION_DATA header with 20 bytes of garbage payload/tag. */
    unsigned char bad[25] = {23, 3, 3, 0, 20};
    for (int i = 5; i < 25; i++) bad[i] = (unsigned char)(0xA5 ^ i);
    tls_put(&c->server.out, bad, sizeof bad);
}

static void accept_all(void) {
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0 && errno == EINTR) continue;
        if (fd < 0 && (errno == EAGAIN || errno == ECONNABORTED)) return;
        if (fd < 0) fail("accept");
        if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) fail("fcntl");
        int slot = 0;
        while (slot < MOST_CONNS && conns[slot] != NULL) slot++;
        if (slot == MOST_CONNS) fail("too many conns");
        struct conn *c = calloc(1, sizeof *c);
        if (!c) fail("calloc");
        c->socket = fd;
        c->id = ++total_conns;
        c->server.last_alert = -1;
        tls_server_show(&c->server, &CERT);
        conns[slot] = c;
    }
}

static void drop_conn(int slot) {
    struct conn *c = conns[slot];
    if (c->server.last_alert == 0) alerts_zero++;
    else if (c->server.last_alert == 20) alerts_bad_mac++;
    else if (c->server.last_alert < 0) alerts_none++;
    else alerts_other++;
    close(c->socket);
    tls_server_free(&c->server);
    free(c);
    conns[slot] = NULL;
}

static int take(struct conn *c) {
    unsigned char buf[READ_STEP];
    ssize_t n = recv(c->socket, buf, sizeof buf, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 1;
    if (n <= 0) return 0;
    tls_put(&c->server.in, buf, (size_t)n);
    tls_server_run(&c->server);
    if (c->server.last_alert >= 0) return 0;
    if (!c->server.finished) return 1;

    for (;;) {
        if (c->bulk_remaining > 0) {
            if (c->server.request.length == 0) return 1;
            size_t take_n = c->server.request.length < c->bulk_remaining
                ? c->server.request.length
                : c->bulk_remaining;
            tls_drop(&c->server.request, take_n);
            c->bulk_remaining -= take_n;
            if (c->bulk_remaining > 0) return 1;
            char reply[64];
            snprintf(reply, sizeof reply, "BULK_OK %zu\n", c->bulk_total);
            tls_server_record(&c->server, TLS_DATA, reply, strlen(reply));
            continue;
        }
        unsigned char *nl = memchr(c->server.request.data, '\n', c->server.request.length);
        if (!nl) return 1;
        size_t line_len = (size_t)(nl - c->server.request.data) + 1;
        char line[256];
        if (line_len >= sizeof line) fail("line too long");
        memcpy(line, c->server.request.data, line_len);
        line[line_len] = '\0';
        tls_drop(&c->server.request, line_len);

        if (strncmp(line, "PING ", 5) == 0) {
            char reply[256];
            snprintf(reply, sizeof reply, "PONG %s", line + 5);
            tls_server_record(&c->server, TLS_DATA, reply, strlen(reply));
        } else if (strncmp(line, "BULK ", 5) == 0) {
            unsigned long count = strtoul(line + 5, NULL, 10);
            if (count == 0) fail("bad bulk length");
            c->bulk_total = (size_t)count;
            c->bulk_remaining = (size_t)count;
        } else if (strcmp(line, "ROTATE\n") == 0) {
            rotate_server_keys(c);
            tls_server_record(&c->server, TLS_DATA, "ROTATED\n", 8);
        } else if (strcmp(line, "BREAK\n") == 0) {
            send_corrupted_record(c);
        } else if (strcmp(line, "EOF\n") == 0) {
            /* Send server close_notify and wait for client's close_notify alert. */
            tls_server_record(&c->server, TLS_ALERT, "\1\0", 2);
            return 1;
        } else {
            fail("unknown command");
        }
    }
}

static int give(struct conn *c) {
    if (c->server.out.length == 0) return 1;
    ssize_t n = send(c->socket, c->server.out.data, c->server.out.length, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 1;
    if (n <= 0) return 0;
    tls_drop(&c->server.out, (size_t)n);
    if (c->closing && c->server.out.length == 0) return 0;
    return 1;
}

int main(int argc, char **argv) {
    (void)tls_put_rsa_key;
    if (argc < 2) fail("usage: tls_public_peer CLIENT [ARGS...]");
    signal(SIGPIPE, SIG_IGN);
    alarm(ALARM_SECONDS);

    tls_port = open_loopback_port(1);
    closed_port = open_loopback_port(0);

    char tls_arg[16], closed_arg[16];
    snprintf(tls_arg, sizeof tls_arg, "%d", tls_port);
    snprintf(closed_arg, sizeof closed_arg, "%d", closed_port);

    char **child_argv = calloc((size_t)argc + 3, sizeof(char *));
    if (!child_argv) fail("calloc");
    for (int i = 1; i < argc; i++) child_argv[i - 1] = argv[i];
    child_argv[argc - 1] = tls_arg;
    child_argv[argc] = closed_arg;

    pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        execv(child_argv[0], child_argv);
        fail("execv");
    }

    int status = 0;
    int child_done = 0;
    for (;;) {
        if (!child_done) {
            pid_t got = waitpid(child, &status, WNOHANG);
            if (got < 0 && errno != EINTR) fail("waitpid");
            if (got == child) child_done = 1;
        }
        int active = 0;
        for (int i = 0; i < MOST_CONNS; i++) if (conns[i]) active++;
        if (child_done && active == 0) break;

        struct pollfd fds[1 + MOST_CONNS];
        int map[1 + MOST_CONNS];
        nfds_t nfds = 0;
        if (!child_done) {
            fds[nfds].fd = listener;
            fds[nfds].events = POLLIN;
            map[nfds++] = -1;
        }
        for (int i = 0; i < MOST_CONNS; i++) {
            if (!conns[i]) continue;
            fds[nfds].fd = conns[i]->socket;
            fds[nfds].events = POLLIN | (conns[i]->server.out.length > 0 ? POLLOUT : 0);
            map[nfds++] = i;
        }

        int ready = poll(fds, nfds, 20);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) fail("poll");

        for (nfds_t k = 0; k < nfds; k++) {
            if (fds[k].revents == 0) continue;
            if (map[k] < 0) {
                accept_all();
                continue;
            }
            int slot = map[k];
            if (!conns[slot]) continue;
            if ((fds[k].revents & POLLOUT) && !give(conns[slot])) {
                drop_conn(slot);
                continue;
            }
            if ((fds[k].revents & (POLLIN | POLLHUP | POLLERR)) && !take(conns[slot])) {
                drop_conn(slot);
                continue;
            }
        }
    }

    close(listener);
    free(child_argv);
    if (!WIFEXITED(status)) return 128 + WTERMSIG(status);
    if (WEXITSTATUS(status) != 0) return WEXITSTATUS(status);
    printf("peer: conns=%d alerts_zero=%d alerts_bad_mac=%d alerts_none=%d alerts_other=%d\n",
           total_conns, alerts_zero, alerts_bad_mac, alerts_none, alerts_other);
    return 0;
}
