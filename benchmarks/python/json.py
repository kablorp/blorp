"""JSON Benchmark for Python

json.loads and json.dumps use the C speedups (_json) that ship with CPython, so
this column mostly measures native routines, not Python code.

The file is named json.py like the module it imports. That works because the
harness runs it from another directory; run it by hand with `python3 -P`.
"""
import json
import sys

with open(sys.argv[-1], encoding="utf-8") as handle:
    text = handle.read()

document = json.loads(text)
entries = document["coordinates"]
count = len(entries)


def scaled_mean(name):
    total = 0.0
    for entry in entries:
        total += entry[name]
    return round(total / count * 1e9)


rendered = json.dumps(document, separators=(",", ":"))

print(f"json coordinates: {count}")
print(f"json mean x: {scaled_mean('x')} y: {scaled_mean('y')} z: {scaled_mean('z')}")
print(f"json rendered bytes: {len(rendered.encode('utf-8'))}")
