/* Put before the https e2e program's C (test/test_compile/https.brp) on macOS, it lets the test's own root judge, which is in no
 * keychain and which no trust setting knows: the judging that the program makes is the one it always makes, with one root
 * more. It also slows the judging of the certificate named "slow", and prints, when the process ends, how many judgings there
 * were and how many of their threads have not ended. A fetch that gives up may do so before its judging starts, and on a busy
 * machine some do, so the count leaves out the certificates that such fetches meet, "slow" and "abandoned" (tls_peer.c): of the
 * slow ones it tells only whether there were any. */
#define _DARWIN_C_SOURCE
#include "../../../test_common/test_codegen/test_runtime/fixtures/tls_certificates.h"
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <unistd.h>

/* Longer than a fetch of the slow server waits, so each is left during its judging, by enough for a busy machine that stalls
 * the program: a fetch cancelled after its judging has ended may send its request, since a send is never cancelled. */
enum { SLOW_JUDGING_MILLISECONDS = 6000, THREADS_END_MILLISECONDS = 10000 };

static atomic_int counted_judgings, slow_judgings, judging_threads_started, judging_threads_ended;
static _Thread_local int judges;

/* The test's root, made once, by the first judging. */
static CFArrayRef roots;
static pthread_once_t root_made = PTHREAD_ONCE_INIT;
static void make_the_root(void) {
    static const struct tls_certificate ROOT = {
        "test root", "test root", TLS_AUTHORITY_KEY, TLS_AUTHORITY_KEY, NULL, 0, 1, {0}, -100, 100};
    struct tls_bytes root = {0};
    tls_put_certificate(&root, &ROOT);
    CFDataRef data = CFDataCreate(NULL, root.data, (CFIndex)root.length);
    const void *certificate = SecCertificateCreateWithData(NULL, data);
    roots = CFArrayCreate(NULL, &certificate, 1, &kCFTypeArrayCallBacks);
    CFRelease(certificate);
    CFRelease(data);
    tls_free(&root);
}

static bool trusting_evaluate(SecTrustRef trust, CFErrorRef *error) {
    tls_require(pthread_once(&root_made, make_the_root) == 0);
    if (!judges) judges = 1, atomic_fetch_add(&judging_threads_started, 1);
    tls_require(SecTrustSetAnchorCertificates(trust, roots) == errSecSuccess);
    CFArrayRef chain = SecTrustCopyCertificateChain(trust);
    CFStringRef subject = SecCertificateCopySubjectSummary((SecCertificateRef)(uintptr_t)CFArrayGetValueAtIndex(chain, 0));
    if (CFEqual(subject, CFSTR("slow"))) {
        atomic_fetch_add(&slow_judgings, 1);
        usleep(SLOW_JUDGING_MILLISECONDS * 1000);
    } else if (!CFEqual(subject, CFSTR("abandoned"))) {
        atomic_fetch_add(&counted_judgings, 1);
    }
    CFRelease(subject);
    CFRelease(chain);
    return SecTrustEvaluateWithError(trust, error);
}

/* Every thread runs inside this, and one that judged a server is counted as it ends. */
struct thread_start {
    void *(*body)(void *);
    void *argument;
};
static void *trusting_thread(void *given) {
    const struct thread_start start = *(struct thread_start *)given;
    free(given);
    void *const result = start.body(start.argument);
    if (judges) atomic_fetch_add(&judging_threads_ended, 1);
    return result;
}
static int trusting_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*body)(void *), void *argument) {
    struct thread_start *const start = malloc(sizeof *start);
    tls_require(start != NULL);
    *start = (struct thread_start){body, argument};
    const int failed = pthread_create(thread, attributes, trusting_thread, start);
    if (failed) free(start);
    return failed;
}

/* The program closes its standard output before it ends, so the line at the end has a descriptor of its own. */
static int report_output;
__attribute__((constructor)) static void keep_the_output(void) { report_output = dup(STDOUT_FILENO); }
__attribute__((destructor)) static void report_what_is_left(void) {
    for (int waited = 0; waited < THREADS_END_MILLISECONDS; waited += 10) {
        if (atomic_load(&judging_threads_ended) == atomic_load(&judging_threads_started)) break;
        usleep(10000);
    }
    char line[200];
    const int slow = atomic_load(&slow_judgings);
    const int length = snprintf(line, sizeof line, "judgings: %d, and %s slow; %d of their threads left\n",
        atomic_load(&counted_judgings), slow > 0 ? "some" : "none",
        atomic_load(&judging_threads_started) - atomic_load(&judging_threads_ended));
    tls_require(write(report_output, line, (size_t)length) == length);
}

/* The pool's helpers retire soon, so that a descriptor still open is one that was left. */
#define BLORP_HELPER_IDLE_MILLISECONDS 300
#define SecTrustEvaluateWithError trusting_evaluate
#define pthread_create trusting_pthread_create
