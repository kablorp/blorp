// Mandelbrot benchmark after the Computer Language Benchmarks Game rules, run
// on one thread: an N by N bitmap of the set over [-1.5, 0.5] by [-1, 1], at
// most 50 iterations of z = z^2 + c per pixel, 8 pixels per byte with the
// first pixel in the high bit and zero padding at the end of each row. It
// prints the size, the number of set pixels and a 32-bit FNV-1a checksum of
// the packed bytes instead of writing the PBM file.

package main

import (
	"fmt"
	"math/bits"
	"os"
	"strconv"
)

const (
	maxIterations       = 50
	escapeRadiusSquared = 4.0
	defaultSize         = 200
	pixelsPerByte       = 8
	fnvOffsetBasis      = uint32(2166136261)
	fnvPrime            = uint32(16777619)
)

// mul keeps a product rounded on its own: Go fuses x*y + z on arm64 unless the
// product is converted explicitly.
func mul(a, b float64) float64 { return float64(a * b) }

func staysBounded(cr, ci float64) bool {
	zr, zi, zrSquared, ziSquared := 0.0, 0.0, 0.0, 0.0
	for i := 0; i < maxIterations; i++ {
		zi = mul(mul(2.0, zr), zi) + ci
		zr = (zrSquared - ziSquared) + cr
		zrSquared = mul(zr, zr)
		ziSquared = mul(zi, zi)
		if (zrSquared + ziSquared) > escapeRadiusSquared {
			return false
		}
	}
	return true
}

func main() {
	size := defaultSize
	if len(os.Args) > 1 {
		if v, err := strconv.Atoi(os.Args[1]); err == nil {
			size = v
		}
	}
	sizeFloat := float64(size)
	setPixels := 0
	hash := fnvOffsetBasis

	for y := 0; y < size; y++ {
		ci := (mul(2.0, float64(y)) / sizeFloat) - 1.0
		packed := uint32(0)
		inByte := 0
		for x := 0; x < size; x++ {
			cr := (mul(2.0, float64(x)) / sizeFloat) - 1.5
			packed <<= 1
			if staysBounded(cr, ci) {
				packed |= 1
			}
			inByte++
			if inByte == pixelsPerByte {
				setPixels += bits.OnesCount32(packed)
				hash = (hash ^ packed) * fnvPrime
				packed = 0
				inByte = 0
			}
		}
		if inByte > 0 {
			packed = (packed << (pixelsPerByte - inByte)) & 0xFF
			setPixels += bits.OnesCount32(packed)
			hash = (hash ^ packed) * fnvPrime
		}
	}
	fmt.Printf("mandelbrot size: %d\n", size)
	fmt.Printf("mandelbrot set pixels: %d\n", setPixels)
	fmt.Printf("mandelbrot checksum: %d\n", hash)
}
