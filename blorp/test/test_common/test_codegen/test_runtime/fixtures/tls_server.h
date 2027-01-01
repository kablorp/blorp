/* A TLS 1.3 server in memory: the peer that https's tests talk to (TLS_PLAN.md, "Testing"). It moves bytes
 * between two buffers and knows no socket.
 *
 * It is written here, and is not the system's server or OpenSSL, because a test has to be a hostile server: it makes
 * records that no library would send, one at a time, and counts each byte of a request that reaches it. It shares no line
 * with the Blorp client, so a mistake in one shows against the other. It speaks one suite, ChaCha20-Poly1305 with SHA-256
 * on X25519, and checks what the client sends as strictly as it needs to. A test's server needs no constant time. */
#ifndef BLORP_TEST_TLS_SERVER_H
#define BLORP_TEST_TLS_SERVER_H
#include "tls_certificates.h"

/* ---- bytes that came ------------------------------------------------------------------------------------------------- */

static uint64_t tls_number(const unsigned char *data, int width) {
    uint64_t value = 0;
    while (width-- > 0) value = value << 8 | *data++;
    return value;
}
/* Drops the first `count` bytes. */
static void tls_drop(struct tls_bytes *from, size_t count) {
    tls_require(count <= from->length);
    if (count == 0) return;
    memmove(from->data, from->data + count, from->length - count);
    from->length -= count;
}

/* ---- ciphers --------------------------------------------------------------------------------------------------------- */

__extension__ typedef unsigned __int128 tls_wide;

static uint32_t tls_little(const unsigned char *data) {
    return (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}
static void tls_quarter(uint32_t *state, int a, int b, int c, int d) {
    static const int TURNS[4] = {16, 12, 8, 7};
    for (int step = 0; step < 4; step++) {
        const int to = step % 2 == 0 ? a : c, from = step % 2 == 0 ? b : d, mixed = step % 2 == 0 ? d : b;
        state[to] += state[from];
        const uint32_t both = state[mixed] ^ state[to];
        state[mixed] = both << TURNS[step] | both >> (32 - TURNS[step]);
    }
}
/* One block of ChaCha20's stream (RFC 8439, section 2.3). */
static void tls_chacha_block(const unsigned char key[32], const unsigned char nonce[12], uint32_t count, unsigned char block[64]) {
    uint32_t first[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574}, state[16];
    for (int word = 0; word < 8; word++) first[4 + word] = tls_little(key + 4 * word);
    first[12] = count;
    for (int word = 0; word < 3; word++) first[13 + word] = tls_little(nonce + 4 * word);
    memcpy(state, first, sizeof state);
    for (int round = 0; round < 10; round++) {
        for (int column = 0; column < 4; column++) tls_quarter(state, column, 4 + column, 8 + column, 12 + column);
        for (int column = 0; column < 4; column++)
            tls_quarter(state, column, 4 + (column + 1) % 4, 8 + (column + 2) % 4, 12 + (column + 3) % 4);
    }
    for (int word = 0; word < 16; word++)
        for (int byte = 0; byte < 4; byte++) block[4 * word + byte] = (unsigned char)((state[word] + first[word]) >> (8 * byte));
}
/* Poly1305 in two limbs of 64 bits and a third for what is above them (RFC 8439, section 2.5). */
struct tls_poly {
    uint64_t by[2], sum[3];
};
static void tls_poly_take(struct tls_poly *poly, const unsigned char *data, size_t length) {
    for (size_t at = 0; at < length; at += 16) {
        unsigned char block[16] = {0};
        memcpy(block, data + at, length - at < 16 ? length - at : 16); /* the suite pads each part to a whole block */
        const uint64_t low = (uint64_t)tls_little(block + 4) << 32 | tls_little(block);
        const uint64_t high = (uint64_t)tls_little(block + 12) << 32 | tls_little(block + 8);
        tls_wide carried = (tls_wide)poly->sum[0] + low;
        const uint64_t a0 = (uint64_t)carried;
        carried = (tls_wide)poly->sum[1] + high + (uint64_t)(carried >> 64);
        const uint64_t a1 = (uint64_t)carried, a2 = poly->sum[2] + (uint64_t)(carried >> 64) + 1;
        const uint64_t r0 = poly->by[0], r1 = poly->by[1];
        const tls_wide p0 = (tls_wide)a0 * r0, p1a = (tls_wide)a0 * r1, p1b = (tls_wide)a1 * r0;
        const tls_wide p2 = (tls_wide)a1 * r1 + (tls_wide)a2 * r0;
        const uint64_t p3 = a2 * r1;
        uint64_t t[4];
        t[0] = (uint64_t)p0;
        carried = (p0 >> 64) + (uint64_t)p1a + (uint64_t)p1b;
        t[1] = (uint64_t)carried;
        carried = (carried >> 64) + (p1a >> 64) + (p1b >> 64) + (uint64_t)p2;
        t[2] = (uint64_t)carried;
        t[3] = (uint64_t)(carried >> 64) + (uint64_t)(p2 >> 64) + p3;
        /* 2^130 is 5 here: what is above bit 130 comes back as 4 times and once itself. */
        const uint64_t over0 = t[2] & ~UINT64_C(3), over1 = t[3];
        const tls_wide fifth = ((tls_wide)over1 << 62) | over0 >> 2;
        const tls_wide whole = ((tls_wide)over1 << 64) | over0;
        carried = (tls_wide)t[0] + (uint64_t)whole + (uint64_t)fifth;
        poly->sum[0] = (uint64_t)carried;
        carried = (carried >> 64) + t[1] + (uint64_t)(whole >> 64) + (uint64_t)(fifth >> 64);
        poly->sum[1] = (uint64_t)carried;
        poly->sum[2] = (t[2] & 3) + (uint64_t)(carried >> 64);
    }
}
/* ChaCha20-Poly1305 of `length` bytes from `data` into `result`, and the tag of the encrypted ones, which are `result` when
 * it seals and `data` when it opens (RFC 8439, section 2.8). */
static void tls_cipher(const unsigned char key[32], const unsigned char nonce[12], const unsigned char header[5],
    const unsigned char *data, size_t length, unsigned char *result, int seals, unsigned char tag[16]) {
    unsigned char block[64];
    tls_chacha_block(key, nonce, 0, block);
    const uint64_t pad[2] = {(uint64_t)tls_little(block + 20) << 32 | tls_little(block + 16),
        (uint64_t)tls_little(block + 28) << 32 | tls_little(block + 24)};
    struct tls_poly poly = {{((uint64_t)tls_little(block + 4) << 32 | tls_little(block)) & UINT64_C(0x0ffffffc0fffffff),
                                ((uint64_t)tls_little(block + 12) << 32 | tls_little(block + 8)) & UINT64_C(0x0ffffffc0ffffffc)},
        {0, 0, 0}};
    tls_poly_take(&poly, header, 5);
    if (!seals) tls_poly_take(&poly, data, length);
    for (size_t at = 0; at < length; at++) {
        if (at % 64 == 0) tls_chacha_block(key, nonce, (uint32_t)(1 + at / 64), block);
        result[at] = data[at] ^ block[at % 64];
    }
    if (seals) tls_poly_take(&poly, result, length);
    unsigned char lengths[16] = {5};
    for (int byte = 0; byte < 8; byte++) lengths[8 + byte] = (unsigned char)((uint64_t)length >> (8 * byte));
    tls_poly_take(&poly, lengths, sizeof lengths);
    /* Once less the modulus, 2^130 - 5, when the sum reaches it. */
    tls_wide carried = (tls_wide)poly.sum[0] + 5;
    const uint64_t less0 = (uint64_t)carried;
    carried = (tls_wide)poly.sum[1] + (uint64_t)(carried >> 64);
    const uint64_t less1 = (uint64_t)carried;
    const int reaches = poly.sum[2] + (uint64_t)(carried >> 64) >= 4;
    carried = (tls_wide)(reaches ? less0 : poly.sum[0]) + pad[0];
    const uint64_t tag0 = (uint64_t)carried, tag1 = (reaches ? less1 : poly.sum[1]) + pad[1] + (uint64_t)(carried >> 64);
    for (int byte = 0; byte < 8; byte++) tag[byte] = (unsigned char)(tag0 >> (8 * byte)), tag[8 + byte] = (unsigned char)(tag1 >> (8 * byte));
}

/* Numbers modulo 2^255 - 19, in five limbs of 51 bits. */
typedef uint64_t tls_field[5];
enum { TLS_LIMB_BITS = 51 };
static const uint64_t TLS_LIMB = (UINT64_C(1) << TLS_LIMB_BITS) - 1;
static void tls_field_times(tls_field result, const tls_field one, const tls_field other) {
    tls_wide sums[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++) sums[(i + j) % 5] += (tls_wide)one[i] * other[j] * (i + j >= 5 ? 19 : 1);
    uint64_t over = 0;
    for (int i = 0; i < 5; i++) {
        sums[i] += over;
        result[i] = (uint64_t)sums[i] & TLS_LIMB;
        over = (uint64_t)(sums[i] >> TLS_LIMB_BITS);
    }
    result[0] += 19 * over;
    result[1] += result[0] >> TLS_LIMB_BITS;
    result[0] &= TLS_LIMB;
}
/* `one` + `other`, or less `other` with twice the modulus added, so that no limb falls below 0. */
static void tls_field_plus(tls_field result, const tls_field one, const tls_field other, int subtracts) {
    for (int i = 0; i < 5; i++) result[i] = subtracts ? one[i] + 2 * (i == 0 ? TLS_LIMB - 18 : TLS_LIMB) - other[i] : one[i] + other[i];
    for (int i = 0; i < 4; i++) result[i + 1] += result[i] >> TLS_LIMB_BITS, result[i] &= TLS_LIMB;
    result[0] += 19 * (result[4] >> TLS_LIMB_BITS);
    result[4] &= TLS_LIMB;
}
/* X25519 (RFC 7748, section 5). */
static void tls_x25519(unsigned char result[32], const unsigned char private[32], const unsigned char point[32]) {
    unsigned char scalar[32];
    memcpy(scalar, private, 32);
    scalar[0] &= 248;
    scalar[31] = (scalar[31] & 127) | 64;
    tls_field u = {0}, pairs[4] = {{1}, {0}, {0}, {1}}; /* x2, z2, x3, z3 */
    for (int bit = 0; bit < 255; bit++) u[bit / TLS_LIMB_BITS] |= (uint64_t)(point[bit / 8] >> (bit % 8) & 1) << (bit % TLS_LIMB_BITS);
    memcpy(pairs[2], u, sizeof u);
    for (int bit = 254; bit >= 0; bit--) {
        const int swaps = scalar[bit / 8] >> (bit % 8) & 1;
        uint64_t *const x2 = pairs[swaps ? 2 : 0], *const z2 = pairs[swaps ? 3 : 1];
        uint64_t *const x3 = pairs[swaps ? 0 : 2], *const z3 = pairs[swaps ? 1 : 3];
        static const tls_field FACTOR = {121665};
        tls_field a, aa, b, bb, e, c, d, da, cb, t;
        tls_field_plus(a, x2, z2, 0), tls_field_times(aa, a, a);
        tls_field_plus(b, x2, z2, 1), tls_field_times(bb, b, b);
        tls_field_plus(e, aa, bb, 1);
        tls_field_plus(c, x3, z3, 0), tls_field_plus(d, x3, z3, 1);
        tls_field_times(da, d, a), tls_field_times(cb, c, b);
        tls_field_plus(t, da, cb, 0), tls_field_times(x3, t, t);
        tls_field_plus(t, da, cb, 1), tls_field_times(t, t, t), tls_field_times(z3, u, t);
        tls_field_times(x2, aa, bb);
        tls_field_times(t, FACTOR, e), tls_field_plus(t, aa, t, 0), tls_field_times(z2, e, t);
    }
    /* x2 / z2, by z2 to the power 2^255 - 21: every bit but the second and the fourth. */
    tls_field inverse = {1};
    for (int bit = 254; bit >= 0; bit--) {
        tls_field_times(inverse, inverse, inverse);
        if (bit != 2 && bit != 4) tls_field_times(inverse, inverse, pairs[1]);
    }
    tls_field x;
    tls_field_times(x, pairs[0], inverse);
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 4; i++) x[i + 1] += x[i] >> TLS_LIMB_BITS, x[i] &= TLS_LIMB;
        x[0] += 19 * (x[4] >> TLS_LIMB_BITS), x[4] &= TLS_LIMB;
    }
    tls_field less = {x[0] + 19, x[1], x[2], x[3], x[4]};
    for (int i = 0; i < 4; i++) less[i + 1] += less[i] >> TLS_LIMB_BITS, less[i] &= TLS_LIMB;
    const uint64_t *const least = less[4] >> TLS_LIMB_BITS ? less : x;
    memset(result, 0, 32);
    for (int bit = 0; bit < 255; bit++) result[bit / 8] |= (unsigned char)((least[bit / TLS_LIMB_BITS] >> (bit % TLS_LIMB_BITS) & 1) << (bit % 8));
}

/* ---- an RSA key of 2,048 bits, and its signature --------------------------------------------------------------------- */

enum { TLS_RSA_BYTES = 256, TLS_RSA_WORDS = TLS_RSA_BYTES / 4 };
static const char TLS_RSA_MODULUS[] =
    "dbcab9f61a2d8683f9ae4761ded4ba6c43b130e84cf0d4a1128f8271739cfea406009027d5716b9caf2de82394414d96ec72743e"
    "7df8bca4f6d63b8836433220c48f58f0b18e6fcfa4756db8d3a91a986cb9f6cdf8820c974a8eda8ed3292625a65b252d6a09aa70"
    "c12f072f0258dcc6890a5a160b3a459a05d9ff41a411c08274b7a3c9a5dc7c04473fa39bac8bedee98593de864564bd303dad5b8"
    "113602e4a37c7547c83d7876ebbc765d05cfe7ab3e8cc25617376ccf3836c15a38d51f1090d0b611b4d281b0cbf20c8e1d419cbb"
    "11776721e77caf81f287cc2a67525503df255d5ee9c6027d6567b5d0c98ebd184ad59ba6a2811dcaed98f40dfa4adf69";
static const char TLS_RSA_PRIVATE[] =
    "084b4c8c75152ff8f1be8206d756f9807da6f580a4aba7687b27f37d16c6ef448f0ded22b5af29a7906447f8f4bea8a00804f32e"
    "4b086c8d009c19c3c48171663368b1eb6655e8d20203a4ebf73fcfc73dfe200a4a8514d6ce3b5913cff3e2f2c385f7bf909b7405"
    "3c830aef3b1451a383d7224a67eacf66d62ef16f1f93046bcdf6a3685139247c6d403b09a341e0f4d9b35bd8af6b2356ce8179b6"
    "3bb512bb3af99c467d801be0aaf3010c167426e58e696e010e856b2856e2c153eb795fd702808deb7ac01942f95ec5ffa2339cc3"
    "1648589eb1a874600f3dc9a6e460c4b866c32e8a8021b1cb2437533f463a657f93af7ff4c7c9196cbc855a906cae60e1";
static void tls_rsa_number(tls_large number, const char hex[2 * TLS_RSA_BYTES + 1]) {
    memset(number, 0, sizeof(tls_large));
    for (int digit = 0; digit < 2 * TLS_RSA_BYTES; digit++)
        number[TLS_RSA_WORDS - 1 - digit / 8] = number[TLS_RSA_WORDS - 1 - digit / 8] << 4 | (uint32_t)(hex[digit] <= '9' ? hex[digit] - '0' : hex[digit] - 'a' + 10);
}
/* The public half, with its kind, as a certificate has it (RFC 3279, section 2.3.1). */
static void tls_put_rsa_key(struct tls_bytes *to) {
    static const unsigned char RSA[] = {0x30, 13, 0x06, 9, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 1, 0x05, 0}, EXPONENT[] = {1, 0, 1};
    unsigned char bytes[TLS_RSA_BYTES];
    tls_large modulus;
    tls_rsa_number(modulus, TLS_RSA_MODULUS);
    tls_from_large(bytes, modulus, TLS_RSA_WORDS);
    const size_t all = to->length;
    tls_put(to, RSA, sizeof RSA);
    const size_t bits = to->length;
    der_integer(to, bytes, sizeof bytes);
    der_integer(to, EXPONENT, sizeof EXPONENT);
    der_wrap(to, bits, DER_SEQUENCE);
    const unsigned char no_unused_bits = 0;
    tls_put_before(to, bits, &no_unused_bits, 1);
    der_wrap(to, bits, DER_BITS);
    der_wrap(to, all, DER_SEQUENCE);
}
/* Appends RSA-PSS's signature of `count` bytes at `data`, with SHA-256 and a salt of zeros (RFC 8017, sections 8.1.1 and
 * 9.1.1). */
static void tls_put_rsa_signature(struct tls_bytes *to, const void *data, size_t count) {
    enum { MASKED = TLS_RSA_BYTES - TLS_HASH_BYTES - 1 };
    unsigned char block[TLS_RSA_BYTES] = {0}, salted[8 + 2 * TLS_HASH_BYTES] = {0}, mask[TLS_HASH_BYTES];
    unsigned char *const hash = block + MASKED;
    tls_sha256(data, count, salted + 8);
    tls_sha256(salted, sizeof salted, hash);
    block[MASKED - TLS_HASH_BYTES - 1] = 1;
    for (int at = 0; at < MASKED; at++) {
        if (at % TLS_HASH_BYTES == 0) {
            unsigned char seed[TLS_HASH_BYTES + 4] = {0};
            memcpy(seed, hash, TLS_HASH_BYTES);
            seed[sizeof seed - 1] = (unsigned char)(at / TLS_HASH_BYTES);
            tls_sha256(seed, sizeof seed, mask);
        }
        block[at] ^= mask[at % TLS_HASH_BYTES];
    }
    block[0] &= 0x7f;
    block[TLS_RSA_BYTES - 1] = 0xbc;

    /* 2^2048 and 2^4096 modulo the modulus, by doubling 1. */
    tls_large modulus, private, power = {1}, one, squared, base;
    tls_rsa_number(modulus, TLS_RSA_MODULUS);
    tls_rsa_number(private, TLS_RSA_PRIVATE);
    for (int bit = 0; bit < 2 * 8 * TLS_RSA_BYTES; bit++) {
        if (bit == 8 * TLS_RSA_BYTES) memcpy(one, power, sizeof one);
        for (int word = TLS_RSA_WORDS; word > 0; word--) power[word] = power[word] << 1 | power[word - 1] >> 31;
        power[0] <<= 1;
        tls_reduce(power, modulus, TLS_RSA_WORDS);
    }
    memcpy(squared, power, sizeof squared);
    tls_to_large(base, block, TLS_RSA_WORDS);
    tls_times(base, base, squared, modulus, TLS_RSA_WORDS);
    memcpy(power, one, sizeof power);
    for (int bit = 8 * TLS_RSA_BYTES - 1; bit >= 0; bit--) {
        tls_times(power, power, power, modulus, TLS_RSA_WORDS);
        if (private[bit / 32] >> (bit % 32) & 1) tls_times(power, power, base, modulus, TLS_RSA_WORDS);
    }
    tls_times(power, power, (const tls_large){1}, modulus, TLS_RSA_WORDS);
    tls_from_large(block, power, TLS_RSA_WORDS);
    tls_put(to, block, sizeof block);
}

/* ---- the server ----------------------------------------------------------------------------------------------------- */

enum { TLS_CHANGE_CIPHER = 20, TLS_ALERT = 21, TLS_HANDSHAKE = 22, TLS_DATA = 23 };
enum { TLS_VERSION_IN_RECORDS = 0x0303, TLS_VERSION_1_3 = 0x0304, TLS_CHACHA20_POLY1305 = 0x1303, TLS_X25519 = 0x1d };
enum { TLS_RECORD_HEADER = 5, TLS_RECORD_MOST = 1 << 14 };
/* What one side seals with. */
struct tls_keys {
    unsigned char secret[TLS_HASH_BYTES], key[32], iv[12];
    uint64_t records;
};
struct tls_server {
    /* Set before the client's first bytes. */
    struct tls_bytes chain;      /* what it shows: a Certificate's entries */
    int signs_with_rsa;          /* by TLS_RSA_PRIVATE, in its P-256 key's stead */
    int is_thief;                /* signs with a key that is not its certificate's */
    int breaks_finished;         /* its Finished is wrong by a bit */

    struct tls_bytes in, out;
    struct tls_bytes transcript; /* every handshake message */
    unsigned char master[TLS_HASH_BYTES];
    struct tls_keys client, server, client_data;
    int seals;                   /* both sides seal, once the server's hello is sent */
    int finished;                /* the client's Finished was right */

    /* What the client said. */
    char server_name[256];       /* "" when it sent none */
    struct tls_bytes request;    /* every byte of data that it sent under the session's keys */
    int last_alert;              /* its last alert's number, which starts as its owner sets it */
};
static void tls_server_free(struct tls_server *server) {
    tls_free(&server->chain);
    tls_free(&server->in);
    tls_free(&server->out);
    tls_free(&server->transcript);
    tls_free(&server->request);
}
/* Adds a certificate to the chain it shows, the server's own first. */
static void tls_server_show(struct tls_server *server, const struct tls_certificate *certificate) {
    const size_t mark = server->chain.length;
    tls_put_certificate(&server->chain, certificate);
    tls_put_length(&server->chain, mark, 3);
    tls_put_number(&server->chain, 0, 2); /* no extensions */
}
/* HMAC with SHA-256 (RFC 2104), by a key of one hash. */
static void tls_hmac(const unsigned char key[TLS_HASH_BYTES], const void *data, size_t length, unsigned char result[TLS_HASH_BYTES]) {
    enum { BLOCK = 64 };
    unsigned char outer[BLOCK + TLS_HASH_BYTES];
    struct tls_bytes inner = {0};
    for (int byte = 0; byte < BLOCK; byte++) {
        const unsigned char of_key = byte < TLS_HASH_BYTES ? key[byte] : 0;
        tls_put_number(&inner, of_key ^ 0x36, 1);
        outer[byte] = of_key ^ 0x5c;
    }
    tls_put(&inner, data, length);
    tls_sha256(inner.data, inner.length, outer + BLOCK);
    tls_sha256(outer, sizeof outer, result);
    tls_free(&inner);
}
/* HKDF-Expand-Label (RFC 8446, section 7.1), for at most one hash. */
static void tls_expand(const unsigned char secret[TLS_HASH_BYTES], const char *label, const unsigned char *context, size_t context_length,
    unsigned char *result, size_t count) {
    struct tls_bytes info = {0};
    tls_put_number(&info, count, 2);
    tls_put_number(&info, 6 + strlen(label), 1);
    tls_put(&info, "tls13 ", 6);
    tls_put(&info, label, strlen(label));
    tls_put_number(&info, context_length, 1);
    tls_put(&info, context, context_length);
    tls_put_number(&info, 1, 1);
    unsigned char output[TLS_HASH_BYTES];
    tls_hmac(secret, info.data, info.length, output);
    memcpy(result, output, count);
    tls_free(&info);
}
static void tls_hash(const struct tls_bytes *bytes, unsigned char result[TLS_HASH_BYTES]) {
    tls_sha256(bytes->data, bytes->length, result);
}
static void tls_keys_from(struct tls_keys *keys, const unsigned char secret[TLS_HASH_BYTES], const char *label, const unsigned char hash[TLS_HASH_BYTES]) {
    tls_expand(secret, label, hash, TLS_HASH_BYTES, keys->secret, TLS_HASH_BYTES);
    tls_expand(keys->secret, "key", NULL, 0, keys->key, sizeof keys->key);
    tls_expand(keys->secret, "iv", NULL, 0, keys->iv, sizeof keys->iv);
    keys->records = 0;
}
static void tls_nonce(struct tls_keys *keys, unsigned char nonce[12]) {
    memcpy(nonce, keys->iv, 12);
    for (int byte = 0; byte < 8; byte++) nonce[4 + byte] ^= (unsigned char)(keys->records >> (56 - 8 * byte));
    keys->records++;
}
/* Sends one record of at most 16 KiB, sealed once the server's hello is sent. */
static void tls_server_record(struct tls_server *server, int type, const void *data, size_t length) {
    static unsigned char plain[TLS_RECORD_MOST + 1], sealed[TLS_RECORD_MOST + 1];
    tls_require(length <= TLS_RECORD_MOST);
    const size_t start = server->out.length;
    if (!server->seals) {
        tls_put_number(&server->out, (uint64_t)type, 1);
        tls_put_number(&server->out, TLS_VERSION_IN_RECORDS, 2);
        tls_put_number(&server->out, length, 2);
        tls_put(&server->out, data, length);
        return;
    }
    tls_put_number(&server->out, TLS_DATA, 1);
    tls_put_number(&server->out, TLS_VERSION_IN_RECORDS, 2);
    tls_put_number(&server->out, length + 1 + 16, 2);
    if (length > 0) memcpy(plain, data, length);
    plain[length] = (unsigned char)type;
    unsigned char nonce[12], tag[16];
    tls_nonce(&server->server, nonce);
    tls_cipher(server->server.key, nonce, server->out.data + start, plain, length + 1, sealed, 1, tag);
    tls_put(&server->out, sealed, length + 1);
    tls_put(&server->out, tag, sizeof tag);
}
/* Sends the handshake message of `type` in `body`, over as many records as it takes, and notes it. */
static void tls_server_message(struct tls_server *server, int type, const struct tls_bytes *body) {
    struct tls_bytes message = {0};
    tls_put_number(&message, (uint64_t)type, 1);
    tls_put_number(&message, body->length, 3);
    tls_put(&message, body->data, body->length);
    tls_put(&server->transcript, message.data, message.length);
    for (size_t at = 0; at < message.length; at += TLS_RECORD_MOST) {
        const size_t left = message.length - at;
        tls_server_record(server, TLS_HANDSHAKE, message.data + at, left < TLS_RECORD_MOST ? left : TLS_RECORD_MOST);
    }
    tls_free(&message);
}
/* Finished's 32 bytes over every handshake message so far, by the holder of `keys` (RFC 8446, section 4.4.4). */
static void tls_verify_data(const struct tls_server *server, const struct tls_keys *keys, unsigned char result[TLS_HASH_BYTES]) {
    unsigned char finished_key[TLS_HASH_BYTES], digest[TLS_HASH_BYTES];
    tls_expand(keys->secret, "finished", NULL, 0, finished_key, sizeof finished_key);
    tls_hash(&server->transcript, digest);
    tls_hmac(finished_key, digest, sizeof digest, result);
}
/* The key schedule as far as the handshake's keys (RFC 8446, section 7.1). */
static void tls_server_derive(struct tls_server *server, const unsigned char shared[32]) {
    static const unsigned char ZEROS[TLS_HASH_BYTES];
    unsigned char early[TLS_HASH_BYTES], derived[TLS_HASH_BYTES], handshake[TLS_HASH_BYTES], digest[TLS_HASH_BYTES];
    unsigned char empty[TLS_HASH_BYTES];
    tls_sha256("", 0, empty);
    tls_hmac(ZEROS, ZEROS, sizeof ZEROS, early);
    tls_expand(early, "derived", empty, sizeof empty, derived, sizeof derived);
    tls_hmac(derived, shared, 32, handshake);
    tls_hash(&server->transcript, digest);
    tls_keys_from(&server->client, handshake, "c hs traffic", digest);
    tls_keys_from(&server->server, handshake, "s hs traffic", digest);
    tls_expand(handshake, "derived", empty, sizeof empty, derived, sizeof derived);
    tls_hmac(derived, ZEROS, sizeof ZEROS, server->master);
}
/* Notes what the ClientHello in `body` offers, and answers with the server's whole flight. */
static void tls_server_hello(struct tls_server *server, const unsigned char *body, size_t length) {
    /* A test needs no forward secrecy. */
    static const unsigned char PRIVATE[32] = {9, 8, 7, 6, 5, 4, 3, 2, 1}, BASE[32] = {9};
    const unsigned char *share = NULL;
    size_t at = 34;
    int offers_version = 0, offers_suite = 0;
    tls_require(length > 35 && body[at] == 32);
    const unsigned char *const session_id = body + at + 1;
    at += 1 + (size_t)body[at];
    const size_t suites = (size_t)tls_number(body + at, 2);
    for (size_t index = 0; index < suites; index += 2) offers_suite |= tls_number(body + at + 2 + index, 2) == TLS_CHACHA20_POLY1305;
    at += 2 + suites;
    at += 1 + (size_t)body[at];
    for (at += 2; at + 4 <= length;) {
        const unsigned char *const extension = body + at + 4;
        const size_t kind = (size_t)tls_number(body + at, 2), size = (size_t)tls_number(body + at + 2, 2);
        tls_require(at + 4 + size <= length);
        if (kind == 0) { /* server_name: a list's length, a kind, a name's length and the name */
            const size_t name = (size_t)tls_number(extension + 3, 2);
            tls_require(name < sizeof server->server_name && name + 5 == size);
            memcpy(server->server_name, extension + 5, name);
            server->server_name[name] = '\0';
        } else if (kind == 43) {
            for (size_t index = 1; index + 1 < size; index += 2) offers_version |= tls_number(extension + index, 2) == TLS_VERSION_1_3;
        } else if (kind == 51) {
            tls_require(size == 2 + 4 + 32 && tls_number(extension + 2, 2) == TLS_X25519);
            share = extension + 6;
        }
        at += 4 + size;
    }
    tls_require(offers_version && offers_suite && share != NULL);

    /* The hello shows its random bytes and its session id to all, so neither may be its secret, and no two hellos may share
       one. */
    static unsigned char last_share[32];
    unsigned char shared[32], mine[32];
    for (int part = 0; part < 2; part++) {
        tls_x25519(shared, part == 0 ? body + 2 : session_id, BASE);
        tls_require(memcmp(shared, share, 32) != 0);
    }
    tls_require(memcmp(body + 2, session_id, 32) != 0 && memcmp(last_share, share, 32) != 0);
    memcpy(last_share, share, 32);
    tls_x25519(mine, PRIVATE, BASE);
    tls_x25519(shared, PRIVATE, share);
    struct tls_bytes message = {0};
    tls_put_number(&message, TLS_VERSION_IN_RECORDS, 2);
    for (int index = 0; index < 32; index++) tls_put_number(&message, 7, 1); /* its random bytes */
    tls_put_number(&message, 32, 1);
    tls_put(&message, session_id, 32);
    tls_put_number(&message, TLS_CHACHA20_POLY1305, 2);
    tls_put_number(&message, 0, 1); /* no compression */
    tls_put_number(&message, 6 + 40, 2);
    tls_put_number(&message, 43, 2), tls_put_number(&message, 2, 2), tls_put_number(&message, TLS_VERSION_1_3, 2);
    tls_put_number(&message, 51, 2), tls_put_number(&message, 36, 2), tls_put_number(&message, TLS_X25519, 2);
    tls_put_number(&message, 32, 2);
    tls_put(&message, mine, sizeof mine);
    tls_server_message(server, 2, &message);
    tls_server_derive(server, shared);
    tls_server_record(server, TLS_CHANGE_CIPHER, "\1", 1); /* as a server does for old networks (appendix D.4) */
    server->seals = 1;

    message.length = 0;
    tls_put_number(&message, 0, 2); /* no extensions */
    tls_server_message(server, 8, &message);

    message.length = 0;
    tls_put(&message, server->chain.data, server->chain.length);
    tls_put_length(&message, 0, 3);
    const unsigned char no_context = 0;
    tls_put_before(&message, 0, &no_context, 1);
    tls_server_message(server, 11, &message);

    struct tls_bytes signed_bytes = {0};
    unsigned char digest[TLS_HASH_BYTES];
    for (int index = 0; index < 64; index++) tls_put_number(&signed_bytes, 0x20, 1);
    tls_put(&signed_bytes, "TLS 1.3, server CertificateVerify", 34); /* with the 0 that ends it */
    tls_hash(&server->transcript, digest);
    tls_put(&signed_bytes, digest, sizeof digest);
    message.length = 0;
    if (server->signs_with_rsa) tls_put_rsa_signature(&message, signed_bytes.data, signed_bytes.length);
    else tls_put_signature(&message, server->is_thief ? TLS_AUTHORITY_KEY : TLS_SERVER_KEY, signed_bytes.data, signed_bytes.length);
    tls_put_length(&message, 0, 2);
    tls_put_before(&message, 0, server->signs_with_rsa ? "\10\4" : "\4\3", 2); /* RSA-PSS or P-256's ECDSA, with SHA-256 */
    tls_server_message(server, 15, &message);
    tls_free(&signed_bytes);

    unsigned char verify_data[TLS_HASH_BYTES];
    tls_verify_data(server, &server->server, verify_data);
    verify_data[0] ^= (unsigned char)server->breaks_finished;
    message.length = 0;
    tls_put(&message, verify_data, sizeof verify_data);
    tls_server_message(server, 20, &message);
    tls_free(&message);
    tls_hash(&server->transcript, digest);
    tls_keys_from(&server->client_data, server->master, "c ap traffic", digest);
    tls_keys_from(&server->server, server->master, "s ap traffic", digest);
}
static void tls_server_take_message(struct tls_server *server, const unsigned char *message, size_t length) {
    tls_require(!server->finished);
    if (!server->seals) {
        tls_require(message[0] == 1);
        tls_put(&server->transcript, message, length);
        tls_server_hello(server, message + 4, length - 4);
        return;
    }
    unsigned char expected[TLS_HASH_BYTES];
    tls_verify_data(server, &server->client, expected);
    tls_require(message[0] == 20 && length == 4 + sizeof expected && memcmp(message + 4, expected, sizeof expected) == 0);
    server->client = server->client_data;
    server->finished = 1;
}
/* Reads every whole record the client has sent, and answers each. */
static void tls_server_run(struct tls_server *server) {
    static unsigned char opened[TLS_RECORD_MOST + 256];
    while (server->in.length >= TLS_RECORD_HEADER) {
        int type = server->in.data[0];
        const size_t size = (size_t)tls_number(server->in.data + 3, 2);
        if (server->in.length < TLS_RECORD_HEADER + size) return;
        const unsigned char *content = server->in.data + TLS_RECORD_HEADER;
        size_t length = size;
        if (server->seals && type != TLS_CHANGE_CIPHER) {
            unsigned char nonce[12], tag[16];
            tls_require(type == TLS_DATA && size > 16 && size - 16 <= sizeof opened);
            length = size - 16;
            tls_nonce(&server->client, nonce);
            tls_cipher(server->client.key, nonce, server->in.data, content, length, opened, 0, tag);
            tls_require(memcmp(tag, content + length, 16) == 0);
            while (length > 0 && opened[length - 1] == 0) length--;
            tls_require(length > 0);
            type = opened[--length];
            content = opened;
        }
        if (type == TLS_ALERT) {
            /* A warning when it is the closing one, and fatal otherwise (RFC 8446, section 6). */
            tls_require(length == 2 && content[0] == (content[1] == 0 ? 1 : 2));
            server->last_alert = content[1];
        } else if (type == TLS_DATA) {
            tls_require(server->finished);
            tls_put(&server->request, content, length);
        } else if (type == TLS_HANDSHAKE) {
            tls_require(length >= 4 && length == 4 + (size_t)tls_number(content + 1, 3));
            tls_server_take_message(server, content, length);
        } else {
            tls_require(type == TLS_CHANGE_CIPHER && length == 1 && content[0] == 1);
        }
        tls_drop(&server->in, TLS_RECORD_HEADER + size);
    }
}
#endif
