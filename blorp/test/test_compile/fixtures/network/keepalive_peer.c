/* Loopback plain-HTTP and TLS 1.3 persistent-connection peer for L6 UpstreamClient E2E.
 *
 *   keepalive_peer CLIENT [ARGUMENTS...]
 *
 * Listens on two loopback ports (PLAIN, TLS), spawns CLIENT with those two ports appended,
 * and serves HTTP/1.1 keep-alive exchanges:
 *   GET /ping   -> 200 OK "conn=<id> req=<n>" (stays open)
 *   GET /close  -> 200 OK + connection: close "closing <id>" (closes after drain)
 *   GET /drop   -> closes socket immediately without answering (peer EOF)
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
enum { PLAIN = 0, TLS = 1, PORTS = 2 };

static const struct tls_certificate CERT = {
    "trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"localhost", "127.0.0.1", "::1"}, -1, 90
};

static struct { int listener, number, connections; } ports[PORTS];

struct conn {
    int socket, port, id, reqs, closing;
    struct tls_server server;
};
static struct conn *conns[MOST_CONNS];

static void fail(const char *what) {
    fprintf(stderr, "keepalive_peer: %s: %s\n", what, strerror(errno));
    exit(PEER_FAILED);
}

static void listen_port(int p) {
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof addr;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&addr, len) < 0 || listen(fd, BACKLOG) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) < 0) fail("listen");
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) fail("fcntl");
    ports[p].listener = fd;
    ports[p].number = ntohs(addr.sin_port);
}

static void say(struct conn *c, const char *text) {
    if (c->port == PLAIN) tls_put(&c->server.out, text, strlen(text));
    else tls_server_record(&c->server, TLS_DATA, text, strlen(text));
}

static void accept_all(int p) {
    for (;;) {
        int fd = accept(ports[p].listener, NULL, NULL);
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
        c->port = p;
        c->id = ++ports[p].connections;
        c->server.last_alert = -1;
        if (p == TLS) tls_server_show(&c->server, &CERT);
        conns[slot] = c;
    }
}

static void drop_conn(int slot) {
    struct conn *c = conns[slot];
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
    if (c->port == PLAIN) {
        tls_put(&c->server.request, buf, (size_t)n);
    } else {
        tls_put(&c->server.in, buf, (size_t)n);
        tls_server_run(&c->server);
        if (c->server.last_alert == 0) return 0;
        if (!c->server.finished) return 1;
    }
    for (;;) {
        if (c->server.request.length < 4) return 1;
        unsigned char *end = memmem(c->server.request.data, c->server.request.length, "\r\n\r\n", 4);
        if (!end) return 1;
        size_t head_len = (size_t)(end - c->server.request.data) + 4;
        char head[1024];
        if (head_len >= sizeof head) fail("head too long");
        memcpy(head, c->server.request.data, head_len);
        head[head_len] = '\0';
        tls_drop(&c->server.request, head_len);
        char path[64] = "";
        if (sscanf(head, "%*s %63s", path) != 1) fail("bad request line");
        if (strcmp(path, "/drop") == 0) return 0;
        char body[64], reply[256];
        if (strcmp(path, "/close") == 0) {
            snprintf(body, sizeof body, "closing %d", c->id);
            snprintf(reply, sizeof reply, "HTTP/1.1 200 OK\r\nconnection: close\r\ncontent-length: %zu\r\n\r\n%s",
                     strlen(body), body);
            say(c, reply);
            if (c->port == TLS) tls_server_record(&c->server, TLS_ALERT, "\1\0", 2);
            c->closing = 1;
            return 1;
        }
        c->reqs++;
        snprintf(body, sizeof body, "conn=%d req=%d", c->id, c->reqs);
        snprintf(reply, sizeof reply, "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n\r\n%s", strlen(body), body);
        say(c, reply);
    }
}

static int give(struct conn *c) {
    struct tls_bytes *out = &c->server.out;
    while (out->length > 0) {
        ssize_t n = send(c->socket, out->data, out->length, 0);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 1;
        if (n < 0) return 0;
        tls_drop(out, (size_t)n);
    }
    return !c->closing;
}

int main(int argc, char **argv) {
    (void)tls_put_rsa_key;
    alarm(ALARM_SECONDS);
    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) return PEER_FAILED;
    char p0[16], p1[16];
    listen_port(PLAIN);
    listen_port(TLS);
    snprintf(p0, sizeof p0, "%d", ports[PLAIN].number);
    snprintf(p1, sizeof p1, "%d", ports[TLS].number);
    char **child_argv = calloc((size_t)argc + 3, sizeof *child_argv);
    if (!child_argv) fail("calloc");
    memcpy(child_argv, argv + 1, (size_t)(argc - 1) * sizeof *child_argv);
    child_argv[argc - 1] = p0;
    child_argv[argc] = p1;
    pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        signal(SIGPIPE, SIG_DFL);
        execv(child_argv[0], child_argv);
        fail("execv");
    }
    free(child_argv);
    int status = 0, exited = 0;
    for (;;) {
        struct pollfd fds[PORTS + MOST_CONNS];
        int slots[MOST_CONNS], count = 0;
        for (int p = 0; p < PORTS; p++) fds[p] = (struct pollfd){ports[p].listener, POLLIN, 0};
        for (int s = 0; s < MOST_CONNS; s++) {
            if (!conns[s]) continue;
            short ev = POLLIN | (conns[s]->server.out.length > 0 ? POLLOUT : 0);
            fds[PORTS + count] = (struct pollfd){conns[s]->socket, ev, 0};
            slots[count++] = s;
        }
        if (exited && count == 0) break;
        int ready = poll(fds, (nfds_t)(PORTS + count), 10);
        if (ready < 0) {
            if (errno == EINTR) continue;
            fail("poll");
        }
        for (int i = 0; i < count; i++) {
            int s = slots[i];
            if ((fds[PORTS + i].revents && !take(conns[s])) || !give(conns[s])) drop_conn(s);
        }
        for (int p = 0; p < PORTS; p++)
            if (fds[p].revents) accept_all(p);
        if (!exited) {
            pid_t done = waitpid(child, &status, WNOHANG);
            if (done < 0 && errno != EINTR) fail("waitpid");
            exited = (done == child);
        }
    }
    if (WIFSIGNALED(status)) return PEER_FAILED;
    return WEXITSTATUS(status);
}
