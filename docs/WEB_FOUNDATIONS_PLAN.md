# Web foundations: base64 and hex, hashes, URLs, media types, HTTP messages

Status: landings 1, base64 and hex, and 2, SHA-1, SHA-256 and HMAC-SHA256,
landed on 2026-12-02. Revised on 2026-12-08 after a standards review, with
Keith's decisions W1 to W4 ("Standards"). Landings 3, URLs, and 4, media types,
landed. Landing 5 is split in two: 5a, the request reader, landed on
2026-12-08, and 5b, the response writer, landed on 2026-12-09, the calendar
having landed in `time`. Step 2 of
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
| `url` | 3 | RFC 3986 URLs and their resolution, percent-encoding, query strings | `Url`, `Authority`, `UrlError`, `PercentError`, `to_url`, `resolve`, `path_segments`, `percent_encode`, `percent_encode_bytes`, `percent_decode`, `percent_decode_bytes`, `from_query`, `to_query` |
| `media_type` | 4 | RFC 9110 media types, parsed and written, and by file extension | its own brief |
| `http` | 5 | RFC 9112 HTTP/1.1 requests read and responses written over `Bytes` | its own brief |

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
until W5's L3. The round constants are hexadecimal literals, spelled as
FIPS 180-4 prints them. Until Blorp had those literals, `hex_words`
converted hex text while compiling, adding each digit as
`word * 16 + digit`. Whole 64-byte blocks are read in place from the input; only the last one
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

### Standards

Each module names the standard it follows, and the limits it keeps on
purpose. Its README section repeats both, so a reader knows which inputs
another implementation accepts that Blorp refuses.

| Module | Follows | Deliberate limits |
| --- | --- | --- |
| `base64` | RFC 4648 section 4; section 5 as RFC 7515 (JSON Web Signature) profiles it, without padding | Strict: whitespace, nonzero pad bits and padded base64url are errors. WHATWG's "forgiving-base64", which browsers use for data URLs, is not provided. |
| `hex` | RFC 4648 section 8, which calls base 16 case-insensitive | Writes lowercase, reads either case. |
| `sha1`, `sha256` | FIPS 180-4; RFC 2104 for HMAC | None. |
| `url` | RFC 3986, strictly | No IRIs (RFC 3987), no internationalized host names (IDNA), no IPv6 zone identifiers (RFC 6874). Not the WHATWG URL Standard. Ports above 65535 are errors. |
| `url`'s query strings | The `application/x-www-form-urlencoded` format of the WHATWG URL Standard, section 5 | Strict: a malformed escape and invalid UTF-8 are errors, where the standard keeps the `%` and substitutes U+FFFD. |
| `media_type` | RFC 9110 section 8.3.1, with RFC 9110 tokens; RFC 6838 registrations for the extension table | The table holds only IANA-registered types. |
| `http` | RFC 9110 semantics and RFC 9112 HTTP/1.1 message syntax | Rejects wherever the RFCs let a recipient reject, and is lenient only where they require or recommend it (empty list elements, RFC 9110 section 5.6.1.2; empty lines before a request, RFC 9112 section 2.2). No HTTP/2 or HTTP/3, and no TLS (LD3). |

**Keith's decisions, 2026-12-08,** answering the standards review of this
plan:

- **W1. URLs follow RFC 3986 strictly,** not the WHATWG URL Standard that
  browsers implement. A text browsers accept but RFC 3986 does not is an
  error: a non-ASCII host (`https://bücher.example/`), a backslash, a space,
  a tab or newline inside the text.
- **W2. Query parsing is strict.** It reads the WHATWG form encoding (`+` is
  a space, `&` separates pairs, the first `=` splits a pair) but rejects a
  malformed escape and invalid UTF-8. Its documentation calls it strict and
  names the difference.
- **W3. Relative references and their resolution** (RFC 3986 sections 4.2
  and 5) are in landing 3. An HTTP client following a redirect needs them,
  since `Location` may be relative (RFC 9110 section 10.2.2).
- **W4.** Keith asked for this revision and for its review.

**Test data,** the coordinator's reading of Keith's "no third-party code":
the tests use the standards' own examples (RFC 3986 sections 1.1.2 and 5.4,
RFC 4231, RFC 9112's message examples) and public-domain government vectors
(NIST's). They do not import third-party suites such as web-platform-tests'
`urltestdata.json`, which is BSD-licensed. Keith may relax this.

### Landing 3: URLs, percent-encoding and query strings

**Problem.** A server routes on a request target's path and query, and a
client takes a URL apart to connect, writes its request line, and resolves
the relative `Location` of a redirect. No module parses a URL. The legacy's
`net/url.brp` split at the first `://`, `/`, `#`, `?` and `:` with no
validation (a port was `parse_int` of the rest, `None` when it failed),
returned `String` errors, and left percent-coding to C builtins.

```blorp
import:
    url: UrlError, PercentError, to_url, from_query


-- "https://example.com:8443/search?q=blorp+lang#top" has scheme "https",
-- authority Some({ user_info = None, host = "example.com", port = Some(8443) }),
-- path "/search", query Some("q=blorp+lang") and fragment Some("top"), so
-- its terms are [("q", "blorp lang")].
pure func search_terms(text: String) -> Result[List[(String, String)], String]:
    address ?= text.to_url().map_err(pure func(error: UrlError) -> String: "${error}")
    address.query.get_or("").from_query().map_err(pure func(error: PercentError) -> String: "${error}")
```

**The types.** A `Url` is RFC 3986's `URI`,
`scheme ":" hier-part ["?" query] ["#" fragment]` (section 3), as a
`private_create record`. Any module reads its fields; only `url.brp` builds
one, so every `Url` is a valid URI. The authority is one optional record,
because RFC 3986 allows user info and a port only beside a host.

```blorp
---
A URI (RFC 3986, section 3). Build one with `to_url` or `resolve`. Each part
is as written, still percent-encoded, after section 6.2.2.1's case
normalization: the scheme and host in lowercase, and the two hex digits of
every escape in uppercase. Writing a `Url` and parsing the text gives back
an equal `Url`.
---
private_create record Url {
    scheme: String,
    -- None unless `//` follows the scheme.
    authority: Option[Authority],
    -- May be "" ("http://example.com" has path ""). With an authority it is
    -- "" or starts with "/"; without one it never starts with "//". A
    -- String, not a `Path`.
    path: String,
    -- After `?`; Some("") for a bare `?`.
    query: Option[String],
    -- After `#`.
    fragment: Option[String]
}


---
A URI's authority (RFC 3986, section 3.2): `user_info@host:port`.
---
private_create record Authority {
    -- Before `@`. Section 3.2.1 deprecates a password here; it is kept, not
    -- interpreted.
    user_info: Option[String],
    -- A registered name, an IPv4 address, or an IP literal with its
    -- brackets; "" in file:///etc/hosts.
    host: String,
    -- 0 to 65535. None when absent or empty ("http://h:/"); leading zeros
    -- are not kept, so ":0080" is Some(80).
    port: Option[Int]
}
```

| Function | Result | Meaning |
| --- | --- | --- |
| `text.to_url()` | `Result[Url, UrlError]` | RFC 3986's `URI` rule, validated in full: scheme, user info, host (registered name, IPv4, IPv6 or IPvFuture literal), port, path, query and fragment, each against its section 3 grammar |
| `base.resolve(reference)` | `Result[Url, UrlError]` | parses `reference` as a `URI-reference` (section 4.1, relative or absolute) and resolves it against `base` by section 5.2's strict algorithm, removing dot segments (5.2.4) |
| `"${url}"` | `String` | the parts joined again (section 5.3) |
| `url.path_segments()` | `Option[List[String]]` | the path split at `/`, then each segment decoded, so `%2F` stays inside its segment; None when a segment's bytes are not UTF-8 |
| `text.percent_encode()` | `String` | each UTF-8 byte except the unreserved (`A`-`Z`, `a`-`z`, `0`-`9`, `-`, `.`, `_`, `~`) as `%XX` in uppercase (sections 2.1 and 2.3) |
| `data.percent_encode_bytes()` | `String` | the same for any bytes |
| `text.percent_decode()` | `Result[String, PercentError]` | each `%XX`, in either case, as its byte; the bytes must be UTF-8; `+` stays `+` |
| `text.percent_decode_bytes()` | `Result[Bytes, PercentError]` | the same without the UTF-8 check, since RFC 3986 lets an escape carry any byte (`%FF`) |
| `query.from_query()` | `Result[List[(String, String)], PercentError]` | the form encoding, strictly (W2): `&` separates pairs, empty pairs are skipped, the first `=` splits name from value (a pair without one has value `""`), `+` is a space, then each side is percent-decoded; order and repeats are kept |
| `pairs.to_query()` | `String` | the same encoding: a space as `+`, `A`-`Z`, `a`-`z`, `0`-`9`, `*`, `-`, `.` and `_` kept, every other UTF-8 byte as `%XX` |

`from_query` and `to_query` pair as `from_base64` and `to_base64` do. The
`_bytes` forms have names of their own because one module cannot declare a
function name twice, even for different receivers (`duplicate function
name`).

```blorp
---
Why `to_url` or `resolve` refused a text. An offset counts code points from
the start of the text that was parsed: for `resolve`, the reference.
---
fixed union UrlError:
    -- No `:` ends a scheme before the first `/`, `?` or `#`. Only `to_url`
    -- reports it, since a reference may be relative.
    MissingScheme
    -- The scheme does not start with a letter, or holds a character other
    -- than a letter, digit, `+`, `-` or `.`, at this offset.
    InvalidScheme(Int)
    -- A character its part cannot hold, such as a space, a backslash, a
    -- second `#` or any non-ASCII character.
    InvalidCharacter(Int)
    -- A `%` without two hex digits after it.
    InvalidEscape(Int)
    -- An IP literal that breaks section 3.2.2's grammar, or a `[` that no
    -- `]` closes, at the `[`.
    InvalidHost(Int)
    -- A port that is not digits from 0 to 65535, at its first character.
    InvalidPort(Int)


---
Why `percent_decode`, `percent_decode_bytes` or `from_query` refused a
text. An offset counts code points from the start of that text.
---
fixed union PercentError:
    -- A `%` without two hex digits after it.
    InvalidEscape(Int)
    -- The escapes starting at this offset decode to bytes that are not
    -- UTF-8. `percent_decode_bytes` never reports it.
    NotUtf8(Int)
```

A variant one function cannot reach is documented at the variant, as
`Base64Error.MissingPadding` is for `from_base64_url`. The unions share
`InvalidEscape`, the same fact under one name, as `path`'s `PathError` and
`SegmentError` share `Empty`; a module importing both writes
`UrlError.InvalidEscape`. Errors are found left to right, so the first
offending character's error is the one reported, after `MissingScheme`.
Each union implements `Stringable`, every variant with a hint:

- `MissingScheme`: "no scheme: write http://host/path; a request target
  such as /search?q=x is not a URL";
- `InvalidScheme`: "a scheme starts with a letter and holds only letters,
  digits, +, - and .";
- `InvalidCharacter`: "this character is not allowed here: write a space as
  %20 and other characters as UTF-8 escapes; a non-ASCII host needs its xn-- form";
- `InvalidEscape`: "write % itself as %25";
- `InvalidHost`: "an IPv6 host is written [::1], with no zone identifier";
- `InvalidPort`: "a port is digits from 0 to 65535";
- `NotUtf8`: "the escapes must spell UTF-8; use percent_decode_bytes for
  other bytes".

**Decisions in this brief:**

- **Validated in full.** Every part is checked against its section 3
  grammar, IPv6 literals included (`IPv6address` and `IPvFuture`, section
  3.2.2), so a `Url` is always an RFC 3986 URI. The draft's "full IPv6
  validation waits" is withdrawn: it would have accepted `[not-an-address]`.
- **Case normalization only** (section 6.2.2.1): the scheme and host,
  IP literals included, in lowercase, and escapes' hex digits in
  uppercase. Percent-encoding normalization (6.2.2.2) is not applied, and
  dot segments stay in a parsed path; `resolve` removes them, as section
  5.2 requires.
- **Round trips.** `"${url}"` parses back to an equal `Url`. A text comes
  back unchanged when it is already normalized: lowercase scheme and host,
  uppercase escapes, and no empty port or leading zeros in a port.
- **`resolve` keeps its result writable.** Section 5.2.4 can leave a path
  starting with `//` and no authority (base `x:/a`, reference `/.//g`
  gives `//g`), which section 3.3 forbids, because written out it would
  read as an authority. The result's path then starts with `/.`, as the
  WHATWG URL Standard writes such a path; it means the same resource and
  parses back to itself.
- **Ports above 65535 are errors.** RFC 3986's `port = *DIGIT` has no
  bound, but every scheme that uses a port means a TCP or UDP port, and an
  unbounded digit string would overflow `Int`.
- **Components stay encoded;** decoding is the caller's, per component,
  since a decoded `/` in a path segment means something else.
  `path_segments` decodes after splitting for that reason, and returns
  `Option` because a `Url`'s escapes are well formed by construction,
  leaving UTF-8 as its one failure. `""` gives `[]`, `"/"` gives `[""]`,
  `"/a/"` gives `["a", ""]`, and a rootless path splits the same way
  (`"a/b"` and `"/a/b"` both give `["a", "b"]`): a caller that needs the
  difference reads `path.starts_with("/")`. A server mapping a path to a
  file passes each segment to `path`'s `join_segment`, which rejects `.`,
  `..` and `/` (`SegmentError.DotSegment`).
- **Two encodings, because the web has two:** `percent_encode` for a path
  segment or any component, and the form encoding, `+` included, for
  queries, as every browser sends a form.
- **A request target is not a URL.** Landing 5 validates the target
  against its own form and the `Host` field against `uri-host [":" port]`,
  then joins them as RFC 9112 section 3.3 prescribes and parses that with
  `to_url`; it does not split `?` and `#` itself.
- **Default ports** (the legacy's `effective_port` and `is_https`) are a
  client's concern and wait for it.
- **Offsets count code points,** following `STRING_PLAN.md`'s S8 for text
  parsers, so `text.slice(offset, offset + 1)` shows the culprit.

**Tests** (`test_url.brp`):

- RFC 3986 section 1.1.2's examples (`ftp`, `http`, `ldap` with an IPv6
  literal, `mailto`, `news`, `tel`, `telnet`, `urn`), each part exact;
- every example of section 5.4.1 (normal) and 5.4.2 (abnormal) against its
  base `http://a/b/c/d;p?q`, exact, with `"http:g"` giving the strict
  parser's answer, `"http:g"`;
- `resolve`'s `//` case: base `x:/a`, reference `/.//g`, path `/.//g`,
  which writes and parses back unchanged;
- IP literals: `[::1]`, `[2001:db8::7]`, `[::ffff:192.0.2.1]` and `[v1.x]`
  accepted, `[2001:DB8::7]` lowercased; `[::1`, nine groups, `[g::]`, two
  `::` and a zone identifier (`[fe80::1%25en0]`) rejected with
  `InvalidHost` at the `[`;
- case normalization: `HTTP://Example.COM/A%c3%bc` has scheme `http`, host
  `example.com` and path `/A%C3%BC`;
- ports: empty, `0`, `65535`, `65536`, leading zeros;
- W1's refusals: a non-ASCII host and path, a backslash, a space, a tab,
  each `InvalidCharacter` at its code-point offset;
- round trips: every valid example parses, writes and parses to an equal
  `Url`, and every normalized one writes back to its own text;
- percent-coding: every byte value through the `Bytes` forms; `%FF`
  through `percent_decode` is `NotUtf8` at its `%`; non-ASCII text
  encodes each UTF-8 byte; lowercase escapes decode; `+` survives
  `percent_decode`;
- `path_segments`: `"/a%2Fb/c"` is `["a/b", "c"]`, `%FF` is None, plus the
  empty, root, rootless and trailing-slash cases;
- the form encoding: `+`, `%2B`, `a=1&&b`, `=x`, `a`, repeated names, each
  W2 refusal with its offset in the query text, and `to_query` round trips;
- precedence: a text with two faults reports the earlier;
- mutations: removing dot-segment removal fails only the section 5.4
  cases; accepting a zone identifier fails only its case.

### Landing 4: media types

**What it needs to do.** A server names the type of a file it sends, and
reads `Content-Type` to tell a form (`application/x-www-form-urlencoded`)
from an upload (`multipart/form-data`), whose `boundary` parameter it needs
to split the parts. So landing 4 is a parsed media type, not only a table.

**The standard.** RFC 9110 section 8.3.1:
`type "/" subtype *( OWS ";" OWS [ parameter ] )`, where type, subtype and
parameter names are tokens (section 5.6.2) and case-insensitive, and a
parameter value is a token or a quoted string (5.6.4); the two forms of a
value are equivalent (5.6.6). The parser takes RFC 9110's tokens, which
are broader than RFC 6838's `restricted-name` (section 4.2), because those
are what HTTP allows a sender to write.

- **`MediaType`,** a `private_create record` with `main_type` and
  `subtype`, both lowercased, and `parameters: List[(String, String)]`,
  names lowercased and values unquoted, in order. `main_type` avoids the
  keyword `type`.
- **`text.to_media_type() -> Result[MediaType, MediaTypeError]`,** strict:
  a missing `/`, a non-token character, an unterminated quoted string and a
  repeated parameter name (RFC 6838 section 4.3) are errors with offsets.
- **`"${media}"`** writes it back, quoting a value only when it is empty or
  not a token, and escaping only `"` and `\` inside quotes (5.6.4).
- **`media.get_parameter(name) -> Option[String]`,** matching the name
  without regard to case, as `json`'s `get_` readers are named.
- **`extension.media_type_for_extension() -> Option[MediaType]`,** taking
  an extension without its dot, as `path`'s `extension` returns it, and
  matching it without regard to case. An unknown extension is `None`,
  which answers the plan's earlier question. The server then omits
  `Content-Type`, leaving the recipient to assume
  `application/octet-stream` or examine the data (RFC 9110 section 8.3),
  or sends `application/octet-stream` itself; the server's brief chooses.
  The table holds the IANA-registered types, each entry citing its
  registration, and three unregistered ones. Keith first decided
  (2026-12-08) on registered types only: "We don't need any of that right
  now. We need to fill in the blanks for web server and clients; not
  browsers." Told that IANA registers no type for `wav`, `webm` or `tar`
  and that these are the types in common use, he said "If it's just
  inferring content type from file extension, I suppose we can fill that
  out", then "Yes, add them". So `wav` is `audio/wav`, `webm` is
  `video/webm` and `tar` is `application/x-tar`, kept together under a
  comment that says so.
- **Decisions made in the brief:**
  - `MediaTypeError` is a `fixed union`: `InvalidCharacter(Int)`,
    `UnexpectedEnd`, `UnclosedQuote(Int)` and `RepeatedParameter(Int)`,
    offsets in code points, each with a hint.
  - Written form: `type/subtype`, then `;name=value` with no space; a value
    is bare when it is a non-empty token, else quoted with `\` before `"`
    and `\` only; an empty value is `""`.
  - Strict: no `obs-text` (so a byte offset is a code-point offset), no
    whitespace beside `/` or `=`, none before or after the text (blanks
    that end it are `InvalidCharacter` at the first), empty parameters
    accepted, a repeated name reported when its name ends. `==` compares
    parameter values exactly.
- **Not here:** content negotiation (`Accept` and q-values, RFC 9110
  section 12.5.1), MIME sniffing, and multipart parsing (RFC 7578), each
  waiting for a named consumer.

### Landing 5: HTTP/1.1 messages

**What it needs to do.** Read a request from the bytes a connection has
delivered so far, and write a response, purely; the networking track's
server supplies the socket and the clock. Its brief, written before it
starts, must meet RFC 9112 and RFC 9110 as follows. Section numbers are
RFC 9112's unless named.

**The split (2026-12-08).** The writer must write `Date` in IMF-fixdate,
which needs a weekday and a month from a time, and the library had no
calendar yet (`time.brp` had `Duration` and a monotonic clock, and
`toml.brp`'s civil `Date` had no conversion from an instant). The calendar
was a port in `LIBRARY_DOMAINS_PLAN.md`'s step 2 with its own brief, and has
landed in `time`; the reader needed none of it. **Landing 5a** is the
reader, with the `Field` and `Status` types the writer reuses; **landing
5b** is the writer. "Writing a response" below is 5b's.

**Reading a request.** The reader works in two steps, so a server can act
between them:

1. **The head:** the request line and the header section. Its result is
   the head and the bytes it used, more bytes needed, or a rejection.
2. **The body,** framed as the head says, **one part per call:** one whole
   chunk, or a whole `Content-Length` body. Its result is that part, or
   the end with any trailer fields, with the bytes used, more bytes
   needed, or a rejection. This refines the first draft, whose body step
   returned the whole body. Each call reads from the start of the bytes it
   is given, so a peer that sends a chunked body in one-byte chunks, one
   byte per packet, would make the server rescan every chunk line on every
   call: time quadratic in the body, on the order of 10^11 steps for a
   1 MiB body from one connection. One part per call bounds each call's
   work by one chunk line, so the total is linear. It is the shape of
   Rust's `httparse` (`parse_chunk_size`), and what the streaming bodies of
   `LIBRARY_DOMAINS_PLAN.md`'s "Decisions" (2026-12-08) will need. The head
   stays one step, with a `previously_received` hint that keeps a head fed
   a byte at a time linear (see the Measurements entry).

Feeding a message one byte at a time must give the same results as feeding
it whole. (The head step reports a fault when its parse runs: at the end of
the section, at a bare CR or LF, or past the head's bound, not at the
fault's first byte, and so not when the request line's CRLF arrives:
`GET /\r\n`, an HTTP/0.9 request, is `Incomplete` until a server's timeout
ends it, and `GET /\r\n\r\n` is `InvalidRequestLine`. This is a deliberate
cost of the linear head step, and the header limits still bound the bytes;
the body step reports at the first byte.) A rejection is a reason from a
union, and a total function maps each reason to its status code, so a
rejection cannot carry an arbitrary number. Every rejection closes the
connection, because the body may be unread (section 9.3: a server "MUST read
the entire request message body or close the connection"), and its response
carries `Connection: close` (section 9.6). The same rule covers a server
that answers after the head without running the body step, as it may for
`Expect` or a failed authorization: the writer is told whether the body was
read, and when it was not, the response carries `Connection: close` and the
server closes (RFC 9110 section 10.1.1 also asks such a server to say
whether it will close). A server that keeps the connection runs the body
step first and discards the body.

- **`Expect: 100-continue`** (RFC 9110 section 10.1.1). A head that asks
  for it tells the server so; the server writes an interim 100 response,
  or a final status, before reading the body, since it "MUST NOT wait for
  the content". An HTTP/1.0 request's expectation is ignored, as that
  section requires, and any other expectation is answered with 417, the
  strict choice it allows.
- **Request line** (section 3): method, request target and version, each
  separated by a single space (the strict choice; section 3 lets a
  recipient split on any whitespace). The method is a token, kept as
  written, since methods are case-sensitive (RFC 9110 section 9.1); one
  longer than the limit is 501 (section 3). The version is `HTTP/` and two
  digits, `HTTP` case-sensitive (section 2.3); `HTTP/1.x` for x above 1 is
  read as 1.1 (RFC 9110 section 6.2), and any other major version is 505
  (RFC 9110 section 15.6.6). One empty line before the request line is
  skipped (section 2.2 SHOULD ignore at least one), one of the reader's two
  leniencies; a second is `InvalidRequestLine`, so a peer cannot send
  them forever.
- **Lines** (section 2.2): outside the content, each line ends with CRLF;
  a bare LF there is 400 (a recipient MAY accept it as a line end), and so
  is a bare CR. A line
  starting with whitespace between the request line and the first field
  is 400 (section 2.2 lets a recipient reject it or consume it).
- **Request target** (section 3.2), validated against its own form:
  - origin-form, `absolute-path ["?" query]`;
  - absolute-form, RFC 3986's `absolute-URI`, which an origin server MUST
    accept (3.2.2);
  - asterisk-form, only with `OPTIONS` (3.2.4);
  - authority-form belongs to `CONNECT` (3.2.3), which this library does
    not implement: 501.

  A fragment is 400, and so is user info in an absolute-form target (RFC
  9110 section 4.2.4). A target longer than the limit is 414 (section 3,
  MUST); the default limit allows a request line of at least 8,000 octets,
  the minimum section 3 recommends.
- **Host** (section 3.2): an HTTP/1.1 request with no `Host`, more than
  one, or an invalid value is 400. The value must be
  `uri-host [":" port]` with a nonempty host, since an `http` or `https`
  URI with an empty host MUST be rejected (RFC 9110 sections 4.2.1 and
  4.2.2). An HTTP/1.0 request without `Host` is 400 when its target is in
  origin-form or asterisk-form, the rejection section 3.3 allows when the
  target URI's authority is empty; an absolute-form target brings its own
  authority. With an
  absolute-form target, `Host` must still be valid but the target's
  authority is used (3.2.2, MUST ignore).
- **Target URI** (section 3.3): the scheme is an input to the reader,
  since only the server knows whether the connection is secured. The
  validated host and target are joined as section 3.3 says and parsed with
  `url`'s `to_url`. Validating each piece first stops a `Host` of
  `a.example/admin?` from turning `/x` into the path `/admin`.
- **Fields** (section 5): a field name is a token, compared without regard
  to case. Whitespace between a name and its colon is 400 (5.1, MUST). A
  folded line (`obs-fold`) is 400 (5.2 allows it). A value follows RFC 9110
  section 5.5: CR, LF and NUL are 400 (the strict choice it allows), other
  control characters but tab are 400 too (it calls them invalid), and
  leading and trailing whitespace is not part of the value. Order and
  repeats are kept. A list field such as `Transfer-Encoding`, `Connection`
  or `Expect` skips empty elements (`chunked,` or `, close`), the reader's
  second leniency, because RFC 9110 section 5.6.1.2 says a recipient MUST
  accept them.
- **Body length** (section 6), the rules that stop request smuggling:
  - `Transfer-Encoding` in an HTTP/1.0 request is faulty framing: 400 and
    close (6.1, MUST);
  - `Transfer-Encoding` with `Content-Length` is 400 and close (6.1 lets
    a server reject it, and MUST close);
  - `Transfer-Encoding` whose final coding is not `chunked`, or that
    applies `chunked` twice, is 400 and close (6.3, item 4; 6.1);
    another coding before `chunked` is 501 (6.1), since only `chunked` is
    implemented; coding names compare without regard to case (section 7);
  - `chunked` (7.1): chunk extensions parsed and ignored, within a length
    limit (7.1.1); trailer fields read and kept apart from the header
    fields (7.1.2);
  - `Content-Length` (RFC 9110 section 8.6): digits only; several fields
    or a list are 400 and close even when the values agree (the strict
    choice 8.6 allows);
  - each length, decimal or hexadecimal, is checked against the body
    limit as its digits are read, so a numeral too large for `Int` is
    rejected before it can wrap (7.1 and RFC 9110 section 8.6 say a
    recipient MUST anticipate overflow); a body over the limit is 413;
  - neither field means no body (6.3, item 7).
- **Limits,** a record the caller sets, with defaults: request target
  (414), method (501), header section (431, RFC 6585 section 5), body
  (413, RFC 9110 section 15.5.14) and chunk extension (400). Principle 1:
  no input makes the reader allocate without bound. The head step checks
  its limits when its parse runs (above); the body step, as bytes arrive.
- **Persistence** (section 9.3): an HTTP/1.1 request keeps the connection
  open unless it says `Connection: close`; an HTTP/1.0 request closes it
  unless it says `keep-alive`. Connection options compare without regard to
  case (RFC 9110 section 7.6.1).

**Writing a response** (landing 5b, with these refinements of the first
draft, each from its brief's review):

- **A checked status:** a `Status` is a *final* status, 200 to 599; the first
  draft said 100 to 599. The one interim response written is `100 Continue`,
  which has its own function, and a 1xx passed where a final response belongs
  would be written as if it ended the exchange. `101` needs `Upgrade` and `103`
  is not here, so a 1xx cannot be a `Status`. `to_status` builds any code in the
  range; the 44 registered codes (RFC 9110 section 15, RFC 6585) have constants,
  one per code. The status line is `HTTP/1.1`, the code and the reason phrase,
  with the space before the phrase written even when the phrase is empty
  (section 4, MUST). 305, 306, 418 and 426 have no constant (426 needs
  `Upgrade`, which the writer owns).
- **Checked fields:** `to_field` builds a field only when the name is a token
  and the value is visible ASCII with spaces or tabs between (RFC 9110 section
  5.5), so a response cannot carry an injected line (response splitting).
- **The writer owns the framing:** `content-length`, `transfer-encoding`,
  `connection`, `upgrade` and `date`; `to_field` refuses them and a `Response`
  holding one (copied from a request's head, say) has it dropped. It frames by
  `Content-Length` and never writes `Transfer-Encoding` in this landing:
  - `204` and `304` carry no `Content-Length` and no content (RFC 9110 section
    8.6, MUST NOT on 204; the 304 refines the first draft, since omitting the
    length is never wrong);
  - `205` carries `content-length: 0` and no content (RFC 9110 section 15.3.6),
    since without a length it would be read until the connection closes
    (section 6.3, item 8);
  - a response to `HEAD` carries the body's length and none of it. The caller
    passes the body a `GET` would send, not a length, so no wrong length can be
    passed (an empty body would give `content-length: 0`, which section 8.6
    forbids unless true), as Go's server does;
  - any other response's `Content-Length` is its body's length.
- **The connection's state is the server's to say.** `Exchange` carries the
  request head, `body_read` (a request without content counts as read) and
  `closing` (a server that does not keep connections, or is shutting down, or
  answers `408`, must say `close`: RFC 9112 section 9.6, RFC 9110 section
  15.5.9). `keeps_connection` is the request's `persistent`, content read, and
  not `closing`. When it is False the response says `connection: close`; when it
  is True on an HTTP/1.0 request the response says `connection: keep-alive`
  (Appendix C.2.2).
- **Rejections have their own writer,** `write_rejection`: the rejection's
  status, `content-length: 0` and `connection: close`, no content for any
  method, since the reader can reject a request before its method is known
  and a response to `HEAD` must not carry content (RFC 9110 section 9.3.2).
- **Interim responses:** `write_continue` writes `HTTP/1.1 100 Continue` for
  the reader's `Expect` step; the reader sets `expects_continue` only on
  HTTP/1.1 requests, so it is never sent to a 1.0 client (RFC 9110 section
  15.2, MUST NOT).
- **`Date`** (RFC 9110 section 6.6.1): the writer takes the time as an
  `Option`. With a time it writes `date` in IMF-fixdate (5.6.7) on every final
  response (a MUST on 2xx to 4xx, a MAY on 5xx; one rule is simpler); with
  `None`, a server without a clock, it writes none, as such a server MUST
  NOT. `to_http_date` writes the same date for `last-modified` and similar
  fields. Reading an HTTP-date waits for its first consumer (conditional
  requests, or the client); it must then accept all three formats and
  take the current time, which rfc850-date's two-digit years need (5.6.7,
  MUST).
- **Field bytes:** names go out lowercase, as the reader stores them (names
  ignore case, and HTTP/2 and HTTP/3 require lowercase), and a value goes out a
  byte per code point, so a request's `obs-text` byte is written back as itself.
  The version is always `HTTP/1.1`, also to a 1.0 request (RFC 9110 section
  6.2).
- **Methods:** a general-purpose server MUST support `GET` and `HEAD` (RFC
  9110 section 9.1) and answers 501 to a method it does not implement; the
  server's README example does both.

**Dependencies:** landing 3, for the target URI; the calendar, in `time`,
for IMF-fixdate's weekday, day and month; the wall clock (that plan's step
3) only for the server that calls the writer. The Bytes toolkit and
`binary`, which the earlier outline waited for, have landed.

**Tests** take RFC 9112's examples; every rejection above with its status
code and its closed connection; the smuggling cases (both length fields;
two `Content-Length` fields, equal and different; `Transfer-Encoding:
chunked, gzip` and `gzip, chunked`; `Transfer-Encoding` in HTTP/1.0; a
20-digit `Content-Length` and a 17-digit chunk size; a folded line; a space
before a colon; a bare CR); the `Host` cases (missing, repeated, empty,
injected path, absolute-form with a different `Host`); `Expect:
100-continue` in HTTP/1.1 and 1.0; `HTTP/1.2` read as 1.1 and `HTTP/2.0`
answered with 505; the framing of 1xx, 204, 304 and `HEAD` responses; an
early final response without the body step closing the connection; empty
list elements; a response with and without a clock; each limit at and past its bound; and
the one-byte-at-a-time property for both steps.

**Not here:** HTTP/2 and HTTP/3, TLS (LD3), cookies (RFC 6265),
compression, caching and conditional requests, range requests, chunked
responses and streaming, multipart bodies (RFC 7578), WebSocket framing
(RFC 6455's handshake already has `sha1` and `base64`), and the client's
half (writing requests, reading responses), which the networking track's
client brings with its own brief.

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

**The 2026-12-08 revision's reviews,** one per concern. A standards review
read every section the plan cites, in the RFCs and the WHATWG URL
Standard; an ergonomics review read the API against the library. Taken:

- the standards review's two blockers, both in landing 5: the
  `Expect: 100-continue` step between head and body, and no
  `Content-Length` on 1xx and 204 responses, nor on `HEAD` and 304
  responses unless it is a 200 `GET` response's length;
- its should-fixes: `Host` and the target validated before the target URI
  is joined; lengths checked against the limit as their digits are read;
  bare CR rejected only outside the content; every rejection closing the
  connection; RFC 9110's whole field-value grammar; `Transfer-Encoding` in
  HTTP/1.0; repeated `Content-Length` rejected even when equal; `resolve`'s
  `//` path; minor versions above 1.1; `Date` without a clock and
  rfc850-date's years; the `Authority` record; and its citation nits;
- the ergonomics review's: round trips stated as `Url` equality;
  `path_segments` returning `Option`; `NotUtf8` with an offset; a hint for
  every variant; `from_query` for `parse_query`; `main_type` and
  `get_parameter`; extensions without a dot; in landing 5, a union of
  rejection reasons, a checked status and checked fields; and an example
  that surfaces errors.

A second round on the blocker and soundness fixes confirmed them all and
found four more, each taken: a final response sent before the body is
read closes the connection (RFC 9112 section 9.3); a bare LF is rejected
only outside the content; empty list elements are accepted (RFC 9110
section 5.6.1.2, MUST); and a `HEAD` response's length is the `GET`
response's, whatever its status. It also limited the HTTP/1.0 `Host`
rejection to targets without their own authority.

**Landing 5b's brief was reviewed for standards conformance and for
ergonomics;** its findings are folded into "Writing a response" above. Two
suggestions were declined: `encode_response` for `write_response`, because
the reader's pure steps are `read_request_head` and `read_body_part`, and the
writer pairs with them; and a `content_type_field(MediaType) -> Field`,
because a `MediaType` itself comes from an `Option` or a `Result`, so it moves
the unwrapping without removing it.

Declined: one `percent_encode` name for `String` and `Bytes`, because a
module cannot declare a name twice (probed: `duplicate function name`);
and a second error union for `resolve` without `MissingScheme`, because
`Base64Error.MissingPadding` already sets the precedent of a variant
documented as one function's.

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
  later landing), streaming (incremental) hashing, lenient base64, IRIs and
  internationalized host names, and the rest of each landing's "Not here".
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
  landing 2 read its hex constants with `word * 16 + digit` until hexadecimal
  literals replaced them. Bitwise landed
  after the evaluator's operation table; adding them is compiler work.
- **A query lookup:** the first value for a name in `from_query`'s pairs,
  once a server needs it more than once; `find` serves until then.
- **The LSP's percent-coding.** `src/lsp/protocol.brp` has private
  `percent_encoded` and `percent_decoded`, which could use landing 3's.
- **NIST's SHA test vectors.** The SHA suites use FIPS 180-4's examples and
  padding edges. NIST's public-domain byte-oriented vectors cover every
  message length up to several blocks; adding them is cheap if a hash
  change ever needs more assurance.
- **Forgiving base64, IRIs and IDNA** wait for a named consumer: parsing
  data URLs as browsers do, or accepting a non-ASCII host (W1 rejects it).

- **A field from a literal is an `Option`.** `to_field("Content-Type", "text/html")`
  returns `Option[Field]`, so a handler that sends a fixed field writes a
  three-line `match` (the README's `html_fields`) to turn it into a list. A
  literal that cannot be wrong is the common case. Revisit after a server uses
  it: options are a `fields_of(pairs)` that drops refused pairs, or a `Field`
  built from a compile-time-checked literal.
- **Reading an HTTP date:** landing 5's `Date` bullet says when, and what it
  must accept.

## Measurements

Each landing's record. Host: Apple M4, arm64, macOS. Raw logs and samples
are under `build/libweb/` (ignored) in the landing's worktree.

### Landing 5b: the response writer

Base `31b90179c`, one commit on `claude/http-response`. Logs are under
`build/libhttp-response/` in the landing's worktree.

- **Lines:** `http.brp` 1,592 to 2,028 formatted (ceiling 2,140; 436 new
  lines against about 310 estimated); `test_http.brp` 2,004 to 3,002; 76 cases
  in the suite, 19 new (`narrow3.log`, whose 77th pass line is the suite's).
- **Mutations** (eleven), each run and reverted, in `mutations.txt` and
  `mutate.py`: every one fails only tests of its own subject. The record
  joins two runs against `d47c9d38a`: the first stopped at mutation 8, whose
  pattern did not match, and the second ran 8 to 11 after it was fixed;
  `mutate.py` now runs all eleven.
- **Hello world** (`effects/hello.brp`, the candidate's test compiler,
  `BLORP_LEAK_CHECK=strict`): 55,336 allocations with main's library and
  55,335 with the candidate's, byte-identical C.
- **Importers pay for `time`.** A program that imports only `read_request_head`
  compiles with 386,749 allocations against main's library and 418,493 with
  the candidate's (+31,744, +8.2%), of which `time`'s calendar is about
  19,000. `test_http.brp`, as a program with a trivial `main`: 728,508 to
  982,478 allocations, with the suite itself 1,000 lines longer.
- **Gate:** `make -C blorp test` on `d47c9d38a`: 5,220 passed, 0 failed
  (`make-test.log`). The review's fixes then added two comments to
  `http.brp` and changed this plan (the http suite: `narrow-amended.log`).
  Rebased onto `d1cc406c7`, whose two new commits change code generation
  and add the CI script: 5,223 passed, 0 failed (`make-test-rebased.log`).
- **Self-compile cost** (`self-compile-cost 31b90179c d47c9d38a --rounds 3`,
  `self-compile-cost.log`): fixed input allocations +0.0000% (ceiling
  +0.05%) and instructions -0.011% (+0.3%), byte-identical C; own source
  allocations +0.004% and instructions +0.140%, reported, not held. The
  compiler does not import `http`, so it was not rerun after the rebase.
- **Review** (one pass, no blockers): the probes held every rule, and no
  input put a CR or LF outside the content or a second framing field into a
  response. Taken: these counts, the follow-up's wording, the mutation
  record's note, and comments on two unreachable fallbacks. Declined: naming
  `"HEAD"`, `"close"` and `"keep-alive"`, since the reader writes every
  protocol token as a literal beside its RFC citation, and naming only the
  writer's would be inconsistent; and four style nits.

### Landing 5a: the request reader

Base `33cff5089`, one commit on `claude/http-request`. Logs are under
`build/libhttp/` in the landing's worktree.

- **Lines:** `http.brp` 1,592 formatted, under its ceiling of 1,640;
  `test_http.brp` 2,004, formatted.
- **Line ceiling, a coordinator correction (2026-12-08).** `http.brp` was
  set at 1,500 lines (about 1,000 estimated, times landings 3 and 4's 1.5).
  The first draft measured 1,468. It parsed the head from the start on
  every call, so a 16 KiB head fed one byte at a time took about 10 s of
  CPU, which a trickling peer could repeat per connection. The fix, a scan
  of only the newly received bytes before the full parse (picohttpparser's
  `last_len`), is new code. Compressing text to fit would hide growth,
  which the repository's rules forbid, so the ceiling became 1,560 lines. The draft
  then met it at 1,538. The code review found that reading parts or
  pipelined requests by slicing the buffer copied quadratically, and that a
  flood of empty lines defeated the fast path; the fixes (a start offset
  on both steps, one leading empty line, a clamped hint, an `Option` in
  place of a sentinel) are new code, so the coordinator raised the ceiling
  again, to 1,600. The draft met it at 1,597. Keith then asked for an
  edge-case pass before landing ("Before landing"); it found the bare-LF
  reasons and the leading-zero rules inconsistent, and the fixes (one
  chunk-line limit in place of a 16-digit cap, and the trailer and
  request-line notes) brought a last correction, to 1,640.
- **Tests:** 57 cases, the narrow suite passing (`narrow.log`).
- **Mutations** (seven), each reverted, each failing only tests about its
  own subject (`mut1.log` to `mut7.log`, summary in `mutations.txt`): a bare
  LF accepted as a line end (4 tests); `Transfer-Encoding` accepted with
  `Content-Length` (1); two equal `Content-Length` fields accepted (1); a
  `Content-Length` read whole before it is compared with the limit (1);
  `Host` joined without validating (2); `obs-fold` accepted as a
  continuation (2); and, added in the edge-case pass, the chunk-size check
  against `body_bytes` removed, so a size is read whole (4).
- **Hello world** (`effects/hello.brp`, the candidate's test compiler, each
  library as `--library-root`, `BLORP_LEAK_CHECK=strict`): 55,335
  allocations with main's library and 55,334 to 55,335 with the candidate's
  (the final commit gave 55,334), and byte-identical C.
- **The head's rescans, and the hint.** As first written, a head of 255
  field lines of 64 bytes (16,347 bytes with its request line), fed one byte
  at a time, took about 10 s: every call parsed from the start, so one
  trickling connection cost a server that much CPU. The fix is
  picohttpparser's `last_len`: `read_request_head` takes
  `previously_received`, the length at the previous `Incomplete` call (0 on
  the first). It scans only from three bytes before that, and returns
  `Incomplete` without parsing unless those bytes hold a bare CR or LF or
  the CRLF CRLF that ends the section, or `received` is past the head's
  bound (`method_bytes + target_bytes + header_section_bytes` plus the
  request line's 12 fixed bytes). The hint decides only when the whole
  parse runs, never its result; 0 is always correct, a wrong hint only
  delays an answer to the section's end or the bound. The cost: head faults
  surface at the section's end, a bare CR or LF, or the bound, not at their
  first byte. The same test now takes about 0.1 s over the test's own 1.7 s
  of prefix copies with the true length, and about 3 s over it with the hint
  always 0 (suite runs of 1.8 s and 4.8 s, `clang -O2`, Apple M4); after the
  offsets below it still takes 1.7 s in all, the test's own copies. The hint
  is the length at the previous call *for this request*, `start` on its first
  call, clamped to `start` when below it or above `received.length()`; a
  server resets it for each request on a kept-alive connection, since the
  bytes after the previous request were never scanned.
- **Offsets.** Both steps take `start` and `used` counts from it, since
  `Bytes.slice` copies: a loop that slices the rest of the buffer per part
  copied about 90 GB for a 1 MiB buffer of one-byte chunks (20,000 chunks
  took 1.7 s when sliced). By offset, the 20,000 one-byte chunks (120,005
  bytes) take 0.02 s in the suite. One empty line before the request line is
  skipped and a second is `InvalidRequestLine`, which ends a flood of `\r\n`
  that would otherwise trigger a full parse every second byte.
- **Decisions of the implementer:** the body step takes the bytes first
  (`received.read_body_part(start, framing, content_read, limits)`), as
  `read_request_head` does, since the brief's README example calls it with
  the bytes as receiver and its signature did not; `server_wide` is a
  function, `head.is_server_wide()`, not a field, since it is exactly an
  empty target path; `expects_continue` is false for `Length(0)` as for
  `NoBody`, there being no content (RFC 9110, section 10.1.1); a bare CR or LF is
  `BareLineEnd` everywhere in the head, the request line included, where the
  brief's "earlier row wins" would make it `InvalidRequestLine` in the
  request line; a byte past a section limit is `HeaderSectionTooLarge`
  even when it would also be another fault; a chunk extension is checked
  against its grammar when its line's CRLF arrives.
- **Keith's edge-case pass (before landing).** About 290 probes from kinds
  of cases that other parsers and smuggling write-ups test (nothing
  copied) became rows in nine new table tests: framing obfuscations,
  `Content-Length` forms, `Expect`, targets, the version string, chunk
  lines, extensions, terminators, trailers, offsets and clamps. Three
  results changed. (1) Request-line faults wait for the section's end, a
  bare CR or LF, or the bound (rule 1 above), pinned by `GET /\r\n` being
  `Incomplete`: the code was right and the brief was overtaken by the
  linear head step. (2) One reason for a bare line end: a bare CR or LF
  outside the content is `BareLineEnd` in the chunked body too (size line,
  after chunk data, last chunk, trailer), as it already was in the head,
  so a client sees one reason for one fault. (3) Leading zeros count by
  value: the 16-digit chunk-size cap is gone, a size is checked against
  `body_bytes` digit by digit, and `chunk_extension_bytes` became
  `chunk_line_bytes`, one limit (default 1,024) for the size digits and
  extensions together, up to the CR; exceeding it is `ChunkLineTooLong`
  (400). `Content-Length` keeps accepting leading zeros, bounded by the
  header section limit. Trailer fields never govern framing; the reader
  returns them unfiltered and the docs say a server must not merge
  `Content-Length`, `Transfer-Encoding` or `Host` from them into the head
  (RFC 9110, section 6.5.1).
- **Gate:** `make -C blorp test` on `05b90e317`, the final code (the landing
  commit amends only its docs and one comment), 5,145 passed, none failed
  (`make-test.log`); the review fixes' commit before the edge-case pass gave
  5,136. Main then moved to `ee1011ca5`, which touches `blorp/src`; rebased
  onto it, the gate passed again with 5,157 (`make-test-rebased.log`), and
  CI passed on the rebased commit.
- **A README fix before landing.** The review-fix round had left two copies
  of the library README's HTTP section: the first held the new opening,
  offset and hint text and then repeated the Bytes table and the Binary
  through Media types sections; the second held the old sliced-buffer
  opening and the new tables, limits and rejection text. The edge-case
  review read only its own round's delta and missed it. The coordinator kept
  the new text from each copy and removed the rest, so the README gains one
  index line and one HTTP section, as `git diff` against main shows. Lesson:
  a review of a later round also reads the whole diff against the base, not
  only the round's delta.
- **Self-compile cost** (`self-compile-cost 33cff5089 05b90e317 --rounds 5`,
  `self-compile-cost.log`): fixed-input allocations +0.0000% (ceiling
  +0.05%), instructions −0.016% (+0.3%), and byte-identical C; own-source
  allocations +0.014% (+0.1%), instructions +0.21% (+0.3%), peak heap
  +0.057%.

### Landing 4: media types

Base `6cc4873e4`, one commit on `claude/media-type`. Logs are under
`build/libmedia/` in the landing's worktree.

- **Gate:** `make -C blorp test` passed on `63ce1c777`, exit 0, 5,088
  passes and no failures (`make-test.log`), with the dispatched CI run
  `48218238341` on the same commit. Replayed onto `77664949c` as main
  moved, the gate passed again: 5,088 passes, no failures
  (`make-test-rebased.log`).
- **`self-compile-cost 6cc4873e4 63ce1c777 --rounds 5`,** against the
  ceilings set before implementation:

  | | base | candidate | change | ceiling |
  | --- | ---: | ---: | ---: | ---: |
  | fixed-input allocations | 16,263,206 | 16,263,206 | +0.0000% | +0.05% |
  | fixed-input peak heap, bytes | 234,725,382 | 234,725,382 | +0.0000% | |
  | fixed-input instructions, median of 5 | 18,044,840,262 | 18,032,594,936 | -0.0679% | +0.3% |
  | own-source allocations | 16,263,206 | 16,264,554 | +0.0083% | +0.1% |
  | own-source peak heap, bytes | 234,725,381 | 236,867,678 | +0.9127% | |
  | own-source instructions, median of 5 | 18,053,985,630 | 18,064,185,453 | +0.0565% | +0.3% |

  The fixed-input C is identical (`525c4f026d945f3a`). Own-source peak
  heap, which has no ceiling, rose 0.91% while its allocations rose
  0.008%. Raw samples are under
  `build/self-compile-cost/6cc4873e4-63ce1c777/`.
- **Lines:** `media_type.brp` 569 formatted; `test_media_type.brp` 427.
- **Line ceiling, a coordinator correction (2026-12-08).** `media_type.brp`
  was set at 550 lines, allowing for Blorp's verbosity as landing 3
  measured it. The first draft met it exactly, at 550, but only after
  comments were shortened to make room for the three unregistered entries
  Keith added after the ceiling was set. The review then asked for each
  entry's correct registry reference, rewrapped text, and an outcome
  union in place of two flags that could disagree. Compressing text to fit
  would hide growth, which the repository's rules forbid, so the ceiling
  became 580 lines.
- **Tests:** 20 cases, narrow suite passing (`narrow.log`).
- **Mutations** (six), each reverted, each failing only tests about its own
  subject (`mut1.log` to `mut6.log`): type and subtype not lowercased; a
  repeated parameter accepted; the writer never quoting; case-sensitive
  extension lookup; quoted-pair unescaping skipped; obs-text accepted.
- **Hello world** (`effects/hello.brp`, the candidate's test compiler, each
  library as `--library-root`, `BLORP_LEAK_CHECK=strict`): 55,335
  allocations with main's library and with the candidate's, 55,334 on a
  rerun of each, and byte-identical C.
- **Deviation:** the brief's test list said a tab in a quoted string is
  refused, but its grammar (`qdtext`) allows HTAB, so a tab is accepted and
  written quoted; other controls are refused.

### Landing 3: URLs

Base `7a529b74b`, one commit on `claude/url`. Logs are under `build/liburl/`
in the landing's worktree.

- **Gate:** `make -C blorp test` passed on `095a8e4f4`, exit 0, 5,053
  passes and no failures (`make-test.log`), with the dispatched CI run
  `48199779957` on the same commit. Replayed onto `ff2b2fe8e` as main
  moved, the gate passed again: 5,056 passes, no failures
  (`make-test-rebased.log`).
- **`self-compile-cost 7a529b74b 095a8e4f4 --rounds 5`,** against the
  ceilings set before implementation:

  | | base | candidate | change | ceiling |
  | --- | ---: | ---: | ---: | ---: |
  | fixed-input allocations | 16,081,072 | 16,081,072 | +0.0000% | +0.05% |
  | fixed-input peak heap, bytes | 232,178,407 | 232,178,407 | +0.0000% | |
  | fixed-input instructions, median of 5 | 17,692,211,754 | 17,690,639,832 | -0.0089% | +0.3% |
  | own-source allocations | 16,081,072 | 16,082,905 | +0.0114% | +0.1% |
  | own-source peak heap, bytes | 232,178,406 | 232,256,269 | +0.0335% | |
  | own-source instructions, median of 5 | 17,721,708,442 | 17,742,810,518 | +0.1191% | +0.3% |

  The fixed-input C is identical (`97e76ae00ff981f0`). Raw samples are
  under `build/self-compile-cost/7a529b74b-095a8e4f4/`.
- **Lines:** `url.brp` 1,099 formatted; `test_url.brp` 802.
- **Line ceiling, a coordinator correction (2026-12-08).** `url.brp` was
  set at 800 lines from an uncompiled estimate of about 650. The draft
  reached 876 lines with the percent-coding and query functions still to
  write, a projected 1,000, so it stopped for a growth audit. The growth
  comes from how Blorp is written, not from extra machinery:
  - `and`, `or` and `not` are calls, and the formatter puts each call of a
    chain on its own line, so every test with several clauses becomes a
    column;
  - `?=` is allowed only among a body's top-level statements, which forces
    small helpers;
  - full section 3 validation, IPv6 and IPvFuture included (about 100
    lines), is the plan's decision.

  Cutting IPv6 would undo that decision, and a second module would change
  the plan. The ceiling became 1,050 lines. The finished draft measured
  1,088: the percent-coding and query half took 212 lines, not the 120
  projected, mostly loops that record a failure and `break`, since `?=`
  cannot sit in a loop. The coordinator raised the ceiling again, to
  1,100, rather than split out a module that Python's `urllib.parse` and
  Go's `net/url` both keep with URLs. With the review's fixes the module
  is 1,099 lines.
- **Tests:** 34 cases, narrow suite passing (`narrow.log`): RFC 3986
  sections 1.1.2, 5.4.1 and 5.4.2 exactly, the `//` case, dot
  removal for a reference with an authority or scheme, merge against a base
  without an authority, IP literals,
  case, ports, W1's refusals, round trips, percent-coding with every byte,
  `path_segments`, the form encoding with offsets, precedence, error text,
  the plan's example, and one case for each of four decisions made in the
  implementation: a character after `]` other than `:` is
  `InvalidCharacter` at it; a bad port is `InvalidPort` at its first
  character, non-ASCII included; `NotUtf8` is per maximal run of escapes,
  left to right; `:foo` is `InvalidScheme(0)`.
- **Mutations** (seven), each reverted, each failing only tests about its own
  subject (`mut1.log` to `mut6.log`):
  - dot-segment removal disabled: the two section 5.4 cases, the
    writable-result case, which also removes dots, and the two new resolution
    cases;
  - the `/.` prefix removed: the writable-result case;
  - zone identifiers accepted: the malformed-literal case and the
    zone-identifier case;
  - the 65535 bound removed: "ports" and the resolution-offsets case, which
    holds a `//h:99999` reference;
  - `+` left as `+` in `from_query`: the plan's example, `from_query` and
    `to_query` cases;
  - lowercase hex in `percent_encode`: the every-byte, uppercase-escape and
    `to_query` cases;
  - dot removal dropped from the branch for a reference with a scheme or
    authority: only "dot segments go from references with an authority or
    scheme".
- **Hello world:** the test compiler (`BLORP_LEAK_CHECK=strict`) compiling a
  hello-world program takes 55,373 allocations on main (55,374 on a rerun)
  and 55,373 with `url.brp`, with byte-identical C.
- **Deviation:** the plan's example now writes `-> String` on its lambdas,
  which the compiler requires.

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
