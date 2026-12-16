/* Put before the https e2e program's C (test/test_compile/https.brp) on a system where https is unavailable. Every lookup
 * says that it was made, on standard error, and fails, so a fetch that prints nothing there has looked nothing up. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <netdb.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int reported_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **found) {
    static const char TOLD[] = "a name was looked up\n";
    (void)node, (void)service, (void)hints, (void)found;
    return write(STDERR_FILENO, TOLD, strlen(TOLD)) == (ssize_t)strlen(TOLD) ? EAI_FAIL : EAI_SYSTEM;
}
#define getaddrinfo reported_getaddrinfo
