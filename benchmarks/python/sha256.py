"""SHA-256 benchmark over FIPS 180-4, using hashlib.sha256, which CPython
backs with OpenSSL (and so with the CPU's SHA instructions where OpenSSL finds
them). Round i hashes the buffer with round i-1's digest written over its
first 32 bytes."""
import hashlib
import sys

DEFAULT_BYTES = 1048576
DEFAULT_ROUNDS = 1
DIGEST_BYTES = 32

# The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
# state after it steps.
SEED = 12345
LCG_MULTIPLIER = 1664525
LCG_INCREMENT = 1013904223
STATE_MASK = 0xFFFFFFFF
BYTE_SHIFT = 16


def argument_or(index, fallback):
    try:
        return int(sys.argv[index])
    except (IndexError, ValueError):
        return fallback


def main():
    byte_count = max(argument_or(1, DEFAULT_BYTES), DIGEST_BYTES)
    rounds = argument_or(2, DEFAULT_ROUNDS)
    buffer = bytearray(byte_count)
    state = SEED
    for index in range(byte_count):
        state = (state * LCG_MULTIPLIER + LCG_INCREMENT) & STATE_MASK
        buffer[index] = (state >> BYTE_SHIFT) & 0xFF

    digest = hashlib.sha256(buffer).digest()
    for _ in range(1, rounds):
        buffer[:DIGEST_BYTES] = digest
        digest = hashlib.sha256(buffer).digest()

    print("sha256 bytes: %d rounds: %d" % (byte_count, rounds))
    print("sha256 digest: %s" % digest.hex())


if __name__ == "__main__":
    main()
