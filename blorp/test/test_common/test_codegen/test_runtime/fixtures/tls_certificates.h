/* Bytes, signatures and the certificates that TLS's tests show (TLS_PLAN.md, "Testing").
 *
 * A test makes its own certificates when it starts, so none can expire in the repository. The keys written here guard
 * nothing. The signatures are made here too, so that the tests need no library: whoever judges them, macOS or Blorp, shares
 * no line with this. */
#ifndef BLORP_TEST_TLS_CERTIFICATES_H
#define BLORP_TEST_TLS_CERTIFICATES_H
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

/* ---- SHA-256 and P-256's signatures ---------------------------------------------------------------------------------- */

enum { TLS_HASH_BYTES = 32 };
static uint32_t tls_turned(uint32_t word, int by) { return word >> by | word << (32 - by); }
/* SHA-256 (FIPS 180-4, section 6.2). */
static void tls_sha256(const void *data, size_t length, unsigned char result[TLS_HASH_BYTES]) {
    static const uint32_t ROUNDS[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    struct tls_bytes padded = {0};
    tls_put(&padded, data, length);
    tls_put_number(&padded, 0x80, 1);
    while (padded.length % 64 != 56) tls_put_number(&padded, 0, 1);
    tls_put_number(&padded, (uint64_t)length * 8, 8);
    for (size_t block = 0; block < padded.length; block += 64) {
        uint32_t words[64], now[8];
        for (int at = 0; at < 64; at++) {
            if (at < 16) {
                words[at] = 0;
                for (int byte = 0; byte < 4; byte++) words[at] = words[at] << 8 | padded.data[block + (size_t)(4 * at + byte)];
            } else {
                const uint32_t early = words[at - 15], late = words[at - 2];
                words[at] = words[at - 16] + words[at - 7] + (tls_turned(early, 7) ^ tls_turned(early, 18) ^ early >> 3)
                    + (tls_turned(late, 17) ^ tls_turned(late, 19) ^ late >> 10);
            }
        }
        memcpy(now, state, sizeof now);
        for (int at = 0; at < 64; at++) {
            const uint32_t a = now[0], e = now[4];
            const uint32_t one = now[7] + (tls_turned(e, 6) ^ tls_turned(e, 11) ^ tls_turned(e, 25)) + ((e & now[5]) ^ (~e & now[6]))
                + ROUNDS[at] + words[at];
            const uint32_t two = (tls_turned(a, 2) ^ tls_turned(a, 13) ^ tls_turned(a, 22)) + ((a & now[1]) ^ (a & now[2]) ^ (now[1] & now[2]));
            memmove(now + 1, now, 7 * sizeof *now);
            now[0] = one + two;
            now[4] += one;
        }
        for (int word = 0; word < 8; word++) state[word] += now[word];
    }
    tls_free(&padded);
    for (int byte = 0; byte < TLS_HASH_BYTES; byte++) result[byte] = (unsigned char)(state[byte / 4] >> (24 - 8 * (byte % 4)));
}

/* Large numbers are words of 32 bits, the least significant first, with room for one word more. */
enum { TLS_WORDS_MOST = 64 };
typedef uint32_t tls_large[TLS_WORDS_MOST + 1];
static void tls_to_large(tls_large number, const unsigned char *bytes, int words) {
    memset(number, 0, sizeof(tls_large));
    for (int byte = 0; byte < 4 * words; byte++) number[words - 1 - byte / 4] |= (uint32_t)bytes[byte] << (24 - 8 * (byte % 4));
}
static void tls_from_large(unsigned char *bytes, const tls_large number, int words) {
    for (int byte = 0; byte < 4 * words; byte++) bytes[byte] = (unsigned char)(number[words - 1 - byte / 4] >> (24 - 8 * (byte % 4)));
}
/* `number`, which is less than twice `modulus`, modulo it. */
static void tls_reduce(tls_large number, const tls_large modulus, int words) {
    tls_large less = {0};
    uint32_t borrowed = 0;
    for (int word = 0; word < words; word++) {
        const uint64_t left = (uint64_t)number[word] - modulus[word] - borrowed;
        less[word] = (uint32_t)left;
        borrowed = (uint32_t)(left >> 63);
    }
    if (number[words] >= borrowed) memcpy(number, less, sizeof less);
}
/* Montgomery's product: `one` by `other` over 2^(32 * words), modulo `modulus`, which is odd. */
static void tls_times(tls_large result, const tls_large one, const tls_large other, const tls_large modulus, int words) {
    uint32_t sum[TLS_WORDS_MOST + 2] = {0}, inverse = 1; /* of the modulus, modulo 2^32 */
    for (int step = 0; step < 5; step++) inverse *= 2 - modulus[0] * inverse;
    for (int digit = 0; digit < words; digit++) {
        uint64_t over = 0;
        for (int word = 0; word < words; word++, over >>= 32) over += sum[word] + (uint64_t)one[digit] * other[word], sum[word] = (uint32_t)over;
        over += sum[words];
        sum[words] = (uint32_t)over;
        sum[words + 1] = (uint32_t)(over >> 32);
        const uint32_t factor = 0 - sum[0] * inverse;
        over = (sum[0] + (uint64_t)factor * modulus[0]) >> 32;
        for (int word = 1; word < words; word++, over >>= 32) over += sum[word] + (uint64_t)factor * modulus[word], sum[word - 1] = (uint32_t)over;
        over += sum[words];
        sum[words - 1] = (uint32_t)over;
        sum[words] = sum[words + 1] + (uint32_t)(over >> 32);
    }
    memset(result, 0, sizeof(tls_large));
    memcpy(result, sum, (size_t)(words + 1) * sizeof *sum);
    tls_reduce(result, modulus, words);
}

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
static void der_integer(struct tls_bytes *to, const unsigned char *bytes, size_t count) {
    const size_t mark = to->length;
    while (count > 1 && *bytes == 0) bytes++, count--;
    if (*bytes >= 0x80) tls_put_number(to, 0, 1);
    tls_put(to, bytes, count);
    der_wrap(to, mark, 0x02);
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

/* Appends the signature of `count` bytes at `data` by a P-256 key, with SHA-256, as DER: what a certificate here, and the
 * server of tls_server.h, are signed with. The number that should be new and secret for each signature is always 1. So its
 * first half, r, is the curve's own point G, and s is the hash plus r times the key. Anyone could work the key out. */
static void tls_put_signature(struct tls_bytes *to, const unsigned char key[TLS_KEY_BYTES], const void *data, size_t count) {
    enum { WORDS = 8 };
    static const unsigned char ORDER[] = {
        0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51};
    static const unsigned char G[] = {
        0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63, 0xa4, 0x40, 0xf2,
        0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96};
    /* G by 2^256, modulo the order, which Montgomery's product divides by 2^256 again. */
    static const unsigned char G_RAISED[] = {
        0xdc, 0x9c, 0x32, 0x6f, 0x3a, 0xa4, 0xfd, 0x50, 0xb4, 0x5c, 0x50, 0x45, 0xfa, 0x01, 0xc5, 0xa1,
        0xc1, 0x68, 0xb2, 0xc5, 0x33, 0x39, 0x39, 0xf7, 0x9e, 0x38, 0xe7, 0x57, 0x5e, 0x24, 0xb5, 0xff};
    unsigned char bytes[TLS_HASH_BYTES];
    tls_large order, raised, private, hash, s;
    tls_to_large(order, ORDER, WORDS);
    tls_to_large(raised, G_RAISED, WORDS);
    tls_to_large(private, key + TLS_POINT_BYTES, WORDS);
    tls_sha256(data, count, bytes);
    tls_to_large(hash, bytes, WORDS);
    tls_reduce(hash, order, WORDS);
    tls_times(s, raised, private, order, WORDS);
    uint64_t over = 0;
    for (int word = 0; word <= WORDS; word++, over >>= 32) over += (uint64_t)s[word] + hash[word], s[word] = (uint32_t)over;
    tls_reduce(s, order, WORDS);
    tls_from_large(bytes, s, WORDS);
    const size_t mark = to->length;
    der_integer(to, G, sizeof G);
    der_integer(to, bytes, sizeof bytes);
    der_wrap(to, mark, 0x30);
}

enum { TLS_SIGNS = 0x80, TLS_ENCIPHERS = 0x20, TLS_NO_USAGE = 0x100, TLS_EMPTY_USAGE = 0x200 };
/* A certificate to make. Its days count from now, so a certificate that has ended ends before 0. */
struct tls_certificate {
    const char *subject, *issuer;
    const unsigned char *key, *issuer_key; /* the subject's and the issuer's */
    const struct tls_bytes *other_key;     /* the subject's instead, public, with its kind, or NULL */
    unsigned usage;                        /* its key usage's first byte, one of the two above, or 0 for the usual one */
    int is_authority;
    const char *names[4];                  /* DNS names, and addresses as text */
    int starts, ends;
};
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
/* The subject's public key, with its kind (RFC 5480, section 2.1). */
static void der_public_key(struct tls_bytes *to, const struct tls_certificate *certificate) {
    static const unsigned char P256[] = {0x30, 19, 0x06, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 0x06, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7};
    if (certificate->other_key != NULL) {
        tls_put(to, certificate->other_key->data, certificate->other_key->length);
        return;
    }
    const size_t all = to->length;
    tls_put(to, P256, sizeof P256);
    const size_t bits = to->length;
    tls_put_number(to, 0, 1); /* no unused bits */
    tls_put(to, certificate->key, TLS_POINT_BYTES);
    der_wrap(to, bits, DER_BITS);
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
