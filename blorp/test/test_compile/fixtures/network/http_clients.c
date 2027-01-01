/* The clients of network/http_server's e2e case (test/test_compile/network.brp). It starts fixtures/network/http_server
 * with its standard error on a pipe and SIGTERM at its default, reads the `port N` line the server writes to standard error, and checks
 * in turn, each on connections of its own and each against the raw bytes of the replies:
 *
 *   get           a GET is answered 200 with the program's answer;
 *   keep-alive    two requests, the second sent after the first's reply, are answered on one connection;
 *   pipelining    two requests sent in one write are answered in order;
 *   continue      `Expect: 100-continue` is answered `100 Continue` before the content is sent, and then the echo;
 *   too large     a content length over the server's limit is answered 413, with no 100, and the connection closes;
 *   one byte      content sent a byte per write is echoed whole;
 *   trailers      chunked content and its trailer fields, sent a byte per write, are read to their end, and so is
 *                 the next request on that connection;
 *   malformed     a malformed request line is answered 400, the connection closes, and the server reports the rejection;
 *   slow start    a connection that sends nothing is closed, with no response, at the server's request timeout (one
 *                 second), not at its idle timeout (three);
 *   burst         2,000 requests sent in one stream, from a child so that the replies are read as they come, are
 *                 answered in order and in full;
 *   large         content longer than the server sends with its head arrives whole, and the reply to a request sent
 *                 after it on the connection follows it;
 *   clean close   clients that close after one reply leave the server serving the next;
 *   closing       once the server reports that it is answering a request for SLOW_PATH, SIGTERM cancels its serve,
 *                 and that request is answered with `connection: close`, and the connection closes.
 *
 * Every final reply, in every check, must carry a `date` field that is this machine's time as it was sent.
 *
 * Then it requires that the server returns 0, and copies whatever else the server writes to standard error to its own,
 * for the e2e case to check: nothing, or a strict run's leak report. It prints one line per check and exits 0, or
 * writes what went wrong to standard error and exits CLIENTS_FAILED.
 *
 *   http_clients SERVER [ARGUMENTS...]
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    CLIENTS_FAILED = 99,
    ALARM_SECONDS = 30,
    PORT_LINE_MOST = 32,
    REPLY_MOST = 2048,
    STATUS_MOST = 96,
    CONTENT_MOST = 256,
    /* No reply of a healthy server takes this long; a hung one fails the check instead of the alarm. */
    RECEIVE_TIMEOUT_SECONDS = 5,
    /* A byte of content a write, with this pause between them, so the server sees each one alone. */
    BYTE_PAUSE_NANOSECONDS = 5 * 1000 * 1000,
    CLEAN_CLOSES = 3,
    /* An IMF-fixdate is 29 characters, as `Sun, 06 Nov 1994 08:49:37 GMT`. */
    DATE_MOST = 64,
    /* How much older than the client's clock a reply's date may be: the time from the server writing the reply to
       the client reading its head, which takes milliseconds, and is far below this on any machine the tests run on. */
    DATE_SLACK_SECONDS = 5,
    /* The server closes a connection that sent nothing after one second (its request timeout), and after three if
       it waited its idle timeout instead: this is between, with a margin of a second each way. */
    SLOW_START_MOST_MILLISECONDS = 2000,
    SLOW_START_LEAST_MILLISECONDS = 500,
    MILLISECONDS_PER_SECOND = 1000,
    BURST_REQUESTS = 2000,
    /* The content the server answers LARGE_PATH with: more than the 16 KiB it sends with its head. */
    LARGE_BYTES = 100000,
    LARGE_FILL = 'x'
};

/* The server's limit on content is 64 bytes: this is the length that is over it. */
#define OVER_THE_LIMIT "65"
#define ANSWER "the answer\n"
#define OK_STATUS "HTTP/1.1 200 OK"
#define HOST_LINE "Host: localhost\r\n"
#define GET_REQUEST "GET / HTTP/1.1\r\n" HOST_LINE "\r\n"
/* The server answers this path only once its serve is cancelled. */
#define SLOW_PATH "/slow"
#define LARGE_PATH "/large"
#define CLOSING_FIELD "\r\nconnection: close\r\n"

static pid_t server = -1;
static int errors = -1;

static void fail(const char *what) {
    fprintf(stderr, "http_clients: %s: %s\n", what, strerror(errno));
    if (server > 0) kill(server, SIGKILL);
    exit(CLIENTS_FAILED);
}
static void fail_because(const char *what) {
    fprintf(stderr, "http_clients: %s\n", what);
    if (server > 0) kill(server, SIGKILL);
    exit(CLIENTS_FAILED);
}
static void fail_expecting(const char *check, const char *expected, const char *got) {
    fprintf(stderr, "http_clients: %s: expected %s; got %s\n", check, expected, got);
    if (server > 0) kill(server, SIGKILL);
    exit(CLIENTS_FAILED);
}

static struct sockaddr_in address;

/* A connection with a receive timeout, so a server that never answers fails the check that waits for it. */
static int connected(void) {
    const int client = socket(AF_INET, SOCK_STREAM, 0);
    if (client < 0) fail("socket");
    const struct timeval timeout = {RECEIVE_TIMEOUT_SECONDS, 0};
    if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) != 0) fail("SO_RCVTIMEO");
    if (connect(client, (const struct sockaddr *)&address, sizeof address) != 0) fail("connect");
    return client;
}
static void send_all(int client, const char *bytes, size_t length) {
    while (length > 0) {
        const ssize_t sent = send(client, bytes, length, 0);
        if (sent < 0 && errno == EINTR) continue;
        if (sent < 0) fail("send");
        bytes += sent;
        length -= (size_t)sent;
    }
}
static void send_text(int client, const char *text) { send_all(client, text, strlen(text)); }

/* What has arrived on one connection and has not been taken as a reply yet. */
struct reader {
    int client;
    char bytes[REPLY_MOST];
    size_t held;
};
static void start_reading(struct reader *reader, int client) {
    reader->client = client;
    reader->held = 0;
}
/* Takes more bytes: 1 when some arrived, 0 at the server's close. A timeout is a failure. */
static int take_more(struct reader *reader, const char *check) {
    for (;;) {
        if (reader->held == sizeof reader->bytes) fail_expecting(check, "a reply that fits", "a longer one");
        const ssize_t got = recv(reader->client, reader->bytes + reader->held, sizeof reader->bytes - reader->held, 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) fail_expecting(check, "bytes or a close", "nothing in time");
        if (got < 0) fail("recv");
        reader->held += (size_t)got;
        return got > 0;
    }
}

/* One reply as it came: its status line, whether it says the connection closes, and its content, which is as long as
   its `content-length` says. */
struct reply {
    char status[STATUS_MOST];
    int closing;
    char content[CONTENT_MOST];
    size_t content_length;
};

/* Where the first `\r\n\r\n` of `held` bytes starts, or NULL. */
static const char *head_end_in(const char *bytes, size_t held) {
    for (size_t at = 0; at + 4 <= held; at++)
        if (memcmp(bytes + at, "\r\n\r\n", 4) == 0) return bytes + at;
    return NULL;
}
static const char *header_end(const struct reader *reader) { return head_end_in(reader->bytes, reader->held); }
/* Where the bytes from `head` to `end` hold `text`, ignoring case, or NULL. */
static const char *find_text(const char *head, const char *end, const char *text) {
    const size_t length = strlen(text);
    for (const char *at = head; at + length <= end; at++)
        if (strncasecmp(at, text, length) == 0) return at;
    return NULL;
}
static size_t declared_length(const char *head, const char *end) {
    static const char name[] = "\r\ncontent-length: ";
    const char *const field = find_text(head, end, name);
    return field == NULL ? 0 : (size_t)strtoul(field + sizeof name - 1, NULL, 10);
}
/* Copies the value of the `date` field in the head from `head` to the `\r\n\r\n` at `end` to `value`: 1 when there is
   one, 0 when there is none. */
static int date_value(const char *head, const char *end, char *value, size_t most, const char *check) {
    static const char name[] = "\r\ndate: ";
    const char *const field = find_text(head, end, name);
    if (field == NULL) return 0;
    const char *const start = field + sizeof name - 1;
    /* The field ends at a line end, at `end` itself when it is the last one. */
    const size_t length = (size_t)((const char *)memchr(start, '\r', (size_t)(end - start) + 1) - start);
    if (length >= most) fail_expecting(check, "a short date", "a long one");
    memcpy(value, start, length);
    value[length] = '\0';
    return 1;
}
/* Whether `value` is the IMF-fixdate (RFC 9110, section 5.6.7) of a second from DATE_SLACK_SECONDS before `now` to
   `now`, byte for byte as the C library writes one in the C locale. The server wrote it before the reply arrived, by
   the same clock, so it is no later than `now`. */
static int is_recent_date(const char *value) {
    /* The server's own clock: time() reads a coarser one on Linux, which can still show the second before. */
    struct timespec reading;
    if (clock_gettime(CLOCK_REALTIME, &reading) != 0) fail("clock_gettime");
    const time_t now = reading.tv_sec;
    for (time_t second = now - DATE_SLACK_SECONDS; second <= now; second++) {
        struct tm parts;
        char written[DATE_MOST];
        if (gmtime_r(&second, &parts) == NULL) fail("gmtime_r");
        if (strftime(written, sizeof written, "%a, %d %b %Y %H:%M:%S GMT", &parts) == 0) fail("strftime");
        if (strcmp(written, value) == 0) return 1;
    }
    return 0;
}
/* Takes the next reply from `reader`, reading as much as it needs. An interim reply (1xx) has no content. A final
   reply must carry the date it was sent (RFC 9110, section 6.6.1). */
static void take_reply(struct reader *reader, struct reply *reply, const char *check) {
    const char *end;
    while ((end = header_end(reader)) == NULL)
        if (!take_more(reader, check)) fail_expecting(check, "a reply", "the connection closing first");
    const size_t head_length = (size_t)(end - reader->bytes) + 4;
    const char *line_end = memchr(reader->bytes, '\r', head_length);
    const size_t status_length = (size_t)(line_end - reader->bytes);
    if (status_length >= sizeof reply->status) fail_expecting(check, "a short status line", "a long one");
    memcpy(reply->status, reader->bytes, status_length);
    reply->status[status_length] = '\0';
    /* The head's last field ends at `end`, so the search takes in the line end that follows it. */
    reply->closing = find_text(reader->bytes, end + 2, CLOSING_FIELD) != NULL;
    const int interim = strncmp(reply->status, "HTTP/1.1 1", 10) == 0;
    reply->content_length = interim ? 0 : declared_length(reader->bytes, end);
    if (!interim) {
        char date[DATE_MOST];
        if (!date_value(reader->bytes, end, date, sizeof date, check)) fail_expecting(check, "a date", "none");
        if (!is_recent_date(date)) fail_expecting(check, "the date it was sent", date);
    }
    if (reply->content_length >= sizeof reply->content) fail_expecting(check, "short content", "long content");
    const size_t reply_length = head_length + reply->content_length;
    while (reader->held < reply_length)
        if (!take_more(reader, check)) fail_expecting(check, "the whole content", "the connection closing first");
    memcpy(reply->content, reader->bytes + head_length, reply->content_length);
    reply->content[reply->content_length] = '\0';
    memmove(reader->bytes, reader->bytes + reply_length, reader->held - reply_length);
    reader->held -= reply_length;
}
static void expect_reply(struct reader *reader, const char *check, const char *status, const char *content) {
    struct reply reply;
    take_reply(reader, &reply, check);
    if (strcmp(reply.status, status) != 0) fail_expecting(check, status, reply.status);
    if (strcmp(reply.content, content) != 0) fail_expecting(check, content, reply.content);
}
/* The server closes without sending anything more, and nothing was left over from the replies. */
static void expect_close(struct reader *reader, const char *check) {
    if (reader->held != 0) fail_expecting(check, "no more bytes", "some");
    if (take_more(reader, check)) fail_expecting(check, "the connection closed", "more bytes");
}
static void close_client(int client) {
    if (close(client) != 0) fail("close");
}

static void post_request(char *request, size_t most, const char *content) {
    snprintf(request, most, "POST / HTTP/1.1\r\n" HOST_LINE "Content-Length: %zu\r\n\r\n%s", strlen(content), content);
}

static void get_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, GET_REQUEST);
    expect_reply(&reader, "get", OK_STATUS, ANSWER);
    close_client(client);
    printf("get: a GET was answered 200 with the answer\n");
}

static void keep_alive_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, GET_REQUEST);
    expect_reply(&reader, "keep-alive, first", OK_STATUS, ANSWER);
    send_text(client, GET_REQUEST);
    expect_reply(&reader, "keep-alive, second", OK_STATUS, ANSWER);
    close_client(client);
    printf("keep-alive: two requests in turn on one connection were both answered\n");
}

static void pipelining_check(void) {
    char requests[2 * CONTENT_MOST];
    post_request(requests, sizeof requests / 2, "first");
    post_request(requests + strlen(requests), sizeof requests / 2, "second");
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, requests);
    expect_reply(&reader, "pipelining, first", OK_STATUS, "first");
    expect_reply(&reader, "pipelining, second", OK_STATUS, "second");
    close_client(client);
    printf("pipelining: two requests in one write were answered in order\n");
}

static void continue_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "POST / HTTP/1.1\r\n" HOST_LINE "Expect: 100-continue\r\nContent-Length: 5\r\n\r\n");
    expect_reply(&reader, "continue, interim", "HTTP/1.1 100 Continue", "");
    send_text(client, "hello");
    expect_reply(&reader, "continue, final", OK_STATUS, "hello");
    close_client(client);
    printf("continue: 100-continue was answered 100 before the content, then the echo\n");
}

/* A line the server writes to its standard error, such as a refused request's report, that starts with `prefix`. */
static void expect_report(const char *check, const char *prefix) {
    char line[CONTENT_MOST];
    size_t held = 0;
    for (;;) {
        if (held == sizeof line - 1) fail_expecting(check, "a short report", "a long one");
        const ssize_t got = read(errors, line + held, 1);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read the server's report");
        if (got == 0) fail_expecting(check, "the server's report", "the server's end");
        if (line[held] == '\n') break;
        held++;
    }
    line[held] = '\0';
    if (strncmp(line, prefix, strlen(prefix)) != 0) fail_expecting(check, prefix, line);
}

static void too_large_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "POST / HTTP/1.1\r\n" HOST_LINE "Expect: 100-continue\r\nContent-Length: " OVER_THE_LIMIT "\r\n\r\n");
    expect_reply(&reader, "too large", "HTTP/1.1 413 Content Too Large", "");
    expect_close(&reader, "too large");
    close_client(client);
    expect_report("too large", "rejected: ");
    printf("too large: a content length over the limit was answered 413 with no 100, and the connection closed\n");
}

static void one_byte_check(void) {
    static const char content[] = "abcdefghijklmnopqrst";
    const int client = connected();
    const int no_delay = 1;
    if (setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof no_delay) != 0) fail("TCP_NODELAY");
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "POST / HTTP/1.1\r\n" HOST_LINE "Content-Length: 20\r\n\r\n");
    const struct timespec pause = {0, BYTE_PAUSE_NANOSECONDS};
    for (size_t at = 0; at < sizeof content - 1; at++) {
        send_all(client, content + at, 1);
        nanosleep(&pause, NULL);
    }
    expect_reply(&reader, "one byte", OK_STATUS, content);
    close_client(client);
    printf("one byte: content sent a byte per write was echoed whole\n");
}

static void trailers_check(void) {
    static const char sent[] = "5\r\nhello\r\n0\r\nA: b\r\nC: d\r\n\r\n";
    const int client = connected();
    const int no_delay = 1;
    if (setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &no_delay, sizeof no_delay) != 0) fail("TCP_NODELAY");
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "POST / HTTP/1.1\r\n" HOST_LINE "Transfer-Encoding: chunked\r\n\r\n");
    const struct timespec pause = {0, BYTE_PAUSE_NANOSECONDS};
    for (size_t at = 0; at < sizeof sent - 1; at++) {
        send_all(client, sent + at, 1);
        nanosleep(&pause, NULL);
    }
    expect_reply(&reader, "trailers", OK_STATUS, "hello");
    send_text(client, GET_REQUEST);
    expect_reply(&reader, "trailers, next request", OK_STATUS, ANSWER);
    close_client(client);
    printf("trailers: chunked content and trailers sent a byte per write were read to their end\n");
}

static void malformed_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "GARBAGE\r\n\r\n");
    expect_reply(&reader, "malformed", "HTTP/1.1 400 Bad Request", "");
    expect_close(&reader, "malformed");
    close_client(client);
    expect_report("malformed", "rejected: the first line is not a valid HTTP/1.1 start line");
    printf("malformed: a malformed request line was answered 400, the connection closed, and the server reported it\n");
}

static long milliseconds_now(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) fail("clock_gettime");
    return (long)now.tv_sec * MILLISECONDS_PER_SECOND + now.tv_nsec / (1000 * 1000);
}

static void slow_start_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    const long started = milliseconds_now();
    expect_close(&reader, "slow start");
    const long waited = milliseconds_now() - started;
    if (waited > SLOW_START_MOST_MILLISECONDS || waited < SLOW_START_LEAST_MILLISECONDS) {
        char got[STATUS_MOST];
        snprintf(got, sizeof got, "a close after %ld milliseconds", waited);
        fail_expecting("slow start", "a close at the request timeout, about 1000 milliseconds", got);
    }
    close_client(client);
    printf("slow start: a connection that sent nothing was closed at the request timeout, not the idle timeout\n");
}

/* Sends every request of the burst in one stream and ends with the stream's last byte. It runs in a child, so that
   a server that has not read everything yet, while it waits for us to read its replies, cannot stop the sending. */
static void send_burst(int client) {
    char request[CONTENT_MOST];
    for (int index = 0; index < BURST_REQUESTS; index++) {
        char content[16];
        snprintf(content, sizeof content, "%04d", index);
        post_request(request, sizeof request, content);
        send_text(client, request);
    }
}

static void burst_check(void) {
    const int client = connected();
    const pid_t sender = fork();
    if (sender < 0) fail("fork");
    if (sender == 0) {
        send_burst(client);
        _exit(0);
    }
    struct reader reader;
    start_reading(&reader, client);
    for (int index = 0; index < BURST_REQUESTS; index++) {
        char content[16];
        snprintf(content, sizeof content, "%04d", index);
        expect_reply(&reader, "burst", OK_STATUS, content);
    }
    int status = 0;
    while (waitpid(sender, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) fail_because("burst: the sender failed");
    close_client(client);
    printf("burst: %d pipelined requests in one write were answered in order and in full\n", BURST_REQUESTS);
}

static void large_check(void) {
    static char bytes[LARGE_BYTES + REPLY_MOST];
    const int client = connected();
    send_text(client, "GET " LARGE_PATH " HTTP/1.1\r\n" HOST_LINE "\r\n" GET_REQUEST);
    size_t held = 0;
    const char *end = NULL;
    size_t reply_length = 0;
    while (end == NULL || held < reply_length) {
        if (held == sizeof bytes) fail_expecting("large", "a reply that fits", "a longer one");
        const ssize_t got = recv(client, bytes + held, sizeof bytes - held, 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) fail_expecting("large", "bytes", "nothing in time");
        if (got < 0) fail("recv");
        if (got == 0) fail_expecting("large", "the whole content", "the connection closing first");
        held += (size_t)got;
        if (end == NULL && (end = head_end_in(bytes, held)) != NULL)
            reply_length = (size_t)(end - bytes) + 4 + declared_length(bytes, end);
    }
    if (strncmp(bytes, OK_STATUS "\r\n", strlen(OK_STATUS) + 2) != 0) fail_expecting("large", OK_STATUS, "another status");
    char date[DATE_MOST];
    if (!date_value(bytes, end, date, sizeof date, "large")) fail_expecting("large", "a date", "none");
    if (!is_recent_date(date)) fail_expecting("large", "the date it was sent", date);
    const size_t head_length = (size_t)(end - bytes) + 4;
    if (reply_length - head_length != LARGE_BYTES) fail_expecting("large", "content-length: 100000", "another length");
    for (size_t at = head_length; at < reply_length; at++)
        if (bytes[at] != LARGE_FILL) fail_expecting("large", "content of x", "another byte");
    /* What arrived after the large reply is the start of the next one. */
    struct reader reader;
    start_reading(&reader, client);
    if (held - reply_length > sizeof reader.bytes) fail_expecting("large", "a short next reply", "a long one");
    memcpy(reader.bytes, bytes + reply_length, held - reply_length);
    reader.held = held - reply_length;
    expect_reply(&reader, "large, next", OK_STATUS, ANSWER);
    close_client(client);
    printf("large: content longer than the head's send arrived whole, and the next reply followed it\n");
}

static void clean_close_check(void) {
    for (int index = 0; index < CLEAN_CLOSES; index++) {
        const int client = connected();
        struct reader reader;
        start_reading(&reader, client);
        send_text(client, GET_REQUEST);
        expect_reply(&reader, "clean close", OK_STATUS, ANSWER);
        close_client(client);
    }
    const int next = connected();
    struct reader reader;
    start_reading(&reader, next);
    send_text(next, GET_REQUEST);
    expect_reply(&reader, "clean close, next client", OK_STATUS, ANSWER);
    close_client(next);
    printf("clean close: clients that closed after one reply left the server serving the next\n");
}

static void closing_check(void) {
    const int client = connected();
    struct reader reader;
    start_reading(&reader, client);
    send_text(client, "GET " SLOW_PATH " HTTP/1.1\r\n" HOST_LINE "\r\n");
    expect_report("closing", "answering slowly");
    /* Ends the server's other first: branch, which cancels its serve. */
    if (kill(server, SIGTERM) != 0) fail("send the server SIGTERM");
    struct reply reply;
    take_reply(&reader, &reply, "closing");
    if (strcmp(reply.status, OK_STATUS) != 0) fail_expecting("closing", OK_STATUS, reply.status);
    if (!reply.closing) fail_expecting("closing", "connection: close", "a reply without it");
    expect_close(&reader, "closing");
    close_client(client);
    printf("closing: a request being answered at SIGTERM was answered with connection: close, and the connection "
           "closed\n");
}

/* Copies the rest of the server's standard error to ours, until the server closes it. */
static void copy_rest(void) {
    char buffer[REPLY_MOST];
    for (;;) {
        const ssize_t got = read(errors, buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read the server's standard error");
        if (got == 0) return;
        if (fwrite(buffer, 1, (size_t)got, stderr) != (size_t)got) fail("copy the server's standard error");
    }
}

/* The server's first line on standard error, `port N`, read a byte at a time so nothing after it is taken. */
static int read_port(int from) {
    char line[PORT_LINE_MOST];
    size_t held = 0;
    for (;;) {
        if (held == sizeof line - 1) fail_because("the server's first line is not a port");
        const ssize_t got = read(from, line + held, 1);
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
        fprintf(stderr, "http_clients: usage: http_clients SERVER [ARGUMENTS...]\n");
        return CLIENTS_FAILED;
    }
    /* A server that has gone makes a send fail with EPIPE, which fail reports, rather than end us. */
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) fail("ignore SIGPIPE");
    int pipes[2];
    if (pipe(pipes) != 0) fail("pipe");
    server = fork();
    if (server < 0) fail("fork");
    if (server == 0) {
        /* The server's handler installs itself only over the default, which this run may not have inherited. */
        if (signal(SIGTERM, SIG_DFL) == SIG_ERR || dup2(pipes[1], STDERR_FILENO) < 0) _exit(CLIENTS_FAILED);
        close(pipes[0]);
        close(pipes[1]);
        execv(argv[1], argv + 1);
        _exit(CLIENTS_FAILED);
    }
    if (close(pipes[1]) != 0) fail("close");
    errors = pipes[0];

    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)read_port(errors));
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) fail("inet_pton");

    get_check();
    keep_alive_check();
    pipelining_check();
    continue_check();
    too_large_check();
    one_byte_check();
    trailers_check();
    malformed_check();
    slow_start_check();
    burst_check();
    large_check();
    clean_close_check();
    closing_check();

    copy_rest();
    int status = 0;
    while (waitpid(server, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    server = -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        fail_because("the server did not return 0 at SIGTERM");
    printf("the server returned 0 at SIGTERM, once it had drained\n");
    return 0;
}
