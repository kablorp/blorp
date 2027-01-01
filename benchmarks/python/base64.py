"""Base64 benchmark over RFC 4648 section 4, using the base64 module's
b64encode and b64decode (CPython implements them in C through binascii).
The module shares its name with this file; the harness runs it from another
directory so the import finds the real one, as with json.py."""
import base64
import sys

DEFAULT_BYTES = 1000001
DEFAULT_ROUNDS = 1

# The buffer's generator: a 32-bit LCG, each byte being bits 16 to 23 of the
# state after it steps.
SEED = 12345
LCG_MULTIPLIER = 1664525
LCG_INCREMENT = 1013904223
STATE_MASK = 0xFFFFFFFF
BYTE_SHIFT = 16

FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
WORD_MASK = 0xFFFFFFFFFFFFFFFF


def generate(count):
    values = bytearray(count)
    state = SEED
    for index in range(count):
        state = (state * LCG_MULTIPLIER + LCG_INCREMENT) & STATE_MASK
        values[index] = (state >> BYTE_SHIFT) & 0xFF
    return bytes(values)


def fnv1a(values):
    """64-bit FNV-1a, printed as a signed integer like the other ports."""
    hash_value = FNV_OFFSET
    for value in values:
        hash_value = ((hash_value ^ value) * FNV_PRIME) & WORD_MASK
    return hash_value - (1 << 64) if hash_value >> 63 else hash_value


def argument_or(index, fallback):
    try:
        return int(sys.argv[index])
    except (IndexError, ValueError):
        return fallback


def main():
    byte_count = argument_or(1, DEFAULT_BYTES)
    rounds = argument_or(2, DEFAULT_ROUNDS)
    original = generate(byte_count)
    text = b""
    decoded = b""
    verified = 0

    for _ in range(rounds):
        text = base64.b64encode(original)
        decoded = base64.b64decode(text, validate=True)
        if decoded == original:
            verified += 1

    print("base64 bytes: %d rounds: %d" % (byte_count, rounds))
    print("base64 encoded length: %d" % len(text))
    print("base64 encoded checksum: %d" % fnv1a(text))
    print("base64 decoded checksum: %d" % fnv1a(decoded))
    print("base64 verified rounds: %d" % verified)


if __name__ == "__main__":
    main()
