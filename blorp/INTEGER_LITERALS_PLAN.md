# Hexadecimal, binary and separated number literals

Status: decided by Keith on 2026-12-08 in conversation; this plan records the
design and the coordinator's choices on the small points, for review before
implementation.

## Decisions

- **Separators (Keith):** `_` may group digits in any number literal:
  `1_000_000`, `0xFFFF_FFFF`, `0b1010_0101`, `6.022_140_76e23`.
- **Two new bases (Keith):** `0x` for hexadecimal and `0b` for binary.
- **A hex or binary literal is an ordinary integer literal (Keith).** It takes
  its type from context exactly as a decimal literal does. It is not a type,
  and nothing converts it.
- **The bit-pattern rule, for hex and binary only (Keith):**
  - A hex or binary literal names bits.
  - It fits a type that has at least as many bits as the literal needs.
  - In a signed type, a pattern that reaches the top bit is negative:
    `0xFFFF_FFFF` is -1 as an `Int32`.
  - Decimal literals still must fit the type's range as values.
- **Under a minus, a literal is a value (Keith):** `-0x80` is -128, and a
  negated literal must fit as a value, whatever its base.
- **Errors state the width (Keith):** `0xFFF needs 12 bits, but UInt8 has 8`.
- **Coordinator's choices, open to Keith's override:**
  - **Prefix case:** the prefix is lowercase only; `0X1F` is rejected with
    help.
  - **Digit case:** hex digits may be either case, and the formatter keeps
    them as written.
  - **Leading zeros:** they are allowed after a prefix (`0x00FF`,
    `0b0000_0011`), since they show a width. Decimal still rejects them.
  - **Left out:** octal, literal suffixes, and byte or character literals,
    until a consumer needs them.

## The problem

Blorp spells integers only in decimal. A value that is really a bit pattern
loses its meaning, or cannot be written at all:

```blorp
-- string.brp: the FNV-1a offset basis is 0xCBF29CE484222325, which is above
-- INT_MAX, so it is written as its signed reinterpretation.
private STRING_HASH_BASIS: Int = -3750763034362895579

-- dict.brp: the golden-ratio constant 0x9E3779B97F4A7C15.
private HASH_SPREAD: Int = -7046029254386353131

-- _sha_blocks.brp: a 32-bit mask.
WORD_MASK: Int = 4294967295

-- display_width.brp: UTF-8 lead-byte limits; the leading 1 bits are the meaning.
private TWO_BYTE_LEAD_LIMIT: Int = 224
```

The SHA-1 and SHA-256 round constants are spelled as hex text and converted
while compiling by `hex_words` in `_sha_blocks.brp`. `WEB_FOUNDATIONS_PLAN.md`
records that this is "since Blorp has no hexadecimal literal".

To reproduce, on main:

```blorp
func main():
    mask = 0xFF
```

The output today is an error at `2:12`, `numeric literals cannot have
suffixes or separators`, from the lexer's `NUMERIC_SUFFIX`, because the `x`
reads as a suffix.

## The rules

### Lexing

A number token starts at a decimal digit, as today.

- **The prefix decides the base.** `0x` starts a hexadecimal run, whose digits
  are `0`–`9`, `a`–`f` and `A`–`F`. `0b` starts a binary run of `0` and `1`.
  Anything else is decimal.
- **Hex and binary branch before the exponent check** (`numeric_token`,
  `lex.brp` around line 942). In `0x1E5` the `E` is a digit, and hex and
  binary literals have no fraction or exponent.
- **Separators:** `_` may stand between two digits of the literal's base,
  anywhere in a decimal, hex or binary integer, and in a Float's integer part,
  fraction and exponent.
  - `1_000.000_1` and `1e1_0` are accepted.
  - The separator check runs before the suffix check, because `_` is an
    `IdentifierByte`.
  - `1_`, `1__0`, `0x_FF`, `0xFF_`, `1_.5`, `1_e5` and `1e_5` all report the
    separator error.
  - `_1` is a name, as today.
  - `0_1` is a decimal with a leading zero, and its error is unchanged.
- **Classifying a bad character.** The rule for the character that ends a
  digit run:
  - **A decimal digit outside the base** is a digit error: the `2` in `0b102`.
  - **A letter directly after the prefix** is a digit error: `0xG1`, `0bar`.
  - **A letter after at least one valid digit** is the suffix error: `0xFFu8`,
    `0xFFg`, `0b1e5`, `1u8`.
- **Uppercase prefixes:** `0X` and `0B` are rejected with help to write them
  in lowercase.
- **Octal:** `0o` is rejected by name rather than as a suffix on `0`.
- **Dots after a literal.** After a hex or binary literal, a dot follows
  today's `dotted` rule for integers:
  - `0..n` is a range;
  - `0xFF.abs()` is a UFCS call;
  - `0xFF.5` and `0x1.8p3` are rejected: hexadecimal and binary literals have
    no fraction.

The token keeps its spelling in `IntegerLiteral(String)`, as today. The parser
strips separators where it converts a value: in `integer_value`, `float_value`,
and the exponent digits behind `exponent_token`. The formatter prints literals
from the source text (`flat.brp`'s `number_text`). It also re-reads spellings
in `operand_spelling` and `literal_spelling` (`parse.brp` around lines
2541–2563), so the base, digit case and separators survive formatting with no
change there.

### Parsing: the written form, kept until checking

Today the parser turns every literal into a signed `Int`, and the checker
range-checks that `Int` against the type. The bit-pattern rule needs to know,
until the type is fixed, whether the literal names bits and how many it needs.
So the parser publishes the written form:

```blorp
---
An integer literal before checking gives it a type. A decimal literal, and any
literal under a folded minus, is a signed value, which must fit the type. A
hexadecimal or binary literal is a bit pattern, which fits any type with at
least `bit_count` bits; in a signed type, a pattern that reaches the top bit is
negative.
---
fixed union IntegerLiteral:
    SignedLiteral(Int)
    BitPatternLiteral(BitPattern)


fixed record BitPattern {
    -- The bits, wrapped into 64: `0xFFFF_FFFF_FFFF_FFFF` is -1.
    bits: Int,
    -- The position of the highest 1 bit, plus one; 0 for a zero. Leading
    -- zeros do not count, so `0x00FF` needs 8.
    bit_count: Int
}
```

The two variants carry different facts, so this is not a `Bool` plus an
`Option`. Where the parser uses it:

- **Expressions:** `IntegerExpression(Int)` becomes
  `IntegerExpression(IntegerLiteral)` in the parsed syntax.
  - Synthesized literals, such as `IntegerExpression(entries.length())` in
    `expressions.brp`, are `SignedLiteral`.
- **Patterns:**
  - Today `LiteralPattern` (`syntax.brp` around line 1149) is shared by parsed
    and checked patterns. Emission (`emit.brp:3624`), evaluation
    (`evaluate.brp:1558`) and verification (`verify.brp:4248`) read its
    `ExactInt(Int)`.
  - So the parsed pattern gets its own literal, `ParsedLiteralPattern`, with
    `ParsedExactBytes(...)` and `ParsedExactInt(IntegerLiteral)`.
  - Checking resolves it into the unchanged checked `ExactInt(Int)`, and no
    later phase changes.
  - The negative pattern path (`negative_literal_pattern`, `parse.brp:4335`)
    yields `ParsedExactInt(SignedLiteral)`.
  - `ParsedExactBytes` is wired through `patterns.brp:21` and
    `flat.brp:63,326`.
- **Ranges:**
  - A decimal literal above `INT_MAX` is rejected while parsing, as today.
  - A pattern of more than 64 bits is rejected while parsing, with an error
    that names the bit count.
- **A folded minus** (`consume_minus`, `parse.brp` around line 2415) produces a
  `SignedLiteral`. For a pattern it folds only when the value fits an `Int`:
  - **`bit_count < 64`:** the result is `0 - bits`.
  - **`bits == INT_MIN`:** this is `-0x8000_0000_0000_0000`, so the result is
    `INT_MIN`.
  - **Any other 64-bit pattern** gets the parser's existing out-of-range error.
    Example: `-0xFFFF_FFFF_FFFF_FFFF`, whose wrapped bits are -1 and would
    otherwise negate to +1.

### Checking: one function resolves the value, once

```blorp
-- The value `literal` has in `format`, or why it does not fit. A bit pattern
-- of exactly the format's width has the top bit set: in Int32 it is negative,
-- and in Int its wrapped bits already are.
pure func literal_value(
    literal: IntegerLiteral,
    format: IntegerFormat
) -> Result[Int, LiteralMisfit]:
    match literal:
        SignedLiteral(value):
            if integer_fits(format, value):
                Ok(value)
            else:
                Err(ValueOutOfRange(value))
        BitPatternLiteral(pattern):
            if pattern.bit_count > format.bit_width():
                Err(PatternTooWide(pattern.bit_count))
            else:
                match format:
                    Int32Format:
                        if pattern.bit_count == INT32_BITS:
                            Ok(pattern.bits - INT32_MODULUS)
                        else:
                            Ok(pattern.bits)
                    UInt8Format | Int64Format:
                        Ok(pattern.bits)
```

`LiteralMisfit` maps one-to-one onto the two check errors,
`IntegerLiteralOutOfRange` and `IntegerPatternTooWide`. Every caller (an
expression, a freeze, a pattern, a declared local) turns a misfit into a check
error in one shared helper, so the choice of error never drifts between
callers.

`bit_width` goes beside `integer_limits` on `IntegerFormat`. Nothing
subtracts 2^64, so the 64-bit case needs no special arithmetic.

The value is resolved once, when the format is known, and the checked program
holds an `Int` from then on. The checker carries a literal through four
places:

- **`DeferredInteger` and `AcceptedInteger`** (`constructors.brp:1797`,
  `inference.brp:202`) carry the `IntegerLiteral` while the format is open.
  - They are converted to `Int` today at `expressions.brp:2739`, before the
    format is known, and must not be.
  - `literal_default` (`inference.brp:1809`) resolves an unconstrained literal
    as `Int64Format`.
- **`LiteralInteger` stays `Int`, and each literal resolves exactly once.**
  - A literal whose format is known resolves in `plan_integer_literal`
    (`expressions.brp:1331`) and goes straight to `LiteralInteger`. It never
    becomes `AcceptedInteger`.
  - A deferred one resolves where it is frozen (`expressions.brp:5265`), the
    way `AcceptedFloat` already is.
  - `finish_pending_value` (`:5373`) then has no range check left to make.
- **`DeclaredInteger`** (`errors.brp:96`) carries the value resolved in the
  local's declared format, for the help on a later mismatch.
- **Tuple indices** (`expressions.brp:2147`) resolve their literal as
  `Int64Format`, so `t[0x1]` is index 1.
- **Patterns** resolve `ParsedExactInt` with `literal_value` against the
  scrutinee's format. This replaces `fits` and the `ExactInt` error at
  `patterns.brp:906-926`.

Lowering, specialization, constant evaluation, verification and emission read
only checked values, and do not change.

The worked table, which the checker's tests cover cell by cell:

| Literal | `UInt8` | `Int32` | `Int` |
|---|---|---|---|
| `0b11` | 3 | 3 | 3 |
| `0b1_1111_1111` | needs 9 bits | 511 | 511 |
| `0xFFF` | needs 12 bits | 4095 | 4095 |
| `0x00FF` | 255 | 255 | 255 |
| `0xFFFF_FFFF` | needs 32 bits | -1 | 4294967295 |
| `0x8000_0000` | needs 32 bits | -2147483648 | 2147483648 |
| `0xCBF2_9CE4_8422_2325` | needs 64 bits | needs 64 bits | -3750763034362895579 |
| `-0x80` | does not fit | -128 | -128 |
| `-0xFFFF_FFFF` | does not fit | does not fit | -4294967295 |
| `-0x8000_0000_0000_0000` | does not fit | does not fit | -9223372036854775808 |
| `-0xFFFF_FFFF_FFFF_FFFF` | parse error | parse error | parse error |

### Error messages

Each message has its exact text and span checked by a test. They follow the
lexer's existing style: the message states the fact, and the help says what to
write.

| Case | Message | Help |
|---|---|---|
| `0x`, `0b` | `0x needs hexadecimal digits` / `0b needs binary digits` | `write digits after the prefix, such as 0xFF` / `0b1010` |
| `0xG1`, `0bar` | `G is not a hexadecimal digit` / `a is not a binary digit` | `hexadecimal digits are 0 to 9 and A to F` / `binary digits are 0 and 1` |
| `0b102` | `2 is not a binary digit` | `binary digits are 0 and 1` |
| `0X1F`, `0B1` | `write the prefix in lowercase` | `write 0x1F` / `write 0b1` |
| `0o17` | `octal literals are not supported` | `write 0xF, 0b1111 or 15` |
| `1__0`, `1_`, `0x_FF`, `1_e5` | `an underscore goes between two digits` | `write 1_000, 0xFFFF_FFFF or 0b1010_0101` |
| `0xFF.5`, `0x1.8p3` | `hexadecimal and binary literals have no fraction` | `write a Float in decimal, such as 12.0` |
| `0xFFu8`, `1u8` | `numeric literals cannot have suffixes` | `a literal takes its type from its context, as in mask: UInt8 = 0xFF` |
| `007` | `integer literals cannot have leading zeros` | `write 7; Blorp has no octal, and only 0x and 0b literals keep leading zeros` |
| 65+ bits | `this literal needs 65 bits, but the widest integer, Int, has 64` | `write at most 16 hexadecimal or 64 binary digits after leading zeros` |
| too wide | `this literal needs 12 bits, but UInt8 has 8` | `UInt8 holds 0x00 to 0xFF; use Int32 or Int for a wider pattern` |

More detail on these messages:
- **`NUMERIC_SUFFIX` changes.** The message drops "or separators", and the
  help stops forbidding underscores.
- **The "too wide" error** is a new `IntegerPatternTooWide(Int, IntegerFormat)`
  carrying the bit count. It points at the literal by its span, so it needs no
  spelling.
  - Its help depends on the format. For `Int32` it is `Int32 holds 0x0000_0000
    to 0xFFFF_FFFF; use Int for a wider pattern`.
  - `Int` cannot get here, because the parser has already rejected patterns
    over 64 bits.
- **A negated literal that doesn't fit** keeps the existing
  `IntegerLiteralOutOfRange` message and help.

### Formatting, the LSP and the grammar

- **Formatter:** no change. A test checks that it keeps `0xCbF2`, `0b0011`,
  `1_000` and `1_000.000_1` as written.
- **LSP:** no change. Its tokens classify `IntegerLiteral` as a number, and a
  semantic-token test covers a hex literal.
- **Grammar:** `grammar.ebnf` gains `hex_integer`, `binary_integer` and the
  separator rule. Its lexical notes change, including lines 41 and 47, which
  say "no separators". `test/test_grammar` checks conformance.
- **README:** "Numbers and operators" drops "hexadecimal and digit separators
  are rejected" and adds:

  > Hexadecimal (`0xFF`) and binary (`0b1010`) literals name bits, and `_`
  > may separate the digits of any number: `1_000_000`, `0xFFFF_FFFF`. A hex
  > or binary literal fits any type with enough bits, so `0xFF` is 255 as a
  > `UInt8` or an `Int`. Leading zeros don't count: `0x00FF` needs 8 bits. In
  > a signed type, a pattern that reaches the top bit is negative:
  > `0xFFFF_FFFF` is -1 as an `Int32` but 4294967295 as an `Int`. A decimal
  > literal, or any literal under a minus, is a value that must fit:
  > `-0x80` is -128, and `-0xFFFF_FFFF` does not fit an `Int32`. There are
  > no octal, suffix or hexadecimal Float forms. The `hex` module is
  > different: it converts hex text to `Bytes` while a program runs.

## First consumers

These go in a second commit in the same landing, measured separately:

- `string.brp`: `STRING_HASH_BASIS: Int = 0xCBF2_9CE4_8422_2325`, and the
  prime as `0x100_0000_01B3`.
- `dict.brp`: `HASH_SPREAD: Int = 0x9E37_79B9_7F4A_7C15` and
  `HASH_COMBINE_PRIME`.
- `_sha_blocks.brp`:
  - `WORD_MASK: Int = 0xFFFF_FFFF`;
  - the SHA-1 and SHA-256 round constants as `List[Int]` literals of hex
    words, as FIPS 180-4 prints them;
  - `hex_words` deleted if nothing else uses it.
- `display_width.brp`: the lead-byte limits as `0b1000_0000`, `0b1110_0000`
  and `0b1111_0000`.

Each rewrite keeps the generated C identical, except the SHA constants: their
computation moves from evaluation to literals, so their compile cost is
reported.

**`string.brp` and `dict.brp` wait for a seed rotation.** The compiler
imports both, so the pinned seed compiles them, and the seed rejects `0x`
(`dict.brp:17:35: error: numeric literals cannot have suffixes or
separators`). Step 2 rewrites the other two modules; the two waiting
rewrites are kept as a patch in the landing's worktree, under
`build/integer-literals/step2b/`, for the first rotation after this lands.
The seed pinned on 2026-12-21 accepts `0x`, and `CLEANUP_PLAN.md` L2 made both
rewrites, with identical C.

## Acceptance

Run `make -C blorp test` on the landing commit, and dispatch `blorp.yml`,
because the change touches `src/` and `standard_library/`. Beyond that:

1. **Lexer suite** (`test/test_common/test_syntax/test_lex/`, a new
   `test_number_literals.brp`):
   - tokens and spans for every accepted form, including `0x1E5`,
     `1_000.000_1`, `1e1_0` and `0xFF.abs()`;
   - every lexical error in the table, with exact text and span, and the
     classification rule's three cases;
   - `0..10`, `0x0..0xF` and `1.5.identity()`.
2. **Parser suite:**
   - `IntegerLiteral` for each form;
   - `bit_count` for `0x00FF` (8), `0x0` (0) and 64-bit patterns;
   - the 65-bit error;
   - the minus folds: `-0b1`, `-0x8000_0000_0000_0000` and
     `-0xFFFF_FFFF_FFFF_FFFF`;
   - `ParsedExactInt` in patterns.
3. **Checker suite:**
   - every cell of the worked table, for an annotated literal, a deferred
     literal through an operand, a list element, a tuple index and a `match`
     pattern;
   - both "too wide" helps, with exact text.
4. **End to end:** a native fixture prints these, with the expected stdout:
   - `0xFFFF_FFFF` as an `Int32` and as an `Int`;
   - `0xFF` as a `UInt8`;
   - `0xCBF2_9CE4_8422_2325`;
   - `1_000_000`;
   - `1_000.5`;
   - a match on `0x7F`.
5. **Formatter:** a fixture that keeps every spelling.
6. **Mutations, each caught by a named test:**
   - drop the `Int32` subtraction;
   - test `>=` instead of `>` against the width;
   - count leading zeros in `bit_count`;
   - fold every 64-bit pattern under a minus;
   - accept `1__0`;
   - accept `0X`;
   - apply the bit-pattern rule to `SignedLiteral`;
   - default an unconstrained pattern to `Int32`.

## Costs

The ceilings are set before implementation and measured with
`blorp/scripts/self-compile-cost`, `--rounds 3`, on the final commit of each
step:

- **Self-compile, fixed input:**
  - allocations ≤ +0.1%;
  - instructions ≤ +0.3%;
  - C identical for step 1, since no compiler source uses the new forms.
- **Hello-world compile allocations:** within ±10 of main.
- **Production lines in `blorp/src`:** a growth audit at +340.
  - The estimate is about 120 in the lexer, 70 in the parser, 40 in the syntax
    model, 70 in checking and 40 in rendering.
  - It is estimated from this sketch, not a spike, so exceeding it stops the
    change for an audit rather than rejecting it.
- **Growth audit, 2026-12-08 (coordinator, routine correction):** the
  ceiling moves from +340 to +480 net production lines.
  - Step 1's first build measured +520 net: lexer +259, parser +140, syntax
    model +29, checking +76, rendering +16.
  - Most of the miss is the estimate itself, which was sketched rather than
    spiked, plus the formatter's one-call-per-line chains. The rest was three
    computed help texts.
  - Those helps are cut to fixed text: octal conversion, leading-zero
    `write 7`, and the uppercase prefix. Decimal and prefixed literals also
    share one dot check. Together these come to about +445.
  - **Accepted deviations:**
    - known-format literals resolve into a new `ResolvedInteger(Int)` while
      planning, so their misfits are reported earlier than today's range
      check;
    - the separator error points at the underscores;
    - a decimal digit after a separator in a prefixed literal (`0b1_2`) gets
      the digit error.
- **Step 2 (consumers):** report the compile instructions of a program that
  imports `sha256`, before and after. No ceiling is set, because the
  direction is expected to be down.

## Results

Apple M4, macOS 26.7.1, Apple clang 21.0.0. Raw samples are under
`build/integer-literals/` (ignored) in the landing's worktree.

- **Step 1,** after review and replayed on main `d2ee6d390`, whose `length`
  counts code points, `self-compile-cost d2ee6d390 <step 1> --rounds 5`:
  - review made a byte in a bit pattern that is not a digit or separator an
    error rather than skipping it, and made `INT64_BITS` in `syntax.brp` the
    one width of Int for the parser and checking; the replay counts literal
    offsets with `byte_length` and `byte_slice`;
  - fixed input: allocations 16,023,985 to 16,023,988 (+0.0000%),
    instructions 17,743,925,294 to 17,752,352,635 (+0.048%), C identical;
  - a 3-round run beside the full gate read +0.19%; run alone, the base's
    own samples spread 0.4%, so that reading was load;
  - own source: allocations +0.35% and instructions +0.40%, from the larger
    compiler source;
  - hello-world compile allocations 55,334 on main and with step 1, from
    each side's own-source C linked with memory diagnostics;
  - production lines in `blorp/src` +592 and -136, net +456, under the
    +480 ceiling.
- **Step 2,** measured on main `8f0299333`, before the replay. Of the files
  step 2 touches, the replay changed only `hex_words`, which step 2 deletes,
  and `display_width`'s byte offsets. A program printing the SHA-256 and
  SHA-1 of `"abc"`, compiled
  by one compiler against each step's library: instructions, median of 5,
  370,558,531 to 206,470,487 (-44.3%), and allocations 214,303 to 140,286
  (-34.5%). `hex_words` and its helpers no longer reach the C; the
  constants' C is unchanged. A program using `display_width` emits
  identical C. `self-compile-cost <step 1> <step 2> --rounds 3`: fixed-input
  C identical, allocations equal, instructions +0.05%, which is noise.

## Out of scope

- Octal, literal suffixes, and byte or character literals.
- An `Int.to_hex` formatter.
- Unsigned 64-bit integers.
- Any change to builtin labels.
- C++'s `1'000` separator, which lexes as a character literal and keeps
  today's error.
