/* SHA-256 benchmark over FIPS 180-4, written from the standard's text: the
   64-byte block schedule and compression function of section 6.2, with the
   padding of section 5.1.1. Plain portable scalar C, no vector or SHA
   instructions. Round i hashes the buffer with round i-1's digest written over
   its first 32 bytes. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_BYTES 1048576
#define DEFAULT_ROUNDS 1
#define DIGEST_BYTES 32
#define BLOCK_BYTES 64
#define LENGTH_BYTES 8

/* The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
   state after it steps. */
#define SEED 12345u
#define LCG_MULTIPLIER 1664525u
#define LCG_INCREMENT 1013904223u
#define BYTE_SHIFT 16

/* Section 4.2.2: the first 32 bits of the fractional parts of the cube roots
   of the first 64 primes. */
static const uint32_t ROUND_CONSTANTS[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

/* Section 5.3.3: the first 32 bits of the fractional parts of the square roots
   of the first 8 primes. */
static const uint32_t INITIAL_HASH[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
};

static uint32_t rotate_right(uint32_t word, int count) {
    return (word >> count) | (word << (32 - count));
}

/* Section 6.2.2: folds one 64-byte block into the eight-word state. */
static void compress(uint32_t state[8], const uint8_t *block) {
    uint32_t schedule[64];
    for (int t = 0; t < 16; t++) {
        schedule[t] = ((uint32_t)block[4 * t] << 24) | ((uint32_t)block[4 * t + 1] << 16)
                      | ((uint32_t)block[4 * t + 2] << 8) | (uint32_t)block[4 * t + 3];
    }
    for (int t = 16; t < 64; t++) {
        uint32_t s0 = rotate_right(schedule[t - 15], 7) ^ rotate_right(schedule[t - 15], 18)
                      ^ (schedule[t - 15] >> 3);
        uint32_t s1 = rotate_right(schedule[t - 2], 17) ^ rotate_right(schedule[t - 2], 19)
                      ^ (schedule[t - 2] >> 10);
        schedule[t] = s1 + schedule[t - 7] + s0 + schedule[t - 16];
    }

    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int t = 0; t < 64; t++) {
        uint32_t big_sigma1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choice = (e & f) ^ (~e & g);
        uint32_t first = h + big_sigma1 + choice + ROUND_CONSTANTS[t] + schedule[t];
        uint32_t big_sigma0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t second = big_sigma0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + first;
        d = c;
        c = b;
        b = a;
        a = first + second;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

static void sha256(const uint8_t *data, size_t count, uint8_t digest[DIGEST_BYTES]) {
    uint32_t state[8];
    memcpy(state, INITIAL_HASH, sizeof state);
    size_t whole = count / BLOCK_BYTES * BLOCK_BYTES;
    for (size_t offset = 0; offset < whole; offset += BLOCK_BYTES) compress(state, data + offset);

    /* Section 5.1.1: a 1 bit, zeros, then the bit length in 8 bytes, filling a
       final block, or two when fewer than 9 bytes remain free. */
    uint8_t tail[2 * BLOCK_BYTES] = {0};
    size_t remaining = count - whole;
    memcpy(tail, data + whole, remaining);
    tail[remaining] = 0x80;
    size_t tail_bytes = remaining + 1 + LENGTH_BYTES <= BLOCK_BYTES ? BLOCK_BYTES : 2 * BLOCK_BYTES;
    uint64_t bit_length = (uint64_t)count * 8;
    for (int index = 0; index < LENGTH_BYTES; index++)
        tail[tail_bytes - 1 - index] = (uint8_t)(bit_length >> (8 * index));
    for (size_t offset = 0; offset < tail_bytes; offset += BLOCK_BYTES) compress(state, tail + offset);

    for (int word = 0; word < 8; word++) {
        digest[4 * word] = (uint8_t)(state[word] >> 24);
        digest[4 * word + 1] = (uint8_t)(state[word] >> 16);
        digest[4 * word + 2] = (uint8_t)(state[word] >> 8);
        digest[4 * word + 3] = (uint8_t)state[word];
    }
}

int main(int argc, char **argv) {
    size_t byte_count = argc > 1 ? (size_t)atoll(argv[1]) : DEFAULT_BYTES;
    long long rounds = argc > 2 ? atoll(argv[2]) : DEFAULT_ROUNDS;
    /* The chaining overwrites 32 bytes, so the buffer holds at least that. */
    if (byte_count < DIGEST_BYTES) byte_count = DIGEST_BYTES;
    uint8_t *buffer = malloc(byte_count);
    uint32_t state = SEED;
    for (size_t index = 0; index < byte_count; index++) {
        state = state * LCG_MULTIPLIER + LCG_INCREMENT;
        buffer[index] = (uint8_t)(state >> BYTE_SHIFT);
    }

    uint8_t digest[DIGEST_BYTES];
    sha256(buffer, byte_count, digest);
    for (long long round = 1; round < rounds; round++) {
        memcpy(buffer, digest, DIGEST_BYTES);
        sha256(buffer, byte_count, digest);
    }

    printf("sha256 bytes: %zu rounds: %lld\n", byte_count, rounds);
    printf("sha256 digest: ");
    for (int index = 0; index < DIGEST_BYTES; index++) printf("%02x", digest[index]);
    printf("\n");
    return 0;
}
