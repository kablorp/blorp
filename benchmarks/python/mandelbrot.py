"""Mandelbrot benchmark after the Computer Language Benchmarks Game rules, run
on one thread: an N by N bitmap of the set over [-1.5, 0.5] by [-1, 1], at most
50 iterations of z = z^2 + c per pixel, 8 pixels per byte with the first pixel
in the high bit and zero padding at the end of each row. It prints the size,
the number of set pixels and a 32-bit FNV-1a checksum of the packed bytes
instead of writing the PBM file."""

import sys

MAX_ITERATIONS = 50
ESCAPE_RADIUS_SQUARED = 4.0
DEFAULT_SIZE = 200
PIXELS_PER_BYTE = 8
FNV_OFFSET_BASIS = 2166136261
FNV_PRIME = 16777619
HASH_MASK = 0xFFFFFFFF


def stays_bounded(cr, ci):
    zr = zi = zr_squared = zi_squared = 0.0
    for _ in range(MAX_ITERATIONS):
        zi = ((2.0 * zr) * zi) + ci
        zr = (zr_squared - zi_squared) + cr
        zr_squared = zr * zr
        zi_squared = zi * zi
        if (zr_squared + zi_squared) > ESCAPE_RADIUS_SQUARED:
            return False
    return True


def main():
    size = int(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_SIZE
    size_float = float(size)
    set_pixels = 0
    hash_value = FNV_OFFSET_BASIS

    for y in range(size):
        ci = ((2.0 * y) / size_float) - 1.0
        packed = 0
        in_byte = 0
        for x in range(size):
            cr = ((2.0 * x) / size_float) - 1.5
            packed = (packed << 1) | (1 if stays_bounded(cr, ci) else 0)
            in_byte += 1
            if in_byte == PIXELS_PER_BYTE:
                set_pixels += packed.bit_count()
                hash_value = ((hash_value ^ packed) * FNV_PRIME) & HASH_MASK
                packed = 0
                in_byte = 0
        if in_byte > 0:
            packed = (packed << (PIXELS_PER_BYTE - in_byte)) & 0xFF
            set_pixels += packed.bit_count()
            hash_value = ((hash_value ^ packed) * FNV_PRIME) & HASH_MASK

    print("mandelbrot size: %d" % size)
    print("mandelbrot set pixels: %d" % set_pixels)
    print("mandelbrot checksum: %d" % hash_value)


if __name__ == "__main__":
    main()
