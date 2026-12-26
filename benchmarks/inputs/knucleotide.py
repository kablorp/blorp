"""Generates the knucleotide benchmark input: a FASTA file with three sequences.

Usage: python3 knucleotide.py OUTPUT_PATH

Written from the published rules of the Computer Language Benchmarks Game's
fasta program: three sequences (">ONE Homo sapiens alu", ">TWO IUB ambiguity
codes", ">THREE Homo sapiens frequency") of 2n, 3n and 5n letters in lines of 60.
ONE repeats the 287-letter ALU sequence. TWO and THREE draw letters from a
cumulative probability table using one linear congruential generator that
continues across both (IM = 139968, IA = 3877, IC = 29573, seed 42).

The rules draw r = last / IM as a double and pick the first letter whose
cumulative probability is >= r. This generator does the same comparison in
integers, so every Python version writes the same bytes: probabilities are
integers in units of 1e-13, and "cumulative >= last / IM" becomes
"cumulative * IM >= last * PROBABILITY_SCALE". It differs from the doubles
version only where a cumulative double lands within rounding error of last / IM.
"""

import bisect
import sys

N = 1_500_000
LINE_LENGTH = 60
IM, IA, IC, SEED = 139968, 3877, 29573, 42
PROBABILITY_SCALE = 10**13

ALU = (
    "GGCCGGGCGCGGTGGCTCACGCCTGTAATCCCAGCACTTTGG"
    "GAGGCCGAGGCGGGCGGATCACCTGAGGTCAGGAGTTCGAGA"
    "CCAGCCTGGCCAACATGGTGAAACCCCGTCTCTACTAAAAAT"
    "ACAAAAATTAGCCGGGCGTGGTGGCGCGCGCCTGTAATCCCA"
    "GCTACTCGGGAGGCTGAGGCAGGAGAATCGCTTGAACCCGGG"
    "AGGCGGAGGTTGCAGTGAGCCGAGATCGCGCCACTGCACTCC"
    "AGCCTGGGCGACAGAGCGAGACTCCGTCTCAAAAA"
)

# Probabilities in units of 1e-13.
IUB = (
    ("a", 2700000000000), ("c", 1200000000000), ("g", 1200000000000),
    ("t", 2700000000000), ("B", 200000000000), ("D", 200000000000),
    ("H", 200000000000), ("K", 200000000000), ("M", 200000000000),
    ("N", 200000000000), ("R", 200000000000), ("S", 200000000000),
    ("V", 200000000000), ("W", 200000000000), ("Y", 200000000000),
)  # fmt: skip
HOMO_SAPIENS = (
    ("a", 3029549426680), ("c", 1979883004921),
    ("g", 1975473066391), ("t", 3015094502008),
)  # fmt: skip


class Table:
    def __init__(self, letters_and_probabilities):
        assert sum(p for _, p in letters_and_probabilities) == PROBABILITY_SCALE
        self.letters = [letter for letter, _ in letters_and_probabilities]
        self.thresholds = []
        total = 0
        for _, probability in letters_and_probabilities:
            total += probability
            self.thresholds.append(total * IM)


class Random:
    def __init__(self):
        self.last = SEED

    def letter(self, table):
        self.last = (self.last * IA + IC) % IM
        return table.letters[bisect.bisect_left(table.thresholds, self.last * PROBABILITY_SCALE)]


def write_lines(out, letters):
    for start in range(0, len(letters), LINE_LENGTH):
        out.write(letters[start : start + LINE_LENGTH] + "\n")


def main():
    random = Random()
    iub, homo_sapiens = Table(IUB), Table(HOMO_SAPIENS)
    with open(sys.argv[1], "w", newline="", encoding="ascii") as out:
        out.write(">ONE Homo sapiens alu\n")
        repeated = (ALU * (2 * N // len(ALU) + 1))[: 2 * N]
        write_lines(out, repeated)
        out.write(">TWO IUB ambiguity codes\n")
        write_lines(out, "".join(random.letter(iub) for _ in range(3 * N)))
        out.write(">THREE Homo sapiens frequency\n")
        write_lines(out, "".join(random.letter(homo_sapiens) for _ in range(5 * N)))


main()
