# Stack frames in unoptimized builds

**Status:** step 1 is implemented (2026-12-09). Nothing else here is proposed.

## Problem

`blorp run` builds at `-O0`, and Clang gives every C local there its own
stack slot, even locals in sibling blocks. The emitter declared one local per
value, plus a copy for every ownership obligation, so deep recursion
overflowed much sooner than it should.

`toml.parse_value` before 7b2ca33b2 had a 16,512-byte frame. With that
library, 512 nested containers segfault in the default 8 MiB stack. To
reproduce, copy `standard_library/`, take `toml.brp` from `7b2ca33b2~1`,
compile a program that calls `toml.parse` with `--library-root` set to the
copy, and run:

```bash
clang -std=c11 -O0 -fstack-check -fstack-usage -c program.c -o program.o
```

`program.su` lists each frame by line; every generated function is one line,
and its source name is in a comment on it.

All frame figures below are Apple clang 21.0.0 on arm64 unless noted.

## Which temporaries dominated

Stack slots by kind before step 1, read from the `alloca`s of `-O0` LLVM IR:

| Kind | `parse_value` | the compiler's 6,266 compiled Blorp functions |
|---|---|---|
| Frame bytes | 16,512 | 7,212,016 |
| Owner copies (`blorp_owner_N`) | 41% | 22% |
| Clang's by-value argument copies | 1% | 19% |
| Constructed records and variants | 22% | 8% |
| Join and arm variables | 16% | 7% |
| Field and payload reads | 2% | 9% |
| Call results | 6% | 7% |
| Other locals | 2% | 14% |
| Not a local (spills, saved registers) | 10% | 13% |

The owner copies carried no information:

```c
const struct blorp_u_18 blorp_owner_10=blorp_vl_27;(void)blorp_owner_10;
```

Neither name was assigned again, and
[`verify.brp`](../blorp/src/common/codegen/verify/verify.brp) already proved that a
borrow, a stored payload, a return and a yield each name the value their owner
holds. An optimized build removes the copy.

## Step 1: emit no owner copy

The value is named wherever the owner was:

```c
-- before
const struct blorp_u_18 blorp_vl_27=...;(void)blorp_vl_27;
const struct blorp_u_18 blorp_owner_10=blorp_vl_27;(void)blorp_owner_10;
blorp_vl_17=blorp_owner_10;goto blorp_selection_17_done;

-- after
const struct blorp_u_18 blorp_vl_27=...;(void)blorp_vl_27;
blorp_vl_17=blorp_vl_27;goto blorp_selection_17_done;
```

- A transfer already carries its value, so emission prints that.
- A drop and a reuse release carry only the owner. `own` publishes one table,
  `OwnedFunction.owners`, each row a value and its type, and `verify` checks
  both against the instruction that introduces the owner. A table was chosen
  over a `ValueId` in `DropOwner` and `ReleaseForReuse`, which would have
  changed about 110 test sites against 28.

This rests on a rule the emitter keeps and no check enforces: **a value's C
variable is never assigned while an owner of that value is live.** Join
results, arm inputs and loop results are assigned on a yield or edge, before
any owner of them exists, and a recur assigns `blorp_h_*`, not the
per-iteration `blorp_vl_*`, which are `const`. The rule is recorded above
`append_local_name` in [`emit.brp`](../blorp/src/common/codegen/emit/emit.brp), and
any later slot reuse must keep it.

### Measured effect

On the unchanged compiler source, the new compiler's C is byte-identical to a
text rewrite of the old compiler's C that removes the 88,983 copies. The
compiler-wide frame figures below come from that rewrite of `build/blorp.c`.

| | Before | After |
|---|---|---|
| `parse_value` frame, arm64 | 16,512 | 8,800 (−47%) |
| `parse_value` frame, `-arch x86_64` | 14,792 | 7,960 (−46%) |
| Compiler's C, all frames, arm64 | 8.13 MB | 6.28 MB (−23%) |
| Compiler's C, largest frame, arm64 | 201,600 | 140,736 (−30%) |
| Compiler's C, largest frame, `-arch x86_64` | 133,048 | 77,576 (−42%) |
| Frames over 4 KiB, arm64 | 333 | 208 |
| Compiler's emitted C | 42.27 MB | 35.63 MB (−16%) |
| TOML probe's emitted C | 841,506 | 759,147 (−10%) |

The pre-7b2ca33b2 parser now runs 512 nested arrays and inline tables in
8 MiB: each level costs `parse_value` plus `parse_array`, 8,800 + 3,024
bytes instead of 16,512 + 4,208.

### Self-compile cost

Base 31b90179c against this change's code on an arm64 Mac (Mac16,12), seed
`blorp-seed-43e2a3e1f6f4`, stage 2 linked at `-O2`, with
`blorp/scripts/self-compile-cost <base> <change> --rounds 3 --stage2`. Raw
samples are under `build/self-compile-cost/31b90179c-41b21e024/`.

| Row | Base | Change | Difference |
|---|---|---|---|
| Fixed input, allocations | 16,377,575 | 16,270,497 | −0.65% |
| Fixed input, retired instructions | 18,125,564,804 | 17,730,191,604 | −2.18% |
| Fixed input, peak heap bytes | 238,493,825 | 230,847,361 | −3.21% |
| Own source, allocations | 16,377,575 | 16,258,762 | −0.73% |
| Own source, retired instructions | 18,111,355,949 | 17,720,795,594 | −2.16% |
| Stage 2, allocations | 16,377,575 | 16,377,575 | 0.00% |
| Stage 2, retired instructions | 18,166,641,726 | 18,199,554,860 | +0.18% |

The stage-2 compilers emit identical C (`757877fe0cbeeb2b`), so the compiler
built from the new C behaves as the one built from the old. It runs slightly
more instructions at `-O2`: the three samples of each side do not overlap, as
they also did not against 7b2ca33b2 (+0.11%). The cause is not identified. A
compiler built from this change's own C would carry both this and the saving
from emitting less C; the two together were not measured.

### Ceilings and results

| Ceiling, set before implementation | Result |
|---|---|
| Fixed-input allocations and instructions: no increase | −0.65%, −2.18% |
| Production lines under `src/`: at most +10 net | −11 net (+198/−209) |

Test lines are +85 net (+315/−230).

## Considered, not proposed

- **Join forwarding.** An inner join writes straight into the outer join's
  variable. After step 1 it takes `parse_value` from 8,800 to 6,512, but only
  1.7% more off the compiler's total, and the emitter has to pass destination
  names down. Worth revisiting if a real recursion needs it.
- **Sharing slots between sibling arms.** The bound is large (`parse_value`
  8,800 to about 2,900). The direct way, reusing a variable per type, does
  not reach it: Clang at `-O0` makes a hidden temporary for each struct
  assigned to an existing variable (a three-arm test: 368 bytes initialized,
  464 assigned).
- **Passing large records by pointer.** This removes Clang's by-value
  argument copies, 26% of the compiler's frame bytes after step 1, but
  changes the emitted calling convention.
- **`blorp run` at `-O1`.** `parse_value` falls to 272 bytes, but this trades
  away compile speed and does nothing for C the user builds at `-O0`.

## Limits of this evidence

- Linux and GCC frames were not measured. GCC shares slots between disjoint
  scopes, so expect a smaller gain there.
- Recursion depth stays bounded by the stack. Step 1 raises the bound; it
  does not remove it.
