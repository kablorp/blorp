#!/usr/bin/env python3
"""Write the bf benchmark's program text: `bf.py OUTPUT_PATH`.

The program is written for this benchmark (nothing is copied from a published
bf program). It uses only `+ - < > [ ] .`; the generator also scatters lower
case words with no command characters through it, which every interpreter must
ignore. The text is built from fixed counts with no randomness, so every
machine writes the same bytes.

Tape layout (cell numbers): 0 = outer counter, 1 = inner counter, 2 = x,
3 = y, 4 = scratch.

What it computes: OUTER_ROUNDS rounds, each running the inner loop
INNER_ROUNDS times. One inner pass adds 3 to x, then MIX_STEPS times adds one
of x and y into the other, alternating (y += x, x += y, y += x, ...). An
addition is the classic destructive copy: the source is emptied into the
target and the scratch cell, then the scratch cell is emptied back into the
source, so the loops run as many times as the source's value, about 128 on
average. After each round's inner loop the program prints x and y as two raw
bytes. All cells wrap modulo 256, and the outer counter starts at
256 - OUTER_ROUNDS by writing that many minus signs, which exercises wrapping
below zero.

Why the output is what it is: x and y are a pair of mod-256 running values
that carry on from round to round, so the 2 * OUTER_ROUNDS output bytes are
fixed by the constants below. With the constants as set the run executes about
2.9 * 10^8 operations once runs of `+`/`-` and `>`/`<` are folded.
"""

import sys

OUTER_ROUNDS = 200
INNER_ROUNDS = 250
MIX_STEPS = 4

OUTER_COUNTER = 0
INNER_COUNTER = 1
CELL_X = 2
CELL_Y = 3
SCRATCH = 4


class Writer:
    """Emits commands while tracking the pointer, so moves are written once."""

    def __init__(self):
        self.pieces = []
        self.pointer = 0

    def text(self, commands):
        self.pieces.append(commands)

    def goto(self, cell):
        step = cell - self.pointer
        self.pieces.append((">" if step > 0 else "<") * abs(step))
        self.pointer = cell

    def add_into(self, source, target):
        """target += source, leaving source unchanged, using SCRATCH."""
        self.goto(source)
        self.text("[-")
        self.goto(target)
        self.text("+")
        self.goto(SCRATCH)
        self.text("+")
        self.goto(source)
        self.text("]")
        self.goto(SCRATCH)
        self.text("[-")
        self.goto(source)
        self.text("+")
        self.goto(SCRATCH)
        self.text("]")


def write_program():
    writer = Writer()
    writer.text("count rounds " + "-" * (256 - OUTER_ROUNDS) + "\n")
    writer.text("[ ")
    writer.goto(INNER_COUNTER)
    writer.text("\nset up the inner counter " + "+" * INNER_ROUNDS + "\n")
    writer.text("[ run the inner loop ")
    writer.goto(CELL_X)
    writer.text("+++")
    for step in range(MIX_STEPS):
        if step % 2 == 0:
            writer.add_into(CELL_X, CELL_Y)
        else:
            writer.add_into(CELL_Y, CELL_X)
    writer.goto(INNER_COUNTER)
    writer.text("-")
    writer.text(" ]\nprint x and y ")
    writer.goto(CELL_X)
    writer.text(".")
    writer.goto(CELL_Y)
    writer.text(".")
    writer.goto(OUTER_COUNTER)
    writer.text("-")
    writer.text(" ]\n")
    return "".join(writer.pieces)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: bf.py OUTPUT_PATH")
    with open(sys.argv[1], "w", newline="\n") as output:
        output.write(write_program())


if __name__ == "__main__":
    main()
