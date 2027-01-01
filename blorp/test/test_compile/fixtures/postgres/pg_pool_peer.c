/* Loopback Postgres 3.0 + TLS 1.3 peer for L7 pooled postgres/pool E2E tests.
 *
 *   pg_pool_peer CLIENT [ARGUMENTS...]
 *
 * Listens on three loopback ports (PLAIN, TLS, TLS_REFUSE), spawns CLIENT with those
 * three ports appended, and serves stateful Postgres 3.0 extended-query sessions:
 *   - TLS port requires 8-byte SSLRequest -> 'S', asserts ClientHello omits ALPN (ext 16),
 *     completes TLS 1.3 handshake, and supports `TLS_ROTATE` (NewSessionTicket + KeyUpdate).
 *   - TLS_REFUSE port replies 'N' to SSLRequest and closes.
 *   - Tracks committed work, explicit ROLLBACKs, unclean in-tx closes, keepalives, and SNI.
 */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include "../../../test_common/test_codegen/test_runtime/fixtures/tls_server.h"
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    PEER_FAILED = 99,
    ALARM_SECONDS = 60,
    READ_STEP = 1 << 14,
    MOST_CONNS = 64,
    BACKLOG = 32,
    MAX_SP = 8
};
enum { PLAIN = 0, TLS = 1, TLS_REFUSE = 2, PORTS = 3 };

static const struct tls_certificate CERT = {
    "trusted", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"localhost", "127.0.0.1", "::1"}, -1, 90
};

static struct { int listener, number, connections; } ports[PORTS];

static int committed_work = 0;
static int explicit_rollbacks = 0;
static int unclean_tx_closes = 0;
static int keepalive_count = 0;
static int arm_ping_drop = 0;
static int forbidden_alpn = 0;

struct conn {
    int socket, port, id, closing;
    int ssl_upgraded;      /* 0: awaiting SSLRequest on TLS ports, 1: upgraded */
    int alpn_checked;      /* 1 once ClientHello extensions were inspected */
    int logged_in;
    char tx_status;        /* 'I', 'T', 'E' */
    int staged;
    int sp_count;
    char sp_names[MAX_SP][32];
    int sp_staged[MAX_SP];
    char pending_sql[256];
    char pending_param[256];
    int64_t slow_until_ms;
    struct tls_server server;
};
static struct conn *conns[MOST_CONNS];

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void fail(const char *what) {
    fprintf(stderr, "pg_pool_peer: %s: %s\n", what, strerror(errno));
    exit(PEER_FAILED);
}

static uint32_t read_be32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t read_be16(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void put_be16(struct tls_bytes *b, uint16_t v) {
    unsigned char raw[2] = {(unsigned char)(v >> 8), (unsigned char)(v & 0xff)};
    tls_put(b, raw, 2);
}

static void put_be32(struct tls_bytes *b, uint32_t v) {
    unsigned char raw[4] = {
        (unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)(v & 0xff)
    };
    tls_put(b, raw, 4);
}

static void put_cstr(struct tls_bytes *b, const char *s) {
    tls_put(b, s, strlen(s) + 1);
}

static void pg_emit(struct conn *c, const void *data, size_t len) {
    if (c->port == PLAIN || !c->ssl_upgraded) {
        tls_put(&c->server.out, data, len);
    } else {
        const unsigned char *p = (const unsigned char *)data;
        while (len > 0) {
            size_t chunk = len < TLS_RECORD_MOST ? len : TLS_RECORD_MOST;
            tls_server_record(&c->server, TLS_DATA, p, chunk);
            p += chunk;
            len -= chunk;
        }
    }
}

static void pg_frame(struct conn *c, char kind, const struct tls_bytes *body) {
    struct tls_bytes frame = {0};
    tls_put(&frame, &kind, 1);
    put_be32(&frame, (uint32_t)(body->length + 4));
    if (body->length > 0) tls_put(&frame, body->data, body->length);
    pg_emit(c, frame.data, frame.length);
    tls_free(&frame);
}

static void pg_auth_ok(struct conn *c) {
    struct tls_bytes b = {0};
    put_be32(&b, 0);
    pg_frame(c, 'R', &b);
    tls_free(&b);
}

static void pg_param_status(struct conn *c, const char *k, const char *v) {
    struct tls_bytes b = {0};
    put_cstr(&b, k);
    put_cstr(&b, v);
    pg_frame(c, 'S', &b);
    tls_free(&b);
}

static void pg_ready(struct conn *c) {
    struct tls_bytes b = {0};
    tls_put(&b, &c->tx_status, 1);
    pg_frame(c, 'Z', &b);
    tls_free(&b);
}

static void pg_command_complete(struct conn *c, const char *tag) {
    struct tls_bytes b = {0};
    put_cstr(&b, tag);
    pg_frame(c, 'C', &b);
    tls_free(&b);
}

static void pg_error(struct conn *c, const char *sqlstate, const char *msg) {
    struct tls_bytes b = {0};
    const char s_field = 'S', c_field = 'C', m_field = 'M', end = 0;
    tls_put(&b, &s_field, 1);
    put_cstr(&b, "ERROR");
    tls_put(&b, &c_field, 1);
    put_cstr(&b, sqlstate);
    tls_put(&b, &m_field, 1);
    put_cstr(&b, msg);
    tls_put(&b, &end, 1);
    pg_frame(c, 'E', &b);
    tls_free(&b);
}

static void pg_one_row(struct conn *c, int ncols, const char *const *names, const char *const *vals) {
    struct tls_bytes desc = {0}, row = {0};
    put_be16(&desc, (uint16_t)ncols);
    put_be16(&row, (uint16_t)ncols);
    for (int i = 0; i < ncols; i++) {
        put_cstr(&desc, names[i]);
        put_be32(&desc, 0);    /* table OID */
        put_be16(&desc, 0);    /* attr num */
        put_be32(&desc, 25);   /* TEXT OID */
        put_be16(&desc, 0xffff);
        put_be32(&desc, 0xffffffffu);
        put_be16(&desc, 0);    /* text format */

        size_t vlen = strlen(vals[i]);
        put_be32(&row, (uint32_t)vlen);
        tls_put(&row, vals[i], vlen);
    }
    pg_frame(c, 'T', &desc);
    pg_frame(c, 'D', &row);
    tls_free(&desc);
    tls_free(&row);
}

/* Inspects the first TLS ClientHello record to verify ALPN (extension 16) is NOT offered. */
static int check_client_hello_no_alpn(struct conn *c) {
    struct tls_bytes *in = &c->server.in;
    if (in->length < TLS_RECORD_HEADER) return 1;
    size_t rec_len = (size_t)tls_number(in->data + 3, 2);
    if (in->length < TLS_RECORD_HEADER + rec_len) return 1;
    c->alpn_checked = 1;
    if (in->data[0] != TLS_HANDSHAKE || rec_len < 4) return 1;
    const unsigned char *msg = in->data + TLS_RECORD_HEADER;
    if (msg[0] != 1) return 1;
    const unsigned char *body = msg + 4;
    size_t len = rec_len - 4;
    if (len < 35) return 1;
    size_t at = 34;
    size_t sid_len = body[at];
    at += 1 + sid_len;
    if (at + 2 > len) return 1;
    size_t suites = (size_t)tls_number(body + at, 2);
    at += 2 + suites;
    if (at + 1 > len) return 1;
    size_t comps = body[at];
    at += 1 + comps;
    if (at + 2 > len) return 1;
    size_t ext_total = (size_t)tls_number(body + at, 2);
    at += 2;
    size_t ext_end = at + ext_total;
    if (ext_end > len) ext_end = len;
    while (at + 4 <= ext_end) {
        size_t kind = (size_t)tls_number(body + at, 2);
        size_t size = (size_t)tls_number(body + at + 2, 2);
        if (at + 4 + size > ext_end) break;
        if (kind == 16) {
            fprintf(stderr, "pg_pool_peer: client offered forbidden ALPN extension on Postgres TLS\n");
            forbidden_alpn = 1;
            return 0;
        }
        at += 4 + size;
    }
    return 1;
}

static void rotate_tls_server_keys(struct conn *c) {
    /* Valid RFC 8446 NewSessionTicket: lifetime(4) age_add(4) nonce(1+1) ticket(2+4) ext(2) = 18B body. */
    static const unsigned char TICKET[] = {
        4, 0, 0, 18,
        0, 0, 1, 0,
        1, 2, 3, 4,
        1, 0x2a,
        0, 4, 't', 'i', 'c', 'k',
        0, 0
    };
    /* Valid RFC 8446 KeyUpdate: update_not_requested (0). */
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

static int execute_pending(struct conn *c) {
    const char *sql = c->pending_sql;
    if (strcmp(sql, "DROP_NOW") == 0) return 0;

    if (c->tx_status == 'E' &&
        strcmp(sql, "ROLLBACK") != 0 &&
        strcmp(sql, "COMMIT") != 0 &&
        strncmp(sql, "ROLLBACK TO SAVEPOINT ", 22) != 0) {
        pg_error(c, "25P02", "current transaction is aborted");
        pg_ready(c);
        return 1;
    }

    if (strcmp(sql, "SELECT 1") == 0) {
        if (arm_ping_drop > 0) {
            arm_ping_drop--;
            return 0;
        }
        keepalive_count++;
        const char *names[1] = {"one"};
        const char *vals[1] = {"1"};
        pg_one_row(c, 1, names, vals);
        pg_command_complete(c, "SELECT 1");
        pg_ready(c);
    } else if (strcmp(sql, "SELECT conn_id") == 0) {
        char id_buf[32];
        snprintf(id_buf, sizeof id_buf, "%d", c->id);
        const char *names[1] = {"id"};
        const char *vals[1] = {id_buf};
        pg_one_row(c, 1, names, vals);
        pg_command_complete(c, "SELECT 1");
        pg_ready(c);
    } else if (strcmp(sql, "SELECT echo $1") == 0) {
        const char *names[1] = {"val"};
        const char *vals[1] = {c->pending_param};
        pg_one_row(c, 1, names, vals);
        pg_command_complete(c, "SELECT 1");
        pg_ready(c);
    } else if (strcmp(sql, "SELECT stats") == 0) {
        char b0[32], b1[32], b2[32], b3[32], b4[32];
        snprintf(b0, sizeof b0, "%d", committed_work);
        snprintf(b1, sizeof b1, "%d", explicit_rollbacks);
        snprintf(b2, sizeof b2, "%d", unclean_tx_closes);
        snprintf(b3, sizeof b3, "%d", keepalive_count);
        snprintf(b4, sizeof b4, "%d", ports[c->port].connections);
        const char *names[6] = {"committed", "rollbacks", "unclean", "keepalives", "conns", "sni"};
        const char *vals[6] = {b0, b1, b2, b3, b4, c->server.server_name[0] ? c->server.server_name : "none"};
        pg_one_row(c, 6, names, vals);
        pg_command_complete(c, "SELECT 1");
        pg_ready(c);
    } else if (strcmp(sql, "BEGIN") == 0) {
        c->tx_status = 'T';
        c->staged = 0;
        c->sp_count = 0;
        pg_command_complete(c, "BEGIN");
        pg_ready(c);
    } else if (strcmp(sql, "COMMIT") == 0) {
        if (c->tx_status == 'T') {
            committed_work += c->staged;
            c->staged = 0;
            c->sp_count = 0;
            c->tx_status = 'I';
            pg_command_complete(c, "COMMIT");
        } else if (c->tx_status == 'E') {
            explicit_rollbacks++;
            c->staged = 0;
            c->sp_count = 0;
            c->tx_status = 'I';
            pg_command_complete(c, "ROLLBACK");
        } else {
            pg_command_complete(c, "COMMIT");
        }
        pg_ready(c);
    } else if (strcmp(sql, "ROLLBACK") == 0) {
        if (c->tx_status != 'I') explicit_rollbacks++;
        c->staged = 0;
        c->sp_count = 0;
        c->tx_status = 'I';
        pg_command_complete(c, "ROLLBACK");
        pg_ready(c);
    } else if (strncmp(sql, "SAVEPOINT ", 10) == 0) {
        const char *name = sql + 10;
        if (c->sp_count < MAX_SP) {
            snprintf(c->sp_names[c->sp_count], sizeof c->sp_names[0], "%.31s", name);
            c->sp_staged[c->sp_count] = c->staged;
            c->sp_count++;
        }
        pg_command_complete(c, "SAVEPOINT");
        pg_ready(c);
    } else if (strncmp(sql, "ROLLBACK TO SAVEPOINT ", 22) == 0) {
        const char *name = sql + 22;
        int found = -1;
        for (int i = c->sp_count - 1; i >= 0; i--) {
            if (strcmp(c->sp_names[i], name) == 0) {
                found = i;
                break;
            }
        }
        if (found >= 0) {
            c->staged = c->sp_staged[found];
            c->sp_count = found + 1;
            c->tx_status = 'T';
            pg_command_complete(c, "ROLLBACK");
        } else {
            pg_error(c, "3B001", "savepoint does not exist");
        }
        pg_ready(c);
    } else if (strncmp(sql, "RELEASE SAVEPOINT ", 18) == 0) {
        const char *name = sql + 18;
        int found = -1;
        for (int i = c->sp_count - 1; i >= 0; i--) {
            if (strcmp(c->sp_names[i], name) == 0) {
                found = i;
                break;
            }
        }
        if (found >= 0) {
            c->sp_count = found;
            pg_command_complete(c, "RELEASE");
        } else {
            pg_error(c, "3B001", "savepoint does not exist");
        }
        pg_ready(c);
    } else if (strcmp(sql, "INSERT work") == 0) {
        if (c->tx_status == 'T') c->staged++;
        else committed_work++;
        pg_command_complete(c, "INSERT 0 1");
        pg_ready(c);
    } else if (strcmp(sql, "FAIL_SQL") == 0) {
        if (c->tx_status == 'T') c->tx_status = 'E';
        pg_error(c, "23505", "duplicate key value");
        pg_ready(c);
    } else if (strcmp(sql, "ARM_PING_DROP") == 0) {
        arm_ping_drop = 1;
        pg_command_complete(c, "OK");
        pg_ready(c);
    } else if (strcmp(sql, "TLS_ROTATE") == 0) {
        if (c->port == TLS) rotate_tls_server_keys(c);
        pg_command_complete(c, "ROTATED");
        pg_ready(c);
    } else if (strcmp(sql, "SLOW_OK") == 0) {
        c->slow_until_ms = now_ms() + 1000;
    } else {
        pg_error(c, "42601", "unknown test statement");
        pg_ready(c);
    }
    return 1;
}

static int process_pg(struct conn *c) {
    struct tls_bytes *req = &c->server.request;
    for (;;) {
        if (!c->logged_in) {
            if (req->length < 8) return 1;
            uint32_t pkt_len = read_be32(req->data);
            if (pkt_len < 8 || pkt_len > 4096) return 0;
            if (req->length < pkt_len) return 1;
            uint32_t code = read_be32(req->data + 4);
            if (code != 196608u) return 0;
            /* Parse key/value pairs for user. */
            char user[64] = "";
            size_t at = 8;
            while (at < pkt_len && req->data[at] != 0) {
                const char *k = (const char *)(req->data + at);
                size_t klen = strnlen(k, pkt_len - at);
                at += klen + 1;
                if (at >= pkt_len) break;
                const char *v = (const char *)(req->data + at);
                size_t vlen = strnlen(v, pkt_len - at);
                at += vlen + 1;
                if (strcmp(k, "user") == 0) snprintf(user, sizeof user, "%.*s", (int)vlen, v);
            }
            tls_drop(req, pkt_len);
            if (strcmp(user, "baduser") == 0) {
                pg_error(c, "28P01", "password authentication failed");
                c->closing = 1;
                return 1;
            }
            c->logged_in = 1;
            c->tx_status = 'I';
            pg_auth_ok(c);
            pg_param_status(c, "client_encoding", "UTF8");
            pg_ready(c);
            continue;
        }
        if (req->length < 5) return 1;
        char kind = (char)req->data[0];
        uint32_t msg_len = read_be32(req->data + 1);
        if (msg_len < 4 || msg_len > 65536) return 0;
        if (req->length < 1 + msg_len) return 1;
        const unsigned char *body = req->data + 5;
        size_t blen = msg_len - 4;

        if (kind == 'P') {
            /* Parse: stmt_name\0 query\0 int16 ntypes ... */
            size_t name_len = strnlen((const char *)body, blen);
            if (name_len + 1 < blen) {
                const char *q = (const char *)(body + name_len + 1);
                size_t qlen = strnlen(q, blen - name_len - 1);
                snprintf(c->pending_sql, sizeof c->pending_sql, "%.*s", (int)qlen, q);
            }
            c->pending_param[0] = '\0';
        } else if (kind == 'B') {
            /* Bind: portal\0 stmt\0 int16 nfmt fmt... int16 nparams [int32 len bytes]... */
            size_t at = 0;
            at += strnlen((const char *)body + at, blen - at) + 1;
            if (at < blen) at += strnlen((const char *)body + at, blen - at) + 1;
            if (at + 2 <= blen) {
                uint16_t nfmt = read_be16(body + at);
                at += 2 + (size_t)nfmt * 2;
            }
            if (at + 2 <= blen) {
                uint16_t nparams = read_be16(body + at);
                at += 2;
                if (nparams >= 1 && at + 4 <= blen) {
                    int32_t plen = (int32_t)read_be32(body + at);
                    at += 4;
                    if (plen >= 0 && at + (size_t)plen <= blen) {
                        snprintf(c->pending_param, sizeof c->pending_param, "%.*s", (int)plen, (const char *)(body + at));
                    }
                }
            }
        } else if (kind == 'S') {
            tls_drop(req, 1 + msg_len);
            if (!execute_pending(c)) return 0;
            continue;
        } else if (kind == 'X') {
            tls_drop(req, 1 + msg_len);
            if (c->port == TLS && c->ssl_upgraded && c->server.finished) {
                tls_server_record(&c->server, TLS_ALERT, "\1\0", 2);
            }
            c->closing = 1;
            return 1;
        }
        tls_drop(req, 1 + msg_len);
    }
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
        c->tx_status = 'I';
        c->server.last_alert = -1;
        if (p == TLS) tls_server_show(&c->server, &CERT);
        conns[slot] = c;
    }
}

static void drop_conn(int slot) {
    struct conn *c = conns[slot];
    if (c->tx_status != 'I') unclean_tx_closes++;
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
        return process_pg(c);
    }
    if (!c->ssl_upgraded) {
        tls_put(&c->server.in, buf, (size_t)n);
        if (c->server.in.length < 8) return 1;
        uint32_t len = read_be32(c->server.in.data);
        uint32_t code = read_be32(c->server.in.data + 4);
        if (len != 8u || code != 80877103u) return 0;
        tls_drop(&c->server.in, 8);
        if (c->port == TLS_REFUSE) {
            const char refuse = 'N';
            tls_put(&c->server.out, &refuse, 1);
            c->closing = 1;
            return 1;
        }
        const char accept_byte = 'S';
        tls_put(&c->server.out, &accept_byte, 1);
        c->ssl_upgraded = 1;
        if (c->server.in.length == 0) return 1;
    } else {
        tls_put(&c->server.in, buf, (size_t)n);
    }

    if (!c->alpn_checked && !check_client_hello_no_alpn(c)) return 0;
    tls_server_run(&c->server);
    if (c->server.last_alert == 0) return 0;
    if (!c->server.finished) return 1;
    return process_pg(c);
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
    char p0[16], p1[16], p2[16];
    listen_port(PLAIN);
    listen_port(TLS);
    listen_port(TLS_REFUSE);
    snprintf(p0, sizeof p0, "%d", ports[PLAIN].number);
    snprintf(p1, sizeof p1, "%d", ports[TLS].number);
    snprintf(p2, sizeof p2, "%d", ports[TLS_REFUSE].number);
    char **child_argv = calloc((size_t)argc + 4, sizeof *child_argv);
    if (!child_argv) fail("calloc");
    memcpy(child_argv, argv + 1, (size_t)(argc - 1) * sizeof *child_argv);
    child_argv[argc - 1] = p0;
    child_argv[argc] = p1;
    child_argv[argc + 1] = p2;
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
            if (conns[s]->slow_until_ms > 0 && now_ms() >= conns[s]->slow_until_ms) {
                conns[s]->slow_until_ms = 0;
                pg_command_complete(conns[s], "SLOW");
                pg_ready(conns[s]);
            }
            if (((fds[PORTS + i].revents & (POLLIN | POLLHUP | POLLERR)) && !take(conns[s])) || !give(conns[s])) drop_conn(s);
        }
        for (int p = 0; p < PORTS; p++)
            if (fds[p].revents) accept_all(p);
        if (!exited) {
            pid_t done = waitpid(child, &status, WNOHANG);
            if (done < 0 && errno != EINTR) fail("waitpid");
            exited = (done == child);
        }
    }
    if (forbidden_alpn) return PEER_FAILED;
    if (WIFSIGNALED(status)) return PEER_FAILED;
    return WEXITSTATUS(status);
}
