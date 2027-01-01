/* Native probe of what a TLS client asks of macOS (TLS_PLAN.md): randomness, and a judge of the server. It is built with
 * the unmodified production fragment, which the suite writes as tls_runtime.c with probe_bytes as the Bytes type.
 *
 * The test's root is in no keychain, and no trust setting changes. The probe renames SecTrustEvaluateWithError to add the
 * root to the one judging at hand and then makes the real call, so names, dates and chains are truly judged. The calls that
 * a judging makes are renamed too, to fail on request and to count what is made and freed.
 *
 * Each case is the first argument, and a case that passes returns 0 and prints nothing. The suite's -DJUDGINGS=N is how
 * many judgings the case that counts what they leave makes, its -DRACE_ROUNDS=N the rounds of the race, and its
 * -DTIMING_SLACK_MILLISECONDS=N how late a judging may leave its deadline or cancel. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#if !defined(JUDGINGS) || !defined(RACE_ROUNDS) || !defined(TIMING_SLACK_MILLISECONDS)
#error "build with -DJUDGINGS=N, -DRACE_ROUNDS=N and -DTIMING_SLACK_MILLISECONDS=N"
#endif

#define require(condition)                                                                    \
    do {                                                                                      \
        if (!(condition)) {                                                                   \
            fprintf(stderr, "tls_test: line %d: %s does not hold\n", __LINE__, #condition);  \
            exit(1);                                                                          \
        }                                                                                     \
    } while (0)

struct named_case {
    const char *name;
    void (*run)(void);
};
enum { CASE_ALARM_SECONDS = 240 };

static void randomness_is_given(void);
static void random_bytes_is_bounded_and_releases_on_error(void);
static void certificates_load_trust_reports_platform(void);
static long long live_allocations(void);

static atomic_int fail_getentropy_on_call;
static atomic_int getentropy_calls;
static int probe_getentropy(void *buffer, size_t length) {
    const int target = atomic_load(&fail_getentropy_on_call);
    const int call = atomic_fetch_add(&getentropy_calls, 1) + 1;
    if (target > 0 && call == target) {
        errno = EIO;
        return -1;
    }
    return getentropy(buffer, length);
}

#ifndef __APPLE__

enum cert_load_mode {
    CERT_LOAD_PASSTHROUGH = 0,
    CERT_LOAD_VALID = 1,
    CERT_LOAD_MISSING = 2,
    CERT_LOAD_NEGATIVE_SIZE = 3,
    CERT_LOAD_OVERSIZE = 4,
    CERT_LOAD_FIFO = 5,
    CERT_LOAD_READ_FAIL = 6
};
static enum cert_load_mode linux_cert_mode = CERT_LOAD_PASSTHROUGH;
static int linux_cert_open_calls = 0;
static size_t linux_cert_read_offset = 0;
static const int LINUX_CERT_FAKE_FD = 999001;
static const char LINUX_CERT_PAYLOAD[] = "FAKE-CA-PEM";

static int probe_linux_open(const char *path, int flags) {
    if (linux_cert_mode == CERT_LOAD_PASSTHROUGH) return open(path, flags);
    linux_cert_open_calls++;
    if (linux_cert_mode == CERT_LOAD_MISSING) {
        errno = ENOENT;
        return -1;
    }
    if (linux_cert_mode == CERT_LOAD_VALID && linux_cert_open_calls == 1) {
        errno = ENOENT;
        return -1;
    }
    linux_cert_read_offset = 0;
    return LINUX_CERT_FAKE_FD;
}
static int probe_linux_fstat(int fd, struct stat *st) {
    if (fd != LINUX_CERT_FAKE_FD) return fstat(fd, st);
    memset(st, 0, sizeof *st);
    switch (linux_cert_mode) {
    case CERT_LOAD_VALID:
    case CERT_LOAD_READ_FAIL:
        st->st_mode = S_IFREG | 0644;
        st->st_size = (off_t)(sizeof LINUX_CERT_PAYLOAD - 1);
        return 0;
    case CERT_LOAD_NEGATIVE_SIZE:
        st->st_mode = S_IFREG | 0644;
        st->st_size = -1;
        return 0;
    case CERT_LOAD_OVERSIZE:
        st->st_mode = S_IFREG | 0644;
        st->st_size = 8388609;
        return 0;
    case CERT_LOAD_FIFO:
        st->st_mode = S_IFIFO | 0644;
        st->st_size = 10;
        return 0;
    default:
        errno = EBADF;
        return -1;
    }
}
static ssize_t probe_linux_read(int fd, void *buf, size_t count) {
    if (fd != LINUX_CERT_FAKE_FD) return read(fd, buf, count);
    if (linux_cert_mode == CERT_LOAD_READ_FAIL) {
        errno = EIO;
        return -1;
    }
    const size_t total = sizeof LINUX_CERT_PAYLOAD - 1;
    if (linux_cert_read_offset >= total) return 0;
    size_t chunk = total - linux_cert_read_offset;
    if (chunk > 5) chunk = 5;
    if (chunk > count) chunk = count;
    memcpy(buf, LINUX_CERT_PAYLOAD + linux_cert_read_offset, chunk);
    linux_cert_read_offset += chunk;
    return (ssize_t)chunk;
}
static int probe_linux_close(int fd) {
    if (fd == LINUX_CERT_FAKE_FD) return 0;
    return close(fd);
}

#define getentropy probe_getentropy
#define open probe_linux_open
#define fstat probe_linux_fstat
#define read probe_linux_read
#define close probe_linux_close
#include "tls_runtime.c"
#undef close
#undef read
#undef fstat
#undef open
#undef getentropy

/* Where the system judges no server, load_trust does not return USE_SYSTEM_JUDGE. */
static void the_system_does_not_judge(void) {
    /* The judging uses these two, and here there is none. A program has the lookup and the sockets, which use them too. */
    (void)blorp_thread_start;
    (void)blorp_wait_readable;
    probe_bytes bytes = NULL;
    int64_t error = 0;
    const uint8_t ok = blorp_certificates_load_trust(&bytes, &error);
    if (ok == BLORP_FS_SUCCEEDED) {
        blorp_list_drop_0_b(bytes);
    } else {
        require(error == BLORP_CERT_NO_ROOTS);
    }
}
static const struct named_case CASES[] = {
    {"the_system_does_not_judge", the_system_does_not_judge},
    {"randomness_is_given", randomness_is_given},
    {"random_bytes_is_bounded_and_releases_on_error", random_bytes_is_bounded_and_releases_on_error},
    {"certificates_load_trust_reports_platform", certificates_load_trust_reports_platform}};
static void wait_for_threads(void) {}
static void everything_given_back(void) { require(live_allocations() == 0); }

#else

#include "tls_certificates.h"
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <mach/mach.h>
#include <malloc/malloc.h>

static const int64_t MILLISECOND = 1000000;
static const int64_t SECOND = 1000000000;
enum { MAX_DESCRIPTOR = 1024, DESCRIPTOR_LIMIT = 4096, WAIT_SECONDS = 20 };
/* The system's own worker threads, which come and go with its checks. A judging's thread is counted exactly, by its
 * place. */
enum { SYSTEM_THREADS = 8 };

static void pause_for(long milliseconds) {
    const struct timespec pause = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}

/* ---- what a judging asks of the system, which a case may change ------------------------------------------------------ */

/* The test's root, which judges every certificate in place of the machine's own. */
static CFArrayRef roots;
static const struct tls_certificate ROOT = {
    "test root", "test root", TLS_AUTHORITY_KEY, TLS_AUTHORITY_KEY, NULL, 0, 1, {0}, -100, 100};

/* Every Security and CoreFoundation object that the runtime was given, and every one that it released. */
static atomic_int objects_made, objects_released;
static void *made(const void *object) {
    if (object != NULL) atomic_fetch_add(&objects_made, 1);
    return (void *)(uintptr_t)object;
}

/* Which of a judging's calls fails, counted from 0; none when it is negative. */
static atomic_int failing_call = -1, calls;
static int call_fails(void) { return atomic_fetch_add(&calls, 1) == atomic_load(&failing_call); }

/* How the next judgings go. */
enum judgement {
    JUDGE_BY_TEST_ROOT,
    JUDGE_BY_MACHINE, /* with no root added: what a program meets */
    JUDGE_AS_SCRIPTED /* refused with `scripted_reason`, or with no reason when it is 0 */
};
static enum judgement judgement;
static long scripted_reason;
/* A judging that stalls waits for a token, which a case gives one at a time. */
static atomic_int stalls, tokens, stalled;
static atomic_int race_delay_microseconds;
static bool probe_evaluate(SecTrustRef trust, CFErrorRef *error) {
    Boolean may_fetch = true;
    require(SecTrustGetNetworkFetchAllowed(trust, &may_fetch) == errSecSuccess && !may_fetch);
    if (atomic_load(&stalls)) {
        atomic_fetch_add(&stalled, 1);
        for (int left = atomic_load(&tokens);; left = atomic_load(&tokens)) {
            if (left > 0 && atomic_compare_exchange_weak(&tokens, &left, left - 1)) break;
            pause_for(2);
        }
    }
    const int delay = atomic_load(&race_delay_microseconds);
    if (delay > 0) {
        const struct timespec pause = {0, delay * 1000L};
        nanosleep(&pause, NULL);
    }
    if (judgement == JUDGE_AS_SCRIPTED) {
        if (scripted_reason != 0) *error = made(CFErrorCreate(NULL, kCFErrorDomainOSStatus, scripted_reason, NULL));
        return false;
    }
    if (judgement == JUDGE_BY_TEST_ROOT) require(SecTrustSetAnchorCertificates(trust, roots) == errSecSuccess);
    const bool trusted = SecTrustEvaluateWithError(trust, error);
    (void)made(*error);
    return trusted;
}
static OSStatus probe_create_trust(CFTypeRef certificates, CFTypeRef policy, SecTrustRef *trust) {
    if (call_fails()) return errSecParam;
    const OSStatus status = SecTrustCreateWithCertificates(certificates, policy, trust);
    (void)made(*trust);
    return status;
}

static atomic_int fail_pipe, fail_thread, fail_calloc;
/* The system cannot watch the judging's pipe. */
static int fail_wait;
static int probe_select(int count, fd_set *readable, fd_set *writable, fd_set *failed, struct timeval *timeout) {
    if (!fail_wait) return select(count, readable, writable, failed, timeout);
    errno = EBADF;
    return -1;
}
static int probe_pipe(int ends[2]) {
    if (!atomic_load(&fail_pipe)) return pipe(ends);
    errno = EMFILE;
    return -1;
}
static int probe_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument) {
    return atomic_load(&fail_thread) ? EAGAIN : pthread_create(thread, attributes, routine, argument);
}
/* Every record that calloc gave and that is not freed yet: a judging's is too small for the memory's growth to show. */
enum { RECORD_PLACES = 1024 };
static _Atomic(void *) records[RECORD_PLACES];
static int swap_record(void *from, void *to) {
    for (int place = 0; place < RECORD_PLACES; place++) {
        void *expected = from;
        if (atomic_compare_exchange_strong(&records[place], &expected, to)) return 1;
    }
    return 0;
}
static int live_records(void) {
    int count = 0;
    for (int place = 0; place < RECORD_PLACES; place++) count += atomic_load(&records[place]) != NULL;
    return count;
}
static void *probe_calloc(size_t count, size_t size) {
    void *const record = atomic_load(&fail_calloc) ? NULL : calloc(count, size);
    if (record != NULL) require(swap_record(NULL, record));
    return record;
}
static void probe_free(void *memory) {
    if (memory != NULL) (void)swap_record(memory, NULL);
    free(memory);
}
/* A judging's thread holds still for a moment after it closes its pipe, as dns_test.c's do: one that closed before it left
 * the record is then caught, since the waiter it woke reads a record that still has two holders. */
static pthread_t case_thread;
static int probe_close(int descriptor) {
    const int result = close(descriptor);
    if (!pthread_equal(pthread_self(), case_thread)) pause_for(1);
    return result;
}

#define CFStringCreateWithBytes(...) (call_fails() ? NULL : made(CFStringCreateWithBytes(__VA_ARGS__)))
#define CFDataCreate(...) (call_fails() ? NULL : made(CFDataCreate(__VA_ARGS__)))
#define CFArrayCreate(...) made(CFArrayCreate(__VA_ARGS__))
#define CFArrayCreateMutable(...) made(CFArrayCreateMutable(__VA_ARGS__))
#define SecCertificateCreateWithData(...) (call_fails() ? NULL : made(SecCertificateCreateWithData(__VA_ARGS__)))
#define SecPolicyCreateSSL(...) (call_fails() ? NULL : made(SecPolicyCreateSSL(__VA_ARGS__)))
#define SecTrustCreateWithCertificates probe_create_trust
#define SecTrustSetNetworkFetchAllowed(...) (call_fails() ? errSecParam : SecTrustSetNetworkFetchAllowed(__VA_ARGS__))
#define SecTrustEvaluateWithError probe_evaluate
#define SecCertificateCopyValues(...) (call_fails() ? NULL : made(SecCertificateCopyValues(__VA_ARGS__)))
#define SecTrustCopyKey(...) (call_fails() ? NULL : made(SecTrustCopyKey(__VA_ARGS__)))
#define SecKeyCopyAttributes(...) (call_fails() ? NULL : made(SecKeyCopyAttributes(__VA_ARGS__)))
#define CFRelease(object) (atomic_fetch_add(&objects_released, 1), CFRelease(object))
#define select probe_select
#define pipe probe_pipe
#define pthread_create probe_pthread_create
#define calloc probe_calloc
#define free probe_free
#define close probe_close
#define getentropy probe_getentropy

#include "tls_runtime.c"

#undef getentropy
#undef close
#undef free
#undef calloc
#undef pthread_create
#undef pipe
#undef select
#undef CFRelease
#undef SecKeyCopyAttributes
#undef SecTrustCopyKey
#undef SecCertificateCopyValues
#undef SecTrustEvaluateWithError
#undef SecTrustSetNetworkFetchAllowed
#undef SecTrustCreateWithCertificates
#undef SecPolicyCreateSSL
#undef SecCertificateCreateWithData
#undef CFArrayCreateMutable
#undef CFArrayCreate
#undef CFDataCreate
#undef CFStringCreateWithBytes

/* ---- helpers ------------------------------------------------------------------------------------------------------ */

/* A sanitizer has an allocator of its own, so only an ordinary build's bytes are counted. */
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
enum { COUNTS_BYTES = 0 };
#else
enum { COUNTS_BYTES = 1 };
#endif
static int open_descriptors(void) {
    int count = 0;
    for (int descriptor = 0; descriptor < MAX_DESCRIPTOR; descriptor++) count += fcntl(descriptor, F_GETFD) >= 0;
    return count;
}
static int thread_count(void) {
    thread_act_array_t threads;
    mach_msg_type_number_t count;
    require(task_threads(mach_task_self(), &threads, &count) == KERN_SUCCESS);
    for (mach_msg_type_number_t index = 0; index < count; index++) mach_port_deallocate(mach_task_self(), threads[index]);
    vm_deallocate(mach_task_self(), (vm_address_t)threads, count * sizeof *threads);
    return (int)count;
}
/* What malloc has given out and not got back, for the runtime and for every library in the process. The process's memory as
 * the system counts it is no measure: it goes up and down by hundreds of KiB with the pages that malloc keeps. */
static int64_t bytes_in_use(void) {
    malloc_statistics_t statistics;
    malloc_zone_statistics(NULL, &statistics);
    return (int64_t)statistics.size_in_use;
}
/* Waits for `condition`, which is a comparison of an atomic, for a bounded time. */
#define eventually(condition)                                              \
    do {                                                                   \
        const int64_t give_up = blorp_clock_now() + WAIT_SECONDS * SECOND; \
        while (!(condition) && blorp_clock_now() < give_up) pause_for(1);  \
        require(condition);                                                \
    } while (0)
static int threads_at_start;
static int descriptors_at_start;
static int records_at_start;
static void wait_for_threads(void) { eventually(thread_count() <= threads_at_start); }
/* Every judging's thread has gone, and no object, descriptor, place or allocation of any judging is left. */
static void everything_given_back(void) {
    eventually(atomic_load(&blorp_cert_judging_now) == 0);
    eventually(atomic_load(&objects_made) == atomic_load(&objects_released));
    eventually(open_descriptors() == descriptors_at_start);
    eventually(live_records() == records_at_start);
    wait_for_threads();
    require(live_allocations() == 0);
}

static probe_bytes bytes_of(const void *data, size_t length) {
    const probe_bytes bytes = blorp_memory_allocate(sizeof *bytes + length);
    require(bytes != NULL);
    atomic_init(&bytes->references, 1);
    bytes->length = (int64_t)length;
    bytes->capacity = length;
    if (length > 0) memcpy(bytes->values, data, length);
    return bytes;
}

/* ---- claims -------------------------------------------------------------------------------------------------------- */

/* The schemes of RFC 8446, section 4.2.3. */
enum {
    RSA_PKCS1_SHA256 = 0x0401,
    P256_SHA256 = 0x0403,
    P384_SHA384 = 0x0503,
    RSA_PSS_SHA256 = 0x0804,
    RSA_PSS_SHA384 = 0x0805,
    RSA_PSS_SHA512 = 0x0806,
    ED25519 = 0x0807
};
static const char CONTENT[] = "what the server signs";

static const struct tls_certificate GOOD = {"good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0,
    {"good.test", "*.wild.test", "127.0.0.1", "2606:4700::1111"}, -1, 90};

/* What a server claims: its chain as the runtime reads it, and the signature over CONTENT. */
struct claim {
    const char *host;
    size_t host_length;
    struct tls_bytes chain, signature, content;
    int64_t scheme;
};
static void show(struct claim *claim, const struct tls_certificate *certificate) {
    const size_t mark = claim->chain.length;
    tls_put_certificate(&claim->chain, certificate);
    tls_put_length(&claim->chain, mark, 3);
}
/* A claim that shows nothing yet, signed by the server's P-256 key. */
static struct claim signed_claim(const char *host) {
    struct claim claim = {.host = host, .host_length = strlen(host), .scheme = P256_SHA256};
    tls_put(&claim.content, CONTENT, sizeof CONTENT);
    tls_put_signature(&claim.signature, TLS_SERVER_KEY, CONTENT, sizeof CONTENT);
    return claim;
}
static struct claim claim_of(const char *host, const struct tls_certificate *certificate) {
    struct claim claim = signed_claim(host);
    show(&claim, certificate);
    return claim;
}
/* The public half of `key`, with its kind (RFC 3279, section 2.3, and RFC 5480, section 2.1). */
static struct tls_bytes public_key_of(SecKeyRef key) {
    static const unsigned char P256[] = {0x06, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 0x06, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7};
    static const unsigned char P384[] = {0x06, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 0x06, 5, 0x2b, 0x81, 4, 0, 34};
    static const unsigned char RSA[] = {0x06, 9, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 1, 0x05, 0};
    struct tls_bytes info = {0};
    SecKeyRef public = SecKeyCopyPublicKey(key);
    CFDataRef data = SecKeyCopyExternalRepresentation(public, NULL);
    CFDictionaryRef attributes = SecKeyCopyAttributes(public);
    require(data != NULL && attributes != NULL);
    if (CFEqual(CFDictionaryGetValue(attributes, kSecAttrKeyType), kSecAttrKeyTypeRSA)) tls_put(&info, RSA, sizeof RSA);
    else if (CFDataGetLength(data) == TLS_POINT_BYTES) tls_put(&info, P256, sizeof P256);
    else tls_put(&info, P384, sizeof P384);
    der_wrap(&info, 0, DER_SEQUENCE);
    const size_t bits = info.length;
    tls_put_number(&info, 0, 1); /* no unused bits */
    tls_put(&info, CFDataGetBytePtr(data), (size_t)CFDataGetLength(data));
    der_wrap(&info, bits, DER_BITS);
    der_wrap(&info, 0, DER_SEQUENCE);
    CFRelease(attributes);
    CFRelease(data);
    CFRelease(public);
    return info;
}
/* As a server with another key claims, signed by `algorithm` and said to be by `scheme`. */
static struct claim claim_by(SecKeyRef key, SecKeyAlgorithm algorithm, int64_t scheme) {
    struct tls_bytes public_key = public_key_of(key);
    struct tls_certificate certificate = GOOD;
    certificate.other_key = &public_key;
    struct claim claim = claim_of("good.test", &certificate);
    tls_free(&public_key);
    claim.signature.length = 0;
    CFDataRef content = CFDataCreate(NULL, (const UInt8 *)CONTENT, sizeof CONTENT);
    CFDataRef signature = SecKeyCreateSignature(key, algorithm, content, NULL);
    require(signature != NULL);
    tls_put(&claim.signature, CFDataGetBytePtr(signature), (size_t)CFDataGetLength(signature));
    CFRelease(signature);
    CFRelease(content);
    claim.scheme = scheme;
    return claim;
}
static void claim_free(struct claim *claim) {
    tls_free(&claim->chain);
    tls_free(&claim->signature);
    tls_free(&claim->content);
}
/* 0, or the code that the judging gave. */
static int64_t judge(const struct claim *claim, int64_t nanoseconds, int cancel) {
    struct blorp_string *const host = blorp_string_from_bytes(claim->host, (int64_t)claim->host_length);
    const probe_bytes chain = bytes_of(claim->chain.data, claim->chain.length);
    const probe_bytes signature = bytes_of(claim->signature.data, claim->signature.length);
    const probe_bytes content = bytes_of(claim->content.data, claim->content.length);
    int64_t error = 0;
    const uint8_t status = blorp_certificates_verify_server_body(host, chain, claim->scheme, signature, content, nanoseconds, &error, cancel);
    blorp_string_release(host);
    /* Freed at once: an abandoned judging's thread must hold copies. */
    blorp_list_drop_0_b(chain);
    blorp_list_drop_0_b(signature);
    blorp_list_drop_0_b(content);
    require((status == BLORP_FS_SUCCEEDED) == (error == 0));
    return error;
}
/* Judges a claim and frees it. */
static int64_t verdict(struct claim claim) {
    const int64_t code = judge(&claim, 10 * SECOND, -1);
    claim_free(&claim);
    return code;
}
/* A key of its own for this run, which no keychain holds. */
static SecKeyRef random_key(CFStringRef type, int bits) {
    CFNumberRef size = CFNumberCreate(NULL, kCFNumberIntType, &bits);
    const void *const names[] = {kSecAttrKeyType, kSecAttrKeySizeInBits};
    const void *const values[] = {type, size};
    CFDictionaryRef attributes = CFDictionaryCreate(NULL, (const void **)(uintptr_t)names, (const void **)(uintptr_t)values, 2,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    SecKeyRef key = SecKeyCreateRandomKey(attributes, NULL);
    require(key != NULL);
    CFRelease(attributes);
    CFRelease(size);
    return key;
}

/* ---- the cases: who is believed -------------------------------------------------------------------------------------- */

static void a_good_claim_is_accepted(void) {
    static const char *const HOSTS[] = {
        "good.test", "GOOD.test", "good.test.", "a.wild.test", "127.0.0.1", "2606:4700::1111", "2606:4700:0:0::1111"};
    for (size_t index = 0; index < sizeof HOSTS / sizeof HOSTS[0]; index++)
        require(verdict(claim_of(HOSTS[index], &GOOD)) == 0);
    /* An authority between, sent after the server's certificate and an unrelated one. */
    static const struct tls_certificate BETWEEN = {
        "an authority", "test root", TLS_AUTHORITY_KEY, TLS_AUTHORITY_KEY, NULL, 0, 1, {0}, -50, 50};
    static const struct tls_certificate BELOW = {
        "good.test", "an authority", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"good.test"}, -1, 40};
    struct claim claim = claim_of("good.test", &BELOW);
    show(&claim, &GOOD);
    show(&claim, &BETWEEN);
    require(verdict(claim) == 0);
    /* RFC 8446, section 4.4.2.2, speaks of a key usage only when there is one. */
    struct tls_certificate unsaid = GOOD;
    unsaid.usage = TLS_NO_USAGE;
    require(verdict(claim_of("good.test", &unsaid)) == 0);
    everything_given_back();
}
/* Each certificate that is not the host's own, current and from a trusted root is refused with its own code. */
static void each_refused_certificate(void) {
    static const struct tls_certificate OTHER = {
        "other.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"other.test"}, -1, 90};
    static const struct tls_certificate EXPIRED = {
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"good.test"}, -90, -1};
    static const struct tls_certificate EARLY = {
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"good.test"}, 2, 90};
    static const struct tls_certificate COMMON_NAME_ONLY = {
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {0}, -1, 90};
    static const struct tls_certificate ORPHAN = {
        "good.test", "an issuer the server leaves out", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"good.test"}, -1, 90};
    static const struct tls_certificate SELF_SIGNED = {
        "good.test", "good.test", TLS_SERVER_KEY, TLS_SERVER_KEY, NULL, 0, 0, {"good.test"}, -1, 90};
    static const struct tls_certificate FORGED = { /* names the root, and is not signed by it */
        "good.test", "test root", TLS_SERVER_KEY, TLS_SERVER_KEY, NULL, 0, 0, {"good.test"}, -1, 90};
    static const struct tls_certificate ENCIPHERS = { /* its key may not sign */
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, TLS_ENCIPHERS, 0, {"good.test"}, -1, 90};
    static const struct tls_certificate DOES_NOTHING = {
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, TLS_EMPTY_USAGE, 0, {"good.test"}, -1, 90};
    static const struct tls_certificate NOT_ASCII = {
        "good.test", "test root", TLS_SERVER_KEY, TLS_AUTHORITY_KEY, NULL, 0, 0, {"b\xc3\xbc.test"}, -1, 90};
#define HOST(text) text, sizeof text - 1
    static const struct {
        const char *host;
        size_t length;
        const struct tls_certificate *certificate;
        enum judgement judgement;
        int64_t code;
    } REFUSED[] = {
        {HOST("evil.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test"), &OTHER, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("a.b.wild.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("wild.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test.."), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("127.0.0.2"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("127.0.0.1"), &OTHER, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("2606:4700::1112"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test"), &COMMON_NAME_ONLY, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test"), &EXPIRED, JUDGE_BY_TEST_ROOT, BLORP_CERT_EXPIRED},
        {HOST("good.test"), &EARLY, JUDGE_BY_TEST_ROOT, BLORP_CERT_EXPIRED},
        {HOST("good.test"), &ORPHAN, JUDGE_BY_TEST_ROOT, BLORP_CERT_UNTRUSTED},
        {HOST("good.test"), &SELF_SIGNED, JUDGE_BY_TEST_ROOT, BLORP_CERT_UNTRUSTED},
        {HOST("good.test"), &FORGED, JUDGE_BY_TEST_ROOT, BLORP_CERT_UNTRUSTED},
        {HOST("good.test"), &GOOD, JUDGE_BY_MACHINE, BLORP_CERT_UNTRUSTED},
        {HOST("good.test"), &ENCIPHERS, JUDGE_BY_TEST_ROOT, BLORP_CERT_UNUSABLE},
        {HOST("good.test"), &DOES_NOTHING, JUDGE_BY_TEST_ROOT, BLORP_CERT_UNUSABLE},
        /* A name with a NUL would be judged as the text before it, and one that is no name at all would not be judged. */
        {HOST("good.test\0.evil.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test\0"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("\0good.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("127.0.0.1\0.evil.test"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("b\xc3\xbc.test"), &NOT_ASCII, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("good.test\xff"), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST(""), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
        {HOST("."), &GOOD, JUDGE_BY_TEST_ROOT, BLORP_CERT_WRONG_NAME},
    };
    for (size_t index = 0; index < sizeof REFUSED / sizeof REFUSED[0]; index++) {
        judgement = REFUSED[index].judgement;
        struct claim claim = claim_of("", REFUSED[index].certificate);
        claim.host = REFUSED[index].host;
        claim.host_length = REFUSED[index].length;
        const int64_t code = verdict(claim);
        if (code != REFUSED[index].code) fprintf(stderr, "refusal %zu: code %lld\n", index, (long long)code);
        require(code == REFUSED[index].code);
    }
    everything_given_back();
}
/* A chain of which any part cannot be read is refused whole, though the server's own certificate may be good. */
static void each_unreadable_chain(void) {
    require(verdict(signed_claim("good.test")) == BLORP_CERT_UNUSABLE);
    static const struct {
        const char *bytes;
        size_t length;
    } REST[] = {{"\0", 1}, {"\0\0", 2}, {"\0\0\0", 3}, {"\0\0\1", 3}, {"\0\0\1\x30", 4}, {"\xff\xff\xff\x30", 4}};
    for (size_t index = 0; index < sizeof REST / sizeof REST[0]; index++) {
        struct claim claim = claim_of("good.test", &GOOD);
        tls_put(&claim.chain, REST[index].bytes, REST[index].length);
        require(verdict(claim) == BLORP_CERT_UNUSABLE);
    }
    /* The certificate cut short, with a length that fits what is left. */
    struct claim claim = claim_of("good.test", &GOOD);
    claim.chain.length -= 1;
    const size_t left = claim.chain.length - 3;
    claim.chain.data[1] = (unsigned char)(left >> 8);
    claim.chain.data[2] = (unsigned char)left;
    require(verdict(claim) == BLORP_CERT_UNUSABLE);
    everything_given_back();
}
/* Each reason Security gives has its code, one it has no kind for is its own number, and a refusal with no reason at all
 * is still a refusal. */
static void each_reason_has_its_code(void) {
    static const struct {
        long reason;
        int64_t code;
    } REASONS[] = {{errSecCertificateExpired, BLORP_CERT_EXPIRED}, {errSecCertificateNotValidYet, BLORP_CERT_EXPIRED},
        {errSecHostNameMismatch, BLORP_CERT_WRONG_NAME}, {errSecCertificateRevoked, BLORP_CERT_REVOKED},
        {errSecNotTrusted, BLORP_CERT_UNTRUSTED}, {errSecCreateChainFailed, BLORP_CERT_UNTRUSTED},
        {errSecInvalidExtendedKeyUsage, errSecInvalidExtendedKeyUsage}, {0, errSecInternalError}, {1, errSecInternalError}};
    judgement = JUDGE_AS_SCRIPTED;
    for (size_t index = 0; index < sizeof REASONS / sizeof REASONS[0]; index++) {
        scripted_reason = REASONS[index].reason;
        require(verdict(claim_of("good.test", &GOOD)) == REASONS[index].code);
    }
    everything_given_back();
}
/* A judging whose own calls fail, so that it would judge by no name or by another's rules, refuses. */
static void each_call_is_tested(void) {
    static const int64_t CODES[] = {
        BLORP_CERT_WRONG_NAME, /* the host */
        BLORP_CERT_OUT_OF_RESOURCES, BLORP_CERT_OUT_OF_RESOURCES, BLORP_CERT_OUT_OF_RESOURCES, /* the chain, signature, content */
        BLORP_CERT_UNUSABLE, BLORP_CERT_UNUSABLE, /* a certificate's bytes, and the certificate */
        BLORP_CERT_UNUSABLE, BLORP_CERT_UNUSABLE, BLORP_CERT_UNUSABLE, /* the policy, the trust, and no fetching */
        BLORP_CERT_UNUSABLE, /* the key's usage */
        BLORP_CERT_UNPROVEN, BLORP_CERT_UNPROVEN /* the key, and its kind */
    };
    enum { CALLS = sizeof CODES / sizeof CODES[0] };
    for (int call = 0; call < CALLS; call++) {
        atomic_store(&failing_call, call);
        atomic_store(&calls, 0);
        const int64_t code = verdict(claim_of("good.test", &GOOD));
        if (code != CODES[call]) fprintf(stderr, "call %d: code %lld\n", call, (long long)code);
        require(code == CODES[call]);
        everything_given_back();
    }
    atomic_store(&failing_call, -1);
    atomic_store(&calls, 0);
    require(verdict(claim_of("good.test", &GOOD)) == 0);
    require(atomic_load(&calls) == CALLS);
    everything_given_back();
}
/* A signature counts only by the certificate's own key, over the same content, and with the kind of key and the curve that
 * its scheme names. Security alone would take a P-256 key's signature with SHA-384. */
static void each_signature(void) {
    SecKeyRef p256 = random_key(kSecAttrKeyTypeECSECPrimeRandom, 256), p384 = random_key(kSecAttrKeyTypeECSECPrimeRandom, 384);
    SecKeyRef rsa = random_key(kSecAttrKeyTypeRSA, 2048);
    const struct {
        SecKeyRef key;
        SecKeyAlgorithm algorithm;
        int64_t scheme; /* the one that is true of both, or 0 for none that TLS has */
    } SIGNED[] = {
        {p256, kSecKeyAlgorithmECDSASignatureMessageX962SHA256, P256_SHA256},
        {p256, kSecKeyAlgorithmECDSASignatureMessageX962SHA384, 0},
        {p384, kSecKeyAlgorithmECDSASignatureMessageX962SHA384, P384_SHA384},
        {p384, kSecKeyAlgorithmECDSASignatureMessageX962SHA256, 0},
        {rsa, kSecKeyAlgorithmRSASignatureMessagePSSSHA256, RSA_PSS_SHA256},
        {rsa, kSecKeyAlgorithmRSASignatureMessagePSSSHA384, RSA_PSS_SHA384},
        {rsa, kSecKeyAlgorithmRSASignatureMessagePSSSHA512, RSA_PSS_SHA512},
        {rsa, kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256, 0},
    };
    static const int64_t SCHEMES[] = {
        P256_SHA256, P384_SHA384, RSA_PSS_SHA256, RSA_PSS_SHA384, RSA_PSS_SHA512, RSA_PKCS1_SHA256, ED25519, 0, -1};
    for (size_t index = 0; index < sizeof SIGNED / sizeof SIGNED[0]; index++) {
        for (size_t scheme = 0; scheme < sizeof SCHEMES / sizeof SCHEMES[0]; scheme++) {
            const int is_true = SIGNED[index].scheme != 0 && SCHEMES[scheme] == SIGNED[index].scheme;
            const int64_t code = verdict(claim_by(SIGNED[index].key, SIGNED[index].algorithm, SCHEMES[scheme]));
            if (code != (is_true ? 0 : BLORP_CERT_UNPROVEN))
                fprintf(stderr, "signature %zu said to be %llx: code %lld\n", index, (long long)SCHEMES[scheme], (long long)code);
            require(code == (is_true ? 0 : BLORP_CERT_UNPROVEN));
        }
        if (SIGNED[index].scheme == 0) continue;
        enum { CUT, LENGTHENED, EMPTIED, FIRST_BYTE, LAST_BYTE, CONTENT_CHANGED, CONTENT_CUT, WAYS };
        for (int way = 0; way < WAYS; way++) {
            struct claim claim = claim_by(SIGNED[index].key, SIGNED[index].algorithm, SIGNED[index].scheme);
            struct tls_bytes *const signature = &claim.signature;
            if (way == CUT) signature->length--;
            if (way == LENGTHENED) tls_put(signature, "\0", 1);
            if (way == EMPTIED) signature->length = 0;
            if (way == FIRST_BYTE) signature->data[0] ^= 1;
            if (way == LAST_BYTE) signature->data[signature->length - 1] ^= 1;
            if (way == CONTENT_CHANGED) claim.content.data[3] ^= 1;
            if (way == CONTENT_CUT) claim.content.length--;
            require(verdict(claim) == BLORP_CERT_UNPROVEN);
        }
    }
    /* Another holder of a good certificate's copy, who lacks its key. */
    struct claim claim = claim_of("good.test", &GOOD);
    claim.signature.length = 0;
    tls_put_signature(&claim.signature, TLS_AUTHORITY_KEY, CONTENT, sizeof CONTENT);
    require(verdict(claim) == BLORP_CERT_UNPROVEN);
    CFRelease(rsa);
    CFRelease(p384);
    CFRelease(p256);
    everything_given_back();
}
/* ---- the cases: the judging's thread and its waiter ------------------------------------------------------------------ */

/* A trust service that never answers ends its judging at the deadline, not before it and within the slack after it. The
 * thread then gives back its place, its descriptor and its copies. */
static void a_judging_leaves_at_its_deadline(void) {
    atomic_store(&stalls, 1);
    struct claim claim = claim_of("good.test", &GOOD);
    const int64_t timeout = 100 * MILLISECOND;
    const int64_t began = blorp_clock_now();
    require(judge(&claim, timeout, -1) == BLORP_CERT_TIMED_OUT);
    const int64_t took = blorp_clock_now() - began;
    require(took >= timeout && took <= timeout + TIMING_SLACK_MILLISECONDS * MILLISECOND);
    claim_free(&claim);
    require(atomic_load(&blorp_cert_judging_now) == 1);
    atomic_fetch_add(&tokens, 1);
    everything_given_back();
    /* A deadline that has passed accepts nothing: the waiter looks once and leaves. The readable wait takes an answer that
     * is already there when it looks, so the judging stays stalled: one that could answer would pass whenever the waiter
     * is slow to look. */
    for (int64_t late = -SECOND; late <= 0; late += SECOND) {
        claim = claim_of("good.test", &GOOD);
        require(judge(&claim, late, -1) == BLORP_CERT_TIMED_OUT);
        claim_free(&claim);
        atomic_fetch_add(&tokens, 1);
        everything_given_back();
    }
}
struct delayed_write {
    int descriptor;
    atomic_llong written_at;
};
static void *write_after_delay(void *argument) {
    struct delayed_write *const write_ = argument;
    pause_for(100);
    atomic_store(&write_->written_at, blorp_clock_now());
    require(write(write_->descriptor, "", 1) == 1);
    return NULL;
}
/* A cancel ends a judging within the slack, and one that has already come wins over a judging that would pass. */
static void a_judging_leaves_at_a_cancel(void) {
    int cancel[2];
    require(pipe(cancel) == 0);
    atomic_store(&stalls, 1);
    struct claim claim = claim_of("good.test", &GOOD);
    struct delayed_write canceller = {cancel[1], 0};
    pthread_t thread;
    require(pthread_create(&thread, NULL, write_after_delay, &canceller) == 0);
    require(judge(&claim, 20 * SECOND, cancel[0]) == BLORP_CERT_CANCELLED);
    const int64_t took = blorp_clock_now() - atomic_load(&canceller.written_at);
    require(took >= 0 && took <= TIMING_SLACK_MILLISECONDS * MILLISECOND);
    require(pthread_join(thread, NULL) == 0);
    atomic_fetch_add(&tokens, 1);
    eventually(atomic_load(&blorp_cert_judging_now) == 0);
    atomic_store(&stalls, 0);
    require(judge(&claim, 20 * SECOND, cancel[0]) == BLORP_CERT_CANCELLED);
    claim_free(&claim);
    require(close(cancel[0]) == 0 && close(cancel[1]) == 0);
    everything_given_back();
}
/* 256 judgings at once, abandoned ones included: the 257th is OutOfResources and asks nothing, and a place is given back
 * as soon as one abandoned judging ends. */
static void judgings_are_limited(void) {
    struct rlimit limit;
    require(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur < DESCRIPTOR_LIMIT) {
        limit.rlim_cur = limit.rlim_max < DESCRIPTOR_LIMIT ? limit.rlim_max : DESCRIPTOR_LIMIT;
        require(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    atomic_store(&stalls, 1);
    struct claim claim = claim_of("good.test", &GOOD);
    for (int index = 0; index < BLORP_CERT_VERIFY_MOST; index++)
        require(judge(&claim, MILLISECOND, -1) == BLORP_CERT_TIMED_OUT);
    eventually(atomic_load(&stalled) == BLORP_CERT_VERIFY_MOST);
    const int held = open_descriptors();
    require(judge(&claim, SECOND, -1) == BLORP_CERT_OUT_OF_RESOURCES);
    require(open_descriptors() == held && atomic_load(&blorp_cert_judging_now) == BLORP_CERT_VERIFY_MOST);
    require(atomic_load(&stalled) == BLORP_CERT_VERIFY_MOST);
    atomic_fetch_add(&tokens, 1);
    eventually(atomic_load(&blorp_cert_judging_now) == BLORP_CERT_VERIFY_MOST - 1);
    atomic_store(&stalls, 0);
    require(judge(&claim, 10 * SECOND, -1) == 0);
    claim_free(&claim);
    atomic_fetch_add(&tokens, BLORP_CERT_VERIFY_MOST - 1);
    everything_given_back();
}
/* A judging that cannot start accepts nothing and leaves nothing. */
static void failed_starts_undo_themselves(void) {
    atomic_int *const failures[] = {&fail_pipe, &fail_calloc, &fail_thread};
    for (size_t index = 0; index < sizeof failures / sizeof failures[0]; index++) {
        struct claim claim = claim_of("good.test", &GOOD);
        atomic_store(failures[index], 1);
        require(judge(&claim, SECOND, -1) == BLORP_CERT_OUT_OF_RESOURCES);
        atomic_store(failures[index], 0);
        claim_free(&claim);
        everything_given_back();
    }
}
/* A judging whose wait fails has no answer, though its certificate may well be good: that accepts nothing, and its thread
 * gives back its place when it ends. */
static void a_judging_whose_wait_fails(void) {
    for (int stalled_too = 0; stalled_too < 2; stalled_too++) {
        struct claim claim = claim_of("good.test", &GOOD);
        atomic_store(&stalls, stalled_too);
        fail_wait = 1;
        require(judge(&claim, 10 * SECOND, -1) == BLORP_CERT_OUT_OF_RESOURCES);
        fail_wait = 0;
        claim_free(&claim);
        if (stalled_too) atomic_fetch_add(&tokens, 1);
        everything_given_back();
    }
}
/* Judgings that answer as their waiters give up: whichever leaves the record last frees it. ThreadSanitizer's run of this
 * case is the proof that the answer is published by the thread's leaving the record, not by its close. Each round waits
 * for a place: when the trust service is slow, the judgings it gave up on can hold all BLORP_CERT_VERIFY_MOST of them,
 * and the next would be OutOfResources. */
static void waiters_and_judgings_race(void) {
    struct claim good = claim_of("good.test", &GOOD), evil = claim_of("evil.test", &GOOD);
    for (int round = 0; round < RACE_ROUNDS; round++) {
        eventually(atomic_load(&blorp_cert_judging_now) < BLORP_CERT_VERIFY_MOST);
        atomic_store(&race_delay_microseconds, round % 5 * 400);
        const int is_evil = round % 3 == 0;
        const int64_t code = judge(is_evil ? &evil : &good, round * 7 % 11 * MILLISECOND / 2, -1);
        require(code == BLORP_CERT_TIMED_OUT || code == (is_evil ? BLORP_CERT_WRONG_NAME : 0));
    }
    claim_free(&good);
    claim_free(&evil);
    everything_given_back();
}
/* One judging of a kind: a third pass, a third are refused, and a third are left before they end. A left one is stalled
 * until its waiter has gone. A delay would not do: a waiter slow to look finds the answer already there, and takes it. */
static void one_judging(int index) {
    struct claim claim = claim_of(index % 3 == 1 ? "evil.test" : "good.test", &GOOD);
    const int is_left = index % 3 == 2;
    atomic_store(&stalls, is_left);
    const int64_t code = judge(&claim, is_left ? MILLISECOND / 10 : 10 * SECOND, -1);
    require(code == (is_left ? BLORP_CERT_TIMED_OUT : index % 3 == 1 ? BLORP_CERT_WRONG_NAME : 0));
    claim_free(&claim);
    /* Its thread has read `stalls` by the time it gives back its place. */
    if (is_left) {
        atomic_fetch_add(&tokens, 1);
        eventually(atomic_load(&blorp_cert_judging_now) == 0);
    }
}
/* The counts find any one object. The bytes in use find what a library keeps: the first judgings are not measured, since
 * the system's own caches fill in them. On macOS, SecTrustEvaluateWithError queues five dispatch continuations per judging
 * and each libdispatch worker thread caches up to 1,024 of them (64 KiB); 500 warmups fill the usual two workers (~410
 * judgings), and a second window of PLATEAU_MULTIPLIER * JUDGINGS distinguishes another worker's bounded cache from linear
 * growth. */
static void judgings_leave_nothing(void) {
    enum { FIRST = 500, MOST_BYTES_EACH = 64, PLATEAU_MULTIPLIER = 2 };
    const int first = COUNTS_BYTES ? FIRST : 0;
    for (int index = 0; index < first; index++) one_judging(index);
    everything_given_back();
    const int64_t before = bytes_in_use();
    for (int index = 0; index < JUDGINGS; index++) one_judging(index);
    everything_given_back();
    int measured = JUDGINGS;
    const int64_t after = bytes_in_use();
    int64_t grown = after - before;
    if (COUNTS_BYTES && grown > (int64_t)measured * MOST_BYTES_EACH) {
        measured = PLATEAU_MULTIPLIER * JUDGINGS;
        for (int index = 0; index < measured; index++) one_judging(index);
        everything_given_back();
        grown = bytes_in_use() - after;
    }
    const int bounded = !COUNTS_BYTES || grown <= (int64_t)measured * MOST_BYTES_EACH;
    if (!bounded) fprintf(stderr, "%d judgings left %lld bytes\n", measured, (long long)grown);
    require(bounded);
}

static void certificates_verify_server_accepts_and_refuses(void) {
    struct claim good = claim_of("good.test", &GOOD);
    struct blorp_string *const host = blorp_string_from_bytes(good.host, (int64_t)good.host_length);
    probe_bytes const chain = bytes_of(good.chain.data, good.chain.length);
    probe_bytes const signature = bytes_of(good.signature.data, good.signature.length);
    probe_bytes const content = bytes_of(good.content.data, good.content.length);
    int64_t error = 0;
    judgement = JUDGE_BY_TEST_ROOT;
    require(
        blorp_certificates_verify_server_body(host, chain, good.scheme, signature, content, 5 * SECOND, &error, -1)
        == BLORP_FS_SUCCEEDED
    );
    struct blorp_string *const wrong = blorp_string_from_bytes("other.test", 10);
    error = 0;
    require(
        blorp_certificates_verify_server_body(wrong, chain, good.scheme, signature, content, 5 * SECOND, &error, -1)
        == BLORP_FS_FAILED
        && error == BLORP_CERT_WRONG_NAME
    );
    blorp_string_release(wrong);
    blorp_list_drop_0_b(content);
    blorp_list_drop_0_b(signature);
    blorp_list_drop_0_b(chain);
    blorp_string_release(host);
    claim_free(&good);
    eventually(atomic_load(&blorp_cert_judging_now) == 0);
    everything_given_back();
}

static const struct named_case CASES[] = {
    {"a_good_claim_is_accepted", a_good_claim_is_accepted},
    {"each_refused_certificate", each_refused_certificate},
    {"each_unreadable_chain", each_unreadable_chain},
    {"each_reason_has_its_code", each_reason_has_its_code},
    {"each_call_is_tested", each_call_is_tested},
    {"each_signature", each_signature},
    {"randomness_is_given", randomness_is_given},
    {"random_bytes_is_bounded_and_releases_on_error", random_bytes_is_bounded_and_releases_on_error},
    {"certificates_load_trust_reports_platform", certificates_load_trust_reports_platform},
    {"certificates_verify_server_accepts_and_refuses", certificates_verify_server_accepts_and_refuses},
    {"a_judging_leaves_at_its_deadline", a_judging_leaves_at_its_deadline},
    {"a_judging_leaves_at_a_cancel", a_judging_leaves_at_a_cancel},
    {"judgings_are_limited", judgings_are_limited},
    {"failed_starts_undo_themselves", failed_starts_undo_themselves},
    {"a_judging_whose_wait_fails", a_judging_whose_wait_fails},
    {"waiters_and_judgings_race", waiters_and_judgings_race},
    {"judgings_leave_nothing", judgings_leave_nothing},
};
static void prepare(void) {
    struct tls_bytes root = {0};
    tls_put_certificate(&root, &ROOT);
    CFDataRef data = CFDataCreate(NULL, root.data, (CFIndex)root.length);
    const void *const certificate = SecCertificateCreateWithData(NULL, data);
    require(certificate != NULL);
    roots = CFArrayCreate(NULL, (const void **)(uintptr_t)&certificate, 1, &kCFTypeArrayCallBacks);
    CFRelease(certificate);
    CFRelease(data);
    tls_free(&root);
}

#endif

/* Blorp's own live allocations, which a build with memory diagnostics counts. */
static long long live_allocations(void) {
    long long live = 0;
#if BLORP_MEMORY_DIAGNOSTICS
    for (const struct blorp_memory_thread *thread = blorp_memory_threads; thread != NULL; thread = thread->next)
        live += (long long)thread->allocations - (long long)thread->releases;
#endif
    return live;
}

static void randomness_is_given(void) {
    enum { MOST = 256, TIMES = 100 };
    static unsigned char seen[TIMES][32];
    for (int time_ = 0; time_ < TIMES; time_++) {
        probe_bytes bytes = NULL;
        int64_t error = 0;
        require(blorp_system_random_bytes(32, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == 32);
        memcpy(seen[time_], bytes->values, 32);
        blorp_list_drop_0_b(bytes);
        for (int before = 0; before < time_; before++) require(memcmp(seen[before], seen[time_], 32) != 0);
    }
    probe_bytes bytes = NULL;
    int64_t error = 0;
    require(blorp_system_random_bytes(MOST, &bytes, &error) == BLORP_FS_SUCCEEDED && bytes->length == MOST);
    size_t zeros = 0;
    for (int index = 0; index < MOST; index++) zeros += bytes->values[index] == 0;
    require(zeros < MOST / 8);
    blorp_list_drop_0_b(bytes);
    everything_given_back();
}

static void random_bytes_is_bounded_and_releases_on_error(void) {
    const int64_t sizes[] = {-5, 0, 1, 32, 256, 257, 513};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        probe_bytes bytes = NULL;
        int64_t error = 0;
        const int64_t expected = sizes[i] < 0 ? 0 : sizes[i];
        require(blorp_system_random_bytes(sizes[i], &bytes, &error) == BLORP_FS_SUCCEEDED);
        require(bytes != NULL && bytes->length == expected);
        if (expected >= 256) {
            size_t zeros = 0;
            for (int64_t j = 0; j < expected; j++) zeros += bytes->values[j] == 0;
            require(zeros < (size_t)expected / 8);
        }
        blorp_list_drop_0_b(bytes);
    }
    /* Fail on chunk 1. */
    atomic_store(&getentropy_calls, 0);
    atomic_store(&fail_getentropy_on_call, 1);
    probe_bytes failed = NULL;
    int64_t err = 0;
    require(blorp_system_random_bytes(300, &failed, &err) == BLORP_FS_FAILED);
    require(failed == NULL && err == blorp_fs_errno_code_within(EIO, 0));
    /* Fail on chunk 2 after a partial 256-byte fill, verifying clean release. */
    atomic_store(&getentropy_calls, 0);
    atomic_store(&fail_getentropy_on_call, 2);
    failed = NULL;
    err = 0;
    require(blorp_system_random_bytes(300, &failed, &err) == BLORP_FS_FAILED);
    require(failed == NULL && err == blorp_fs_errno_code_within(EIO, 0));
    atomic_store(&fail_getentropy_on_call, 0);
    everything_given_back();
}

static void certificates_load_trust_reports_platform(void) {
    probe_bytes bytes = NULL;
    int64_t error = 0;
#ifdef __APPLE__
    const uint8_t ok = blorp_certificates_load_trust(&bytes, &error);
    require(ok == BLORP_FS_FAILED && bytes == NULL && error == BLORP_CERT_USE_SYSTEM_JUDGE);
#else
    linux_cert_mode = CERT_LOAD_VALID;
    linux_cert_open_calls = 0;
    require(blorp_certificates_load_trust(&bytes, &error) == BLORP_FS_SUCCEEDED);
    require(bytes != NULL && bytes->length == (int64_t)(sizeof LINUX_CERT_PAYLOAD - 1));
    require(memcmp(bytes->values, LINUX_CERT_PAYLOAD, sizeof LINUX_CERT_PAYLOAD - 1) == 0);
    blorp_list_drop_0_b(bytes);
    bytes = NULL;

    const enum cert_load_mode failures[] = {
        CERT_LOAD_MISSING, CERT_LOAD_NEGATIVE_SIZE, CERT_LOAD_OVERSIZE, CERT_LOAD_FIFO, CERT_LOAD_READ_FAIL};
    for (size_t i = 0; i < sizeof failures / sizeof failures[0]; i++) {
        linux_cert_mode = failures[i];
        linux_cert_open_calls = 0;
        bytes = NULL;
        error = -1;
        require(blorp_certificates_load_trust(&bytes, &error) == BLORP_FS_FAILED);
        require(bytes == NULL && error == BLORP_CERT_NO_ROOTS);
    }
    linux_cert_mode = CERT_LOAD_PASSTHROUGH;
#endif
    everything_given_back();
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: tls_test CASE\n");
        return 2;
    }
    alarm(CASE_ALARM_SECONDS);
#ifdef __APPLE__
    case_thread = pthread_self();
    prepare();
    /* One whole judging first: the system starts threads of its own, and opens descriptors, at its first. */
    probe_bytes ignored_roots = NULL;
    int64_t error = 0;
    require(blorp_certificates_load_trust(&ignored_roots, &error) == BLORP_FS_FAILED && error == BLORP_CERT_USE_SYSTEM_JUDGE);
    require(verdict(claim_of("good.test", &GOOD)) == 0);
    threads_at_start = thread_count() + SYSTEM_THREADS;
    descriptors_at_start = open_descriptors();
    records_at_start = live_records();
#endif
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        if (strcmp(argv[1], CASES[index].name) == 0) {
            CASES[index].run();
            wait_for_threads();
            return 0;
        }
    }
    fprintf(stderr, "tls_test: no case named %s\n", argv[1]);
    return 2;
}
