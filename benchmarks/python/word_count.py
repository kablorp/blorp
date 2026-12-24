"""Word Count Benchmark for Python

str.split, str.lower and Counter run in C inside CPython, so this column mostly
measures the interpreter's native routines, not Python code.
"""
import sys
from collections import Counter

with open(sys.argv[-1], encoding="utf-8") as handle:
    text = handle.read()

words = text.split()
counts = Counter(word.lower() for word in words)
ranked = sorted(counts.items(), key=lambda item: (-item[1], item[0]))

print(f"word_count words: {len(words)} distinct: {len(ranked)}")
for word, count in ranked[:10]:
    print(f"{count} {word}")
