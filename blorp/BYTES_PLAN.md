# Bytes and `binary`

Status: approved, 2026-12-02: Keith accepted B1 to B6 as recommended
("Decisions"). Written against origin/main `f20d41368`.
- **Revision 1:** measurements, the design and the decisions.
- **Revision 2:** a soundness review (0 blockers, 5 should-fixes, 4 nits)
  and an ergonomics review (0 blockers, 5 should-fixes, 3 nits). All were
  taken, and B5's recommendation changed to (b) ("Process").
- **Revision 3:** Keith's decisions; T, the toolkit, lands with this
  record ("T results"), and one acceptance criterion is corrected there.

This is shared foundation 2 of `LIBRARY_DOMAINS_PLAN.md`: a Bytes toolkit
and one `binary` module, which every domain uses. It also settles the names
of `GAMES_PLAN.md` W2's `binary` encoders and W9's readers.

## Problem

`Bytes` (`standard_library/bytes.brp`) has `from_list`, `to_list`, `length`,
`is_empty`, `get`, `get_or`, `slice`, `starts_with`, `to_text`, `to_bytes`
and `+`. A program that parses or builds binary data meets three gaps, each
reproduced on `f20d41368` (commands under "Measurements"):

1. **No search.** The CR LF CR LF that ends an HTTP head can only be found by
   slicing at each offset, `data.slice(index, count).starts_with(marker)`,
   and every slice copies the rest of the data. 20,000 bytes take 7.5
   billion instructions and 20,000 allocations; 40,000 take 29.5 billion.
   Expected: one pass, no allocation.
2. **No builder.** The only append is `data + from_list([byte])`: one
   allocation and about 470 instructions per byte. Expected: a uniquely owned
   Bytes grows in place.
3. **No fixed-width numbers.** A 16-bit big-endian field is two `get`s, two
   Options and `high.to_int() * 256 + low.to_int()`. Nothing writes one, and
   a Float has no byte form at all.

**Slices copy.** `slice` copies byte by byte, so a reader that keeps "what
is left", `rest = rest.slice(100, rest.length())`, is quadratic: 1.8 billion
instructions for 100 KB, 7.3 billion for 200 KB.

**Waiting on this:** HTTP messages (the "Web foundations" lane), WAV, W9's
BMP and QOI, the FFI's `binary` encoders (W2), and `cbor` (F0).

## Measurements

**Provenance:** an Apple M4, macOS 26.7.1, Apple clang 21.0.0; the compiler
from `make -C blorp compiler` at `f20d41368`; main's library plus the draft
code below, in a library copy; the programs, `measure.sh`, the draft
modules and raw output are kept in the main checkout's ignored
`build/bytes-spike-2026-12-02/`. Each program is compiled with
`--library-root <copy>`, then linked twice: at `-O0
-DBLORP_MEMORY_DIAGNOSTICS=1`, run with `BLORP_LEAK_CHECK=strict` (all
balanced), and at `-O2`, run under `/usr/bin/time -l`.

**Per byte** is (run − empty run) ÷ bytes. The empty run makes one Bytes of N
bytes with `repeat` and prints its length: 5 allocations and 12.3 million
instructions at every N measured, almost all of it process start. A resize
is a `realloc`, which the allocation count does not include.

| Workload, at 1,000,000 bytes unless noted | Allocations | Instructions | What it shows |
| --- | --- | --- | --- |
| `data + from_list([byte])`, 10,000 to 40,000 bytes | 1 per byte | ≈ 470 per byte | the only append today |
| a Bytes-level `append_byte`, unique (draft) | 5, as the empty run | 31 per byte | in place today |
| `data + chunk`, 16-byte chunks, unique left | 6 | 9 per byte | `+` is in place today |
| `append_byte` on Bytes in a record field, updated each step | 6 | as above | record reuse keeps it in place |
| `append_byte` inside a private-variant wrapper | 5 | as above | union reuse keeps it in place |
| one `slice` of all but two bytes | +1, and 18 resizes | 38 per byte copied | a copy, grown to 1,048,576 bytes |
| 10,000 slices of 100 bytes | 1 per slice | 79 per byte | a copy each |
| `rest = rest.slice(100, rest.length())`, 100 KB / 200 KB | 2,004 / 4,004 | 1.8 / 7.3 billion | quadratic |
| a `get` loop finding one byte at the end | 0 | 6 per byte | `Option[UInt8]` does not allocate |
| draft `index_of` of a 4-byte needle at the end | 0 | 21 per byte | |
| draft `split` into 10,000 lines of 100 bytes | 1 per piece | ≈ 80 per byte | |
| draft `append_int32_le` × 250,000 | 0 | 122 per value | |
| draft `uint32_le_at` × 250,000 | 0 | 50 per value | |

**The draft's self-compile cost,** `blorp/scripts/self-compile-cost
f20d41368 <draft> --rounds 3`, the draft toolkit and `binary`'s integers on
a throwaway ref: fixed-input allocations and peak heap +0, instructions
+0.028%, identical C; own-source allocations +0.014%, instructions +0.39%.

**What the numbers decide:**
- **In-place append needs no compiler work.** List's consuming helpers
  (`list_update_runtime`) grow a list whose count is 1, through Bytes'
  erased wrapper, a record field (`0bfa05852`) and a private-variant wrapper
  (`27edbbf2b`). So `Bytes` is its own builder.
- **Slices copy, element by element,** through List's `copy_range`
  (`list.brp:172`), which every List `slice`, `take` and `drop` shares. A
  native copy is compiler work for List ("Follow-ups").
- **Search needs no native.**

## Background

- **Bytes** is `union Bytes: private Underlying(List[UInt8])`, stored as the
  List itself (README, "Unions"), so its operations are List operations.
- **The seed reads `bytes.brp`,** because the compiler imports it
  (`src/lsp/lsp_command.brp:8`). An addition there may use only labels the
  pinned seed hosts. Blorp written over List's natives qualifies, and so do
  the draft's new imports, `int: Int methods` and `order: max, min`.
- **W2's `binary`** (`GAMES_PLAN.md`): structured FFI arguments in a fixed
  little-endian layout that C reads with `memcpy` (G23), kept out of
  `bytes.brp` so that the seed never reads it.
- **W6's `to_bits(Float) -> Int` and `float_from_bits(Int) -> Float`** are
  native labels in `float.brp`, which the seed also reads. W5's L2 rotates
  the seed; its L3 adds `Float32` and `wrapped_to_uint8`.
- **The legacy `bytes.brp`** (`01af568c7`) had `index_of(value, start)` and
  16- and 32-bit readers in both orders returning `Option[Int]`, as here;
  its writers wrote at an offset.
- **`NEXT.md`'s "Binary patterns"** (Erlang-style segments and shared
  slices) is the language-level alternative, waiting for a binary-format
  consumer. The consumers above will be its evidence.

## Proposed solution

### The toolkit, in `bytes.brp`

Five functions, in Blorp over List's existing natives, so no seed rotation:

```blorp
-- Appends one byte. In place when data is uniquely owned, as List's append is.
pure func append_byte(data: Bytes, value: UInt8) -> Bytes

-- The first index at or after start that holds value.
pure func index_of_byte(data: Bytes, value: UInt8, start: Int) -> Option[Int]

-- The first index at or after start where needle's bytes occur. For one
-- byte, index_of_byte takes a UInt8.
pure func index_of(data: Bytes, needle: Bytes, start: Int) -> Option[Int]

-- Whether needle's bytes are at offset: a tag check that copies nothing.
pure func occurs_at(data: Bytes, needle: Bytes, offset: Int) -> Bool

-- The pieces between occurrences of separator, in order, each a copy.
pure func split(data: Bytes, separator: Bytes) -> List[Bytes]
```

**Rules, none of which can fail:**
- `start` clamps to 0 through the length, as `slice`'s bounds do: a negative
  start is 0, not counted from the end as in Python. An empty needle occurs
  at the clamped start, and `occurs_at` is `False` wherever the needle does
  not fit.
- `split`: n separators give n + 1 pieces; empty data gives one empty piece;
  an empty separator gives `[data]`.
- `index_of` is n × m in the worst case; HTTP's needles are 1 to 4 bytes.

**Documented, not changed.** `+` concatenates in place when its left side is
uniquely owned; `.add(more)` continues a method chain, which `+` cannot.
`slice` is a copy costing its own length. Its docstring and the README show
the trap and its fix, with the measured cost:

```blorp
-- Quadratic: each slice copies everything left (7.3 billion instructions
-- for 200 KB).
while rest.is_empty().not():
    records = records.append(rest.slice(0, 100))
    rest = rest.slice(100, rest.length())

-- Linear: keep an offset, and copy each record once.
var offset = 0

while offset < data.length():
    records = records.append(data.slice(offset, offset + 100))
    offset = offset + 100
```

**Import:** `bytes: Bytes` selects them for receiver calls,
`data.index_of(marker, 0)`, as it does today's functions.

**Not added, each waiting for its consumer:**
- **HTTP's text helpers:** trimming ASCII whitespace, comparing ignoring
  ASCII case, and hexadecimal numbers. The review's HTTP parser needed about
  30 lines of them. The Web foundations lane adds them, to `bytes.brp` or
  `string.brp`, so that `net/url` and `net/mime` share them.
- `last_index_of`, `ends_with`, joining a List of Bytes (`+` in a loop is in
  place), writing at an offset, and hex and base64, which come back with the
  hashes.

### `binary`

One module, `standard_library/binary.brp`. The compiler does not import it,
so the seed never reads it, and it declares no natives.

**Names say the encoding and, past one byte, the byte order, always.** A
reader is `<encoding>_<order>_at(data, offset)`. Every reader has a writer,
`append_<encoding>_<order>(data, value)`, so a format's field is written
with the name it is read with.

| Encoding | Blorp type | Readers, each with its `append_` writer |
| --- | --- | --- |
| 8 bits | `Int` | `uint8_at`, `int8_at` |
| 16 bits | `Int` | `uint16_le_at`, `uint16_be_at`, `int16_le_at`, `int16_be_at` |
| 32 bits | `Int` | `uint32_le_at`, `uint32_be_at`, `int32_le_at`, `int32_be_at` |
| 64 bits | `Int` | `int64_le_at`, `int64_be_at` |
| binary32 | `Float32` | `float32_le_at`, `float32_be_at` |
| binary64 | `Float` | `float64_le_at`, `float64_be_at` |

Plus `append_bool`, one byte, 0 or 1, for the FFI's layout. A `UInt8` is
written with `bytes`' `append_byte` and read with `get`.

**Rules:**
- **The type rule:** integer encodings are read and written as `Int` (an
  `Int32` through `to_int()`), binary32 as `Float32`, binary64 as `Float`.
- **A reader** returns `None` unless `offset >= 0` and
  `offset <= length - width`, so it never reads part of a value. The test is
  a subtraction from the length, so no sum can overflow at `INT_MAX`.
- **An integer writer** is total: it writes the low bits of the value's two's
  complement, as `wrapped_to_int32` wraps. So `append_uint16_le` and
  `append_int16_le` write the same bytes for the same Int; the name says
  how the format defines the field.
- **No `uint64`:** `int64_le_at` returns all 64 bits as an Int, so a field at
  or above 2^63 reads as negative, as C's conversion to `int64_t` gives.
- **Floats are exact bits.** binary64 goes through W6's `to_bits` and
  `float_from_bits`, which `binary` imports by name; binary32 through
  Float32's own pair (B6). A NaN keeps its sign and payload, quiet or
  signalling.
- **The FFI's layout** (G23) is little-endian, so an adapter's argument is
  written with the `_le` writers, and C reads it with `memcpy`. W2's sketched
  encoders become: `append_int` → `append_int64_le`, `append_float` →
  `append_float64_le`, `append_int32(Int32)` →
  `append_int32_le(value.to_int())`, `append_float32` → `append_float32_le`,
  `append_uint8` → `append_byte`; `append_bool` stays. W2's names would
  also have clashed with String's `append_int`, which appends decimal
  digits.
- **Import:** `binary: Bytes methods` selects every function whose first
  parameter is a Bytes, beside `bytes: Bytes` (checked with the draft).

### How `binary` depends on W5 and W6

- **Integers** use `Bitwise` on Int and W5 L3's `wrapped_to_uint8`, both on
  main. (The draft masked with `to_uint8()` until L3 landed.)
- **binary64** uses W6's `to_bits` and `float_from_bits`. They are native
  labels in `float.brp`, which the seed reads. So their row in the builtin
  table (`syntax.brp`), with `evaluate` and `emit`, must reach the compiler
  before W5's L2 pins a seed. The coordinator places that commit, in L1b's
  landing or just after it. Labels that miss L2 wait for the next rotation,
  and so does `binary`'s float half. `LIBRARY_DOMAINS_PLAN.md`'s order
  listed W6's pair as needing no compiler change; this revision corrects
  it.
- **binary32** needs W5 L3's `Float32`, and B6's pair under the same rule,
  since W5's Q1 puts `float32.brp` in the prelude.
- **`cbor` (F0)** reads its heads with `uint8_at`, `uint16_be_at`,
  `uint32_be_at` and `int64_be_at`, and doubles with `float64_be_at`, so it
  lands after `binary`. G23 widens half and single floats exactly, so `cbor`
  reads their bits with `uint16_be_at` and `uint32_be_at` and builds the
  double's bits itself.

### Alternatives rejected

- **Slices that share storage** (B1 (b)): a 4-byte field would keep a whole
  buffer alive, the reason Java's `substring` went back to copying in 7u6,
  and every List operation would handle a second representation. Offsets
  make it unnecessary.
- **A separate builder type** (B2 (b)): appending is already in place.
- **Readers returning a `Result`** (B3 (b)): the caller knows the offset and
  width, and a fixed header reads best as one `match` over its readers
  (Code), with the format's own error.
- **A cursor that advances,** or **natives for search:** neither is needed
  by formats specified by offsets, at 6 to 21 instructions per byte.

## Code

**Today's slice,** `bytes.brp:57`, over `list.brp:172`'s `copy_range`, which
appends element by element from `[]`:

```blorp
pure func slice(data: Bytes, start: Int, end: Int) -> Bytes:
    match data:
        Bytes.Underlying(contents): Bytes.Underlying(contents.slice(start, end))
```

```blorp
private pure func copy_range[T](values: List[T], start: Int, end: Int) -> List[T]:
    var copied: List[T] = []

    for index in start..end:
        match values.get(index):
            Some(value): copied = copied.append(value)
            None: void

    copied
```

Unchanged; its docstring gains the trap and its fix.

**The toolkit,** as drafted, compiled and measured. `append_byte`,
`occurs_at` and `index_of` share one unchecked comparison, so the search
loop does not check bounds at every offset:

```blorp
pure func append_byte(data: Bytes, value: UInt8) -> Bytes:
    match data:
        Bytes.Underlying(contents): Bytes.Underlying(contents.append(value))


-- Whether wanted's bytes are at offset in contents. Callers have checked
-- that they fit, so no fallback is read.
private pure func fits_at(contents: List[UInt8], wanted: List[UInt8], offset: Int) -> Bool:
    var matches: Bool = True

    for index in 0..wanted.length():
        if contents.get_or(offset + index, 0) != wanted.get_or(index, 0):
            matches = False
            break

    matches


-- `and` evaluates both sides, so the bound is an `if`.
pure func occurs_at(data: Bytes, needle: Bytes, offset: Int) -> Bool:
    contents = data.to_list()
    wanted = needle.to_list()

    if (offset >= 0).and(offset <= contents.length() - wanted.length()):
        contents.fits_at(wanted, offset)
    else:
        False


pure func index_of(data: Bytes, needle: Bytes, start: Int) -> Option[Int]:
    contents = data.to_list()
    wanted = needle.to_list()
    last = contents.length() - wanted.length()
    var index = start
        .max(0)
        .min(contents.length())
    var found: Option[Int] = None

    while index <= last:
        if contents.fits_at(wanted, index):
            found = Some(index)
            break

        index = index + 1

    found
```

`split` keeps a start offset and slices each piece once, so it costs the
data's length, not its square:

```blorp
pure func split(data: Bytes, separator: Bytes) -> List[Bytes]:
    var pieces: List[Bytes] = []
    var start = 0
    var searching = separator.is_empty().not()

    while searching:
        match data.index_of(separator, start):
            Some(at):
                pieces = pieces.append(data.slice(start, at))
                start = at + separator.length()
            None:
                searching = False

    pieces.append(data.slice(start, data.length()))
```

**`binary`'s integer half,** as drafted:

```blorp
-- Whether width bytes start at offset, without a sum that could overflow.
private pure func fits(data: Bytes, offset: Int, width: Int) -> Bool:
    (offset >= 0).and(offset <= data.length() - width)


-- width bytes from offset, most significant first, as an unsigned number.
-- `fits` has checked the offsets, so no fallback is read.
private pure func big_endian(data: Bytes, offset: Int, width: Int) -> Int:
    var value = 0

    for index in 0..width:
        value = value
            .shift_left(8)
            .bit_or(data.get_or(offset + index, 0).to_int())

    value


private pure func read_big(data: Bytes, offset: Int, width: Int) -> Option[Int]:
    if data.fits(offset, width):
        Some(data.big_endian(offset, width))
    else:
        None


-- An unsigned number of `bits` bits, read as two's complement.
private pure func signed(value: Int, bits: Int) -> Int:
    if value < 1.shift_left(bits - 1):
        value
    else:
        value - 1.shift_left(bits)


pure func uint16_be_at(data: Bytes, offset: Int) -> Option[Int]:
    data.read_big(offset, 2)


pure func int16_be_at(data: Bytes, offset: Int) -> Option[Int]:
    data
        .read_big(offset, 2)
        .map(pure func(value: Int) -> Int: value.signed(16))


-- The byte `shift` bits up from value's lowest; wrapped_to_uint8 keeps the low
-- 8 bits, so every Int has one.
private pure func byte_of(value: Int, shift: Int) -> UInt8:
    value
        .shift_right(shift)
        .wrapped_to_uint8()


private pure func written_big(data: Bytes, value: Int, width: Int) -> Bytes:
    var written = data
    var index = width - 1

    while index >= 0:
        written = written.append_byte(value.byte_of(8 * index))
        index = index - 1

    written


pure func append_uint16_be(data: Bytes, value: Int) -> Bytes:
    data.written_big(value, 2)


pure func append_int16_be(data: Bytes, value: Int) -> Bytes:
    data.written_big(value, 2)
```

**The float half,** after W6 and B6 (a), one line each:

```blorp
pure func float64_be_at(data: Bytes, offset: Int) -> Option[Float]:
    data
        .int64_be_at(offset)
        .map(float_from_bits)


pure func append_float32_le(data: Bytes, value: Float32) -> Bytes:
    data.append_int32_le(value.to_bits())
```

**A consumer:** a WAV file's format fields, read with one `match`, so each
offset appears once. The ergonomics review compiled it against the draft:

```blorp
pure func wave_format(data: Bytes, at: Int) -> Result[WaveFormat, WaveError]:
    match (
        data.uint16_le_at(at),
        data.uint16_le_at(at + 2),
        data.uint32_le_at(at + 4),
        data.uint16_le_at(at + 14)
    ):
        (Some(1), Some(channels), Some(rate), Some(depth)):
            Ok({ channels = channels, sample_rate = rate, bits_per_sample = depth })
        (Some(encoding), Some(_), Some(_), Some(_)):
            Err(WaveError.Unsupported(encoding))
        _:
            Err(WaveError.TooShort)
```

## Scope and non-goals

- **Touches:** `standard_library/bytes.brp`, a new
  `standard_library/binary.brp`, their tests, `blorp/README.md`'s Bytes
  section, and `standard_library/README.md`'s index.
- **Not here:** `cbor` (F0, the FFI plan), HTTP's text helpers, hex and
  base64, WAV and image formats, and a native List slice.
- **Nearby:** W5's L1b and L2, W6's float bits, and the Web foundations
  lane.

## Risks and unknowns

- **The seed reads `bytes.brp`.** The toolkit adds no labels; an import of
  `binary`, or a new native, there would break the bootstrap.
- **The float labels' timing** ("How `binary` depends on W5 and W6").
- **`index_of`'s n × m worst case** is fine for short needles. A consumer
  with long needles brings a measurement first.

## Dependencies

- **The toolkit and `binary`'s integers:** none.
- **`binary`'s floats:** W6's labels and B6's before W5's L2 rotation; W5
  L3, for `Float32`.

## Testing

- **`blorp/test/test_standard_library/test_bytes_search.brp`,** a new
  component suite:
  - each search at the start, middle and end, and absent;
  - a start below 0, at `INT_MIN` and past the end;
  - an empty needle, and a needle longer than the data;
  - a needle ending exactly at the last byte;
  - `occurs_at` at −1, at the length, and where the needle overruns;
  - `split` with separators at both ends, adjacent, absent, an empty
    separator, empty data, and a separator longer than the data.
- **`test_binary.brp`:**
  - every reader on one known byte string, in both orders;
  - each signed reader at 0x7f…, 0x80… and 0xff…;
  - offsets −1, `length − width`, `length − width + 1`, `INT_MIN` and
    `INT_MAX`;
  - every writer's bytes for 0, −1, `INT_MIN`, `INT_MAX` and a value past
    its width, and each unsigned and signed pair writing the same bytes;
  - every encoding's round trip;
  - in each float width: −0.0, both infinities, a quiet and a signalling NaN
    (by their bits), the smallest subnormal and the largest finite value;
  - `append_bool`.
- **An e2e fixture, `bytes/building`:** 10,000 bytes appended with
  `append_byte`, with `+` and in a record field, under an exact allocation
  count and an instruction ceiling.
- **How a break is caught:** swapped orders fail only that reader's test;
  `offset + width <= length` fails at `INT_MAX`; stopping one offset early
  fails the needle at the last byte; an append that copies per byte, or
  grows by one slot (a `realloc` the count misses), breaks the fixture's
  instruction ceiling.
- **Commands:** `make -C blorp test-target-components
  TARGET_COMPONENT_SOURCES=<the suite>`, then `make -C blorp test`.

## Acceptance criteria

- [ ] The suites and the fixture pass, with balanced allocations.
- [ ] The `bytes/building` fixture's run keeps a constant allocation count
      at 10,000 and 20,000 bytes ("T results" corrects the rest).
- [ ] On the measurement host, at -O2: `index_of` at most 25 instructions per
      byte, `uint32_le_at` at most 60 per value, both with no allocation.
- [ ] The ceilings below hold.

## Ceilings

From the draft, measured above:
- **Self-compile fixed-input row,** for each landing: allocations +0, and
  instructions at most +0.05% (the draft: +0.028%). The own-source row is
  reported, not held.
- **Production lines:**
  - the toolkit, at most +110 in `bytes.brp` (the formatted draft: +99, and
    `occurs_at` made public);
  - `binary`'s integers, at most +230 (the draft: 201, plus five unsigned
    writers);
  - its floats, at most +60. This is an estimate, so a growth-audit trigger.

## Release strategy

- **T, the toolkit,** and **B1, `binary`'s integers and `append_bool`,** can
  land now, in either order, each one commit with its README rows. The Web
  foundations lane can start against T.
- **B2, `binary`'s floats,** after W6's and B6's labels and W5 L3.
- **If Keith takes B1 (a),** `LIBRARY_DOMAINS_PLAN.md`'s foundation 2 loses
  "shared slices" with this plan's decision record.
- Each backs out by reverting its commit.

## Follow-ups

- **A native List slice:** done, 2026-12-18. `list.slice` copies a range
  with one `memcpy` and one acquire per counted slot, and `copy_range` is
  gone. A 170 MB slicing reproduction fell from 6.17 G retired instructions
  to 48 M at `-O2`, and its resizes from 15,800 to 0.
- **Writers at an offset,** when a format patches a length after the fact.

## Process

- **Soundness review:** its probes of bounds, sign extension, wrapping,
  search edges, name resolution and the seed claims held. Taken: B6 (b)
  loses only the signalling bit; `cbor` widens singles from their bits; the
  float labels' owner; foundation 2's wording; the fixture's ceiling.
- **Ergonomics review:** it compiled WAV, QOI and HTTP code against the
  draft. Taken: a WAV example that compiles, unsigned writers (B5 (b)),
  HTTP's text helpers, and the slice trap documented, with `occurs_at`.

## T results

T, the toolkit, landed with this record.
- **Lines:** `bytes.brp` +112 −2, so +110 net, at its ceiling. The
  formatter wraps `_base`'s import to ten lines, which the draft did not
  count, so the comments were cut to fit; the README carries the rest.
- **Tests:** `test_bytes_search.brp`, nine cases, all passing. Making
  `index_of`'s bound exclusive fails four of them, the last-offset case
  among them.
- **Run costs, measured on the landed code:** the Measurements section's
  programs (`search_toolkit`, `binary_read`, kept in the main checkout's
  `build/bytes-spike-2026-12-02/programs/`), compiled by `make -C blorp
  compiler` at `89568f9a1` against this branch's library, at `-O2`, median of
  3 under `/usr/bin/time -l`. `index_of` of a 4-byte needle at the end of
  1,000,000 bytes: 20.5 instructions per byte; `index_of_byte`: 5.5. Neither
  allocates past the data's own 7, within the acceptance criterion's 25.
- **The fixture** `bytes/building` allocates 11 at both 10,000 and 20,000
  bytes. **Corrected criterion:** revision 2 also promised it an
  instruction ceiling, but e2e runs have none: the harness holds only a
  compile's. Adding one is a new mechanism, which needs Keith's approval
  (`blorp/AGENTS.md`). The constant count rules out a copy per append, and
  `list_reuse_test.c:540` already holds List's growth to doubling, so the
  growth-by-one case the ceiling was for is covered.
- **Self-compile cost, loaded run** (kept so the re-run's reason is on
  file): `blorp/scripts/self-compile-cost 7a0037130 <T> --rounds 5` while
  other lanes' gates ran (load average 11 to 13). Fixed-input allocations
  +0, peak heap +0, identical C. Instructions +0.111%, but the samples
  cannot resolve a 0.05% ceiling: base 14,947, 14,920, 14,933, 14,896 and
  14,859 million against candidate 14,937, 14,940, 14,935, 14,960 and
  14,870 million, base alone spreading 0.6%. The draft read +0.028% on a
  quieter machine.
- **Self-compile cost, quiet run,** with no other gate running (load about
  3): `self-compile-cost 67dd91df9 <T> --rounds 5`: fixed-input allocations
  +0, peak heap +0, instructions −0.065%, identical C; own-source
  allocations +0.011%, instructions +0.065%. Within the ceiling.
- **What every printing program pays.** The prelude's `print` comes from
  `console/output`, which imports `bytes`, so any program that prints loads
  the toolkit's text. Compile allocations, strict leak check, one test
  compiler built at `7a0037130` with the library varied by
  `--library-root` (allocations are deterministic; repeats matched):

  | Program | Before | After | Change |
  | --- | ---: | ---: | ---: |
  | `effects/hello` | 41,937 | 43,267 | +1,330, +3.2% |
  | `sorted_list/searches` | 79,661 | 80,996 | +1,335, +1.7% |
  | `files/lines` | 225,362 | 226,703 | +1,341, +0.6% |
  | `bytes/operations` | 112,820 | 114,156 | +1,336, +1.2% |

  **Where it goes,** by library variants on hello: the new imports +76; six
  signatures with stubbed bodies +408, about 68 each; parsing the six
  bodies +846, about 14 per body line; comments +8. `LIBRARY_COST_PLAN.md`'s
  option (b) is on main, so no unreached body is elaborated, but every
  library body is still lexed and parsed. Instructions on
  `bytes/operations`: 176 to 177 million before, 181 million after.
- **Keith, 2026-12-02,** asked "Accept the toolkit's +1,335 allocations per
  printing program?": "Accept the cost". `sorted_list/searches`' compile
  allocation ceiling moves from 79,666 to 81,001: the candidate's own
  compile reads 80,998 (the table's 80,996 is the library-variant probe,
  main's compiler with the candidate's library), plus main's 3 of
  headroom, since the harness reads a little above a direct compile. Its
  instruction ceiling stays.
- **Replayed onto main at `df4450270`.** The 81,001 ceiling above was for
  the old base: main's `sorted_list/searches` ceiling is now 105,148 (the
  compile reads 98,712 allocations, 202,992,987 instructions with the
  toolkit), so the replay keeps main's and drops the correction. The replay
  also moved `bytes.brp` to `---` doc blocks and `building.brp`'s `print`
  into `allow Console:`.
- **Ceiling correction (coordinator, 2026-12-07, standing delegation):** the
  `bytes/building` compile ceiling moves from 60,108 allocations and
  123,849,714 instructions to 72,558 and 147,335,570. That is the replay's
  reading, 63,094 and 128,117,887, plus the 15% the ceiling was first set
  with. The growth is main's: over the same commits main raised its own
  `sorted_list/searches` ceiling from 79,666 to 105,148 allocations and from
  153,736,281 to 223,069,869 instructions. Nothing in the toolkit changed.
- **The accepted cost, on main's newer e2e ceilings (coordinator,
  2026-12-07):** replayed again onto `2d287f4df`. Every printing program
  compiles +1,328 allocations with the toolkit, uniformly: nine
  `concurrency/filter_*` fixtures each measured +1,328, the same
  `blorp-test` against main's library and the toolkit's. Keith accepted that
  cost (+1,335 on 2026-12-02). Four ceilings set since then had less
  headroom than that, so each moves up by exactly 1,328, keeping main's own
  headroom:
  - `filter_empty`, 55,667 to 56,995;
  - `filter_all_kept`, 58,526 to 59,854;
  - `filter_none_kept`, 55,744 to 57,072;
  - `filter_some_kept`, 56,250 to 57,578.

## B1 results

B1, `binary`'s integer readers and writers with `append_bool`, landed after
T.
- **Lines:** `binary.brp` is 215 lines, within its 230.
- **Tests:** `test_binary.brp`, nine cases, all passing. Writing the bound
  as `offset + width <= length` fails exactly one, the `INT_MAX` case.
- **Self-compile cost, loaded run:** `self-compile-cost <T> <B1> --rounds
  3` under the same load: allocations +0, identical C, instructions +0.087%,
  with base samples of 14,927, 14,950 and 15,068 million (0.9% apart)
  against 14,920, 15,029 and 14,963 million, and an own-source row of
  −0.044%.
- **Self-compile cost, quiet run:** `self-compile-cost <T> <B1> --rounds 5`:
  fixed-input allocations +0, instructions −0.049%, identical C; own-source
  allocations +0.004%, instructions +0.021%. Within the ceiling.
- **Run costs,** measured as T's were: 250,000 `uint32_le_at` reads cost
  48.7 instructions each and 250,000 `append_int32_le` writes 120 each, with
  no allocation past the data's growth, within the criterion's 60.
- **Its bytes** come from `wrapped_to_uint8`, which landed with W5 L3 and
  replaces the earlier mask and `to_uint8()`.
- **Replayed onto main at `df4450270`,** with `---` doc blocks on every
  public function, the README's module table taken from main plus a `binary`
  row, and `byte_of` using `wrapped_to_uint8`.

## Native List slice results

The native slice follow-up, built in three landings on 2026-12-18: the
primitive, a seed that hosts it, then the library's switch to it.
- **The primitive, `7257b3dfc`:** `list.slice` clamps both bounds, returns
  `[]` for an empty range, and otherwise copies the kept slots with one
  `memcpy` and one acquire each. Production +79 −11 lines, inside the
  60–80 estimate; tests +86 −7. `self-compile-cost <before> <primitive>
  --rounds 3 --stage2`: fixed-input and stage-2 allocations +0 with
  identical C at both stages, instructions within ±0.16% under load, and
  own-source allocations +0.086%, the added compiler source. The constant
  oracle's run-time allocations rose from 241 to 257, its four new rows' own
  work.
- **The rotation:** `bootstrap.env` from `blorp-seed-5f21337a4db2` to
  `blorp-seed-7257b3dfca82`. All three seeds emit compiler C `f1f9e2b4…`.
  The Linux pair comes from `scripts/land release` (seed-arm64 647 s,
  seed-amd64 1,336 s). `aarch64-apple-darwin` was qualified here with
  `scripts/blorp-seed-qualify`: 392 fixtures identical under A and B, and
  strict accounting of 19,528,115 allocations, all released. Its first run
  failed in the platform e2e suites on the HTTPS judgings count alone (41
  for 43), and the rerun passed. Six fetches that give up at a short
  deadline or a cancel could give up before their judging on a busy
  machine; `6e5fe2113` sends them to a port the count leaves out.
- **The library's switch:** `take`, `drop`, `slice` and `remove` call
  `list.slice`, and `copy_range` is gone (`list.brp` +8 −39). On a 170 MB
  slicing reproduction, retired instructions fell from 6.17 G to 48 M at
  `-O2` and from 31.8 G to 5.73 G at `-O0`, and resizes from 15,800 to 0,
  with the same 1,102 allocations, all released. `self-compile-cost
  --rounds 3`, measured with a local seed built from the primitive:
  fixed-input allocations +0, identical C, instructions −0.004%; own-source
  allocations −0.20%, instructions −0.17%.
- **Left:** at `-O0`, the per-element loops of layouts whose elements own
  nothing, ≈ 5.7 G of the 5.73 G; one range helper for pattern spreads; a
  `should_fail` test of a wrong `list.slice` signature; and an in-place
  `drop` for a unique source.

## Decisions

**Keith, 2026-12-02:** "Accept all six": B1 to B6 as recommended. B6's two
Float32 labels join W6's pair in W5's L1c, before L2. `LIBRARY_DOMAINS_PLAN.md`'s
foundation 2 now reads "slices that copy, and offsets" for B1 (a).

## Decisions for Keith, as put

- **B1. Slices.** (a) **Copy,** with search and readers taking offsets.
  (b) Share storage. **Recommended: (a)**, for "Alternatives rejected".
- **B2. The builder.** (a) **`Bytes` is its own builder,** through
  `append_byte`, `+` and `binary`'s writers, in place when unique.
  (b) A separate builder type. **Recommended: (a):** measured in place.
- **B3. Reader results.** (a) **`Option`,** `None` past the data.
  (b) A `Result` with `binary`'s own error. (c) A fallback argument.
  **Recommended: (a).**
- **B4. Names.** (a) **Encoding and byte order in every name,** the FFI's
  writers included, replacing W2's sketched `append_int` and the rest.
  (b) W2's type-named, native-order encoders, plus ordered ones for formats.
  **Recommended: (a):** a format's order is a fact of the format, and one
  family serves both.
- **B5. Integer writers.** (a) One per width and order, with the signed
  name. (b) **A writer for every reader,** so unsigned and signed pairs
  write the same bytes. **Recommended: (b),** at the ergonomics review's
  word: most format fields are unsigned, Node, Go and Rust name the unsigned
  writer, and a writer's name follows from its reader's.
- **B6. Float32's bits.** (a) **`to_bits(Float32) -> Int` and
  `float32_from_bits(Int) -> Float32` as natives,** with labels beside W6's
  before W5's L2. (b) `binary` converts between binary32 and binary64 bit
  patterns in Blorp, about 40 lines with subnormals, using only W6's pair; a
  signalling NaN comes back quiet. **Recommended: (a):** exact, one line per
  function, and W6 already reserved the name. It changes W5's L1b scope and
  its seed rotation, so the coordinator takes it to W5's owner once Keith
  decides.
