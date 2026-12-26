"""Generates the csv benchmark input: one RFC 4180 CSV file of about 66 MB.

Usage: python3 csv.py OUTPUT_PATH

The bytes depend only on this file: the generator uses its own SplitMix64
stream and integer arithmetic for every random choice, never `random`, so every
Python version writes the same file. bench.sh regenerates the cached input when
this source changes.

Line endings are LF, in the file and inside quoted fields. RFC 4180 asks for
CRLF, but Go's encoding/csv turns a CRLF inside a quoted field into LF, so only
LF reads back identically in every column.

The header is `id,quantity,amount,category,name,note` and every record has
those six fields:

    id        integer, counting up from 1
    quantity  integer 1..999
    amount    decimal with two places, 0.00..9999.99
    category  one of eight lowercase names
    name      two to four letters, then a space and a number; never quoted
    note      always quoted; a few words, and in some records a comma, a
              doubled quote or a line break (LF)

The note column is the only quoted one, so "the quoted text fields" of the
contract are the decoded notes: every column's parser drops the quotes and
undoubles `""`.
"""

import sys

RECORD_COUNT = 900_000
SEED = 20261225
MASK_64 = (1 << 64) - 1
LETTERS = "abcdefghijklmnopqrstuvwxyz"
CATEGORIES = ["alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel"]
WORDS = [
    "ready", "late", "paid", "open", "hold", "rush", "copy", "split",
    "return", "gift", "bulk", "retail", "trial", "renewal", "credit", "audit",
]
NOTE_WORD_MINIMUM = 3
NOTE_WORD_SPREAD = 6
NAME_LETTERS_MINIMUM = 2
NAME_LETTERS_SPREAD = 3
NAME_NUMBER_BOUND = 100_000
QUANTITY_BOUND = 999
AMOUNT_CENT_BOUND = 1_000_000
# Out of every NOTE_SPECIAL_ODDS notes, one has a comma, one a quote, one a line break.
NOTE_SPECIAL_ODDS = 8
BATCH_RECORDS = 10_000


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


def note_text(rng):
    count = NOTE_WORD_MINIMUM + rng.below(NOTE_WORD_SPREAD)
    words = [WORDS[rng.below(len(WORDS))] for _ in range(count)]
    if rng.below(NOTE_SPECIAL_ODDS) == 0:
        words.insert(rng.below(len(words) + 1), "a,b")
    if rng.below(NOTE_SPECIAL_ODDS) == 0:
        words.insert(rng.below(len(words) + 1), 'the "big" one')
    if rng.below(NOTE_SPECIAL_ODDS) == 0:
        at = rng.below(len(words) + 1)
        words[at:at] = ["first line\nsecond"]
    return '"' + " ".join(words).replace('"', '""') + '"'


def record_text(rng, identifier):
    letters = "".join(
        LETTERS[rng.below(len(LETTERS))]
        for _ in range(NAME_LETTERS_MINIMUM + rng.below(NAME_LETTERS_SPREAD))
    )
    cents = rng.below(AMOUNT_CENT_BOUND)
    return "%d,%d,%d.%02d,%s,%s %d,%s\n" % (
        identifier,
        1 + rng.below(QUANTITY_BOUND),
        cents // 100,
        cents % 100,
        CATEGORIES[rng.below(len(CATEGORIES))],
        letters,
        rng.below(NAME_NUMBER_BOUND),
        note_text(rng),
    )


def main():
    rng = SplitMix64(SEED)
    with open(sys.argv[1], "w", newline="", encoding="ascii") as out:
        out.write("id,quantity,amount,category,name,note\n")
        for first in range(1, RECORD_COUNT + 1, BATCH_RECORDS):
            last = min(first + BATCH_RECORDS, RECORD_COUNT + 1)
            out.write("".join(record_text(rng, identifier) for identifier in range(first, last)))


main()
