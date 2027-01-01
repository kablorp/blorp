/* Put before the C of anvil_client.brp, it lets TLS-Anvil's server be trusted, so that the tests which expect a refusal
 * judge the protocol and not the certificate. Two things of the judging change; the signature, the key's type and its usage
 * are checked by Security with the server's own key, as always.
 *
 * - TLS-Attacker's certificates end with an empty list of extensions, which RFC 5280 forbids and Security will not read:
 *   those four bytes are left out.
 * - A certificate with the suite's own name passes with none of Security's evaluation: not its dates, its issuer or its
 *   host. The suite has no test of those. Its root is not served, and it names no host. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <stdbool.h>
#include <string.h>

static void less_four(UInt8 *length) {
    const int value = (length[0] << 8 | length[1]) - 4;
    length[0] = (UInt8)(value >> 8), length[1] = (UInt8)value;
}

static SecCertificateRef readable_certificate(CFAllocatorRef allocator, CFDataRef data) {
    static const UInt8 NO_EXTENSIONS[] = {0xA3, 0x02, 0x30, 0x00};
    SecCertificateRef certificate = SecCertificateCreateWithData(allocator, data);
    const CFIndex length = CFDataGetLength(data);
    const UInt8 *bytes = CFDataGetBytePtr(data);
    /* Both lengths, of the certificate and of its signed part, are written in two bytes. */
    if (certificate != NULL || length < 8 || bytes[1] != 0x82 || bytes[5] != 0x82) return certificate;
    const CFIndex end = 8 + (bytes[6] << 8 | bytes[7]);
    if (end > length || end < 12 || memcmp(bytes + end - 4, NO_EXTENSIONS, 4) != 0) return NULL;
    CFMutableDataRef shorter = CFDataCreateMutableCopy(NULL, 0, data);
    CFDataDeleteBytes(shorter, CFRangeMake(end - 4, 4));
    less_four(CFDataGetMutableBytePtr(shorter) + 2);
    less_four(CFDataGetMutableBytePtr(shorter) + 6);
    certificate = SecCertificateCreateWithData(allocator, shorter);
    CFRelease(shorter);
    return certificate;
}

static bool trusting_evaluate(SecTrustRef trust, CFErrorRef *error) {
    CFArrayRef chain = SecTrustCopyCertificateChain(trust);
    CFStringRef name = SecCertificateCopySubjectSummary((SecCertificateRef)(uintptr_t)CFArrayGetValueAtIndex(chain, 0));
    const bool is_the_suites = name != NULL && CFStringCompare(name, CFSTR("tls-attacker.com"), 0) == kCFCompareEqualTo;
    if (name != NULL) CFRelease(name);
    CFRelease(chain);
    return is_the_suites || SecTrustEvaluateWithError(trust, error);
}
#define SecCertificateCreateWithData readable_certificate
#define SecTrustEvaluateWithError trusting_evaluate
