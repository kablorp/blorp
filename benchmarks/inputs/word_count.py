"""Generates the word_count benchmark input: about 40 MB of ASCII words.

Usage: python3 word_count.py OUTPUT_PATH

The bytes depend only on this file: the generator uses its own SplitMix64
stream and integer arithmetic, never `random` or floating point, so every
Python version writes the same file. bench.sh regenerates the cached input when
this source changes.

Words come from a fixed vocabulary of made-up lowercase words whose frequency
falls off as 1 / rank (Zipf-like), so a few words are very common and most are
rare. Each word is written in lower, upper or title case, and runs of one to
three ASCII whitespace characters (space, tab, newline) separate the words.
"""

import bisect
import sys

TARGET_BYTES = 40_000_000
VOCABULARY_SIZE = 30_000
SEED = 20261224
MASK_64 = (1 << 64) - 1
SEPARATORS = (" ", "\t", "\n")
# Frequency weights are floor(WEIGHT_SCALE / rank), kept as integers.
WEIGHT_SCALE = 1 << 40
SYLLABLES = (
    "ba", "be", "bi", "bo", "bu", "da", "de", "di", "do", "du", "fa", "fe", "fi",
    "ga", "ge", "go", "ka", "ke", "ki", "ko", "la", "le", "li", "lo", "lu", "ma",
    "me", "mi", "mo", "na", "ne", "ni", "no", "pa", "pe", "pi", "po", "ra", "re",
    "ri", "ro", "sa", "se", "si", "so", "su", "ta", "te", "ti", "to", "tu", "va",
    "ve", "vi", "za", "ze", "zo", "th", "sh", "ch", "st", "tr", "gr", "pl",
)  # fmt: skip
LOWER, UPPER, TITLE = 0, 1, 2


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
        # The modulo bias is about bound / 2**64, below 2**-20 for the largest
        # bound used here (the total weight, about 2**43.4).
        return self.next() % bound


def make_vocabulary(rng):
    words = []
    seen = set()
    while len(words) < VOCABULARY_SIZE:
        syllable_count = 1 + rng.below(4)
        word = "".join(SYLLABLES[rng.below(len(SYLLABLES))] for _ in range(syllable_count))
        if word not in seen:
            seen.add(word)
            words.append(word)
    return words


def main():
    rng = SplitMix64(SEED)
    vocabulary = make_vocabulary(rng)

    cumulative = []
    total_weight = 0
    for rank in range(1, VOCABULARY_SIZE + 1):
        total_weight += WEIGHT_SCALE // rank
        cumulative.append(total_weight)

    written = 0
    with open(sys.argv[1], "w", newline="", encoding="ascii") as out:
        pieces = []
        while written < TARGET_BYTES:
            word = vocabulary[bisect.bisect_right(cumulative, rng.below(total_weight))]
            style = rng.below(3)
            if style == UPPER:
                word = word.upper()
            elif style == TITLE:
                word = word.capitalize()
            separator = "".join(SEPARATORS[rng.below(3)] for _ in range(1 + rng.below(3)))
            pieces.append(word)
            pieces.append(separator)
            written += len(word) + len(separator)
            if len(pieces) >= 100_000:
                out.write("".join(pieces))
                pieces = []
        out.write("".join(pieces))


main()
