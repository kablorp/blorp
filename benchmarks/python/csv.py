"""CSV Benchmark for Python

csv.reader is the C-accelerated `_csv` parser that ships with CPython, so this
column mostly measures native routines plus the per-record Python loop.

The file is named csv.py like the module it imports. That works because the
harness runs it from another directory; run it by hand with `python3 -P`.
"""
import csv
import sys

records = 0
quantity_sum = 0
amount_cents = 0
quoted_bytes = 0
category_counts = {}

with open(sys.argv[-1], encoding="utf-8", newline="") as handle:
    reader = csv.reader(handle)
    next(reader)
    for record in reader:
        records += 1
        quantity_sum += int(record[1])
        amount_cents += int(record[2].replace(".", ""))
        category_counts[record[3]] = category_counts.get(record[3], 0) + 1
        quoted_bytes += len(record[5].encode("utf-8"))

print(f"csv records: {records}")
print(f"csv quantity sum: {quantity_sum}")
print(f"csv amount cents: {amount_cents}")
for category in sorted(category_counts):
    print(f"csv category {category}: {category_counts[category]}")
print(f"csv quoted bytes: {quoted_bytes}")
