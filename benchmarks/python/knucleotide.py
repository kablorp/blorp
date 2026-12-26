"""k-nucleotide Benchmark for Python

Written from the Computer Language Benchmarks Game's k-nucleotide rules, single
threaded: count every k-mer of the ">THREE" sequence in a dict, print the 1-mer
and 2-mer frequencies, then the counts of five fixed k-mers.
Percentages are integer arithmetic so every port prints the same digits.
"""
import sys

SPECIFIC = ("GGT", "GGTA", "GGTATT", "GGTATTTTAATT", "GGTATTTTAATTTATAGT")


def count_kmers(sequence, k):
    counts = {}
    for start in range(len(sequence) - k + 1):
        key = sequence[start : start + k]
        counts[key] = counts.get(key, 0) + 1
    return counts


def percentage(count, total):
    # count / total as thousandths of a percent, rounded half up.
    scaled = (count * 200000 + total) // (2 * total)
    return f"{scaled // 1000}.{scaled % 1000:03d}"


def frequencies(sequence, k):
    counts = count_kmers(sequence, k)
    total = len(sequence) - k + 1
    for key, count in sorted(counts.items(), key=lambda item: (-item[1], item[0])):
        print(f"{key} {percentage(count, total)}")
    print()


with open(sys.argv[-1], encoding="ascii") as handle:
    text = handle.read()

header = text.find(">THREE")
body = text[text.find("\n", header) + 1 :] if header >= 0 else ""
sequence = body.replace("\n", "").upper()

frequencies(sequence, 1)
frequencies(sequence, 2)
for kmer in SPECIFIC:
    print(f"{count_kmers(sequence, len(kmer)).get(kmer, 0)}\t{kmer}")
