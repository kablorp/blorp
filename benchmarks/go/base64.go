// Base64 benchmark over RFC 4648 section 4, using encoding/base64's StdEncoding
// (padded). The Go standard library's codec is hand-tuned for 8-byte groups.
package main

import (
	"bytes"
	"encoding/base64"
	"fmt"
	"os"
	"strconv"
)

const (
	defaultBytes  = 1000001
	defaultRounds = 1

	// The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of
	// the state after it steps.
	seed          = 12345
	lcgMultiplier = 1664525
	lcgIncrement  = 1013904223
	byteShift     = 16

	fnvOffset = 0xcbf29ce484222325
	fnvPrime  = 0x100000001b3
)

func generate(count int) []byte {
	values := make([]byte, count)
	state := uint32(seed)
	for index := range values {
		state = state*lcgMultiplier + lcgIncrement
		values[index] = byte(state >> byteShift)
	}
	return values
}

func fnv1a(values []byte) int64 {
	hash := uint64(fnvOffset)
	for _, value := range values {
		hash = (hash ^ uint64(value)) * fnvPrime
	}
	return int64(hash)
}

func argumentOr(index int, fallback int) int {
	if index < len(os.Args) {
		if value, err := strconv.Atoi(os.Args[index]); err == nil {
			return value
		}
	}
	return fallback
}

func main() {
	byteCount := argumentOr(1, defaultBytes)
	rounds := argumentOr(2, defaultRounds)
	original := generate(byteCount)
	var text string
	var decoded []byte
	verified := 0

	for round := 0; round < rounds; round++ {
		text = base64.StdEncoding.EncodeToString(original)
		bytesBack, err := base64.StdEncoding.DecodeString(text)
		if err != nil {
			fmt.Fprintln(os.Stderr, "base64:", err)
			continue
		}
		decoded = bytesBack
		if bytes.Equal(decoded, original) {
			verified++
		}
	}

	fmt.Printf("base64 bytes: %d rounds: %d\n", byteCount, rounds)
	fmt.Printf("base64 encoded length: %d\n", len(text))
	fmt.Printf("base64 encoded checksum: %d\n", fnv1a([]byte(text)))
	fmt.Printf("base64 decoded checksum: %d\n", fnv1a(decoded))
	fmt.Printf("base64 verified rounds: %d\n", verified)
}
