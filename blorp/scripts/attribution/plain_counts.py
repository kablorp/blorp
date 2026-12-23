#!/usr/bin/env python3
"""Write the plain-count variant of Blorp generated C for the timing stage.

Usage: plain_counts.py IN.c OUT.c

Every atomic read-modify-write on a reference count becomes a relaxed load and store,
which is what a single-threaded runtime would do; the memory orders go with it. The one
other atomic add the normal build runs, `atomic_fetch_add` on the fs runtime's
temporary-name counter (once per written file), becomes plain too, so the timing stage
can require that the plain build has no atomic add at all. String literals are left
alone (see c_literals.py): they hold the runtime's own C, which the compiler under test
must still write unchanged.
"""
import os
import sys

# `python3 -I` leaves this script's directory off the module path.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c_literals  # noqa: E402

PLAIN_DEFINITIONS = r'''#include <stdatomic.h>
#define blorp_plain_fetch_add_explicit(p,v,order) ({ __typeof__(__c11_atomic_load((p),__ATOMIC_RELAXED)) blorp_old=__c11_atomic_load((p),__ATOMIC_RELAXED); __c11_atomic_store((p),blorp_old+(v),__ATOMIC_RELAXED); blorp_old; })
#define blorp_plain_fetch_sub_explicit(p,v,order) ({ __typeof__(__c11_atomic_load((p),__ATOMIC_RELAXED)) blorp_old=__c11_atomic_load((p),__ATOMIC_RELAXED); __c11_atomic_store((p),blorp_old-(v),__ATOMIC_RELAXED); blorp_old; })
#define blorp_plain_fetch_add(p,v) blorp_plain_fetch_add_explicit((p),(v),memory_order_seq_cst)
'''
RENAMES = [
    ("atomic_fetch_add_explicit(", "blorp_plain_fetch_add_explicit("),
    ("atomic_fetch_sub_explicit(", "blorp_plain_fetch_sub_explicit("),
    ("atomic_fetch_add(", "blorp_plain_fetch_add("),
]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1]) as handle:
        hidden, literals = c_literals.hide(handle.read())
    for atomic, plain in RENAMES:
        hidden = hidden.replace(atomic, plain)
    with open(sys.argv[2], "w") as handle:
        handle.write(PLAIN_DEFINITIONS + c_literals.restore(hidden, literals))


if __name__ == "__main__":
    main()
