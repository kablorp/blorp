/* Base64 benchmark over RFC 4648 section 4: standard alphabet, padded with '='.
   Written from the RFC's text; the encoder and decoder are the plain
   three-bytes-to-four-digits form, with no tables beyond the alphabet and no
   vector instructions. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_BYTES 1000001
#define DEFAULT_ROUNDS 1

/* The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
   state after it steps. */
#define SEED 12345u
#define LCG_MULTIPLIER 1664525u
#define LCG_INCREMENT 1013904223u
#define BYTE_SHIFT 16

#define FNV_OFFSET 0xcbf29ce484222325ull
#define FNV_PRIME 0x100000001b3ull

#define INVALID 255

static const char ALPHABET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void generate(uint8_t *values, size_t count) {
    uint32_t state = SEED;
    for (size_t index = 0; index < count; index++) {
        state = state * LCG_MULTIPLIER + LCG_INCREMENT;
        values[index] = (uint8_t)(state >> BYTE_SHIFT);
    }
}

static uint64_t fnv1a(const uint8_t *values, size_t count) {
    uint64_t hash = FNV_OFFSET;
    for (size_t index = 0; index < count; index++) hash = (hash ^ values[index]) * FNV_PRIME;
    return hash;
}

/* Writes the padded text and returns its length; `text` holds 4 * ceil(n / 3). */
static size_t encode(const uint8_t *data, size_t count, char *text) {
    size_t out = 0, index = 0;
    for (; index + 3 <= count; index += 3) {
        uint32_t group = ((uint32_t)data[index] << 16) | ((uint32_t)data[index + 1] << 8) | data[index + 2];
        text[out++] = ALPHABET[(group >> 18) & 63];
        text[out++] = ALPHABET[(group >> 12) & 63];
        text[out++] = ALPHABET[(group >> 6) & 63];
        text[out++] = ALPHABET[group & 63];
    }
    size_t remaining = count - index;
    if (remaining == 1) {
        uint32_t group = (uint32_t)data[index] << 16;
        text[out++] = ALPHABET[(group >> 18) & 63];
        text[out++] = ALPHABET[(group >> 12) & 63];
        text[out++] = '=';
        text[out++] = '=';
    } else if (remaining == 2) {
        uint32_t group = ((uint32_t)data[index] << 16) | ((uint32_t)data[index + 1] << 8);
        text[out++] = ALPHABET[(group >> 18) & 63];
        text[out++] = ALPHABET[(group >> 12) & 63];
        text[out++] = ALPHABET[(group >> 6) & 63];
        text[out++] = '=';
    }
    return out;
}

/* Decodes well-formed padded text; returns the byte count, or -1 for text the
   encoder cannot have written. */
static long decode(const char *text, size_t length, const uint8_t *values, uint8_t *data) {
    if (length % 4 != 0) return -1;
    size_t out = 0;
    for (size_t index = 0; index < length; index += 4) {
        uint32_t group = 0;
        int digits = 0;
        for (int place = 0; place < 4; place++) {
            uint8_t value = values[(uint8_t)text[index + place]];
            if (text[index + place] == '=') {
                if (index + 4 != length || place < 2) return -1;
                group <<= 6;
            } else if (value == INVALID) {
                return -1;
            } else {
                group = (group << 6) | value;
                digits++;
            }
        }
        data[out++] = (uint8_t)(group >> 16);
        if (digits >= 3) data[out++] = (uint8_t)(group >> 8);
        if (digits == 4) data[out++] = (uint8_t)group;
    }
    return (long)out;
}

int main(int argc, char **argv) {
    size_t byte_count = argc > 1 ? (size_t)atoll(argv[1]) : DEFAULT_BYTES;
    long long rounds = argc > 2 ? atoll(argv[2]) : DEFAULT_ROUNDS;
    uint8_t *original = malloc(byte_count + 1);
    uint8_t *decoded = malloc(byte_count + 3);
    char *text = malloc(4 * ((byte_count + 2) / 3) + 1);
    uint8_t values[256];
    memset(values, INVALID, sizeof values);
    for (int digit = 0; digit < 64; digit++) values[(uint8_t)ALPHABET[digit]] = (uint8_t)digit;

    generate(original, byte_count);
    size_t text_length = 0, decoded_count = 0;
    long long verified = 0;
    for (long long round = 0; round < rounds; round++) {
        text_length = encode(original, byte_count, text);
        long count = decode(text, text_length, values, decoded);
        decoded_count = count < 0 ? 0 : (size_t)count;
        if (count >= 0 && decoded_count == byte_count && memcmp(decoded, original, byte_count) == 0)
            verified++;
    }

    printf("base64 bytes: %zu rounds: %lld\n", byte_count, rounds);
    printf("base64 encoded length: %zu\n", text_length);
    printf("base64 encoded checksum: %lld\n", (long long)fnv1a((const uint8_t *)text, text_length));
    printf("base64 decoded checksum: %lld\n", (long long)fnv1a(decoded, decoded_count));
    printf("base64 verified rounds: %lld\n", verified);
    return 0;
}
