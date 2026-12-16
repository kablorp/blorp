/* blorp-link-macos: -framework Security -framework CoreFoundation */
/* The server of the https e2e cases (test/test_compile/https.brp), for macOS. It listens on loopback ports that the system
 * chooses, one for each kind of server, starts the client with them as its last arguments, and serves every connection at
 * once until the client has exited and each connection has been read to its end. Then it prints what each port saw: for a
 * port where no handshake finished, the bytes of a request that reached it, which must be none, and the last alert that a
 * client sent it. It exits with the client's status, or with PEER_FAILED when its own side goes wrong.
 *
 *   tls_peer CLIENT [ARGUMENTS...]
 */
#define _DARWIN_C_SOURCE
#include "../../../test_common/test_codegen/test_runtime/fixtures/tls_server.h"
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

enum { PEER_FAILED = 99, ALARM_SECONDS = 110, READ_STEP = 1 << 16, MOST_CONNECTIONS = 512, BACKLOG = 128 };

/* A server that keeps its client waiting does so for this long, far past the timeout of the client that must leave it. Then
 * a drip's rest is sent at once, a flood closes, and an upload is read and answered, so that a client which starts its
 * timeout again as it gets on ends otherwise than the case expects, and soon. */
enum { WAITING_MILLISECONDS = 3000 };
/* A drip sends a byte this often. */
enum { DRIP_MILLISECONDS = 10 };
/* Enough that the client always has more to read than it has read: the one alert that says nothing is over (RFC 8446, section
 * 6.1), so a client passes over it. */
enum { ALERTS_AT_ONCE = 1000 };
static const char USER_CANCELED[] = {1, 90};
/* It gives up with internal_error. */
static const char GIVES_UP[] = {2, 80};
/* Longer than a length of two bytes can say. */
enum { LONG_NAME_BYTES = 70000 };
/* /slowly rests for this long after each READ_STEP. Its receive buffer has a size of its own, since one that the system
 * grows opens in bursts: so each part of the upload leaves the client well within its timeout, and the whole does not. */
enum { SLOW_READ_MILLISECONDS = 40, SLOW_BUFFER = 1 << 16 };
/* /stop closes once this much of the request has arrived. */
enum { STOP_AFTER_BYTES = 1000000 };

/* The kinds of server, in the order of the ports that the client is given. */
enum { PLAIN, TRUSTED, LOOPBACK6, WRONG_NAME, EXPIRED, STRANGER, SLOW, DRIPPED, SILENT, RSA, CHAINED, ENCIPHERS, THIEF, BREAKS, PORTS };
static const char *const NAMES[PORTS] = {"plain", "trusted", "loopback6", "wrong name", "expired", "stranger", "slow", "dripped",
    "silent", "rsa", "chained", "enciphers", "thief", "breaks"};
/* What each shows. trusting.h knows "test root", and takes its time over "slow". */
#define LOCAL_NAMES {"localhost", "127.0.0.1", "::1"}
static const struct tls_certificate CERTIFICATES[PORTS] = {
    [TRUSTED] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [LOOPBACK6] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [WRONG_NAME] = {"wrong name", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"other.test", "127.0.0.2"}, -1, 90},
    [EXPIRED] = {"expired", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -90, -1},
    [STRANGER] = {"stranger", "unknown root", TLS_SERVER_KEY, TLS_SERVER_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [SLOW] = {"slow", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [DRIPPED] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [SILENT] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    /* For the name alone, not the address. Its key is made when it is first needed. */
    [RSA] = {"rsa", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"localhost"}, -1, 90},
    [CHAINED] = {"chained", "an authority", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [ENCIPHERS] = {"enciphers", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, TLS_ENCIPHERS, 0, LOCAL_NAMES, -1, 90},
    [THIEF] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90},
    [BREAKS] = {"trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, LOCAL_NAMES, -1, 90}};

/* No alert has this number, and closing has 0. */
enum { NO_ALERT = -1 };
static struct {
    int listener, number;
    int connections, finished, last_alert;
    size_t request_bytes;
} ports[PORTS];

/* What a connection does once its answer is sent. */
enum after { WAIT, FINISH_SENDING, CLOSE };
struct connection {
    int socket, port;
    struct tls_server server;
    int answered;
    int tells_last_word; /* prints the client's last alert as the connection ends */
    enum after after;
    int64_t waiting_until; /* while the client is kept waiting, in one of these ways */
    int drips, floods;     /* sends a byte at a time, or ALERTS_AT_ONCE with no pause */
    int64_t dripped_at;
    int reads_slowly;
    int64_t rests_until; /* reads nothing before this */
};
static struct connection *connections[MOST_CONNECTIONS];

static void fail(const char *what) {
    fprintf(stderr, "tls_peer: %s: %s\n", what, strerror(errno));
    exit(PEER_FAILED);
}
static int64_t now(void) {
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) fail("clock_gettime");
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static void listen_on(int port) {
    struct sockaddr_in v4 = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    struct sockaddr_in6 v6 = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_LOOPBACK_INIT};
    struct sockaddr *const address = port == LOOPBACK6 ? (struct sockaddr *)&v6 : (struct sockaddr *)&v4;
    socklen_t length = port == LOOPBACK6 ? sizeof v6 : sizeof v4;
    const int listener = socket(address->sa_family, SOCK_STREAM, 0);
    if (listener < 0) fail("socket");
    if (bind(listener, address, length) != 0) fail("bind");
    if (listen(listener, BACKLOG) != 0) fail("listen");
    if (getsockname(listener, address, &length) != 0) fail("getsockname");
    if (fcntl(listener, F_SETFL, O_NONBLOCK) != 0 || fcntl(listener, F_SETFD, FD_CLOEXEC) != 0) fail("fcntl");
    ports[port].listener = listener;
    ports[port].last_alert = NO_ALERT;
    ports[port].number = ntohs(port == LOOPBACK6 ? v6.sin6_port : v4.sin_port);
}

static SecKeyRef new_rsa_key(void) {
    const int bits = 2048;
    CFNumberRef size = CFNumberCreate(NULL, kCFNumberIntType, &bits);
    const void *names[] = {kSecAttrKeyType, kSecAttrKeySizeInBits}, *values[] = {kSecAttrKeyTypeRSA, size};
    CFDictionaryRef attributes = CFDictionaryCreate(NULL, names, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    SecKeyRef key = SecKeyCreateRandomKey(attributes, NULL);
    if (key == NULL) fail("SecKeyCreateRandomKey");
    CFRelease(attributes);
    CFRelease(size);
    return key;
}
/* What the server at `port` shows, and how it goes wrong. */
static void set_up(struct tls_server *server, int port) {
    struct tls_certificate certificate = CERTIFICATES[port];
    if (port == RSA) {
        static SecKeyRef key;
        if (key == NULL) key = new_rsa_key();
        certificate.other_key = server->rsa_key = key;
    }
    tls_server_show(server, &certificate);
    server->is_thief = port == THIEF;
    server->breaks_finished = port == BREAKS;
    if (port == CHAINED) {
        /* One that has nothing to do with it, and then its issuer: a server may send any, in any order (section 4.4.2). */
        static char long_name[LONG_NAME_BYTES + 1];
        memset(long_name, 'a', LONG_NAME_BYTES);
        const struct tls_certificate unrelated = {
            "unrelated", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {long_name}, -1, 90};
        static const struct tls_certificate BETWEEN = {
            "an authority", "test root", TLS_AUTHORITY_KEY, TLS_AUTHORITY_KEY, NULL, 0, 1, {0}, -50, 50};
        tls_server_show(server, &unrelated);
        tls_server_show(server, &BETWEEN);
    }
}
/* Takes every connection that waits. */
static void accept_all(int port) {
    for (;;) {
        const int accepted = accept(ports[port].listener, NULL, NULL);
        if (accepted < 0 && (errno == EAGAIN || errno == ECONNABORTED)) return;
        if (accepted < 0) fail("accept");
        if (fcntl(accepted, F_SETFL, O_NONBLOCK) != 0) fail("fcntl");
        int place = 0;
        while (place < MOST_CONNECTIONS && connections[place] != NULL) place++;
        if (place == MOST_CONNECTIONS) fail("too many connections");
        struct connection *const made = calloc(1, sizeof *made);
        if (made == NULL) fail("calloc");
        made->socket = accepted;
        made->port = port;
        if (port != PLAIN) set_up(&made->server, port);
        if (port == DRIPPED) made->drips = 1, made->waiting_until = now() + WAITING_MILLISECONDS;
        made->server.last_alert = NO_ALERT;
        connections[place] = made;
        ports[port].connections++;
    }
}

/* ---- answers --------------------------------------------------------------------------------------------------------- */

static void say(struct connection *connection, const char *text) {
    if (connection->port == PLAIN) tls_put(&connection->server.out, text, strlen(text));
    else tls_server_record(&connection->server, TLS_DATA, text, strlen(text));
}
/* TLS's closing message: nothing follows. */
static void say_end(struct connection *connection) {
    if (connection->port != PLAIN) tls_server_record(&connection->server, TLS_ALERT, "\1\0", 2);
}
static void say_text(struct connection *connection, const char *text) {
    char answer[512];
    snprintf(answer, sizeof answer, "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n\r\n%s", strlen(text), text);
    say(connection, answer);
    say_end(connection);
}
static void say_redirect(struct connection *connection, const char *status, const char *scheme_and_host, int port, const char *path) {
    char answer[512], origin[128] = "";
    if (scheme_and_host != NULL) snprintf(origin, sizeof origin, "%s:%d", scheme_and_host, ports[port].number);
    snprintf(answer, sizeof answer, "HTTP/1.1 %s\r\nlocation: %s%s\r\ncontent-length: 0\r\n\r\n", status, origin, path);
    say(connection, answer);
    say_end(connection);
}
static const char FOUND[] = "302 Found", TEMPORARY_REDIRECT[] = "307 Temporary Redirect";
/* The names of the request's fields, in its order. */
static void say_fields(struct connection *connection, const char *head) {
    char names[512] = "";
    for (const char *line = strstr(head, "\r\n"); line != NULL && line[2] != '\r'; line = strstr(line + 2, "\r\n")) {
        const size_t length = strcspn(line + 2, ":");
        if (names[0] != '\0') strlcat(names, ",", sizeof names);
        if (strlen(names) + length + 1 > sizeof names) fail("a field's name is too long");
        strncat(names, line + 2, length);
    }
    say_text(connection, names);
}
/* The length of the content that the request's head gives. */
static size_t content_length(const char *head) {
    const char *const field = strcasestr(head, "content-length:");
    return field == NULL ? 0 : strtoul(field + 15, NULL, 10);
}
/* The content of a request whose digits must run 0 to 9 again and again, so that a part which is missing, or out of its
 * place, shows. Returns 0 to wait for more of it. */
static int say_count(struct connection *connection, const char *head) {
    const struct tls_bytes *const request = &connection->server.request;
    const size_t start = strlen(head), count = content_length(head);
    if (request->length < start + count) return 0;
    size_t right = 0;
    while (right < count && request->data[start + right] == '0' + right % 10) right++;
    char text[64];
    snprintf(text, sizeof text, "%zu bytes, %zu of them right", request->length - start, right);
    say_text(connection, text);
    return 1;
}
/* Answers the request whose head is `head`, or returns 0 to wait for more of it. */
static int answer(struct connection *connection, const char *head, size_t received) {
    char path[128];
    if (sscanf(head, "%*s %127s", path) != 1) fail("the request has no path");
    if (strcmp(path, "/length") == 0) say_text(connection, "hello");
    else if (strcmp(path, "/last-word") == 0) say_text(connection, "hello"), connection->tells_last_word = 1;
    else if (strcmp(path, "/altered") == 0) {
        say_text(connection, "hello");
        connection->server.out.data[TLS_RECORD_HEADER] ^= 1;
        connection->tells_last_word = 1;
    }
    else if (strcmp(path, "/gives-up") == 0) {
        say(connection, "HTTP/1.1 200 OK\r\n\r\nHALF OF THE PAGE");
        tls_server_record(&connection->server, TLS_ALERT, GIVES_UP, sizeof GIVES_UP);
        connection->tells_last_word = 1;
    }
    else if (strncmp(path, "/number/", 8) == 0) say_text(connection, path + 8);
    else if (strcmp(path, "/fields") == 0) say_fields(connection, head);
    else if (strcmp(path, "/name") == 0)
        say_text(connection, connection->server.server_name[0] != '\0' ? connection->server.server_name : "no name was sent");
    else if (strcmp(path, "/until-close") == 0) say(connection, "HTTP/1.1 200 OK\r\n\r\nuntil close"), say_end(connection);
    else if (strcmp(path, "/held") == 0) say(connection, "HTTP/1.1 200 OK\r\n\r\nHALF OF THE PAGE");
    else if (strcmp(path, "/cut") == 0) say(connection, "HTTP/1.1 200 OK\r\n\r\nHALF OF THE PAGE"), connection->after = CLOSE;
    else if (strcmp(path, "/same") == 0) say_redirect(connection, FOUND, NULL, 0, "/fields");
    else if (strcmp(path, "/elsewhere") == 0) say_redirect(connection, FOUND, "https://127.0.0.1", TRUSTED, "/fields");
    else if (strcmp(path, "/to-https") == 0) say_redirect(connection, FOUND, "https://localhost", TRUSTED, "/fields");
    else if (strcmp(path, "/to-refused") == 0) say_redirect(connection, FOUND, "https://localhost", WRONG_NAME, "/fields");
    else if (strcmp(path, "/to-http") == 0) say_redirect(connection, FOUND, "http://127.0.0.1", PLAIN, "/in-the-clear");
    else if (strcmp(path, "/early") == 0) {
        say(connection, "HTTP/1.1 413 Content Too Large\r\ncontent-length: 0\r\nconnection: close\r\n\r\n");
        say_end(connection);
        connection->after = FINISH_SENDING;
    } else if (strcmp(path, "/reset-413") == 0) {
        say(connection, "HTTP/1.1 413 Content Too Large\r\ncontent-length: 4\r\n\r\nstop");
        connection->after = CLOSE;
    } else if (strcmp(path, "/reset-until-close") == 0) {
        say(connection, "HTTP/1.1 200 OK\r\n\r\nHALF OF THE PAGE");
        connection->after = CLOSE;
    } else if (strcmp(path, "/stop") == 0) {
        if (received < STOP_AFTER_BYTES) return 0;
        connection->after = CLOSE;
    } else if (strcmp(path, "/count") == 0) {
        return say_count(connection, head);
    } else if (strcmp(path, "/unread") == 0 || strcmp(path, "/slowly") == 0) {
        if (connection->waiting_until != 0) return say_count(connection, head);
        connection->waiting_until = now() + WAITING_MILLISECONDS;
        if (strcmp(path, "/unread") == 0) {
            connection->rests_until = connection->waiting_until;
            return 0;
        }
        const int buffer = SLOW_BUFFER;
        if (setsockopt(connection->socket, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof buffer) != 0) fail("setsockopt");
        connection->reads_slowly = 1;
        return 0;
    } else if (strcmp(path, "/post-to-refused") == 0) {
        const size_t content = received - strlen(head);
        if (content < content_length(head)) return 0;
        printf("%s: sent a request with %zu bytes of content on to another server\n", NAMES[connection->port], content);
        say_redirect(connection, TEMPORARY_REDIRECT, "https://localhost", WRONG_NAME, "/count");
    } else if (strcmp(path, "/flood") == 0) {
        connection->floods = 1;
        connection->waiting_until = now() + WAITING_MILLISECONDS;
        connection->after = CLOSE;
    } else if (strcmp(path, "/drip") == 0) {
        say_text(connection, "hello");
        connection->drips = 1;
        connection->waiting_until = now() + WAITING_MILLISECONDS;
    } else {
        printf("the %s port saw a request for %s\n", NAMES[connection->port], path);
        say_text(connection, "unexpected");
    }
    return 1;
}

/* ---- connections ----------------------------------------------------------------------------------------------------- */

/* The last alert that a client sent, in words. */
static const char *last_word(int alert) {
    static char words[32];
    if (alert == NO_ALERT) return "no alert";
    snprintf(words, sizeof words, "alert %d", alert);
    return words;
}
/* How many connections reached `port`. A client that gives up in its own time may do so before it connects, and of many at
 * once on a busy machine some do, so of the servers that such clients leave it tells only one connection from several. */
static const char *connections_told(int port) {
    static char words[32];
    if ((port == SLOW || port == SILENT) && ports[port].connections > 1) return "several";
    snprintf(words, sizeof words, "%d", ports[port].connections);
    return words;
}
static void end(int place) {
    struct connection *const connection = connections[place];
    ports[connection->port].finished += connection->server.finished;
    ports[connection->port].request_bytes += connection->server.request.length;
    if (connection->server.last_alert != NO_ALERT) ports[connection->port].last_alert = connection->server.last_alert;
    if (connection->tells_last_word)
        printf("%s: the client's last word was %s\n", NAMES[connection->port], last_word(connection->server.last_alert));
    if (close(connection->socket) != 0) fail("close");
    tls_server_free(&connection->server);
    free(connection);
    connections[place] = NULL;
}
/* Reads what the client sent, and answers it. Returns 0 once the connection has no more. */
static int take(struct connection *connection) {
    static unsigned char data[READ_STEP];
    struct tls_server *const server = &connection->server;
    const ssize_t count = recv(connection->socket, data, sizeof data, 0);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) return 1;
    if (count <= 0) return 0;
    if (connection->reads_slowly) connection->rests_until = now() + SLOW_READ_MILLISECONDS;
    if (connection->port == SILENT) return 1;
    if (connection->port == PLAIN) {
        /* A TLS client's hello is not a request: a server without TLS closes. */
        if (server->request.length == 0 && data[0] == TLS_HANDSHAKE) return 0;
        tls_put(&server->request, data, (size_t)count);
    } else {
        tls_put(&server->in, data, (size_t)count);
        tls_server_run(server);
    }
    if (connection->answered || (connection->port != PLAIN && !server->finished)) return 1;
    const unsigned char *const head_end = memmem(server->request.data, server->request.length, "\r\n\r\n", 4);
    if (head_end == NULL) return 1;
    char head[4096];
    const size_t length = (size_t)(head_end - server->request.data) + 4;
    if (length >= sizeof head) fail("the request's head is too long");
    memcpy(head, server->request.data, length);
    head[length] = '\0';
    connection->answered = answer(connection, head, server->request.length);
    return 1;
}
/* Sends what is due. Returns 0 once the connection is to be closed. */
static int give(struct connection *connection) {
    struct tls_bytes *const out = &connection->server.out;
    const int64_t time = now();
    if (time >= connection->waiting_until) connection->drips = connection->floods = connection->reads_slowly = 0;
    if (connection->drips && time - connection->dripped_at < DRIP_MILLISECONDS) return 1;
    connection->dripped_at = time;
    if (out->length == 0 && connection->floods)
        for (int sent = 0; sent < ALERTS_AT_ONCE; sent++) tls_server_record(&connection->server, TLS_ALERT, USER_CANCELED, 2);
    while (out->length > 0) {
        const ssize_t sent = send(connection->socket, out->data, connection->drips ? 1 : out->length, 0);
        if (sent < 0 && (errno == EAGAIN || errno == EINTR)) return 1;
        if (sent < 0) return 0;
        tls_drop(out, (size_t)sent);
        if (connection->drips) return 1;
    }
    if (connection->after == WAIT || !connection->answered || connection->floods) return 1;
    if (connection->after == CLOSE) return 0;
    (void)shutdown(connection->socket, SHUT_WR);
    connection->after = WAIT;
    return 1;
}

int main(int argc, char **argv) {
    alarm(ALARM_SECONDS);
    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) {
        fprintf(stderr, "tls_peer: usage: tls_peer CLIENT [ARGUMENTS...]\n");
        return PEER_FAILED;
    }
    struct rlimit files;
    if (getrlimit(RLIMIT_NOFILE, &files) != 0) fail("getrlimit");
    if (files.rlim_cur < 2 * MOST_CONNECTIONS) files.rlim_cur = 2 * MOST_CONNECTIONS;

    static char numbers[PORTS][8];
    char **const client = calloc((size_t)argc + PORTS, sizeof *client);
    if (client == NULL) fail("calloc");
    memcpy(client, argv + 1, (size_t)(argc - 1) * sizeof *client);
    for (int port = 0; port < PORTS; port++) {
        listen_on(port);
        snprintf(numbers[port], sizeof numbers[port], "%d", ports[port].number);
        client[argc - 1 + port] = numbers[port];
    }
    const pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        signal(SIGPIPE, SIG_DFL);
        execv(client[0], client);
        fail("execv");
    }
    free(client);
    if (setrlimit(RLIMIT_NOFILE, &files) != 0) fail("setrlimit");

    int status = 0, exited = 0, passes_since_exit = 0;
    for (;;) {
        static struct pollfd watched[PORTS + MOST_CONNECTIONS];
        static int places[MOST_CONNECTIONS];
        int count = 0;
        for (int port = 0; port < PORTS; port++) watched[port] = (struct pollfd){ports[port].listener, POLLIN, 0};
        for (int place = 0; place < MOST_CONNECTIONS; place++) {
            if (connections[place] == NULL) continue;
            const struct connection *const connection = connections[place];
            const int waits = (connection->server.out.length > 0 || connection->floods) && !connection->drips;
            /* poll passes over a connection that rests. */
            const int socket = now() < connection->rests_until ? -1 : connection->socket;
            watched[PORTS + count] = (struct pollfd){socket, (short)(POLLIN | (waits ? POLLOUT : 0)), 0};
            places[count++] = place;
        }
        /* One whole pass after the exit, for a connection that still waited to be accepted. */
        if (exited && count == 0 && passes_since_exit++ > 0) break;
        if (poll(watched, (nfds_t)(PORTS + count), DRIP_MILLISECONDS) < 0 && errno != EINTR) fail("poll");
        for (int index = 0; index < count; index++) {
            const int place = places[index];
            if ((watched[PORTS + index].revents != 0 && !take(connections[place])) || !give(connections[place])) end(place);
        }
        for (int port = 0; port < PORTS; port++)
            if (watched[port].revents != 0) accept_all(port);
        if (!exited) {
            const pid_t ended = waitpid(child, &status, WNOHANG);
            if (ended < 0 && errno != EINTR) fail("waitpid");
            exited = ended == child;
        }
    }

    for (int port = TRUSTED; port < PORTS; port++) {
        if (ports[port].connections == 0) continue;
        if (ports[port].finished > 0) {
            printf("%s: handshakes finished\n", NAMES[port]);
            continue;
        }
        printf("%s: %s connections, no handshake finished, %zu bytes of a request, %s\n", NAMES[port],
                connections_told(port), ports[port].request_bytes, last_word(ports[port].last_alert));
    }
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "tls_peer: the client ended with signal %d\n", WTERMSIG(status));
        return PEER_FAILED;
    }
    return WEXITSTATUS(status);
}
