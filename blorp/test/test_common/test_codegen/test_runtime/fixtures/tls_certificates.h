/* Bytes, P-256 keys and the certificates that TLS's tests show, for macOS (TLS_PLAN.md, "Testing").
 *
 * A test makes its own certificates when it starts, so none can expire in the repository. The keys written here guard
 * nothing, and no key reaches a keychain: SecKeyCreateWithData keeps one in memory. */
#ifndef BLORP_TEST_TLS_CERTIFICATES_H
#define BLORP_TEST_TLS_CERTIFICATES_H
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <arpa/inet.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define tls_require(condition)                                                                    \
    do {                                                                                          \
        if (!(condition)) {                                                                       \
            fprintf(stderr, "tls tests: line %d: %s does not hold\n", __LINE__, #condition);     \
            exit(1);                                                                              \
        }                                                                                         \
    } while (0)

/* ---- bytes --------------------------------------------------------------------------------------------------------- */

struct tls_bytes {
    unsigned char *data;
    size_t length, room;
};
static void tls_put(struct tls_bytes *to, const void *data, size_t count) {
    if (count == 0) return;
    if (to->length + count > to->room) {
        to->room = 2 * (to->length + count);
        to->data = realloc(to->data, to->room);
        tls_require(to->data != NULL);
    }
    memcpy(to->data + to->length, data, count);
    to->length += count;
}
/* `value` in `width` bytes, the most significant first. */
static void tls_put_number(struct tls_bytes *to, uint64_t value, int width) {
    while (width-- > 0) {
        const unsigned char byte = (unsigned char)(value >> (8 * width));
        tls_put(to, &byte, 1);
    }
}
/* Puts `count` bytes before everything written since `mark`. */
static void tls_put_before(struct tls_bytes *to, size_t mark, const void *data, size_t count) {
    const size_t moved = to->length - mark;
    tls_put(to, data, count);
    memmove(to->data + mark + count, to->data + mark, moved);
    memcpy(to->data + mark, data, count);
}
/* Puts the length of everything written since `mark` before it, in `width` bytes, as TLS does. It is
 * inline because not every file that includes this needs it, and an unused function is an error. */
static inline void tls_put_length(struct tls_bytes *to, size_t mark, int width) {
    unsigned char length[4];
    for (int index = 0; index < width; index++)
        length[index] = (unsigned char)((to->length - mark) >> (8 * (width - 1 - index)));
    tls_put_before(to, mark, length, (size_t)width);
}
static void tls_free(struct tls_bytes *bytes) {
    free(bytes->data);
    *bytes = (struct tls_bytes){0};
}

/* ---- keys and certificates ------------------------------------------------------------------------------------------ */

/* A P-256 key pair as X9.63 writes it: 4, X, Y and then the private number. */
enum { TLS_POINT_BYTES = 65, TLS_KEY_BYTES = TLS_POINT_BYTES + 32 };
static const unsigned char TLS_AUTHORITY_KEY[TLS_KEY_BYTES] = {
    0x04, 0x90, 0x6f, 0x8d, 0xb8, 0x65, 0x92, 0xa3, 0xa3, 0xe5, 0xf3, 0xec, 0xbc, 0xd1, 0x41, 0x04, 0x17, 0x31, 0x5d, 0x81,
    0x40, 0x5d, 0xb3, 0x17, 0x35, 0x37, 0x8e, 0x74, 0x21, 0x96, 0x5a, 0x5e, 0x60, 0xf7, 0x43, 0x62, 0x35, 0x0c, 0x3e, 0x91,
    0xdf, 0x8b, 0x6d, 0xcc, 0x99, 0x01, 0x6e, 0x40, 0x22, 0xac, 0x45, 0x7b, 0x6c, 0x1c, 0x93, 0xd0, 0x46, 0x79, 0x93, 0x6a,
    0x8b, 0xde, 0x4d, 0xd0, 0xb5, 0x2d, 0x60, 0xf6, 0x73, 0xbd, 0xed, 0xfa, 0x03, 0x5a, 0xc1, 0x10, 0xd3, 0xfc, 0x17, 0x64,
    0x24, 0x36, 0xef, 0xc5, 0xe5, 0xeb, 0xeb, 0x63, 0x9d, 0x89, 0x2d, 0x8a, 0xac, 0x66, 0x2f, 0x2d, 0xd3};
/* The server's, for its certificate. */
static const unsigned char TLS_SERVER_KEY[TLS_KEY_BYTES] = {
    0x04, 0x80, 0xac, 0x15, 0x2f, 0x2c, 0xee, 0xa9, 0x62, 0xdd, 0xf8, 0x0c, 0x5e, 0x75, 0x0f, 0x10, 0x2f, 0x54, 0xe0, 0xd1,
    0xfe, 0x92, 0x8d, 0x2f, 0xc7, 0x2c, 0xd8, 0x06, 0x42, 0x52, 0xf3, 0xb0, 0x7a, 0x30, 0x5c, 0xaa, 0x92, 0xaa, 0xb6, 0xb8,
    0x53, 0x6e, 0xa5, 0x05, 0x45, 0x7c, 0xea, 0xb8, 0x2a, 0x5f, 0x65, 0x09, 0xc5, 0xc5, 0x2f, 0x3b, 0xe1, 0x9b, 0xe2, 0x8a,
    0xd2, 0x5e, 0x17, 0x9e, 0xf5, 0x60, 0x64, 0xd5, 0x09, 0x99, 0x72, 0x27, 0x61, 0x8f, 0x69, 0xc9, 0x4d, 0x38, 0x9a, 0x97,
    0x79, 0x77, 0xe5, 0xa1, 0xbc, 0x90, 0xf1, 0x83, 0xe9, 0xf3, 0x75, 0xee, 0x60, 0x42, 0xf7, 0x72, 0xb6};

static SecKeyRef tls_key(const unsigned char *bytes, size_t length, CFStringRef class) {
    const void *names[] = {kSecAttrKeyType, kSecAttrKeyClass};
    const void *values[] = {kSecAttrKeyTypeECSECPrimeRandom, class};
    CFDictionaryRef attributes =
        CFDictionaryCreate(NULL, names, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDataRef data = CFDataCreate(NULL, bytes, (CFIndex)length);
    SecKeyRef key = SecKeyCreateWithData(data, attributes, NULL);
    tls_require(key != NULL);
    CFRelease(data);
    CFRelease(attributes);
    return key;
}
/* Appends the signature of `count` bytes at `data` by `key`. */
static void tls_put_signature_by(struct tls_bytes *to, SecKeyRef key, SecKeyAlgorithm algorithm, const void *data, size_t count) {
    CFDataRef message = CFDataCreate(NULL, data, (CFIndex)count);
    CFDataRef signature = SecKeyCreateSignature(key, algorithm, message, NULL);
    tls_require(signature != NULL);
    tls_put(to, CFDataGetBytePtr(signature), (size_t)CFDataGetLength(signature));
    CFRelease(signature);
    CFRelease(message);
}
/* As above by a P-256 key, as DER: what a certificate here, and the server of tls_server.h, are signed with. */
static void tls_put_signature(struct tls_bytes *to, const unsigned char key[TLS_KEY_BYTES], const void *data, size_t count) {
    SecKeyRef private = tls_key(key, TLS_KEY_BYTES, kSecAttrKeyClassPrivate);
    tls_put_signature_by(to, private, kSecKeyAlgorithmECDSASignatureMessageX962SHA256, data, count);
    CFRelease(private);
}

enum { TLS_SIGNS = 0x80, TLS_ENCIPHERS = 0x20, TLS_NO_USAGE = 0x100, TLS_EMPTY_USAGE = 0x200 };
/* A certificate to make. Its days count from now, so a certificate that has ended ends before 0. */
struct tls_certificate {
    const char *subject, *issuer;
    const unsigned char *key, *issuer_key; /* the subject's and the issuer's */
    SecKeyRef other_key;                   /* the subject's instead, private: RSA, P-256 or P-384, or NULL */
    unsigned usage;                        /* its key usage's first byte, one of the two above, or 0 for the usual one */
    int is_authority;
    const char *names[4];                  /* DNS names, and addresses as text */
    int starts, ends;
};
/* Turns everything written since `mark` into one DER value of `tag`. */
static void der_wrap(struct tls_bytes *to, size_t mark, int tag) {
    const size_t length = to->length - mark;
    tls_require(length < 1 << 24);
    /* A length of 128 or more comes after the number of its bytes. */
    const int width = length < 128 ? 0 : length < 1 << 8 ? 1 : length < 1 << 16 ? 2 : 3;
    unsigned char header[5] = {(unsigned char)tag, (unsigned char)(width == 0 ? length : 0x80 | (size_t)width)};
    for (int byte = 0; byte < width; byte++) header[2 + byte] = (unsigned char)(length >> (8 * (width - 1 - byte)));
    tls_put_before(to, mark, header, (size_t)(2 + width));
}
#define DER_PUT(to, ...)                               \
    do {                                               \
        const unsigned char der[] = {__VA_ARGS__};     \
        tls_put((to), der, sizeof der);                \
    } while (0)
enum { DER_SEQUENCE = 0x30, DER_SET = 0x31, DER_OCTETS = 0x04, DER_BITS = 0x03, DER_UTF8 = 0x0c, DER_TIME = 0x17 };
static void der_name(struct tls_bytes *to, const char *common_name) {
    const size_t mark = to->length;
    DER_PUT(to, 0x06, 3, 0x55, 4, 3);
    const size_t value = to->length;
    tls_put(to, common_name, strlen(common_name));
    der_wrap(to, value, DER_UTF8);
    der_wrap(to, mark, DER_SEQUENCE);
    der_wrap(to, mark, DER_SET);
    der_wrap(to, mark, DER_SEQUENCE);
}
static void der_time(struct tls_bytes *to, int days) {
    const time_t when = time(NULL) + (time_t)days * 86400;
    struct tm parts;
    char text[16];
    tls_require(gmtime_r(&when, &parts) != NULL && strftime(text, sizeof text, "%y%m%d%H%M%SZ", &parts) == 13);
    const size_t mark = to->length;
    tls_put(to, text, 13);
    der_wrap(to, mark, DER_TIME);
}
/* An extension 2.5.29.`number`, whose value is everything written since `mark`. */
static void der_extension(struct tls_bytes *to, size_t mark, int number, int critical) {
    der_wrap(to, mark, DER_OCTETS);
    const unsigned char name[] = {0x06, 3, 0x55, 0x1d, (unsigned char)number, 0x01, 1, 0xff};
    tls_put_before(to, mark, name, critical ? sizeof name : sizeof name - 3);
    der_wrap(to, mark, DER_SEQUENCE);
}
static void der_alternative_names(struct tls_bytes *to, const char *const names[4]) {
    const size_t all = to->length;
    for (int index = 0; index < 4 && names[index] != NULL; index++) {
        const size_t mark = to->length;
        unsigned char address[16];
        if (inet_pton(AF_INET, names[index], address) == 1) tls_put(to, address, 4), der_wrap(to, mark, 0x87);
        else if (inet_pton(AF_INET6, names[index], address) == 1) tls_put(to, address, 16), der_wrap(to, mark, 0x87);
        else tls_put(to, names[index], strlen(names[index])), der_wrap(to, mark, 0x82);
    }
    der_wrap(to, all, DER_SEQUENCE);
}
/* The subject's public key, with its kind (RFC 3279, section 2.3, and RFC 5480, section 2.1). */
static void der_public_key(struct tls_bytes *to, const struct tls_certificate *certificate) {
    static const unsigned char P256[] = {0x06, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 0x06, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7};
    static const unsigned char P384[] = {0x06, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 0x06, 5, 0x2b, 0x81, 4, 0, 34};
    static const unsigned char RSA[] = {0x06, 9, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 1, 0x05, 0};
    const size_t all = to->length;
    if (certificate->other_key == NULL) {
        tls_put(to, P256, sizeof P256);
        der_wrap(to, all, DER_SEQUENCE);
        const size_t bits = to->length;
        tls_put_number(to, 0, 1); /* no unused bits */
        tls_put(to, certificate->key, TLS_POINT_BYTES);
        der_wrap(to, bits, DER_BITS);
    } else {
        SecKeyRef public = SecKeyCopyPublicKey(certificate->other_key);
        CFDataRef data = SecKeyCopyExternalRepresentation(public, NULL);
        CFDictionaryRef attributes = SecKeyCopyAttributes(public);
        tls_require(data != NULL && attributes != NULL);
        if (CFEqual(CFDictionaryGetValue(attributes, kSecAttrKeyType), kSecAttrKeyTypeRSA)) tls_put(to, RSA, sizeof RSA);
        else if (CFDataGetLength(data) == TLS_POINT_BYTES) tls_put(to, P256, sizeof P256);
        else tls_put(to, P384, sizeof P384);
        der_wrap(to, all, DER_SEQUENCE);
        const size_t bits = to->length;
        tls_put_number(to, 0, 1);
        tls_put(to, CFDataGetBytePtr(data), (size_t)CFDataGetLength(data));
        der_wrap(to, bits, DER_BITS);
        CFRelease(attributes);
        CFRelease(data);
        CFRelease(public);
    }
    der_wrap(to, all, DER_SEQUENCE);
}
/* Appends `certificate` as DER (RFC 5280, section 4.1). */
static void tls_put_certificate(struct tls_bytes *to, const struct tls_certificate *certificate) {
    static const unsigned char ECDSA_WITH_SHA256[] = {0x30, 10, 0x06, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 2};
    static unsigned char serial;
    const size_t all = to->length;
    DER_PUT(to, 0xa0, 3, 0x02, 1, 2); /* version 3 */
    DER_PUT(to, 0x02, 1, (unsigned char)(1 + serial++ % 127));
    tls_put(to, ECDSA_WITH_SHA256, sizeof ECDSA_WITH_SHA256);
    der_name(to, certificate->issuer);
    size_t mark = to->length;
    der_time(to, certificate->starts);
    der_time(to, certificate->ends);
    der_wrap(to, mark, DER_SEQUENCE);
    der_name(to, certificate->subject);
    der_public_key(to, certificate);
    const size_t extensions = to->length;
    mark = to->length;
    if (certificate->is_authority) DER_PUT(to, 0x30, 3, 0x01, 1, 0xff);
    else DER_PUT(to, 0x30, 0);
    der_extension(to, mark, 19, 1); /* basicConstraints */
    if (certificate->usage != TLS_NO_USAGE) {
        mark = to->length;
        const unsigned usual = certificate->is_authority ? 4 : TLS_SIGNS; /* 4 signs certificates */
        DER_PUT(to, DER_BITS, 2, 0, (unsigned char)(certificate->usage == 0 ? usual : certificate->usage));
        der_extension(to, mark, 15, 1); /* keyUsage */
    }
    if (!certificate->is_authority) {
        mark = to->length;
        DER_PUT(to, 0x30, 10, 0x06, 8, 0x2b, 6, 1, 5, 5, 7, 3, 1); /* serverAuth */
        der_extension(to, mark, 37, 0);                            /* extKeyUsage */
    }
    if (certificate->names[0] != NULL) {
        mark = to->length;
        der_alternative_names(to, certificate->names);
        der_extension(to, mark, 17, 0); /* subjectAltName */
    }
    der_wrap(to, extensions, DER_SEQUENCE);
    der_wrap(to, extensions, 0xa3);
    der_wrap(to, all, DER_SEQUENCE);
    struct tls_bytes signature = {0};
    tls_put_number(&signature, 0, 1); /* no unused bits */
    tls_put_signature(&signature, certificate->issuer_key, to->data + all, to->length - all);
    der_wrap(&signature, 0, DER_BITS);
    tls_put(to, ECDSA_WITH_SHA256, sizeof ECDSA_WITH_SHA256);
    tls_put(to, signature.data, signature.length);
    tls_free(&signature);
    der_wrap(to, all, DER_SEQUENCE);
}
#endif
