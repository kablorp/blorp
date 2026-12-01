# The power operator

Plan revision 2, 2026-11-30, against origin/main `d5c424d59`. It folds in a
soundness review that covered the parser (2 blockers, 5 should-fixes, 4
nits), an ergonomics review (4 should-fixes, 6 nits), and a round-2
soundness check (one should-fix).

**Status:** approved, 2026-11-30: Keith accepted Q1 to Q3 ("Accept all").
One landing after W5 L0; no seed rotation. Landed as `72f7edbe6` on 2026-12-01
(see "Results").

## Problem

Blorp's only power is the Float function `pow`. Int and UInt8 have none,
and the operator a reader expects is rejected before parsing:

```blorp
func main():
    x = 2 ^ 3
```
```
main.brp:2:11: error: unsupported character
help: use ASCII function declarations and numeric literals, parameter names, or calls; keep -> adjacent
```

`**` gets "multiply, or call a power function", but Int has none. Power is
also the only arithmetic operation without a trait to give it an operator
and a generic bound (`standard_library/_base.brp:90-112`).

## Background

- **Keith's decisions, 2026-11-30:**
  - "we should have a trait -- do we? ... the trait should provide the ^
    operator".
  - On the proposal, "I think the proposal makes sense". The proposal was:
    - an `Exponentiable` trait whose member is `power`;
    - Int and Float implementations;
    - `^` binding tighter than `*` and grouping to the right;
    - a help for `**`.
  - "I think we should have E ^ x and drop the special function. Let's use
    ^ for the operator. Write the plan."

  His first note asked for `exponent` in place of `exp`. Dropping `exp`
  supersedes that.
- **The cost of dropping `exp`, measured before the decision.** `E ^ x` is
  C's `pow(E, x)`, and `E` is e rounded to a double. `pow` raises that
  rounding error to the x, so `E ^ x` drifts from e^x as |x| grows. The
  table compares `pow(M_E, x)` with `exp(x)` on macOS libm, at 100,000
  points per range:

  | Range | Results that differ | Worst error |
  | --- | --- | --- |
  | \|x\| ≤ 1 | 17% | 1 ulp |
  | \|x\| ≤ 10 | 85% | 5 ulps |
  | \|x\| ≤ 100 | 98% | 48 ulps |
  | \|x\| ≤ 700 | 99.8% | 334 ulps |

  The soundness review reproduced the table, and the probe's source is
  under "Testing". The compiler doesn't turn `E ^ x` back into `exp`: that
  would be a rewrite keyed on one constant's value, a heuristic that root
  `AGENTS.md` rules out.
- **Where operators live.** Check maps each operator to a trait the prelude
  designates, and calls its one member (`check/expressions.brp:1062-1151`).
  From `specialize` on, an operator is an ordinary call.
- **The precedent for the minus rule.** `-2.abs()` is rejected with "write
  (-2).abs() or -(2.abs()) to say which is meant" (`parse.brp:2381-2422`).

## Proposed solution

### The language

- **The operator.** `a ^ b` calls `Exponentiable.power(a, b)`. Both
  operands and the result are `Self`, as with the other six operators.
  `x.power(y)` works as a method, as `2.add(3)` does today.
- **Not XOR.** A reader from C, Rust, JS or Python reads `^` as XOR, and
  `a ^ b` on Ints compiles either way. The README says "`^` is a power, not
  exclusive or; that is `bit_xor` from `bits`".
- **Precedence.** `^` binds tighter than prefix `-` and looser than postfix,
  and groups to the right:
  - `2 ^ 3 ^ 2` is `2 ^ 9`, and `a * b ^ 2` is `a * (b ^ 2)`;
  - `x.abs() ^ 2` is `(x.abs()) ^ 2`;
  - `2 ^ -1` is accepted: the right operand is a prefix expression;
  - `a - b ^ 2` subtracts `b ^ 2`. That minus is binary, so it isn't
    ambiguous.
- **A minus directly before a power is rejected (Q1).** Maths and Python
  read `-x ^ 2` as -(x²); Excel and others read (-x)². Here `-2` folds into
  one literal and `-x` doesn't, so accepting the form would make `-2 ^ 2`
  equal 4 while `-x ^ 2` equals -4 for x = 2. Rejecting it follows
  `-2.abs()`'s precedent. The message spells the user's operands:

  ```
  main.brp:2:9: error: write -(x ^ 2) or (-x) ^ 2 to say which is meant
  help: '^' binds tighter than prefix '-', so a sign before a power is ambiguous
  ```

  An operand is spelled when it's a name or a literal, with any postfix
  operations as `first_postfix_spelling` writes them (arguments elided):
  `-x.abs() ^ 2` gives "write -(x.abs() ^ 2) or (-x.abs()) ^ 2". If either
  operand can't be spelled, both become `a` and `b`: "write -(a ^ b) or
  (-a) ^ b". Parentheses around the whole power, or around the negated
  operand, make it legal. `-(x) ^ 2` is still rejected, since its minus
  still stands directly before a power. So is `2 ^ -x ^ 2`, whose
  exponent is `-x ^ 2`.
- **Int (Q2).** Wraps like repeated `*`, so `2 ^ 63` is `INT_MIN` and
  `2 ^ 64` is 0, and `0 ^ 0` is 1. A negative exponent gives the exact
  power truncated toward zero, as `/` truncates:
  - 1 for base 1;
  - 1 or -1 for base -1, by the exponent's parity;
  - 0 for every other base, including 0, as division by zero gives 0.

  It never fails.
- **UInt8** has every arithmetic trait but `Negatable`, so it implements
  this one too, wrapping modulo 256.
- **Float** is C's `pow` with its IEEE special cases. Unlike `/` by zero,
  which gives 0, `0.0 ^ -1.0` is infinity, as `log(0.0)` is -infinity.
- **`E`.** `E: Float = 2.718281828459045`, the double nearest e, beside
  `PI` in `float.brp`, and imported like it: `float: E`. A type parameter
  named `E` coexists with it (probed).
- **`power` becomes a reserved free-function name (Q3).** A prelude trait
  member can't share a name with a free function in scope, so a user's
  `func add` already fails with "`add` is a method of the trait `Addable`,
  so no free function can share its name" (probed), and `func power` will
  too. Nothing in the repository
  declares one; `test_name_uses.brp:251` uses `power` as a module alias,
  which stays legal.
- **What goes:** `float.exp` with its builtin, and the free function `pow`.
  The builtin `float.pow` stays as Float's `power` body.
- **Teaching messages:**
  - `**` gets "write a ^ b for a power";
  - `^=` is rejected like `+=`: "'^=' is not supported yet", with "write x
    = x ^ 2".
- **Constants.** `3 ^ 2` folds at compile time (probed). A Float `^` gets
  today's libm error, "`float.pow` is not yet available while compiling a
  constant".

### Which phase owns what

The lexer owns the token and its messages. The parser owns the level and the
minus rule, which is syntactic (rule 8). Check maps `^` to
`Exponentiable.power`. Later phases don't change.

### Alternatives rejected

- **`-x ^ 2` as -(x²), with `-2 ^ 2` re-folded to match.** This is
  Python's reading. The fold would have to look past `^`, and a spreadsheet
  user still reads it the other way.
- **Int `power` as a C builtin,** which would wait for a seed rotation.
- **A negative Int exponent as an error or an Option.** Exponents are
  rarely literals, and principle 1 makes arithmetic infallible. Truncation
  matches `/`.

## Code

**The token,** `lex.brp:1008-1050`. `ASCII_CARET` is defined beside
`ASCII_PERCENT`, and `Caret` joins the symbol union (`syntax.brp:174`):

```blorp
-- Before
                    foreign_operator("**", "multiply, or call a power function")

-- After
                    foreign_operator("**", "write a ^ b for a power")
...
    else if text.byte_is(cursor, ASCII_CARET):
        if text.byte_is(next, ASCII_EQUALS):
            Err(error_at(text, cursor, cursor + 2, compound_assignment("^=", "write x = x ^ 2")))
        else:
            Ok(symbol(text, Caret, cursor, next))
```

**The operator,** `syntax.brp:368`:

```blorp
-- Closed arithmetic punctuation: `+ -` bind below `* / %`, which bind below
-- `^`. Canonical method selection belongs to Check; prefix `-` is
-- NegationExpression.
fixed union ArithmeticOperator:
    AddOperator
    SubtractOperator
    MultiplyOperator
    DivideOperator
    RemainderOperator
    PowerOperator
```

**The level,** `parse.brp`. `consume_prefix` (`:2331`) reaches operands
through `consume_power`. The rest is its own function, because a statement
line that begins with `(` skips `consume_prefix`
(`consume_parenthesized_line_value`, `:4369`) and must still see a `^`:

```blorp
-- `^` binds tighter than prefix `-` and groups to the right: its right
-- operand is a whole prefix expression, so `2 ^ 3 ^ 2` is `2 ^ (3 ^ 2)` and
-- `2 ^ -1` needs no parentheses. Recursion, not a loop: a chain of powers
-- is short.
private pure func consume_power(start: ParserState) -> Result[ParsedValue, Diagnostic]:
    base ?= start.consume_operand()
    base.consume_power_rest()


private pure func consume_power_rest(base: ParsedValue) -> Result[ParsedValue, Diagnostic]:
    if base.inline().and(base.next.at_caret()):
        exponent ?= base.next.shifted(1).consume_prefix()
        Ok(base.joined_arithmetic(PowerOperator, exponent))
    else:
        Ok(base)


private pure func consume_parenthesized_line_value(
    enclosed: ParsedEnclosed
) -> Result[LineForm, Diagnostic]:
    operand ?= enclosed.finish_enclosed_value()
    power ?= operand.consume_power_rest()
    multiplicative ?= power.consume_multiplicative_rest()
    ...
```

- `at_caret` matches `current_symbol()`, as `at_dot_dot` (`:607`) does.
- `joined_arithmetic` is the node `consume_arithmetic_rest` builds for one
  step, factored out so both levels share it.

The minus rule sits where each prefix minus ends:
- **`consume_arithmetic_negation`** (`:2453`) rejects an operand whose base
  is an `ArithmeticExpression(PowerOperator, ...)` with an empty
  `parentheses` list. A parenthesized power records its parentheses
  (`:3082`).
- **`fold_negative_literal`** (`:2383`) rejects a folded literal followed by
  `^`. On that error path only, it parses the exponent with
  `consume_prefix`, so the message can spell it. If that parse fails, as
  in `-2 ^ -x ^ 2` or `-2 ^ )`, its error is discarded and the minus error
  is reported in the `a`/`b` form, so the earliest error always wins.

`operand_spelling(value, names) -> Option[String]` spells a name or literal
with its postfix operations, and serves both sites.

**The trait,** `_base.brp:112`. The prelude's `_base` list
(`prelude.brp:20-27`) and the import lists of `int.brp`, `uint8.brp` and
`float.brp` gain `Exponentiable`:

```blorp
-- `a ^ b`. Float's is C's pow; Int's and UInt8's wrap as repeated `*` does.
trait Exponentiable:
    pure func power(base: Self, exponent: Self) -> Self
```

**Check** gets one arm wherever the six are listed:
- `expressions.brp:1151` (`PowerOperator: errors.ExponentiableTrait`),
  `:1075` (`canonical.power`), and the import list at `:32`;
- `traits.brp:92`, `:623` (binary shape), `:1125` (the designation, with
  `exponentiable_word` and `power_word`), the `power = None` initializer
  at `:1137-1148`, and `:1194`;
- `errors.brp:257`, `render.brp:200`, `model.brp:692` and `names.brp:169`.

The role stays optional, so a test's minimal `_base` without it still
compiles.

**Int,** `int.brp`, after `Modulable`. This body was compiled and run as a
free function; the soundness review checked `INT_MIN` bases and huge
exponents:

```blorp
-- Repeated squaring with wrapping `*`, so the result is the exact power
-- modulo 2^64. A negative exponent gives the exact power truncated toward
-- zero, as `/` truncates: only bases 1 and -1 have a whole reciprocal, and
-- 0 gives 0, as division by zero does.
implements Exponentiable for Int:
    pure func power(base: Self, exponent: Self) -> Self:
        if exponent < 0:
            if base == 1:
                1
            else if base == -1:
                if exponent % 2 == 0:
                    1
                else:
                    -1
            else:
                0
        else:
            var result = 1
            var factor = base
            var remaining = exponent

            while remaining > 0:
                if remaining % 2 == 1:
                    result = result * factor
                factor = factor * factor
                remaining = remaining / 2

            result
```

**UInt8,** `uint8.brp`. 256 divides 2^64, so Int's wrapped power wrapped
again to 8 bits is the exact power modulo 256. `wrap_to_uint8`'s comment
(`:77`), which says it never wraps, is reworded: it now does, by design.

```blorp
implements Exponentiable for UInt8:
    pure func power(base: Self, exponent: Self) -> Self:
        base.to_int().power(exponent.to_int()).wrap_to_uint8()
```

**Float,** `float.brp:156-168`. The module comment (`:3`, `:103`) loses
`exp` and `pow`:

```blorp
-- Before
pure func exp(value: Float) -> Float:
    builtin("float.exp")
...
pure func pow(base: Float, exponent: Float) -> Float:
    builtin("float.pow")

-- After
E: Float = 2.718281828459045
...
-- C's pow, with its IEEE special cases: anything to the power 0.0 is 1.0, and a
-- negative base to a power that is not whole is NaN. `E ^ x` drifts from e^x
-- as |x| grows, because E is rounded.
implements Exponentiable for Float:
    pure func power(base: Self, exponent: Self) -> Self:
        builtin("float.pow")
```

`Exponential` leaves `FloatUnaryFunction` (`syntax.brp:711`), along with its
label (`:842`) and its C name (`codegen/runtime/float.brp:72`).

**Format.** `arithmetic_text` (`format/flat.brp:164`) gains `PowerOperator:
"^"`. In `layout.brp:661`, `additive(operator) -> Bool` becomes
`operator_level(operator) -> ArithmeticLevel`, a three-case fixed union
(sum, product, power). With a Bool, a power would be walked as a link of a
product chain.

## Scope and non-goals

- **Production:**
  - `common/syntax/{lex,syntax,parse,names}.brp`, including the level
    comment at `parse.brp:2102`;
  - `common/analysis/check/{expressions,traits,errors,render,model}.brp`;
  - `common/codegen/runtime/float.brp`;
  - `format/{flat,layout}.brp` and `lsp/tokens.brp`.
- **Library:** `_base`, `prelude`, `int`, `uint8` and `float`.
- **Tests that move mechanically:**
  - dropping `float.exp` changes the builtin-label help text that
    `test_builtin_functions.brp:187`, `test_float_builtin_labels.brp:52`,
    `test_string_literals_syntax.brp:346` and
    `test_string_unit_labels.brp:18` expect, and changes
    `test_numeric_functions.brp:51`;
  - the symbol list in `test_lex.brp:147`, and `test_names.brp:583`;
  - the operator table (`:445`), malformed-trait case (`:520`) and
    `ARITHMETIC_SELECTIONS` in `test_arithmetic_operators.brp`, and
    `fixtures/arithmetic_traits/shapes.brp`.
- **Documentation:**
  - `blorp/README.md` (on origin/main):
    - a Power row in the precedence table (`:321-330`), and `^=` and
      `-x ^ 2` beside `-2.abs()` in the paragraph after it;
    - in the arithmetic paragraph: "Int `^` wraps at 64 bits like `*`, and
      `0 ^ 0` is 1. A negative exponent truncates toward zero like `/`, so
      `3 ^ -1` is 0, and only bases 1 and -1 give nonzero results." Also
      that there's no `power_checked`, and that a Float takes `x ^ 2.0`;
    - the Float functions (`:367-368`): `exp` and `pow` out, and `E` beside
      `PI`, with an example importing `float: E`, the not-XOR sentence,
      and "`E ^ x` is C's `pow` applied to `E`, which is e rounded to a
      double, so it drifts from e^x as |x| grows: up to 5 ulps for
      |x| ≤ 10 and 48 for |x| ≤ 100";
    - the operators table (`:1243-1256`) gains `Exponentiable.power`. Its
      paragraph names Int, UInt8 and Float, and calls `power` reserved like
      `add`. UInt8's "every arithmetic trait but `Negatable`" stays true,
      and the libm note covers Float `^`.
  - `standard_library/README.md`: the prelude text (`:59`, `:94`, `:351`) and
    the Float functions line (`:168`).
  - `grammar.ebnf`: the token list (`:58-61`), the precedence comment
    (`:526`), a `power_expr` level under `prefix_expr` (`:578`) with the
    minus restriction, and the label list (`:797`).
- **Not in scope:**
  - Float raised to an Int power: `x ^ 2` on a Float is a mismatch, as
    `x * 2` is today.
  - Checked power.
  - Int32 and Float32, which W5's L3 adds.
  - Libm in constants.
- **Follow-ups, recorded and not planned:**
  - a teaching help for other languages' function names (`exp`, `pow`,
    `len`), which the checker has no mechanism for;
  - an unknown-value help suggesting the import of `E` or `PI`;
  - relaxing the family conflict by receiver, freeing `power`, `add` and
    the rest as user function names.

## Risks and unknowns

- **Three parser paths must agree:** the negation, the literal fold and
  the parenthesized line. Each has tests and a mutation.
- **Library cost.** About 35 library lines are lexed and parsed by every
  program, at about 30 to 37 allocations a line. E2e ceilings that move
  are re-derived as G1's were.
- **Concurrent work.** W5 L0 edits `syntax.brp`, `check/` and the float
  projections, so this rebases onto it.

## Dependencies

- **W5 L0 lands first.**
- **No seed rotation.** The soundness review ran the pinned seed
  (`1ecf1a4690c8`) on `src/main.brp` with the changed library. It compiled,
  and its C was byte-identical to the unchanged library's, and so was
  hello world's. Nothing in `src` or the library calls `exp` or `pow`.
- **W5 L3** implements `Exponentiable` for Int32 and Float32, and gives
  `float32.brp` no `exp` or `pow`. Its plan gains that line when this
  lands.

## Testing

Write each test first and watch it fail; the narrow loop is the owning
suite (`blorp/AGENTS.md`, "Which gates a change runs").

- **Lex:** `^` is `Caret`; `^=` and `**` give the exact messages above.
- **Parse,** checking each tree, not only acceptance:
  - `a * b ^ 2`, `a ^ b * c`, and `2 ^ 3 ^ 2` grouping to the right;
  - `x.abs() ^ 2`, `2 ^ -1` and `a - b ^ 2`;
  - `-(x ^ 2)`, `(-x) ^ 2` and `(a ^ b) ^ c`, each also as a function
    body's final line, which takes the parenthesized-line path;
  - rejections with exact message, help and span:
    - `-x ^ 2`, `-2 ^ 2`, `-2.5 ^ 2.0` and `-x.abs() ^ 2` spell their
      operands;
    - `-(x) ^ 2` and `2 ^ -x ^ 2` are rejected too, the first in the
      `a`/`b` form;
    - `-2 ^ -x ^ 2` and `-2 ^ )` report the outer minus, in the `a`/`b`
      form.
- **Check:**
  - `"a" ^ "b"` gives "receiver does not implement Exponentiable";
  - `2 ^ 2.0` is a mismatch;
  - a `T: Exponentiable` function is called with Int, UInt8 and Float;
  - a user `func power` gets the family-conflict error.
- **Library** (`test/test_standard_library/`):
  - Int:
    - `0 ^ 0 == 1`, `2 ^ 10 == 1024` and `3 ^ 13 == 1594323`;
    - `2 ^ 63 == INT_MIN`, `2 ^ 64 == 0` and `INT_MIN ^ 3 == 0`;
    - `3 ^ INT_MAX == -6148914691236517205`;
    - `(-2) ^ 3 == -8` and `3 ^ -1 == 0`;
    - `1 ^ -5 == 1`, `(-1) ^ -3 == -1` and `(-1) ^ -4 == 1`;
    - `0 ^ -1 == 0`;
    - `INT_MAX ^ 2 == INT_MAX * INT_MAX`.
  - UInt8: `3 ^ 5 == 243`, `3 ^ 6 == 217`, `2 ^ 8 == 0` and
    `255 ^ 255 == 255`.
  - Float:
    - `E ^ 0.0 == 1.0`, `E ^ 1.0 == E` and `2.0 ^ 10.0 == 1024.0`;
    - `E ^ 1000.0` and `0.0 ^ -1.0` are infinity;
    - `(-8.0) ^ (1.0 / 3.0)` is NaN;
    - `log(E ^ 2.0)` is near 2.0.

    These replace the `exp` and `pow` cases in `test_float_functions.brp`.
- **End to end:**
  - `float/functions` uses `E ^ 0.0` and `2.0 ^ 10.0`, with unchanged
    output;
  - a constant `3 ^ 2` folds to 9;
  - a Float `^` in a constant gives the libm message.
- **Format:**
  - `a^b` prints as `a ^ b`;
  - parentheses survive in `(-x) ^ 2`, `-(x ^ 2)` and `(a ^ b) ^ c`;
  - a long `a * b ^ c * d` breaks only at `*`.
- **LSP:** `^` is coloured as an operator.
- **Mutations.** Prove each, then restore:
  - with `consume_power_rest` grouping to the left, the grouping test fails;
  - with the fold's rule removed, only the literal cases fail;
  - with the call to `consume_power_rest` removed from the parenthesized
    line, only the final-line tests fail;
  - with Int's negative branch returning 1, only its library cases fail.
- **The accuracy probe,** evidence for the README, not a test (`clang -O2
  exp_vs_pow.c -o exp_vs_pow -lm`):

  ```c
  #include <math.h>
  #include <stdint.h>
  #include <stdio.h>
  #include <string.h>
  /* Distance in units in the last place between two finite doubles of one sign. */
  static int64_t ulps(double a, double b) {
      int64_t x, y;
      memcpy(&x, &a, 8);
      memcpy(&y, &b, 8);
      return x > y ? x - y : y - x;
  }
  int main(void) {
      const double E = 2.718281828459045; /* M_E, the double nearest e */
      const double ranges[] = {1, 10, 100, 700};
      for (int r = 0; r < 4; r++) {
          int64_t worst = 0;
          long differ = 0, n = 0;
          for (double x = -ranges[r]; x <= ranges[r]; x += ranges[r] / 50000.0) {
              int64_t d = ulps(exp(x), pow(E, x));
              differ += d != 0;
              worst = d > worst ? d : worst;
              n++;
          }
          printf("|x| <= %g: %ld of %ld differ, worst %lld ulps\n",
                 ranges[r], differ, n, (long long)worst);
      }
      return 0;
  }
  ```

Then the full gate, `make -C blorp test INSTRUCTION_CHECK=on`, and Seed CI.

## Ceilings

Estimated from uncompiled sketches, so each is a growth-audit trigger. The
soundness review counted 110 to 130 production lines, before revision 2
added the line split, the spelling helper and the fold's look-ahead.

| Measure | Ceiling |
| --- | --- |
| Production (`blorp/src`) | at most +160 net |
| Library (`standard_library`) | at most +45 net |
| Fixed input | C identical; allocations and instructions each at most +0.1% |
| Hello world allocations | at most +2.5% |
| Tests | reported, allowed to grow as needed |

The seed run above left the compiler's C unchanged, so any fixed-input
difference stops the change until it's explained.

## Results

Landed as `72f7edbe6` on 2026-12-01, on `c7758c1f8`. The brief, logs and samples
are in the main checkout's ignored `build/games/power/`.

- **Setup:**
  - Apple M4, macOS 26 (Darwin 25.6.0), Apple clang;
  - seed `blorp-seed-ef89a0b4a403`;
  - other sessions' gates shared the machine.
- **Self-compile,** `self-compile-cost <base> <candidate> --rounds 5
  --fixed-input candidate`. The fixed input is the candidate's source,
  because the candidate drops `float.exp`, which the base's library declares.
  - The fixed-input C is identical, and allocations are +0.0088%.
  - Fixed-input instructions, against the +0.1% ceiling, from three
    five-round readings:
    - +0.074%, against `073485e66`;
    - +0.163%, against `35288b5a2`, taken while a gate ran;
    - +0.045%, also against `35288b5a2`.

    Each side's samples spread about 0.2%.
  - Before `consume_power_rest` tested the caret first, the reading was
    +0.109%: `and` is eager, so it called `inline()` on every operand.
  - Own source: allocations +0.25%, instructions +0.23% to +0.36%.
- **Hello world,** with strict-leak `-O0` test compilers, minimum of three:
  - allocations 40,950 to 41,648 (+1.70%; the ceiling is +2.5%);
  - instructions 444.5 M to 455.3 M (+2.4%). Swapping in only the new
    library gives +1.9%, so the parser's new level is about +0.5%.
- **Lines:**
  - production +248 −60 (+188 net), and library +52 net, both over the
    estimates;
  - tests +445 −59.

  The coordinator corrected the ceilings under the standing delegation on
  2026-12-01: production from +160 to +188, and the library from +45 to
  +52. The precedence level is about 35 of `parse.brp`'s lines. About 100
  are Q1's diagnostic, which spells the operands; the uncompiled sketch
  underestimated it.
- **e2e:** no ceiling moved, because method-family admission (`2c5c39450`)
  made a trait cheap to declare. Two runtime allocation counts moved:
  - the arithmetic-operators fixture, 64 to 72, for two added prints;
  - the integer oracle, 19 to 23, for four added strings.
- **Tests:**
  - eleven mutations, each failing its owning suite
    (`mut/results.txt`);
  - the accuracy probe gives 1, 5, 48 and 334 ulps.
- **Review:**
  - Two blockers, with one root cause. The implementer's squash onto a
    newer main had reverted `dfca0de70`, the private-variant construction
    help and its tests, and had deleted a ParallelList test. The
    coordinator restored both. A blame check of every removed line against
    main's recent commits then found nothing else reverted.
  - Two should-fixes. The long pattern line is one the formatter keeps, so
    it stays. The README's Float sentence, which had been folded into Int's
    overflow paragraph, now has its own place.
  - Four nits. The precedence row's wording and a test that `E ^` of minus
    infinity is 0 are fixed; two are kept.
- **Gates:** `make -C blorp test INSTRUCTION_CHECK=on` exited 0 on the final
  commit (299 suites, 4170 tests), and Seed CI run 46735479509 was green.

## Questions for Keith


- **Q1. A minus directly before `^`.** Decided: reject it, spelling
  both groupings. The alternative is Python's -(x²), which makes the
  literal fold look past `^`.
- **Q2. Int with a negative exponent.** Decided: truncate as `/` does,
  giving 1, ±1 or 0. The alternative, 0 for every negative exponent, is
  simpler but wrong for bases 1 and -1.
- **Q3. `power` becomes a reserved free-function name,** as `add`,
  `remainder` and `negate` are. Decided: accept it now, and record the
  family-conflict relaxation as the follow-up that frees all seven. The
  alternative is a rarer member name, such as `raised_to`, which reads
  worse at `x.raised_to(2.0)`.
