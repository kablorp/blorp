/* Mandelbrot benchmark after the Computer Language Benchmarks Game rules, run
   on one thread: an N by N bitmap of the set over [-1.5, 0.5] by [-1, 1], at
   most 50 iterations of z = z^2 + c per pixel, 8 pixels per byte with the first
   pixel in the high bit and zero padding at the end of each row. It prints the
   size, the number of set pixels and a 32-bit FNV-1a checksum of the packed
   bytes instead of writing the PBM file. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* Keep every multiply and add rounded separately so all ports agree bit for bit. */
#pragma STDC FP_CONTRACT OFF

#define MAX_ITERATIONS 50
#define ESCAPE_RADIUS_SQUARED 4.0
#define DEFAULT_SIZE 200
#define PIXELS_PER_BYTE 8
#define FNV_OFFSET_BASIS 2166136261u
#define FNV_PRIME 16777619u

static int stays_bounded(double cr, double ci) {
    double zr = 0.0, zi = 0.0, zr_squared = 0.0, zi_squared = 0.0;
    for (int i = 0; i < MAX_ITERATIONS; i++) {
        zi = ((2.0 * zr) * zi) + ci;
        zr = (zr_squared - zi_squared) + cr;
        zr_squared = zr * zr;
        zi_squared = zi * zi;
        if ((zr_squared + zi_squared) > ESCAPE_RADIUS_SQUARED) return 0;
    }
    return 1;
}

int main(int argc, char **argv) {
    long long size = argc > 1 ? atoll(argv[1]) : DEFAULT_SIZE;
    double size_float = (double)size;
    long long set_pixels = 0;
    uint32_t hash = FNV_OFFSET_BASIS;

    for (long long y = 0; y < size; y++) {
        double ci = ((2.0 * (double)y) / size_float) - 1.0;
        unsigned packed = 0;
        int in_byte = 0;
        for (long long x = 0; x < size; x++) {
            double cr = ((2.0 * (double)x) / size_float) - 1.5;
            packed = (packed << 1) | (unsigned)stays_bounded(cr, ci);
            in_byte++;
            if (in_byte == PIXELS_PER_BYTE) {
                set_pixels += __builtin_popcount(packed);
                hash = (hash ^ packed) * FNV_PRIME;
                packed = 0;
                in_byte = 0;
            }
        }
        if (in_byte > 0) {
            packed = (packed << (PIXELS_PER_BYTE - in_byte)) & 0xFF;
            set_pixels += __builtin_popcount(packed);
            hash = (hash ^ packed) * FNV_PRIME;
        }
    }
    printf("mandelbrot size: %lld\n", size);
    printf("mandelbrot set pixels: %lld\n", set_pixels);
    printf("mandelbrot checksum: %u\n", hash);
    return 0;
}
