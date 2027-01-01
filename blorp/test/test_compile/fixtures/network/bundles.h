/* Put before the https e2e program's C (test/test_compile/https.brp) where Blorp judges servers. Whatever list of roots the
 * machine has, the program finds these: the six letters of the environment's BUNDLES say what is at each place that it looks
 * in, in order, and without them the tests' root is at the first. The date is slow to come after a connection to the "slow"
 * server, so that its judging ends after its deadline. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../../../test_common/test_codegen/test_runtime/fixtures/tls_certificates.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

static const char *const PLACES[] = {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
    "/etc/ssl/ca-bundle.pem", "/etc/pki/tls/cacert.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/ssl/cert.pem"};
enum { PLACES_COUNT = sizeof PLACES / sizeof *PLACES };
static const char *bundles = "g-----";

/* More than any memory has, and no more than a file may say that it holds. */
enum { HUGE_SHIFT = 46 };

/* Between how long a fetch of the slow server waits and how late it may end (fixtures/network/https.brp). */
enum { SLOW_DATE_MILLISECONDS = 500 };
/* Where the slow server's port is, when the program's first argument is "cases". */
enum { SLOW_ARGUMENT = 8 };
static int slow_port = -1;
static atomic_int reaches_the_slow_server;

/* The tests' root, as a bundle has it. */
static struct tls_bytes root;
static void put_text(struct tls_bytes *to, const char *text) { tls_put(to, text, strlen(text)); }
__attribute__((constructor)) static void prepare_the_bundles(int argc, char **argv) {
    static const char DIGITS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const struct tls_certificate ROOT = {
        "test root", "test root", TLS_AUTHORITY_KEY, TLS_AUTHORITY_KEY, NULL, 0, 1, {0}, -100, 100};
    struct tls_bytes der = {0};
    tls_put_certificate(&der, &ROOT);
    put_text(&root, "-----BEGIN CERTIFICATE-----\n");
    for (size_t at = 0; at < der.length; at += 3) {
        const size_t left = der.length - at;
        uint32_t three = 0;
        for (size_t byte = 0; byte < 3; byte++) three = three << 8 | (byte < left ? der.data[at + byte] : 0);
        for (size_t digit = 0; digit < 4; digit++) tls_put(&root, digit <= left ? &DIGITS[three >> (18 - 6 * digit) & 63] : "=", 1);
        if (at % 48 == 45 || left <= 3) put_text(&root, "\n");
    }
    put_text(&root, "-----END CERTIFICATE-----\n");
    tls_free(&der);

    const char *const given = getenv("BUNDLES");
    if (given != NULL) bundles = given;
    tls_require(strlen(bundles) == PLACES_COUNT);
    if (argc > SLOW_ARGUMENT && strcmp(argv[1], "cases") == 0) slow_port = atoi(argv[SLOW_ARGUMENT]);
}
/* A file of its own for each reader, with the root's text after `mark`, or with nothing. */
static int file_of_root(const char *mark) {
    const int file = memfd_create("bundle", MFD_CLOEXEC);
    tls_require(file >= 0);
    if (mark != NULL) {
        tls_require(write(file, mark, strlen(mark)) == (ssize_t)strlen(mark));
        tls_require(write(file, root.data, root.length) == (ssize_t)root.length);
        tls_require(lseek(file, 0, SEEK_SET) == 0);
    }
    return file;
}
static int bundled_open(const char *path, int flags, ...) {
    for (int place = 0; place < PLACES_COUNT; place++) {
        if (strcmp(path, PLACES[place]) != 0) continue;
        switch (bundles[place]) {
        case 'g': return file_of_root("");
        case '#': return file_of_root("#"); /* its owner has commented the root out */
        case 'e': return file_of_root(NULL);
        case 'h': {
            const int file = file_of_root("");
            tls_require(ftruncate(file, (off_t)1 << HUGE_SHIFT) == 0);
            return file;
        }
        case 'd': return open("/", flags);
        case 'p': { /* a pipe that nothing writes to */
            int ends[2];
            tls_require(pipe(ends) == 0 && close(ends[1]) == 0);
            return ends[0];
        }
        case 'x': errno = EACCES; return -1;
        case '-': errno = ENOENT; return -1;
        default: tls_require(!"a letter that BUNDLES has");
        }
    }
    va_list rest;
    va_start(rest, flags);
    const mode_t mode = flags & O_CREAT ? (mode_t)va_arg(rest, unsigned) : 0;
    va_end(rest);
    return open(path, flags, mode);
}
static int noted_connect(int socket, const struct sockaddr *address, socklen_t length) {
    const struct sockaddr_in *const v4 = (const struct sockaddr_in *)(const void *)address;
    atomic_store(&reaches_the_slow_server, address->sa_family == AF_INET && ntohs(v4->sin_port) == slow_port);
    return connect(socket, address, length);
}
/* The runtime reads the date from CLOCK_REALTIME; its other clock, which times a deadline, is never slow. */
static int slow_clock_gettime(clockid_t clock, struct timespec *when) {
    if (clock == CLOCK_REALTIME && atomic_load(&reaches_the_slow_server)) usleep(SLOW_DATE_MILLISECONDS * 1000);
    return clock_gettime(clock, when);
}

/* A machine's own list of hosts has "localhost" and no "localhost.", and this test may run with no network to ask.
 * reported_lookups.h takes its place. */
__attribute__((unused)) static int dotless_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **found) {
    return getaddrinfo(strcmp(node, "localhost.") == 0 ? "localhost" : node, service, hints, found);
}

/* The pool's helpers retire soon, so that a descriptor still open is one that was left. */
#define BLORP_HELPER_IDLE_MILLISECONDS 300
#define open bundled_open
#define connect noted_connect
#define clock_gettime slow_clock_gettime
#define getaddrinfo dotless_getaddrinfo
