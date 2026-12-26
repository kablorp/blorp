// SHA-256 benchmark over FIPS 180-4, using crypto/sha256. On arm64 and amd64
// the package uses the CPU's SHA instructions when it finds them (ARMv8 SHA-2
// here), so this column measures hardware, not Go code. Round i hashes the
// buffer with round i-1's digest written over its first 32 bytes.
package main

import (
	"crypto/sha256"
	"fmt"
	"os"
	"strconv"
)

const (
	defaultBytes  = 1048576
	defaultRounds = 1

	// The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of
	// the state after it steps.
	seed          = 12345
	lcgMultiplier = 1664525
	lcgIncrement  = 1013904223
	byteShift     = 16
)

func argumentOr(index int, fallback int) int {
	if index < len(os.Args) {
		if value, err := strconv.Atoi(os.Args[index]); err == nil {
			return value
		}
	}
	return fallback
}

func main() {
	byteCount := max(argumentOr(1, defaultBytes), sha256.Size)
	rounds := argumentOr(2, defaultRounds)
	buffer := make([]byte, byteCount)
	state := uint32(seed)
	for index := range buffer {
		state = state*lcgMultiplier + lcgIncrement
		buffer[index] = byte(state >> byteShift)
	}

	digest := sha256.Sum256(buffer)
	for round := 1; round < rounds; round++ {
		copy(buffer, digest[:])
		digest = sha256.Sum256(buffer)
	}

	fmt.Printf("sha256 bytes: %d rounds: %d\n", byteCount, rounds)
	fmt.Printf("sha256 digest: %x\n", digest)
}
