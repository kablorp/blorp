"""Generates the json benchmark input: one compact JSON document of about 27 MB.

Usage: python3 json.py OUTPUT_PATH

The bytes depend only on this file: the generator uses its own SplitMix64
stream and integer arithmetic for every random choice, never `random`, so every
Python version writes the same file. bench.sh regenerates the cached input when
this source changes.

The document is

    {"coordinates":[{"name":"abcdefgh 1234","opts":{"1":[1,true]},
                     "x":0.5,"y":0.25,"z":0.125}, ...],"info":"some info"}

with no whitespace and the keys of every object in sorted order, so that Go's
`json.Marshal`, which sorts map keys, writes the same text back. Each float is
`k / 2**53` for an integer k, written with Python's `repr` (the shortest
spelling that round-trips, which Go's encoder also produces). k is at least
2**40, so no float is below 2**-13: Python's `repr` and Go's encoder both write
such floats in plain decimal form instead of exponent form.
"""

import sys

ENTRY_COUNT = 230_000
SEED = 20261224
MASK_64 = (1 << 64) - 1
LETTERS = "abcdefghijklmnopqrstuvwxyz"
NAME_LETTERS = 8
NAME_DIGITS = 10_000
FLOAT_BITS = 53
FLOAT_MINIMUM_NUMERATOR = 1 << 40
FLOAT_DENOMINATOR = 1 << FLOAT_BITS
BATCH_ENTRIES = 10_000


class SplitMix64:
    def __init__(self, seed):
        self.state = seed & MASK_64

    def next(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK_64
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK_64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK_64
        return z ^ (z >> 31)

    def below(self, bound):
        # The modulo bias is about bound / 2**64, far below anything visible.
        return self.next() % bound


def random_float_text(rng):
    numerator = FLOAT_MINIMUM_NUMERATOR + rng.below(FLOAT_DENOMINATOR - FLOAT_MINIMUM_NUMERATOR)
    return repr(numerator / FLOAT_DENOMINATOR)


def entry_text(rng):
    letters = "".join(LETTERS[rng.below(len(LETTERS))] for _ in range(NAME_LETTERS))
    digits = "%04d" % rng.below(NAME_DIGITS)
    x = random_float_text(rng)
    y = random_float_text(rng)
    z = random_float_text(rng)
    return '{"name":"%s %s","opts":{"1":[1,true]},"x":%s,"y":%s,"z":%s}' % (
        letters,
        digits,
        x,
        y,
        z,
    )


def main():
    rng = SplitMix64(SEED)
    with open(sys.argv[1], "w", newline="", encoding="ascii") as out:
        out.write('{"coordinates":[')
        for first in range(0, ENTRY_COUNT, BATCH_ENTRIES):
            last = min(first + BATCH_ENTRIES, ENTRY_COUNT)
            batch = ",".join(entry_text(rng) for _ in range(first, last))
            out.write(("," if first else "") + batch)
        out.write('],"info":"some info"}')


main()
