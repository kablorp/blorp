# Web foundations: base64 and hex, hashes, URLs, media types, HTTP messages

Status: landings 1, base64 and hex, and 2, SHA-1, SHA-256 and HMAC-SHA256,
landed on 2026-12-02; landing 3, URLs, is next. Step 2 of
[`LIBRARY_DOMAINS_PLAN.md`](LIBRARY_DOMAINS_PLAN.md)'s order: pure Blorp,
with no compiler, runtime or prelude change. Five landings, each with its
own tests, review and gates. This document holds the API every landing adds,
the briefs, and each landing's results.

## Problem

Blorp's standard library has no base64, hex, SHA-1, SHA-256, HMAC, URL,
percent-encoding, media-type or HTTP message support. A web service needs
all of them:

- base64 for Basic auth and data URLs, and base64url for tokens;
- SHA-1 for the WebSocket handshake;
- SHA-256 and HMAC-SHA256 for tokens and signatures;
- URLs and query strings for routing;
- HTTP/1.1 messages for a server and a client.

No module provides them (`standard_library/README.md`'s index), so there is
nothing to reproduce: `import: base64: to_base64` fails at load with the
unknown-module diagnostic.

## Background

Decisions that bind this work:

- **LD6 and LD7** (Keith, 2026-12-02): port the legacy library's
  algorithms and tests from `01af568c7`, but reshape every API to today's
  rules: exact error unions, not `String` errors; `Duration`, not Int
  milliseconds; `match` to read unions; UFCS-first style; no name clash with
  the prelude.
- **Hashes are written in Blorp,** not as builtins, unless measurement
  shows Blorp unacceptable; a builtin goes to the coordinator first.
- **No third-party code,** and **no dimensions:** fixed-length bytes such
  as digests are unions with a private variant (the domains plan's "Scope
  and non-goals").
- **LD9:** `builtin(...)` bodies stay in the standard library. These
  modules add none.
- **Keith, 2026-12-01:** "Generally, we want to orient modules around types
  where possible" (the sorted-list plan, landed as `d2e58003a`; read it
  with `git show 0f7c79c9c:blorp/SORTED_LIST_PLAN.md`).

The legacy (`git show 01af568c7:standard_library/src/<path>`) is reference
only, never verified on today's compiler:

- `hash.brp`: SHA-1, SHA-256, SHA-512, MD5, CRC-32 and HMAC-SHA256, every
  one a C builtin over `String`, returning hex text.
- `string.brp:942` and `bytes.brp:340`: `base64_encode`, `base64_decode`,
  `to_hex` and `from_hex`, also C builtins, with `Option` failures.
- `net/url.brp`, `net/mime.brp`, `net/http.brp`: Blorp, with `String`
  errors and naive splitting (a URL's port is `parse_int` of whatever
  follows the first `:`).

So little algorithm survives: every hash and encoding is written fresh
here, against published vectors.

**What today's library offers these modules.** `Bytes` is erased to its
`List[UInt8]`, so `to_list` and `from_list` cost nothing. A List or String
grows in place while it is uniquely held, so an accumulator is linear.
`Int` and `UInt8` implement `Bitwise`, with a logical `shift_right`. A
module constant may call pure functions and loop, so a table is computed
once, while compiling. There is no public wrapping `Int` to `UInt8`
conversion until W5's L3 (`wrapped_to_uint8`); `to_uint8` returns an
`Option`. The LSP's percent-decoder (`src/lsp/protocol.brp:421`) already
matches `to_uint8` with a commented, never-taken `None` arm, and these
modules follow it where an `Int` must become a byte.

## Proposed solution

### The modules

Each module is an explicit import, as `json` is. None enters the prelude.

| Module | Landing | Topic | Exports |
| --- | --- | --- | --- |
| `base64` | 1 | RFC 4648 base64 and base64url | `to_base64`, `from_base64`, `to_base64_url`, `from_base64_url`, `Base64Error` |
| `hex` | 1 | RFC 4648 base 16, two digits a byte | `to_hex`, `from_hex`, `HexError` |
| `sha1` | 2 | FIPS 180-4 SHA-1 | `Sha1Digest`, `sha1`, `to_hex`, `to_bytes` |
| `sha256` | 2 | FIPS 180-4 SHA-256 and RFC 2104 HMAC-SHA256 | `Sha256Digest`, `sha256`, `hmac_sha256`, `verify_hmac_sha256`, `to_hex`, `to_bytes` |
| `_sha_blocks` | 2 | what `sha1` and `sha256` share; internal, as `_launch` is | |
| `url` | 3 | RFC 3986 URLs, percent-encoding, query strings | its own brief |
| `media_type` | 4 | media types by file extension | its own brief |
| `http` | 5 | HTTP/1.1 messages over `Bytes` | its own brief, after the Bytes toolkit's design |

**Why one module per encoding and per hash.** Each has its own error union
or digest type, and a program that hashes need not load base64. A digest
type names its module, as `SortedList` names `sorted_list`. One `encoding`
or `hash` module would load every algorithm for any one of them, and
`hash` is already `Hashable`'s method. Go (`encoding/base64`,
`encoding/hex`, `crypto/sha256`) and Python (`base64`, `hashlib`) split the
same way.

### Landing 1: base64 and hex

```blorp
import:
    base64:
        Base64Error(InvalidCharacter, UnexpectedPadding, MissingPadding, InvalidLength, NonzeroPadBits),
        to_base64,
        from_base64
    bytes: Bytes, String methods
    hex: to_hex, from_hex
```

| Function | Result | Meaning |
| --- | --- | --- |
| `data.to_base64()` | `String` | RFC 4648 section 4: `A`–`Z`, `a`–`z`, `0`–`9`, `+`, `/`, padded with `=` to a multiple of four |
| `text.from_base64()` | `Result[Bytes, Base64Error]` | the bytes `to_base64` encoded; nothing else is accepted |
| `data.to_base64_url()` | `String` | section 5's alphabet, `-` and `_` for `+` and `/`, without padding, as JSON Web Tokens use it (RFC 7515, appendix C) |
| `text.from_base64_url()` | `Result[Bytes, Base64Error]` | the bytes `to_base64_url` encoded; `=` is rejected |
| `data.to_hex()` | `String` | two lowercase digits a byte |
| `text.from_hex()` | `Result[Bytes, HexError]` | two digits a byte, either case |

The names pair as `bytes`' `to_list` and `from_list`, `to_text` and
`to_bytes` do, and as the legacy's `to_hex` and `from_hex` did. The empty
data encodes as the empty text, and the empty text decodes to the empty
data.

**Decoding is strict.** `from_base64` accepts exactly the texts
`to_base64` writes, so `text.from_base64()` succeeding means
`bytes.to_base64() == text`. RFC 4648 section 3.3 says to reject a
character outside the alphabet, and section 3.5 allows rejecting nonzero
pad bits; Rust's `base64` crate rejects both by default. Line breaks and
spaces (MIME's 76-character lines) are therefore errors. Hex is the
exception: `from_hex` accepts either case, as Python's `bytes.fromhex` and
Go's `hex.DecodeString` do, since digests are printed in lowercase and
standards print them in uppercase.

```blorp
-- Why `from_base64` or `from_base64_url` refused a text. An offset counts
-- bytes from the start of the text.
fixed union Base64Error:
    -- A byte that is not one of the form's 64 digits, nor `=`.
    InvalidCharacter(Int)
    -- Padding that does not end the text by filling its last group, at the
    -- offset of its first `=`: `=` in a group's first or second place, more
    -- `=` than the group lacks, a digit after padding, or any `=` in base64url.
    UnexpectedPadding(Int)
    -- Base64's last group has two or three digits, and too few `=`.
    MissingPadding
    -- The last group has a single digit, whose six bits cannot hold a byte.
    InvalidLength
    -- The last digit, at this offset, sets bits past the end of the data
    -- (RFC 4648, section 3.5).
    NonzeroPadBits(Int)


-- Why `from_hex` refused a text.
fixed union HexError:
    -- The byte at this offset is not a hex digit.
    InvalidDigit(Int)
    -- Every byte is a digit, but there is an odd number of them.
    OddLength
```

**Precedence:** a character error (`InvalidCharacter`, `UnexpectedPadding`,
`InvalidDigit`) comes first, at the earliest offset; then a length error
(`InvalidLength`, `MissingPadding`, `OddLength`); then `NonzeroPadBits`. So
`"Zh=!"` is `InvalidCharacter(3)`, and `"Zh="`, whose `h` also sets a pad
bit, is `MissingPadding`. Each cause has its own variant because each has
its own fix: a padded base64url text, Python's `urlsafe_b64encode` output,
is `UnexpectedPadding`, and `"YQ"` given to `from_base64` is
`MissingPadding`.

**Wording:** both unions implement `Stringable`, as `json`'s
`ParseErrorKind` does, with the offset and a hint, such as "the byte at
offset 1 is not a hex digit: use 0-9, a-f or A-F". The tests check every
wording.

**The algorithm,** written fresh: the legacy's were C builtins. The encoder
reads three bytes as 24 bits and appends four digits from a table of
one-character Strings to one accumulator, which grows in place. The decoder
makes one pass and emits each byte when its last bit arrives; the byte
arithmetic stays in `UInt8`, whose shifts drop the bits that belong to the
previous byte, so no `Int` becomes a byte. One spelling of each form's 64
digits builds both its tables (digit by value, and what each of the 256
bytes is) in a constant, so the encoder and decoder cannot disagree. `=` is
padding in both tables, and the form says whether it may appear.

### Landing 2: SHA-1, SHA-256 and HMAC-SHA256

```blorp
import:
    bytes: String methods
    sha256: Sha256Digest, sha256


func main() -> Int:
    print("hello".to_bytes().sha256().to_hex())
    0
```

| Function | Result | Meaning |
| --- | --- | --- |
| `data.sha1()` | `Sha1Digest` | FIPS 180-4 section 6.1; 20 bytes |
| `data.sha256()` | `Sha256Digest` | FIPS 180-4 section 6.2; 32 bytes |
| `key.hmac_sha256(message)` | `Sha256Digest` | RFC 2104 over SHA-256, any key length |
| `key.verify_hmac_sha256(message, tag)` | `Bool` | whether `tag` is the MAC, compared in constant time (Q4) |
| `digest.to_hex()`, `"${digest}"` | `String` | lowercase, 40 or 64 digits |
| `digest.to_bytes()` | `Bytes` | 20 or 32 bytes |

Selecting the digest type reaches its functions through UFCS, so the
example needs no `to_hex` import. The key comes first, as in Python's
`hmac.new(key, message)`, Go's `hmac.New(sha256.New, key)` and Rust's
`new_from_slice(key)`; both are `Bytes`, so the doc comment shows a call.

```blorp
-- A SHA-256 digest: 32 bytes, built only by `sha256` and `hmac_sha256`.
union Sha256Digest:
    private Underlying(Bytes)
```

**The digest's length holds by construction:** only the module builds one,
so a program cannot hold a 31-byte `Sha256Digest`. `Sha1Digest` is the same
with 20 bytes.

**Equality runs in constant time, by intent.** Both digests implement
`Equatable` with an accumulator that ORs every byte's difference, with no
early exit. No test can show timing, and a C optimizer may in principle
reintroduce an exit, so the landing reads the generated C. `Stringable` is
the lowercase hex, so a digest prints. Hashable, and a digest built from
received bytes (`from_bytes(Bytes) -> Option[Sha256Digest]`), wait for a
named consumer; until then a published checksum is compared as hex text.

**SHA-1 is for protocols that require it,** such as the WebSocket handshake
(RFC 6455); its doc comment says it is broken for collision resistance.

**The computation:** 32-bit words in `Int`, masked to their low 32 bits
after each addition and rotation, as Int32 does not reach the library
until W5's L3. The round constants are spelled in hexadecimal, as FIPS
180-4 prints them, and converted once while compiling, since Blorp has no
hexadecimal literal. The constant evaluator has no shifts yet, so the
conversion adds each digit as `word * 16 + digit` (see "Follow-ups").
Whole 64-byte blocks are read in place from the input; only the last one
or two blocks, holding the padding and length, are built. Each block's
message schedule is one List, updated in place.

**`_sha_blocks`** holds what both hashes share, so each concept has one
home: the padding, big-endian words in and out, the rotations, the
constants' reader, and `same_bytes`, the constant-time comparison behind
both digests' `==` and `verify_hmac_sha256`. It is internal, as `_launch`
is.

**Throughput** is measured on 1 MB and recorded under "Measurements". A
builtin is considered only if Blorp is unacceptable, and only through the
coordinator.

### Landings 3 to 5

Each gets its own brief here before it starts.

- **3, `url`:** RFC 3986 parsing into a `Url` whose parts are read through
  functions, percent-encoding and decoding, and query strings, with exact
  error unions (`UrlError`, `PercentError`). The legacy's naive splits are
  not ported.
- **4, `media_type`:** a media type for a file extension. Whether an
  unknown extension is `None` or `application/octet-stream` is its
  question.
- **5, `http`:** parse a request and write a response over `Bytes`,
  purely. It waits for the Bytes toolkit and `binary` design (another lane)
  to say what search and builder it uses.

### Open questions for the coordinator

- **Q1. The module names** `base64`, `hex`, `sha1` and `sha256`, and the
  function names above. Recommended as proposed.
- **Q2. base64url in landing 1.** Tokens (JSON Web Tokens, and URL-safe
  random tokens) use it, so it serves HMAC's first use. Recommended: yes,
  unpadded only, about 15 lines over a shared core.
- **Q3. Strict decoding,** rejecting nonzero pad bits and whitespace.
  Recommended: yes; a lenient decoder can be added when a named input
  needs it.
- **Q4. Verifying a received MAC.** A tag arrives as `Bytes` (or base64url
  text), and no program can build a digest from it. Options: (a)
  `verify_hmac_sha256(key, message, tag: Bytes) -> Bool`, comparing in
  constant time, as Rust's `Mac::verify_slice`; (b) a constant-time
  `matches(digest, tag: Bytes) -> Bool`; (c) neither until tokens land.
  Recommended: (a), in landing 2.

**The coordinator, 2026-12-02:** Q2, Q3 and Q4 (a) as recommended, put to
Keith; his answer is forwarded if it differs. Padded base64url is rejected,
and the README says so, since some APIs pad. MIME's line-broken bodies stay
out of scope: email is not planned. For Q4, constant time in Blorp is best
effort: accumulate every byte pair's XOR without an early exit, and test
that a difference at the first, a middle and the last byte is each found.
The README warns that `==` on `Bytes` is not constant time. A digest's `==`
is its written `Equatable`, which replaces the automatic one that its
private `Bytes` would give, and is constant time by the same intent.

The ergonomics and data-engineer review (2026-12-02, one pass, no blockers)
recommended the names and Q2 to Q4 as proposed. Its should-fixes are taken:
`UnexpectedPadding`, `MissingPadding` and `InvalidLength` split what were
two conflated variants; both error unions get `Stringable` wording with a
hint; the precedence is stated and tested; landing 2's example selects the
digest type; and digests get `Stringable`. Landing 3 will name its
percent-escape error `InvalidEscape`, so its constructors do not clash with
`HexError`'s, and its `Url` readers will avoid `Path`'s names.

## Alternatives rejected

- **Hashes as builtins,** as the legacy had them: against LD7 unless
  measured unacceptable.
- **`Option` failures,** as the legacy's `from_hex` and `base64_decode`
  returned: a caller cannot say which byte was wrong.
- **`String` digests,** as the legacy returned hex text: the length and the
  alphabet would be unchecked conventions, and HMAC would decode the hex it
  had just encoded.
- **Hashing `String`s directly:** `text.to_bytes().sha256()` says which
  bytes are hashed, and one signature per algorithm is half the surface.
- **Encodings in `bytes.brp`:** every program that reads a file imports
  `bytes`, and would load two error unions it does not use.

## Code

Sketches; the implementation is in the landing.

**base64's encoder** reads three bytes at a time and appends four digits to
one String, which grows in place:

```blorp
-- Each group of three bytes is four digits; a short last group is padded or
-- left short, as the form says.
private pure func encode(data: Bytes, digits: List[String], padded: Bool) -> String:
    values = data.to_list()
    var text = ""
    var start = 0

    while start < values.length():
        first = values.get_or(start, 0)
        second = values.get_or(start + 1, 0)
        third = values.get_or(start + 2, 0)
        ...
        start = start + 3

    text
```

**SHA-256's round constants,** as FIPS 180-4 section 4.2.2 prints them:

```blorp
-- The first 32 bits of the fractional parts of the cube roots of the first 64
-- primes (FIPS 180-4, 4.2.2), converted once while compiling.
private ROUND_CONSTANTS: List[Int] = words(
    "428a2f98 71374491 b5c0fbcf e9b5dba5 3956c25b 59f111f1 923f82a4 ab1c5ed5 "
        + ...
)
```

## Scope and non-goals

- **Touch:** the new modules under `blorp/standard_library/`, their suites
  under `blorp/test/test_standard_library/`, `COMPONENT_SOURCES` in
  `blorp/test/driver/driver.brp`, the library README's index and sections,
  `blorp/README.md` where it is user-facing, `NEXT.md`'s library-domains
  entry, and this plan. E2e ceilings only with measured evidence.
- **Do not touch:** `blorp/src/`, the runtime, or the prelude.
- **Not here:** TLS, sockets, compression, CRC-32, MD5, SHA-512, UUIDs (a
  later landing), streaming (incremental) hashing, and lenient base64.
- **Found, for later:** the LSP's percent-decoder
  (`src/lsp/protocol.brp:401`) could use landing 3's once it exists.

## Risks and unknowns

- **Embedded-library cost.** Every library line makes every compile a
  little dearer (`NEXT.md`, "Embedded-library size"), which can push e2e
  instruction ceilings. Each landing measures them on its branch, and the
  coordinator makes routine corrections.
- **Hash throughput.** Blorp's Int arithmetic is 64-bit and wrapping, so a
  32-bit word costs a mask after each addition. If 1 MB takes too long,
  the measurement goes to the coordinator before any builtin.
- **Constant evaluation of the round constants.** Met in landing 2: the
  evaluator has no shifts, so the reader adds digits arithmetically, which
  it can evaluate ("Follow-ups").

## Testing

Each module gets a component suite under
`blorp/test/test_standard_library/`, listed in `COMPONENT_SOURCES`:

- `test_base64.brp`: RFC 4648 section 10's vectors (`""`, `f`, `fo`, `foo`,
  `foob`, `fooba`, `foobar`) both ways in both forms; every byte value
  round-trips; each error kind with its exact offset; the empty input.
- `test_hex.brp`: every byte value both ways; uppercase accepted; each
  error with its offset; the empty input.
- `test_sha1.brp`, `test_sha256.brp`: FIPS 180-4's examples (`abc`, the
  448-bit message, one million `a`), the empty input, the padding edges at
  55, 56, 63, 64 and 65 bytes; RFC 2202 is SHA-1's HMAC and is not
  ported, and RFC 4231's seven cases cover HMAC-SHA256, key longer than a
  block included.

A deliberately broken implementation (one round constant changed, one
alphabet character swapped, the pad-bits check removed) must fail only its
own tests.

Commands, from the repository root:

```bash
make -C blorp compiler test-compiler
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=blorp/test/test_standard_library/test_base64.brp
make -C blorp test
gh workflow run blorp.yml --ref <branch>
```

## Acceptance criteria

- [ ] Each landing's vectors pass, and a deliberately broken implementation
      fails exactly its own tests.
- [ ] `make -C blorp test` and the dispatched Seed job are green on each
      landing's final commit.
- [ ] A code review has no open blocker or should-fix.
- [ ] READMEs, `NEXT.md` and this plan are updated in each landing's commit.
- [ ] Hash throughput on 1 MB is recorded under "Measurements".

## Release strategy

One squashed commit per landing, in order 1 to 5, each landed on green
gates. Nothing depends on these modules, so a landing that misbehaves is
reverted whole.

## Follow-ups

- **`wrapped_to_uint8`.** Landing 2 turns a masked `Int` into a byte with
  `to_uint8` and a never-taken `None` arm, as `src/lsp/protocol.brp:421`
  does. Replace it with W5 L3's `wrapped_to_uint8` once that lands, so the
  dead arm does not stay.
- **Shifts in constants.** The constant evaluator has no bit operations
  (`int.shift_left is not yet available while compiling a constant`), so
  landing 2 reads its hex constants with `word * 16 + digit`. Bitwise landed
  after the evaluator's operation table; adding them is compiler work.
- **The LSP's percent-coding.** `src/lsp/protocol.brp` has private
  `percent_encoded` and `percent_decoded`, which could use landing 3's.

## Measurements

Each landing's record. Host: Apple M4, arm64, macOS. Raw logs and samples
are under `build/libweb/` (ignored) in the landing's worktree.

### Landing 2: SHA-1, SHA-256 and HMAC-SHA256

Stacked on landing 1: base `92382d66c`, candidate `c103ac5be`.

- **Gate:** `make -C blorp test` passed, exit 0 (58, 267 and 35 test
  groups), log `l2-make-test-2.log`. `make -C blorp test-e2e
  INSTRUCTION_CHECK=on` passed, every ceiling held
  (`l2-e2e-instructions.log`). Replayed with landing 1 as main moved,
  last onto `5624ebccd` as `3e4840616`: the gate passed again
  (`l2-make-test-4.log`), with the Seed job on that commit (run
  `47016539376`).
- **`self-compile-cost 92382d66c c103ac5be --rounds 5`:**

  | | base | candidate | change |
  | --- | ---: | ---: | ---: |
  | fixed-input allocations | 13,850,807 | 13,850,807 | +0.0000% |
  | fixed-input peak heap, bytes | 204,941,667 | 204,941,667 | +0.0000% |
  | fixed-input instructions, median of 5 | 15,122,896,545 | 15,127,250,826 | +0.0288% |
  | own-source allocations | 13,850,807 | 13,852,619 | +0.0131% |
  | own-source peak heap, bytes | 204,941,666 | 204,993,460 | +0.0253% |
  | own-source instructions, median of 5 | 15,129,909,024 | 15,138,466,813 | +0.0566% |

  The fixed-input C is identical (`1e4b4a9081727f50`). A first run with
  three rounds read +0.35% for fixed-input instructions, with the base's
  own samples 0.5% apart while other gates ran; five rounds settle it.
- **Hello world:** 41,936 allocations with landing 1's library and 41,938
  with landing 2's, and byte-identical C. The README's SHA-256 example
  compiles with 185,117 allocations, most of them computing the round
  constants while compiling.

- **Lines:** `_sha_blocks.brp` 199, `sha1.brp` 159 and `sha256.brp` 249 in
  the library; the suites `test_sha1.brp` 123 and `test_sha256.brp` 287.
- **Tests:** 5 SHA-1 cases and 8 SHA-256 cases, against FIPS 180-4's
  examples, RFC 4231 (all seven cases; RFC 2202 is HMAC-SHA1's, which this
  landing does not have), RFC 6455's handshake, and digests at the padding's
  edges from Python's `hashlib`. Mutations, each failing only its own tests:
  - SHA-256's first round constant changed fails six of its eight tests,
    all but `verify` and the digest's own comparisons, which agree with
    themselves; SHA-1's pass;
  - SHA-1's first stage constant changed fails four of its five, and
    SHA-256's pass;
  - `same_bytes` reading only 16 bytes fails "verify accepts only the exact
    tag", which changes byte 0, 17 and 31 in turn;
  - a key longer than a block left unhashed fails "RFC 4231 cases" and
    "keys at a block's edge, and empty".
- **Review.** No blockers. Its two should-fixes are taken: each
  `compress` is split into FIPS 180-4's named functions (the four sigmas,
  the message schedules, and `choice` and `majority`, which both hashes
  share from `_sha_blocks`), so every rotation count sits in a function
  that cites its equation; and the byte loops count from `WORD_BYTES` and
  `LENGTH_BYTES`.
- **Throughput,** `clang -O2`, 1 MiB of `index % 251`, best of five, on an
  idle machine after the review's split: SHA-256 12.7 ms (82 MB/s), SHA-1
  12.2 ms (86 MB/s); before it, beside a running gate, 63 to 74 and 80. At
  `-O0`, as component suites compile, SHA-256 takes 808 ms (1.3 MB/s).
  Python's `hashlib`, through OpenSSL with the M4's SHA instructions, takes
  0.66 ms (1,592 MB/s). Blorp's is fast enough for what the web domain
  hashes: HMACs of tokens and handshakes, whose inputs are small. No
  builtin is proposed.
- **Suite time:** at `-O0` the million-`a` cases take most of the two
  suites' 2.3 s.

### Landing 1: base64 and hex

Base `ff0823351` (origin/main), candidate `8ce63729e`.

- **Lines:** `base64.brp` 282 and `hex.brp` 135 in the library; the
  suites `test_base64.brp` 310 and `test_hex.brp` 110.
- **Tests:** 13 base64 cases and 8 hex. Mutations, each failing only its own
  tests:
  - removing the pad-bits check fails "nonzero pad bits name the last
    digit";
  - a pad mask of 1 fails the same test, through its `I` and `C` cases;
  - `/` swapped for `.` in the standard spelling fails "every digit of both
    alphabets in order" and "bytes outside the alphabet are invalid
    characters";
  - hex reading only `A` to `E` fails "digits read in either case".
- **Gate:** `make -C blorp test` passed, exit 0 (51, 267 and 35 test
  groups), log `l1-make-test-2.log`. `make -C blorp test-e2e
  INSTRUCTION_CHECK=on` passed too, every e2e instruction ceiling held, so
  none moves (`l1-e2e-instructions.log`). Seed job: run `46977738276`.
  Replayed five times as main moved (`print_inline`, `style.brp`,
  `blorp run`, terminal landing B0, the concurrency kernel's removal): the
  gate passed again on each replay, last on `4126544ca` over `5624ebccd`
  (`l1-make-test-7.log`), with the Seed job on that commit (run
  `47016535821`).
- **`self-compile-cost ff0823351 8ce63729e --rounds 3`:**

  | | base | candidate | change |
  | --- | ---: | ---: | ---: |
  | fixed-input allocations | 13,704,550 | 13,704,550 | +0.0000% |
  | fixed-input peak heap, bytes | 203,244,812 | 203,244,812 | +0.0000% |
  | fixed-input instructions, median of 3 | 14,939,790,175 | 14,943,570,128 | +0.0253% |
  | own-source allocations | 13,704,550 | 13,705,802 | +0.0091% |
  | own-source peak heap, bytes | 203,244,811 | 203,288,932 | +0.0217% |
  | own-source instructions, median of 3 | 14,963,693,257 | 14,978,031,132 | +0.0958% |

  The fixed-input C is identical (`c8d23a68f137444f`).
- **Hello world** (`effects/hello.brp`, the candidate's test compiler, each
  library as `--library-root`): 41,763 allocations with main's library and
  41,764 with the candidate's, and byte-identical C. Instructions, five runs
  each in two alternating rounds: medians 88.89M and 89.04M with main's
  library, 88.52M and 88.75M with the candidate's, within noise.
- **A program using both modules,** the README's example: 108,529 compile
  allocations.
- **Throughput,** `clang -O2`, 1 MiB of `index % 251`: `to_base64` 14.9 ms
  (70 MB/s), `from_base64` 6.6 ms (160 MB/s), `to_hex` 13.5 ms (78 MB/s).
  At 4 MiB they take 43.7, 25.0 and 35.6 ms: linear, as the accumulators
  grow in place.
