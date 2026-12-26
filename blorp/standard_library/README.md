# Blorp standard library

## Index

Modules are grouped by topic, not by effect. A module may mix pure and impure
functions; the signature says which is which: `pure func` against `func`. Each
line names a root module or folder, its topic, and whether it is pure, mixed
(naming the impure part) or impure.

| Module | Topic | Purity | Permissions |
| --- | --- | --- | --- |
| `_base` | the builtin types and the core traits | pure | none |
| `prelude` | the implicit import of user modules | mixed (selects `console/output` print functions and `concurrent_list`'s `map`/`each`) | `Console` (for `console/output`'s `print*`) |
| `_library_prelude` | the implicit import of library modules | pure | none |
| `_native_errors` | the natives' error protocol, and `fault` | internal, mixed: `fault` is impure | none (`fault` authority) |
| `_launch` | what `process` and `terminal` share to start a program | internal, pure | none |
| `_case_tables` | the generated case mappings that `string`'s `uppercase` and `lowercase` bisect; Unicode 18.0.0 | internal, pure | none |
| `_packed_tables` | the one reader of the generated hex tables, for `display_width` and `string`'s case conversion | internal, pure | none |
| `_display_width_tables` | the generated code point ranges that `display_width` bisects; Unicode 18.0.0 | internal, pure | none |
| `_sha_blocks` | what `sha1` and `sha256` share: blocks, words, padding and a constant-time comparison, which the ciphers use too | internal, pure | none |
| `_sha512` | FIPS 180-4 SHA-384 and SHA-512, for certificates | internal, pure | none |
| `_digests` | `Hash`, the hash that a signature names, and `hashed` | internal, pure | none |
| `_big_numbers` | arithmetic modulo a large odd number, for public numbers only: it is not constant-time | internal, pure | none |
| `_der` | a strict reader of DER, the encoding of certificates and signatures | internal, pure | none |
| `_rsa` | RFC 8017 RSA signatures, PKCS #1 v1.5 and PSS, checked and not made | internal, pure | none |
| `_elliptic` | FIPS 186-5 ECDSA signatures over P-256 and P-384, checked and not made | internal, pure | none |
| `_bytes32` | `Bytes32`, exactly 32 bytes that may be secret, compared in constant time | internal, pure | none |
| `_record_nonce` | `Iv`, and the `Nonce` of each record, made from its number as TLS 1.3 makes it | internal, pure | none |
| `_chacha20_poly1305` | RFC 8439 ChaCha20-Poly1305: `seal` and `open` | internal, pure | none |
| `_aes_gcm` | FIPS 197 AES-128 in NIST SP 800-38D's GCM: `seal` and `open`, bitsliced so that no table is read by a secret | internal, pure | none |
| `_x25519` | RFC 7748 X25519: `share` and `shared_secret` | internal, pure | none |
| `_p256` | P-256 key exchange as TLS 1.3 sends it: `share` and `shared_secret`, with complete formulas and masked windows, so that no branch or address follows a secret | internal, pure | none |
| `bool`, `float32`, `float64`, `int32`, `int64`, `uint8` | number, bit and Boolean operations; `int64` and `float64` hold `Int` and `Float`, which are 64-bit, named for their width beside `int32` and `float32` | pure | none |
| `bytes`, `string` | byte sequences and text | pure | none |
| `binary` | fixed-width integers in `Bytes`, in either byte order | pure | none |
| `debug` | `debug.log` (stderr logging, elided in `--release`) and `debug.to_string` (debug formatting of any value); provided by the prelude as `debug` | pure | none |
| `list`, `dict`, `option`, `result`, `order` | collections, absence, failure and ordering | pure | none |
| `non_empty_list` | `NonEmptyList`, a List statically guaranteed to hold at least one element; an explicit import, not in the prelude | pure | none |
| `set` | `Set[t: Hashable]`, an insertion-ordered hash set; an explicit import, not in the prelude | pure | none |
| `sorted_list` | `SortedList`, a List kept in ascending order and searched by bisection; an explicit import, not in the prelude | pure | none |
| `style` | terminal text styles as data, and the SGR sequences that write them; an explicit import, not in the prelude | pure | none |
| `keys` | the terminal key decoder: `Key`, `TerminalEvent`, `MouseReport`, and `read_events`; an explicit import, not in the prelude | mixed: `read_events` | none (uses lent `Terminal`) |
| `display_width` | terminal columns of text: `display_width`, `truncate_to_width`, `pad_to_width`, `codepoint_width` | pure | none |
| `json` | RFC 8259 JSON | pure | none |
| `toml` | TOML v1.0.0; its date/time values are `time`'s civil types | pure | none |
| `csv` | RFC 4180 CSV, and TSV and other delimiters from a closed set | pure | none |
| `base64`, `hex` | RFC 4648 base64, base64url and hexadecimal text for `Bytes` | pure | none |
| `sha1`, `sha256` | FIPS 180-4 SHA-1 and SHA-256 digests, and RFC 2104 HMAC-SHA256 | pure | none |
| `url` | RFC 3986 URLs (`Url`, `UrlError`, `to_url`, `resolve`), percent-coding and `application/x-www-form-urlencoded` query strings | pure | none |
| `html` | markup from `html"..."` literals (`Html`, `HtmlPart`, `trusted_html`, `render`), each hole escaped, checked or blocked for where it lands; an explicit import, not in the prelude | pure | none |
| `sql` | queries from `sql"..."` literals (`Sql`, `SqlPart`, `trusted_sql`, `identifier`), each hole kept as a parameter; `statement` for a driver; `Row` and its readers; an explicit import, not in the prelude | pure | none |
| `network/ip_address` | IPv4 and IPv6 addresses (`IpAddress`, `to_ip_address`) read and written as RFC 4291 and RFC 5952 text | pure | none |
| `media_type` | RFC 9110 media types (`MediaType`, `MediaTypeError`, `to_media_type`) and a table of the types in common use by file extension | pure | none |
| `network/_clock` | wall-clock time for HTTP dates and certificate validity | internal, mixed | `Clock` |
| `network/_dns` | internal unchecked DNS lookup for `http_client`, keeping `http_client.send` and `dns.lookup` independent flat gateways | internal, mixed | `Network` |
| `network/_reading` | the receive loops that `http_server` and `http_client` share | internal, mixed | `Clock` (it reads a lent connection) |
| `network/_tcp` | internal unchecked TCP connection primitives (`RawConnection`) for `http_client` and `_tls`, keeping `http_client.send` and `tcp.with_connection` independent flat gateways | internal, mixed | `Network` (`connect_unchecked`), none (`receive_raw`, `send_raw`) |
| `network/_public_keys` | a certificate's public key, and whether a signature in a certificate or a handshake is its | internal, pure | none |
| `network/_certificates` | an X.509 certificate read from DER, and whether it may serve or issue | internal, pure | none |
| `network/_certificate_names` | the names that a certificate is for, name constraints, and whether they match a host | internal, pure | none |
| `network/_certificate_paths` | whether a server is the host it says, by a way from its certificate to a root: `judge_claim` | internal, pure | none |
| `network/_roots` | the trusted roots in a file of PEM certificates | internal, pure | none |
| `network/_tls` | a TLS session over a lent connection, for `http_client`, with the platform's randomness and its judgement of the server | internal, mixed | `Network`, `Clock` |
| `network/_tls_messages` | RFC 8446's handshake messages: the client's two, written, and a reader for each of the server's | internal, pure | none |
| `network/_tls_records` | TLS 1.3's key schedule and records, sealed and opened | internal, pure | none |
| `network/_tls_handshake` | a client's TLS 1.3 session as a value: the server's bytes go in; bytes to send, a claim to judge, or data come out | internal, pure | none |
| `network/http` | RFC 9112 HTTP/1.1 requests read from `Bytes` (`read_request_head`, `read_body_part`, `RequestHead`, `Rejection`, `Limits`) and responses written to `Bytes` (`write_response`, `write_rejection`, `Status`, `to_field`), and for a client, requests written (`write_request`, `Method`) and a reply's head read (`read_response_head`, `ResponseFault`); an explicit import, not in the prelude | pure | none |
| `network/http_client` | an HTTP/1.1 client: `get`, `send` and `send_following`, with redirects, one deadline and `https`; an explicit import, not in the prelude | mixed: the fetches; the requests, responses and errors are pure | `Network` (`send` is a checkable gateway; `get` and `send_following` inherit it), `Clock` |
| `network/dns` | names to addresses through the system's resolver (`lookup`, `LookupError`), given up at a timeout or a cancel; an explicit import, not in the prelude | mixed: `lookup`; the error is pure | `Network` (`lookup` is a checkable gateway) |
| `network/tcp` | TCP connections and listeners, lent by scopes that close them (`with_connection`, `with_listener`, `with_listener_on_any_port`), servers that run a handler on each connection (`serve`, `serve_at`), and the bytes sent and received on them; an explicit import, not in the prelude | mixed: the scopes, servers and the operations on a lent socket; the errors are pure | `Network` (`with_connection`, `with_listener`, `with_listener_on_any_port` are checkable gateways; `serve_at` inherits `with_listener`; `connection_ceiling` is residual), none (`serve`, `receive`, `send`, `finish_sending`, `discard_input`, `local_port`, `peer_address`, `peer_port` use a lent `Connection` or `Listener`); a server also needs what its handler needs |
| `wav` | RIFF/WAVE audio decoding and encoding (`WavAudio`, `WavError`); an explicit import, not in the prelude | pure | none |
| `path` | logical paths | pure | none |
| `glob` | compiled path glob matcher (`Glob`, `GlobError`, `compile`, `matches`, `matches_glob`); an explicit import, not in the prelude | pure | none |
| `argument_parser` | pure CLI argument parser read through typed handles (`Flag`, `Valued`, `Repeated`, `ArgumentParserBuilder`, `ArgumentParser`, `ParsedArguments`, `ParseOutcome`, `SpecificationError`, `ArgumentError`); an explicit import, not in the prelude | pure | none |
| `parallel_list` | `parallel` over a `ParallelList`, whose `map` and `filter` run on the thread pool; the prelude selects `parallel` and `ParallelList` | pure | none |
| `concurrent_list` | `concurrently` over a `ConcurrentList`, whose `map` and `each` run impure callbacks on bounded worker fibers; the prelude selects `concurrently` and `ConcurrentList` | mixed: `concurrently` is pure; `map` and `each` are impure | none directly (callbacks propagate their permissions by dataflow; the private natives use `scheduler` authority) |
| `channel` | `Sendable`, the trait check derives for a type that holds no function, and a channel's lent ends, `ChannelSender` (`send`) and `ChannelReceiver` (`receive`); an explicit import, not in the prelude | impure: `send`, `receive` | none (the natives have the `scheduler` authority) |
| `first` | `First(Finished, Timeout)`, the result of `first:`; `cancelled`; and `simulate` for reproducible concurrent tests | impure: `cancelled`, `simulate` | none (a race's deadline needs `Clock`, and work needs its own permissions; the natives have the `scheduler` authority) |
| `random` | pseudo-random numbers | mixed: `random_seed`, `random_generator`, `random_below` and `random_float` read the OS | `Random` |
| `time` | `Duration`, the calendar (`Instant`, civil dates, RFC 3339) and the monotonic clock | mixed: `elapsed`, `sleep` and `sleep_until` | `Clock` |
| `testing` | checks for `assert` (`expect_equal`, `expect_close`, `expect_none`, `expect_err`, `fail`, `skip`) and the `TestFailure` / `TestStop` they return; in scope as `testing` in every test file | pure | none |
| `console/` | the standard streams: `output`, `read_line`, `read_exact` | impure, with pure error rendering | `Console` |
| `files/` | the file system, one module per operation | mixed: each operation is impure, its errors are pure | `FileRead` (gateways: `entry_kind`, `list_directory`, `read_text`, `read_bytes`, `with_reader`; `fold_lines` inherits `with_reader`; `read_chunk` uses lent `Reader`), `FileWrite` (gateways: `write_text`, `write_bytes`, `with_atomic_writer`, `create_directory`, `create_directories`, `remove_file`, `remove_directory`, `remove_directory_tree`, `rename`, `with_temporary_directory`; `write_all` uses lent `Writer`) |
| `environment/` | the process environment: `current_directory` (`get_current_directory`), `variables` (`get_variable`) | mixed: `get_current_directory`, `get_variable` | `Environment` |
| `process` | running a program and capturing its output | mixed: `capture`, `output` and `find_program` | `Process` (gateways: `capture`, `find_program`; `output` inherits `capture`) |
| `terminal` | running a program on this terminal, and reading its keys in raw mode | mixed: `run`, `exit_interrupted`, `with_raw_mode`, `with_alternate_screen`, `with_screen_modes`, `read_input` and `terminal_size` | `Process` (gateway: `run`; residual: `exit_interrupted`), `Terminal` (`with_raw_mode`, `with_alternate_screen`, `with_screen_modes`, `terminal_size`), none (`read_input` uses lent `Terminal`) |
| `termination` | waiting until this process is asked to stop, by SIGTERM or SIGINT (`wait_for_termination`) | impure | `Process` |

Three things the table does not say:

- `_base` is importable: any module may import it. Every other library module with a
  `_`-prefixed path segment, such as `_launch` or `_sha_blocks`, is internal: the loader rejects imports of them
  from user modules (`internal standard library modules cannot be imported`).
- `console/` is the standard streams of the program, piped or not.
  `terminal` is the terminal the program runs in.
- `process` captures a program's output. `terminal.run` hands the program the
  terminal instead.

## Overview

These modules are compiled by Blorp for input programs. They are separate
from the legacy library, preserved at
[`standard_library/src/`](https://github.com/kablorp/blorp/blob/ee9e001c6de8911ee486fd992419bef5bc628e8b/standard_library/src/). All active Blorp tests use this target library. The pinned Blorp compiler seed
uses this target library when compiling compiler source.

The directory was renamed from `standard_library_temp` on 2026-10-18. Dated
benchmark reports and retained raw evidence keep the historical path to preserve
measurement provenance; current commands use `blorp/standard_library`.

The library root contains three designated foundation modules:

- `_base.brp` owns Int, UInt8, Int32, Float, Float32, String, Void, List, Bool, Option, Result, the
  `Equatable`, `Orderable`, `Hashable`, `Stringable` and `Bitwise` traits and the arithmetic traits
  `Addable`, `Subtractable`, `Multipliable`, `Divisible`, `Modulable`,
  `Negatable` and `Exponentiable`, plus the checked-arithmetic error `MathError`. It is the only
  module that may declare builtin types. Any module may import it as `_base`.
- `prelude.brp` imports the base types (including `MathError` by type name,
  without its constructors) and core traits, `dict: Dict`, `order: max, min`,
  the operation modules' methods, `parallel_list`'s `parallel` and `ParallelList`,
  `concurrent_list`'s `concurrently` and `ConcurrentList`,
  `debug as debug`, and `console/output`'s `print`, `print_error`, `print_inline`
  and `print_error_inline`. It is the implicit import of user modules:
  application roots and ordinary user helper modules receive its selections, and
  it cannot be imported explicitly.
- `_library_prelude.brp` imports the methods of Option, Result and Bool. It is the
  implicit import of library modules: every library module except `option`,
  `result` and `bool`, which it imports, receives its `methods` selections,
  and it cannot be imported explicitly.

A library module may live in a folder, as `files/read.brp` imported
as `files/read`. A module file may not sit beside a folder of the same name; the
loader rejects an import that passes through such a name. On disk any folder
counts, but the embedded library records only `.brp` files, so a folder with none
(a README alone) does not count there.

Library modules receive no prelude. Apart from the methods of Option, Result
and Bool, which `_library_prelude.brp` supplies, each one imports what it uses,
including base types, for example `_base: Int, Bool` in `int64.brp`.
Each user-facing library module starts with a `---` block, its module text,
whose first paragraph says in a sentence what the module is for: `blorp doc`
lists the modules with that paragraph. Notes for maintainers go in `--`
comments between that block and `import:`. Public types, traits, constants and
functions use `---` documentation blocks; `--` comments stay for members,
internal helpers, `implements` blocks and test-only protocol decoders/encoders.
`_base.brp` owns canonical Equatable beside the other core traits. The prelude
selects that trait; operation modules provide written
Int/Float/String/List implementations. Equality imports name this one family,
so aliases and contextual callable references dispatch by the actual receiver.
`Orderable` requires `less_than` and defaults `greater_than`, `less_than_or_equal`
and `greater_than_or_equal` from it; the defaults assume a total order. A library
module may implement a trait declared in `_base`, or the canonical Equatable, for
a type declared in `_base`: `int64.brp`, `int32.brp`, `float64.brp` and
`float32.brp` implement Equatable, Orderable, Stringable and the seven
arithmetic traits (plus `Hashable` on `Int` and `Int32`, and `Bitwise` on
`Int`), `uint8.brp` implements Equatable, Orderable, Hashable, Stringable,
Bitwise and six arithmetic traits (all but `Negatable`), `string.brp`
implements Equatable, Orderable, Hashable, Stringable and Addable, and `list.brp`
implements Equatable and Orderable.
`Stringable` has one member, `to_string(value: Self) -> String`, which every
interpolation hole that is not already a String calls. Int, UInt8, Int32,
Float, Float32, String (as the identity) and Bool (`True` and `False`) implement it (`string.brp`
implements `Stringable` for both `String` and `Bool` so `_library_prelude.brp`'s
`bool: Bool methods` does not inject `to_string` into every library module).
Each arithmetic trait has one member: `add`, `subtract`, `multiply`, `divide` and
`remainder` take `(left: Self, right: Self)`, `power` takes `(base: Self,
exponent: Self)`, `negate` takes `(value: Self)`, and each returns `Self`. The
prelude's selection makes them the canonical traits of `+`, `-`, `*`, `/`, `%`,
`^` and prefix `-`, so user code writes `a + b` or
`a.add(b)` alike. Library implementation code uses operators for ordinary
arithmetic and ordering; trait definitions and direct member delegation call
members through UFCS, as in `left.equals(right)`.

`bool.brp` defines pure, ordinary `not`, `and` and `or`. The prelude selects
their methods, so a user module writes `done.not()` and `left.and(right)`
without an import. A direct call needs them selected by name, as in
`bool: not, and, or`. Both binary arguments are eager; use an explicit `match`
to skip evaluation. A user function named `not`, `and` or `or` whose first
parameter could be a Bool is rejected as an overlap with the prelude's
method. On other receivers the names stay available.
They import only other library modules and `_base`, never user modules.

For example, `(42 + 1).to_string().length()` needs no imports. Direct calls
still require named imports such as `int64: add`; `add` selected from both `int64`
and `string` names the one Addable family. IO remains explicit.
Int implements `Orderable` with one signed64 `less_than` builtin and the trait's
defaults. `not_equals` uses the canonical
trait default. Imported `INT_MIN`
and `INT_MAX` are closed scalar literals, with no runtime global storage.
The [imports design](../../docs/README.md#modules-imports-and-the-prelude) defines the full rules.

`environment/current_directory.brp`'s explicit `get_current_directory()` import returns
`Result[Path, CurrentDirectoryError]`: a `Path`, or `NotFound`, `PermissionDenied`,
`InvalidUtf8`, `Unreachable` or `OtherOs(Int)`. The `system.current_directory`
native returns the path as a String or an Int code of the file protocol, which a
decoder in the module (public for its test, not API) turns into the union. Neither branch prints.
`environment/variables.brp`'s explicit `get_variable(name: String)` import returns
`Result[Option[String], EnvironmentVariableError]`: `Ok(Some(value))` when set,
`Ok(None)` when absent, or `Err(InvalidName | InvalidUtf8 | TooLarge)`.
The `system.environment_variable` native returns the UTF-8 String or a dedicated wire code
decoded by `decode_environment_variable_outcome` (public for its test, not API).

`int64.brp` adapts the legacy
[`standard_library/src/int.brp`](https://github.com/kablorp/blorp/blob/ee9e001c6de8911ee486fd992419bef5bc628e8b/standard_library/src/int.brp). Its
arithmetic implementations have builtin bodies except `negate`, which is
`subtract(0, value)` and so wraps `INT_MIN` to itself; `abs` wraps `INT_MIN` to
itself in the same way; `is_between(value, low, high)` includes both ends and
is False when `low` exceeds `high`; `to_string` implements
`Stringable` with a builtin body.
Its six `_checked` functions are ordinary pure functions returning
`Result[Int, MathError]`. `add_checked` and `subtract_checked` compare the
operands with `INT_MIN` and `INT_MAX` without wrapping; `multiply_checked`
detects a wrapped product by dividing it back; `divide_checked`,
`remainder_checked` and `negate_checked` test for 0, -1 and `INT_MIN`.
`MathError` is a fixed union and implements `Stringable` in `int64.brp`
(`"division by zero"`, `"integer overflow"`). The prelude selects `MathError`
by type name alone, so `MathError.Overflow` and `MathError.DivisionByZero` work
without an import while bare `Overflow` and `DivisionByZero` stay free for user
declarations; bare cases require `_base: MathError(DivisionByZero, Overflow)`.
The Float adapter implements the seven arithmetic traits for Float64
(`Exponentiable` as C's `pow`, `negate` as `multiply(value, -1.0)` so that the
sign of zero flips), `Equatable`, `Orderable` and `Stringable` (with a builtin
`to_string`), plus concrete `copysign`, `is_nan`, `is_finite` and `abs`. `copysign` counts a NaN sign as positive so portable arithmetic and constants never observe a NaN's sign bit, which differs between x86-64 and arm64 (`to_bits` exposes the raw bits at run time only). `is_nan`
uses ordinary self-equality, and `is_finite` compares
ordinary self-subtraction with zero; neither requires a builtin label.
Float implements `Orderable`: every comparison with NaN is false, so
it writes its own `less_than_or_equal` and `greater_than_or_equal`.
`Hashable` is an ordinary foundation trait with the pure method
`hash(value: Self) -> Int`. The prelude supplies the trait name and Int's method
route; direct calls use `int64: hash`. Int's written implementation returns its
value unchanged, including negative values and `INT_MIN`. Hashes may be any
signed Int. For values compared by equality, equal values must have equal hashes;
distinct values may collide. Hashable requires Equatable, written or
automatic, so a hashed type also has `==`. A hash is never derived.
String writes its hash in `string.brp` (a fold of its bytes from a fixed basis,
unseeded), UInt8 in `uint8.brp`, Int32 in `int32.brp`, Bool in `bool.brp` (`False` 0, `True` 1),
Void in `result.brp` (`Equatable` and `Hashable`, hashing to 0),
List in `dict.brp`, NonEmptyList in `non_empty_list.brp`, SortedList in `sorted_list.brp`, Bytes in `bytes.brp`,
Path in `path.brp`, Glob in `glob.brp`, Duration, Instant, Date, TimeOfDay, TimeOffset
and Weekday in `time.brp`, Sha1Digest in `sha1.brp`,
Sha256Digest in `sha256.brp`, JsonNumber in `json.brp`, Color and Style in
`style.brp`, Modifiers, Key, MouseButton, MouseAction and MouseReport in
`keys.brp`, and MouseMode, ScreenModes and TerminalSize in `terminal.brp`. The
compiler's `Dict[k, v]` (`k: Hashable`) uses this method
for home slots and still compares keys by equality when probing collisions.

`Int` and `Float` are declared once in `_base.brp`. Other
declarations are enabled only as their features enter the supported subset.
The original modules are preserved in the legacy
[standard_library/src](https://github.com/kablorp/blorp/blob/ee9e001c6de8911ee486fd992419bef5bc628e8b/standard_library/src/).

`blorp compile` embeds `blorp/standard_library` by default; pass
`--library-root <dir>` to override it with a library directory on disk (tests
and the build pass `--library-root blorp/standard_library`). Bare `int64: add`
imports resolve from the active library root; relative imports resolve beside
their importer.

`float64.brp` has the Float functions `square_root`, `sin`, `cos`, `tan`, `atan2`,
`log` and the constants `PI` and `E`, the saturating conversions to Int `floor`,
`ceiling`, `round` and `truncate`, and the roundings that keep a `Float`,
`floor_float`, `ceiling_float` and `round_float`; `int64.brp` has the nearest `to_float(Int)`; see
[Numbers and operators](../../docs/README.md#numbers-and-operators).

`_base.brp` declares the `Bitwise` trait, which `int64.brp` implements on an
Int's 64 bits and `uint8.brp` on a UInt8's 8: `bit_and`, `bit_or`, `bit_xor`,
`bit_not`, `shift_left` and the logical `shift_right`. A shift count outside
the width gives 0.

`random.brp` has the pure SplitMix64 generator `Random`: `seeded`, `next_int`,
`next_below`, `next_float` (each returning `RandomDraw[t] { value, next }`) and
`split` (returning `RandomSplit { parent, child }`, deriving a gamma for `child`
as Java's `SplittableRandom` does).
It matches that class draw for draw, and is not cryptographic. It also has the
impure seeds: `random_seed` (getentropy), `random_generator`, and
`random_below` and `random_float`, which seed and draw once. `random_seed`
stops the program through `fault` if the OS entropy source fails.

`time.brp` has `Duration`, never negative and saturating: `nanoseconds`,
`microseconds`, `milliseconds`, `seconds`, `minutes`, `hours`,
`to_nanoseconds`, `to_seconds`, `+`, `-` and comparison. It also has the impure clock: `elapsed()`, a monotonic
Duration counted from program start, `sleep(duration)` and
`sleep_until(deadline)`; and the calendar: `Instant`, the civil `Date`,
`TimeOfDay` and `TimeOffset`, `Weekday`, and RFC 3339 (see [Time](#time)).

`terminal.brp`, beside `run`, has terminal input: `with_raw_mode(body, on_error)`,
`with_alternate_screen(body, on_error)` and `with_screen_modes(modes, body, on_error)`
lend a `Terminal`, which `read_input(terminal, timeout)` takes and answers with a
`TerminalInput` (and may run directly as the single lent-resource call in a
`first:` branch), and `terminal_size()` reads the window as a `TerminalSize`;
entry's failure is a `TerminalError`. `ScreenModes` (`PLAIN_SCREEN_MODES`)
selects `MouseMode` (`Off`, `Clicks`, `Drags`, `Motion`), `bracketed_paste` and
`focus`. See [Terminal input](../../docs/README.md#terminal-input). Its entry and query
natives declare `Terminal` authority (`terminal.enter_raw_mode`,
`terminal.enter_alternate_screen`, `terminal.enter_screen_modes`, `terminal.size`),
while `terminal.leave` and `terminal.read_input` declare `resource` authority
behind the lent `Terminal` handle: entry fails with terminal's own codes (1 for `InputNotATerminal`,
2 for `InUse`, 3 for `OutputNotATerminal`, 4 for `ChildRunning`) or an errno negated; `terminal.read_input`
takes nanoseconds and returns the bytes typed and then one tag byte (0 `Typed`,
1 `NothingYet`, 2 `Resumed`, 3 `EndOfInput`, 4 `Resized`); and `terminal.size`
returns columns times 65,536 plus rows.

`style.brp` has terminal styles as data: the fixed union `Color` (`Default`,
`Indexed(UInt8)` and `Rgb`), the fixed record `Style` (two colours and the
attributes `bold`, `dim`, `italic`, `underline`, `strikethrough` and `reverse`),
`PLAIN_STYLE` and the sixteen colours `BLACK` to `WHITE` and `BRIGHT_BLACK` to
`BRIGHT_WHITE`. `styled(text, style)` returns the text between the SGR sequence
and a reset, or unchanged for `PLAIN_STYLE`; `colored(text, color)` is its
one-colour form; `style_sequence(style)` is the sequence alone: `ESC[`, a reset
parameter `0`, the parameters (attributes, foreground, background) and `m`. Whether
the terminal supports colour is not detected here.

`keys.brp` decodes the bytes `read_input` returns. `read_events(terminal, decoder,
timeout)` makes one `read_input` call (and may run directly as the single
lent-resource call in a `first:` branch) and returns a `DecodedEvents` record of
`events` (a `List[TerminalEvent]`) and the `decoder` for the next call;
`EMPTY_DECODER`, `decode(decoder, input, waited)` and `read_deadline(decoder,
timeout)` are its pure parts. `KeyDecoder` has two private variants, an
unfinished sequence with the silence since its last byte, and an open paste, so
the pending state is a value the caller threads and cannot edit. `Modifiers` is a
fixed record of `shift`, `alt` and `control` (`NO_MODIFIERS`); `MouseReport` is a
fixed record of a `MouseButton`, a `MouseAction`, a zero-based `column` and `row`
and `Modifiers`. The decoder is a byte-level state machine over the pending bytes
plus the new ones, so a sequence split anywhere decodes as it would whole.
`ESCAPE_WAIT` (25 ms), `SEQUENCE_LIMIT` (32) and `PASTE_PIECE_LIMIT` (16,384) are
public. See [Terminal keys](../../docs/README.md#terminal-keys) and `TUI_PLAN.md`.

`console/` has one module per error type, and reads and writes `Bytes`:

- `output.brp`: `print` and `print_error`, `print_inline` and
  `print_error_inline` (text with no newline), `print_bytes` and
  `print_error_bytes` (bytes exactly as given), and `flush`. Every name that
  writes to the console starts with `print`; the `files/` modules' start with
  `write`. A write a closed pipe refuses is dropped.
- `read_line.brp`: `read_line` and `ReadLineError`.
- `read_exact.brp`: `read_exact` and `ReadExactError`.

Each read returns `Result[Option[Bytes], _]`, with `None` at end of input. When
standard input is a FIFO or pipe, its end is final: every later read returns
`None` at once, so a second writer's bytes go unread. A file's end, or a
terminal's ^D, is not.

`output.brp`'s `print` adapts the legacy
[`standard_library/src/io.brp`](https://github.com/kablorp/blorp/blob/ee9e001c6de8911ee486fd992419bef5bc628e8b/standard_library/src/io.brp). The prelude
supplies `print`, `print_error`, `print_inline` and `print_error_inline`. `print(String) -> Void` is concrete and
impure, mapped to the closed `string.print` operation. It borrows the String,
writes every byte and appends LF. Program input arrives explicitly through
`main(args: List[String])`, including the executable name at index 0.
Other IO declarations remain in the original module. `Void` is declared once in `_base.brp`.

The List adapter provides generic `repeat`, `length`, safe `get`, `append`,
`set`, `set_index` and `concat` APIs. List is declared once
in `_base.brp` as a unary builtin. Every supported finite type can be an element,
including records, unions, Void and nested Lists. A successful get returns an
independently owned element inside ordinary Option; invalid indexes return None.
A nonpositive repeat count creates an empty List. Each repeated occurrence
owns its own stored obligation; final root release destroys each initialized
slot once.

Generic `any`, `map` and `filter` accept pure named functions, pure lambdas
(including immutable data captures) and unchanged forwarded callback parameters. `map` permits distinct input/result types;
`filter` keeps input order, and `any` skips later elements after its first True.
These ordinary source helpers are loops. `map` and `filter` append to a local
accumulator that each append consumes, so they visit every element once, grow
the result in place and use constant C stack.

`parallel_list.brp` declares `parallel(values: List[a], pipeline: pure
(ParallelList[a]) -> ParallelList[b]) -> List[b]` and the `ParallelList`
operations `map` and `filter`, which the prelude selects. Each is a thin
wrapper over a private native, `concurrency.parallel_map` or
`concurrency.parallel_filter`, that applies its callback to each element,
possibly at once on the thread pool, in the order of the input. `map`
allocates its result once, sized to the input. A `concurrent:` block calls no
library function.

List literals are supported. `set_index(values, index, value)` returns
`Option[List[t]]`: `Some(updated)` for a valid index, or `None` for a negative
or out-of-bounds index. `set(values, index, value)` returns `List[t]`:
the updated value for a valid index, or the original value unchanged otherwise.
Replacement arguments are evaluated eagerly in both APIs, including invalid
indices. Updates have value semantics: an update does not change an earlier
alias, and returned managed values remain independently owned. `append` and
`concat` also return owned Lists.

`list: join` imports pure `join(List[String], String) -> String`, also usable
through UFCS. It preserves element order and counted UTF-8/NUL bytes; empty
input returns empty String and separators appear only between elements. The
result owns its content independently of temporary inputs and surviving aliases.
A loop appends each separator and element to a dying String accumulator, so the
work is linear in the output bytes and the C stack is constant.

### Dict

`dict.brp` declares `Dict[k: Hashable, v]`, a union with one private variant:
an insertion-ordered map over parallel Lists and an open-addressing index. Int,
String, Bool and Lists of keys are keys; a record or private-variant union key
writes its own `Hashable` and
`Equatable` first, except that a record or union whose fields are all Equatable
already has `==` and writes only `Hashable`. A key with several parts hashes them
with `combine_hash(seed, value) = (seed + value) * 1099511628211`, wrapping:
start from 0 and combine every part in order, the first included, because
combining two parts directly is symmetric. A List of Hashable elements is
Hashable, combining its length and then each element in order, and a List of keys is a
key; both live in `dict.brp` beside `combine_hash`, since `list.brp` is imported
by `dict.brp`. The prelude imports `dict: Dict`, so
the type and its receiver methods are implicit; `empty` and `dict` are
reached as `import: dict as dict_ops`. All functions are pure.

Literals need no import. `{}` is `empty()` and takes its key and value types from
the expected type; without one it is rejected with "an empty Dict needs its
type", so write `name: Dict[k, v] = {}`. `{k1 => v1, k2 => v2}`, with an optional
trailing comma, is `dict(2)` then `set(k1, v1)` and `set(k2, v2)`, left
to right and each key before its value, so a repeated key keeps its first
position and its last value. Checking calls these functions of this module by
identity, so no other `set` can stand in, and a literal costs what those calls
cost.

`debug.to_string` shows a Dict as the literal that builds it, such as
`{"a" => 1, "b" => 2}`, or `{}` when empty: the live entries in insertion order,
each key and value as `debug.to_string` shows it. The compiler calls this
module's private `debug_text` for it, found as a literal's functions are.

| Function | Contract |
| --- | --- |
| `empty[k: Hashable]() -> Dict[k, v]` | No entries. |
| `dict[k: Hashable](initial_capacity) -> Dict[k, v]` | Room for `initial_capacity` entries before the index grows; at most 1,048,576 are reserved, a larger or negative count is only a hint. |
| `get(self, key) -> Option[v]`, `get_or(self, key, default) -> v`, `contains(self, key) -> Bool` | O(1) average lookups; a missing key is `None` or the eagerly evaluated default. |
| `set(self, key, value) -> Dict[k, v]` | Insert, or replace the value and keep the key's position. O(1) amortized. |
| `update(self, key, default, change) -> Dict[k, v]` | `set` with `change` applied to the key's value, or to `default` when the key is absent, in one lookup. `change` is pure and runs once. O(1) amortized. |
| `remove(self, key) -> Dict[k, v]` | Without the key, order of the rest kept; unchanged when absent. O(1) amortized. |
| `keys(self) -> List[k]`, `values(self) -> List[v]`, `entries(self) -> List[(k, v)]` | Live entries in first-insertion order; a key removed and set again goes last. |
| `length(self) -> Int`, `is_empty(self) -> Bool` | The live entry count, in O(1). |

`implements Equatable for [k: Hashable, v: Equatable]Dict[k, v]` compares lengths, then looks up
each key of one Dict in the other, whatever the order. A Dict is not
`Hashable`, and Float is not a key. An update to a uniquely owned
Dict appends to or sets its field Lists in place; a shared Dict copies on write.
Home slots multiply the hash by an odd constant first, so sequential Int hashes
do not form one long run; slot counts are 2^k - 1, and a rebuild at half load
compacts removed entries.

### Set

Explicitly import `set` for `Set[t: Hashable]`, an insertion-ordered hash set
backed by `Dict[t, Void]` (not in the prelude):

```blorp
import:
    set as set_ops: Set
```

| Function | Contract |
| --- | --- |
| `empty[t: Hashable]() -> Set[t]` | Empty set, O(1). |
| `with_capacity[t: Hashable](initial_capacity) -> Set[t]` | Empty set sized for `initial_capacity` elements (clamped hint, matching `dict.dict`). |
| `from_list[t: Hashable](values) -> Set[t]` | Distinct elements in first-occurrence order. |
| `insert(self, value) -> Set[t]` | Adds `value` at the end, or keeps its existing position when already present. O(1) amortized. |
| `remove(self, value) -> Set[t]` | Removes `value`, preserving order of remaining elements; unchanged when absent. O(1) amortized. |
| `contains(self, value) -> Bool` | O(1) average membership test. |
| `length(self) -> Int`, `is_empty(self) -> Bool` | Live element count, O(1). |
| `to_list(self) -> List[t]` | Elements in insertion order; O(1) when no removals are pending compaction. |
| `merge(left, right) -> Set[t]` | Set union: `left` in order, then elements of `right` not in `left` in `right`'s order. |
| `intersect(left, right) -> Set[t]` | Elements in both sets, in `left`'s order. |
| `difference(left, right) -> Set[t]` | Elements in `left` not in `right`, in `left`'s order. |
| `symmetric_difference(left, right) -> Set[t]` | Elements in exactly one set (`left` uniques in order, then `right` uniques in order). |
| `is_subset(self, other) -> Bool`, `is_superset(self, other) -> Bool` | Subset / superset checks; empty set is a subset of every set. |
| `is_disjoint(self, other) -> Bool` | True when no element belongs to both sets, iterating the smaller set. |

`implements Equatable for [t: Hashable]Set[t]` compares membership regardless of
insertion order. Like `Dict`, `Set` is not `Hashable` and has value semantics
(copy-on-write when shared).

### List queries and copies

The combined library also supplies these ordinary pure helpers:

| Function | Contract |
| --- | --- |
| `get_or(values, index, default) -> t` | Return the indexed value or the eagerly evaluated default. |
| `is_empty(values) -> Bool` | Test whether the length is zero. |
| `last(values) -> Option[t]` | Return the last element, or None for an empty List. |
| `take(values, count) -> List[t]` | Keep a prefix, clamping count to `0..length`. |
| `drop(values, count) -> List[t]` | Remove a prefix with the same clamping. |
| `remove(values, index) -> Option[List[t]]` | Remove exactly one valid element; invalid indexes return None. |
| `slice(values, start, end) -> List[t]` | Keep `start` up to, not including, `end`. Both bounds clamp to `0..length` and an `end` before `start` gives an empty List, so it never fails. |
| `starts_with[element: Equatable](values, prefix) -> Bool` | Whether the leading elements equal `prefix`; every List starts with `[]`. |
| `index_of[element: Equatable](values, needle) -> Option[Int]` | The index of the first element equal to `needle`, or None. |
| `reverse(values) -> List[t]` | Reverse element order. |
| `find(values, predicate: pure (t) -> Bool) -> Option[t]` | Return the first match in input order and skip later elements. |
| `all(values, predicate: pure (t) -> Bool) -> Bool` | Stop at the first False; empty input returns True. |
| `sort[t: Orderable](values) -> List[t]` | Stable ascending order, each element its own key; `sort_by` with the element as the key. |
| `sort_by[key: Orderable](values, key: pure (t) -> key) -> List[t]` | Stable ascending key order; equal keys retain input order. Keys not ordered with themselves, such as Float NaN, sort after all ordered keys in their input order. |
| `zip(left, right) -> List[(t, u)]` | Pair elements at the same index, stopping at the shorter List. |
| `enumerate(values) -> List[(Int, t)]` | Pair each element with its 0-based index (materializes a List of pairs). |
| `fold(values, initial, step: pure (u, t) -> u) -> u` | Left-to-right fold from `initial`. `step` borrows its accumulator, so use a `for` loop with a `var` when building a `List` or `String`. |
| `sum_ints(values) -> Int` | Left-to-right sum from `0`, wrapping on 64-bit overflow. |
| `sum_floats(values) -> Float` | Left-to-right sum from `+0.0`. |
| `sum_int32s(values) -> Int32` | Left-to-right sum from `0`, wrapping modulo `2^32`. |
| `sum_float32s(values) -> Float32` | Left-to-right sum from `+0.0`. |

Inputs are borrowed; returned managed values retain independent ownership and
older aliases remain valid. Predicate, key and `fold` step callbacks may capture
immutable data. The sort key may run more than once per element.
Take/drop/remove/reverse/zip/enumerate copy each kept element once into an
accumulator that grows in place; remove joins its two copies with one `concat`. Find/all visit at most n elements in input order
with constant stack and short-circuiting. Sort is a bottom-up merge sort over
two buffers: each of its log n passes merges adjacent runs from one buffer into
the other with `set`, so a sort does O(n log n) key comparisons and copies with
constant stack, and allocates at most two Lists, each buffer's first copy of a
shared input.

A List of `Orderable` elements is `Orderable`: lexicographic, the first differing
position decides, and a prefix sorts before the longer List. `[1, 2] < [1, 3]`,
`[1] < [1, 2]`. Incomparable elements such as Float NaN compare false for every
ordering operator.

### non_empty_list

Importing `non_empty_list: NonEmptyList, non_empty_list, to_non_empty_list`
brings in `record NonEmptyList[t] { head: t, tail: List[t] }`, a list statically
guaranteed to hold at least one element. Because the invariant is structural,
`values.head`, `last`, `reduce`, `maximum` and `minimum` need no `Option`, and
`is_empty` is intentionally omitted (`values.length() >= 1` always).

The module keeps only what non-emptiness is good at: those total operations,
and the ones whose result is non-empty too. For anything else, such as `get`,
`contains`, `find`, `filter`, `fold` or `join`, call `values.to_list()` first.
That copies, O(n), so keep a plain `List` for code that reads by index.

Build unannotated values with `non_empty_list(x, xs)`, and one element with
`non_empty_list(x, [])` (bare record literals require an expected
`NonEmptyList[t]` type), or convert a `List` with `values.to_non_empty_list()`.
If `non_empty_list` or `to_non_empty_list` clash with local names, import via a
module alias instead: `non_empty_list as nel: NonEmptyList`. To loop without a
copy, handle `values.head` and then loop over `values.tail`; for a longer loop
body, loop over `values.to_list()`.

| Function | Cost | Meaning |
| --- | --- | --- |
| `non_empty_list(head, tail)` | O(1) | Builds `{ head = head, tail = tail }` without needing an annotation. |
| `to_non_empty_list(values)` | O(1) for len 0–1; O(n) for len >= 2 | `Some(NonEmptyList)` when non-empty, `None` for `[]`. |
| `to_list(values)` | O(n) | All elements as a `List` in order. |
| `length`, `last` | O(1) | `length` is always >= 1; `last` returns `t` directly. |
| `maximum`, `minimum` | O(n) | The largest or smallest element, the first of equals, as `max` and `min` pick between two. A NaN never replaces the element held: `[nan, 1.0]` gives NaN, `[1.0, nan]` gives 1.0. |
| `append(values, value)` | amortized O(1) | Adds `value` at the end (COW in place when unique). |
| `prepend(values, value)` | O(n) | Adds `value` at the front; repeated `prepend` is O(n^2) — prefer `append` or `non_empty_list`. |
| `concat`, `concat_list` | O(m + n) | Joins two `NonEmptyList`s or a `NonEmptyList` and a `List` (amortized O(1) when `left` is unique and `right` has one element; O(1) when `List` is empty). |
| `map`, `flat_map` | O(n) / O(total) | Both preserve non-emptiness. |
| `reduce` | O(n) | Left-to-right, with no initial value. |
| `reverse`, `sort`, `sort_by` | O(n) / O(n log n) | Non-emptiness-preserving. |

`NonEmptyList[t]` gets automatic structural `Equatable` and implements
lexicographic `Orderable` (with `Float` NaN returning `False` for every ordering
operator) and `Hashable` (matching `values.to_list().hash()` without allocating
an intermediate `List`).

### sorted_list

Importing `sorted_list: SortedList, to_sorted_list` brings in a List that is kept
in ascending order, so a search halves it at each step. Only the module builds
one (its variant is private), which is how "sorted" stays a fact of the type.
`to_sorted_list` sorts once, in O(n log n); `from_ascending` instead checks, in
O(n), a List that already arrives in order and gives None when it is not (or
holds a value not ordered with itself, such as Float NaN), and
is imported by name too.

| Function | Cost | Meaning |
| --- | --- | --- |
| `count_below(sorted, value) -> Int` | O(log n) | Elements less than `value`: Python's `bisect_left`, C++'s `lower_bound`. |
| `count_at_most(sorted, value) -> Int` | O(log n) | Elements less than or equal to `value`: `bisect_right`, `upper_bound`. A NaN query counts as `count_below`. |
| `contains`, `index_of(sorted, value)` | O(log n) | Whether, and where first, an element is neither less nor greater than `value`. |
| `range(sorted, low, high)` | O(log n) + O(k) | The elements from `low` up to, not including, `high`. |
| `insert(sorted, value)` | O(n) | Adds `value` after its equals (or at the end for a value not ordered with itself). Build with `to_sorted_list`, not repeated `insert`. |
| `discard(sorted, value)` | O(n) | Removes the first equal element; unchanged without one. |
| `length`, `is_empty`, `get`, `get_or`, `first`, `last` | O(1) | As List's, with `first` and `last` the minimum and maximum. |
| `to_list(sorted)` | O(1) | The elements in order, shared. |

Equality is the order's, which can be coarser than `==`. A `SortedList`'s own
`==` and `Hashable` delegate to its underlying `List`. Incomparable elements
such as Float NaN are placed at the end by `to_sorted_list` and `insert`, so
ordered queries stay valid; a NaN query finds nothing.

### display_width

`import display_width: display_width, truncate_to_width, pad_to_width` measures
text in terminal columns, so a program can align and cut it. A code point takes

- 0 columns when its general category is Mn, Me, Cf or Cc: combining marks,
  format characters such as the zero width joiner and the variation selectors,
  and control characters. A width is never negative, so a control character is
  0, not an error as `wcwidth` has it;
- 2 columns when its East Asian Width is W or F, or it has Emoji_Presentation;
- 1 column otherwise.

| Function | Meaning |
| --- | --- |
| `display_width(text) -> Int` | The sum over the code points: `"日本"` is 4, `"e"` and U+0301 together are 1. |
| `truncate_to_width(text, columns) -> String` | The longest prefix of whole code points that fits. A wide character that would cross the limit is dropped, not halved, and the marks after a kept character stay. Fewer than 0 columns count as 0. |
| `pad_to_width(text, columns) -> String` | `text` and spaces on the right up to `columns`; never truncates. |
| `codepoint_width(code_point) -> Int` | One code point's 0, 1 or 2; a value that is no code point is 1. |

The ranges are generated from the Unicode Character Database 18.0.0 by
`blorp/scripts/generate_display_width_tables.brp`, from inputs pinned by
SHA-256, into `_display_width_tables.brp`, which carries Unicode's licence in full. The
rule differs from common `wcwidth` tables in a few places: U+00AD (soft
hyphen) is 0, being Cf, and Hangul Jungseong and Jongseong U+1160 to U+11FF
are 1, being neither Mn, Me, Cf, Cc, W nor F. Grapheme clusters are not
handled: a ZWJ emoji sequence measures as its parts, and a terminal may draw
it narrower. Terminals also differ on ambiguous-width characters, which count
as 1 here.

Importing the module adds about 24 million retired instructions, 28%, to the
compile of a small program that calls it once. The tables are two String
constants of hex digits that each lookup bisects, which costs about 25
nanoseconds per code point; a List constant would measure four times faster
but cost 81% to compile.

### UInt8, Int32 and Float32

`UInt8`, `Int32` and `Float32` are declared by `_base.brp` and implemented in
`uint8.brp`, `int32.brp` and `float32.brp`. Conversions live on their receiver's
module (`int64.brp`, `uint8.brp`, `int32.brp`, `float64.brp`, `float32.brp`) and
parsers (`parse_uint8`, `parse_int32`) live on `String` in `string.brp`; the
prelude selects each module's own receiver methods, so all of these work
everywhere:

- **UInt8 (`uint8.brp`):** `to_int`, `to_int32`, `to_float` and `to_float32`
  widen infallibly. On `Int`, `to_uint8` returns `Option[UInt8]` (`None` outside
  0 to 255), `clamped_to_uint8` saturates and `wrapped_to_uint8` wraps modulo
  256. `parse_uint8` is `parse_int` followed by `to_uint8`. Implements
  `Equatable`, `Orderable`, `Hashable`, `Stringable`, `Bitwise` (native 8-bit
  operations; shift counts outside 0 to 7 give 0) and six arithmetic traits (all
  but `Negatable`: write `0 - value` for the wrapping result).
- **Int32 (`int32.brp`):** `INT32_MIN` and `INT32_MAX` (explicit import from
  `int32`), plus `abs` (wrapping `INT32_MIN` to `INT32_MIN`). `to_int`, `to_float` (exact) and `to_float32` (one rounding) widen;
  `to_uint8` (`Option`), `clamped_to_uint8` and `wrapped_to_uint8` narrow via
  `to_int`. On `Int`, `to_int32` (`Option`), `clamped_to_int32` and
  `wrapped_to_int32` narrow; `parse_int32` is `parse_int` followed by
  `to_int32`. Implements `Equatable`, `Orderable`, `Hashable` (`value.to_int()`),
  `Stringable` and all seven arithmetic traits (`-INT32_MIN` wraps to
  `INT32_MIN`; division/remainder by zero gives 0; `Exponentiable` uses native
  32-bit repeated squaring wrapping modulo 2^32, with negative exponents
  truncating like division). Does not implement `Bitwise`.
- **Float32 (`float32.brp`):** `to_float` widens exactly; `Float.to_float32`
  rounds to nearest (overflow gives infinity); `Int.to_float32` rounds once.
  Implements `Equatable`, `Orderable` (NaN comparisons are all false),
  `Stringable` (6 to 9 significant digits that `strtof` reads back to the same
  32 bits) and all seven arithmetic traits (`negate` flips `-0.0`; `^` calls
  native single-precision `powf`). `is_nan`, `is_finite`, `copysign`, `abs`,
  `square_root`, `sin`, `cos`, `tan`, `atan2`, `log` and the `Int`-returning
  roundings `truncate`, `floor`, `ceiling` and `round` all run natively in
  `Float32` without widening to `Float`. `floor_float32`, `ceiling_float32`
  and `round_float32` round to a whole `Float32` instead of an `Int`.
- **Float bits (`float64.brp`, `float32.brp`):** `to_bits` reads IEEE bits as a
  signed `Int` (preserving NaN sign and payload on x86-64 and arm64); explicit
  imports `float64: float_from_bits` and `float32: float32_from_bits` reconstruct
  a value from an `Int` (low 32 bits for `Float32`).

A fixed-width number in bytes, such as a big-endian 16-bit field, is read with the
[`binary` module](#binary).

### Bytes

`bytes.brp` declares `Bytes`, a union with one private variant over
`List[UInt8]`: a byte sequence that is not a list of small numbers to the
checker. It is not in the prelude. Import it
as `bytes: Bytes, from_list, String methods`: selecting `Bytes` gives its
functions through UFCS, `from_list` takes a List so it is imported by name, and
`String methods` reaches `text.to_bytes()`. A module alias also works: `bytes as
B`, then `B.from_list([1, 2])`.

| Function | Result |
| --- | --- |
| `from_list(values: List[UInt8])` | `Bytes`; erased, so it does not copy |
| `to_list(data)` | the `List[UInt8]`; erased, so it does not copy |
| `length(data)`, `is_empty(data)` | `Int`, `Bool` |
| `get(data, index)` | `Option[UInt8]`, `None` out of range |
| `get_or(data, index, fallback)` | the byte, or `fallback` out of range |
| `slice(data, start, end)` | the bytes from `start` up to `end`; both bounds clamp to the data and an `end` before `start` gives empty data, as List's `take` and `drop` clamp their count |
| `starts_with(data, prefix)` | `Bool`; every data starts with the empty data |
| `append_byte(data, value: UInt8)` | the data with one more byte; in place when `data` is uniquely owned |
| `index_of_byte(data, value: UInt8, start)` | `Option[Int]`, the first index at or after `start` that holds `value` |
| `index_of(data, needle, start)` | `Option[Int]`, the first index at or after `start` where `needle`'s bytes occur; an empty needle occurs at `start` |
| `occurs_at(data, needle, offset)` | `Bool`, whether `needle`'s bytes are at `offset`, copying nothing; `False` where it does not fit |
| `split(data, separator)` | `List[Bytes]`, the pieces between separators, each a copy: n separators give n + 1 pieces, and an empty separator gives `[data]` |
| `to_text(data)` | `Option[String]`, `None` unless the bytes are valid UTF-8; the empty data is `""` |
| `to_bytes(text)` | the text's UTF-8 bytes, including any NUL |

A search's `start` clamps to 0 through the length, as `slice`'s bounds do, so a
negative start is 0, not counted from the end. For one byte, `index_of_byte`
takes a `UInt8`; `index_of` takes a `Bytes`.

`Bytes` implements `Equatable`, `Addable` (concatenation) and `Hashable`, so it
works as a `Dict` key. Appending builds in place: `append_byte`, and `+` whose
left side is uniquely owned, grow the data's own storage, so a loop of
`data = data.append_byte(value)` is linear. `+` cannot continue a method chain;
`.add(more)` can, as in `head.add(body).add(trailer)`.

A slice is a copy of its own length. Walk data with an offset, not by
re-slicing what is left, which copies the rest each time: 200 KB took 7.3
billion instructions that way.

```blorp
-- Quadratic: each slice copies everything left.
while rest.is_empty().not():
    records = records.append(rest.slice(0, 100))
    rest = rest.slice(100, rest.length())

-- Linear: keep an offset, and copy each record once.
var offset = 0

while offset < data.length():
    records = records.append(data.slice(offset, offset + 100))
    offset = offset + 100
```

Constants may call `from_list` directly through compile-time evaluation.
Iterating bytes uses `for byte in data.to_list()`; `to_list` also hands `map`,
`filter` and `find` to the List library at no cost.

### Binary

`binary.brp` reads and writes fixed-width integers in `Bytes`, little-endian
(`_le`) or big-endian (`_be`). Import it as `binary: Bytes methods`. Each name
says how the bytes encode the number, and integers are read and written as
`Int` (an `Int32` through `to_int()`).

| Encoding | Readers, each `(data, offset) -> Option[Int]` | Writers, each `(data, value: Int) -> Bytes` |
| --- | --- | --- |
| 8 bits | `uint8_at`, `int8_at` | `append_uint8`, `append_int8` |
| 16 bits | `uint16_le_at`, `uint16_be_at`, `int16_le_at`, `int16_be_at` | `append_uint16_le`, `append_uint16_be`, `append_int16_le`, `append_int16_be` |
| 32 bits | `uint32_le_at`, `uint32_be_at`, `int32_le_at`, `int32_be_at` | `append_uint32_le`, `append_uint32_be`, `append_int32_le`, `append_int32_be` |
| 64 bits | `int64_le_at`, `int64_be_at` | `append_int64_le`, `append_int64_be` |

- **A reader** returns `None` unless all of the value's bytes are inside the
  data, so it never reads part of one; offsets past either end, `INT_MIN` and
  `INT_MAX` included, give `None`.
- **A writer** appends the value's low bits, two's complement, as the
  `wrapped_to_` conversions keep them. So `append_uint16_le` and
  `append_int16_le` write the same bytes; the name says how the format
  defines the field. Writers append in place when the data is uniquely owned.
- **There is no `uint64`:** `int64_le_at` returns all 64 bits, so a field at
  or above 2^63 reads as negative, as C's conversion to `int64_t` gives.
- `append_bool` writes one byte, 0 or 1, as an FFI adapter reads a Bool.
- A fixed header reads best as one `match` over its readers, each offset once:

```blorp
pure func wave_format(data: Bytes) -> Result[WaveFormat, WaveError]:
    match (data.uint16_le_at(20), data.uint16_le_at(22), data.uint32_le_at(24)):
        (Some(1), Some(channels), Some(rate)): Ok({ channels = channels, sample_rate = rate })
        (Some(encoding), Some(_), Some(_)): Err(WaveError.Unsupported(encoding))
        _: Err(WaveError.TooShort)
```

Floats in bytes come with Float32 (`docs/BYTES_PLAN.md`, B2).

### Largest and smallest

`max[t: Orderable](first, second) -> t` and `min[t: Orderable](first, second) -> t`
are declared once, in `order.brp`, and the prelude selects them. `_base` cannot
hold them, because it declares no functions. Both `max(a, b)` and `a.max(b)`
work for Int, UInt8, Int32, Float, Float32, Duration, a List of Orderable and any user type that implements
`Orderable`. When neither argument is less, both return `first`. String
implements `Orderable` by unsigned UTF-8 byte order (Unicode scalar order), so
`max`, `min`, `List.sort` and `SortedList` accept Strings.

### List membership

`contains[element: Equatable](values: List[element], needle: element) -> Bool`
compares each element with the needle using `==`, in element/needle order, and
stops at the first match. It uses the selected equality implementation. String,
named record and nested List elements work when they satisfy that bound;
authored equality takes precedence. A search by other criteria uses
`any(values, predicate)`. The function is pure and borrows its inputs; managed
aliases remain valid. List equality itself uses a single length/get index walk,
without copying suffixes. Float NaN remains unequal to itself.
It iterates the List once with a `for` loop, doing O(n) work with constant C
stack and ordinary temporary ARC costs. No zero-allocation claim is made.
Further helper optimization is deferred; these equality contracts are supported.

The List update names matched the legacy library, so one compiler source could be
built against both; that constraint is gone. The internal `list.set` builtin implements the
no-op-on-invalid update; checked `set_index` is an ordinary function. The desired
later rename to checked `set` and no-op `set_or_keep` updates this library
and all callers together.
The base module provides the ordinary generic `Result[value, error]` union with
`Ok` and `Err`; it has no compiler-specific behavior.

Bool and MathError are fixed unions and Option and Result are ordinary unions,
all owned by `_base.brp`; user modules receive `Bool`, `Option` and `Result`
with their constructors and `MathError` by type name through the prelude.
`option.brp` provides `is_some`, `is_none`, eager `get_or`, eager `to_result`,
`map` and `and_then`; `result.brp` provides `is_ok`, `is_err`, eager `get_or`,
`to_option`, `map`, `map_err`, `and_then` and `errors` (a
`Result[t, List[e]]`'s errors, or `[]` on `Ok`, so several results' errors
concatenate into one report), plus `Equatable` and `Hashable`
for `Void` (unlocking equality on `Result[Void, e: Equatable]`, `Option[Void]`
and `List[Void]`). These are ordinary generic pure functions over the existing
base unions. The prelude selects both modules' methods, so a user module calls
them as methods, as in `args.get(1).get_or("none")`, without an import. A direct
call such as `is_some(value)` still needs the function imported by name. A
library module receives no prelude, but it receives these methods and Bool's
from `_library_prelude.brp`, except in the three modules `_library_prelude` imports.

The five callback signatures keep their type parameters independent:

```blorp
pure func map(self: Option[t], callback: pure (t) -> u) -> Option[u]
pure func and_then(self: Option[t], callback: pure (t) -> Option[u]) -> Option[u]
pure func map(self: Result[t, e], callback: pure (t) -> u) -> Result[u, e]
pure func map_err(self: Result[t, e], callback: pure (e) -> f) -> Result[t, f]
pure func and_then(self: Result[t, e], callback: pure (t) -> Result[u, e]) -> Result[u, e]
```

Pass a pure named function, a pure lambda with immutable data captures, or
forward a callable parameter. Option.map and and_then invoke
it once for Some; Result.map and and_then once for Ok; map_err once for Err.
The other branch preserves its variant and payload without invoking the callback.
Data arguments evaluate eagerly. Inputs are borrowed and returned managed values
remain independently owned, including bypass payloads. Void payloads are supported.

The String adapter exposes strict counted-byte `parse_int`, `parse_float`,
`length`, `byte_length`, `slice`, `byte_slice`, `codepoint_at`, `byte_at`,
`from_codepoint`, `append_int`, `equals` and `add` operations. Their builtin bodies name only the operation; results refer to the
foundation's designated Bool and Option, found by name in `_base.brp`, and
layout follows the unions' declaration order.

`String` implements `Orderable` by lexicographic unsigned UTF-8 byte order
(Unicode scalar order). `string.is_empty`, `is_blank`, `starts_with`,
`ends_with`, `contains`, `count`, `strip_prefix`, `strip_suffix`, `split`,
`split_once`, `trim`, `trim_start`, `trim_end`, `replace`, `lines`, `codepoints`,
`to_ascii_lowercase`, `uppercase`, `lowercase` and `is_ascii` are ordinary pure helpers:

| Function | Contract |
| --- | --- |
| `is_empty(text) -> Bool` | True when `text` has no code points. |
| `is_blank(text) -> Bool` | True when `text` is empty or holds only the ASCII whitespace `trim` removes. |
| `starts_with(value, prefix) -> Bool` | True when `value` begins with `prefix`; every string starts with `""`. |
| `ends_with(value, suffix) -> Bool` | True when `value` ends with `suffix`; every string ends with `""`. |
| `contains(value, needle) -> Bool` | True when `needle` occurs anywhere in `value`; every string contains `""`. |
| `count(text, part) -> Int` | Occurrences of `part`, leftmost and non-overlapping as `split` finds them; an empty `part` occurs zero times. |
| `strip_prefix(text, prefix) -> Option[String]` | `text` without a leading `prefix`, or `None` when absent. |
| `strip_suffix(text, suffix) -> Option[String]` | `text` without a trailing `suffix`, or `None` when absent. |
| `split(text, separator) -> List[String]` | Leftmost non-overlapping split; empty separator gives `[text]` and `""` gives `[""]`, preserving `text.split(sep).join(sep) == text`. |
| `split_once(text, separator) -> Option[(String, String)]` | Parts before and after the first `separator`, or `None` when empty or absent. |
| `trim`, `trim_start`, `trim_end(text) -> String` | Strip ASCII whitespace (` `, `\t`, `\n`, `\r`); return `text` unchanged when nothing is trimmed. |
| `replace(text, needle, replacement) -> String` | Replace every leftmost non-overlapping `needle` without re-scanning `replacement`; unchanged when `needle` is empty or absent. |
| `lines(text) -> List[String]` | Split at each LF, dropping an immediately preceding CR; trailing line without LF kept; empty text gives `[]`. |
| `codepoints(text) -> List[Int]` | The scalar value of every code point, in order, in one pass. |
| `to_ascii_lowercase(text) -> String` | Lowercases ASCII `A`–`Z`, leaving every other byte unchanged; returns `text` directly when none appear. |
| `uppercase(text) -> String` | Unicode default upper case, independent of locale: `"Straße"` is `"STRASSE"`. Returns `text` directly when nothing changes. |
| `lowercase(text) -> String` | Unicode default lower case: `"ÉCOLE"` is `"école"`, `"İ"` is `"i"` and U+0307. Σ is always σ, never the final ς. Returns `text` directly when nothing changes. |
| `is_ascii(text) -> Bool` | True when every code point is one byte, so `slice` and `codepoint_at` are O(1). |

`uppercase` and `lowercase` apply Unicode's default, locale independent case
conversion: the simple mappings of `UnicodeData.txt`, replaced by the
unconditional entries of `SpecialCasing.txt`, so one letter can become several
(`"ß"` to `"SS"`). Conditional entries (Final_Sigma and the Lithuanian, Turkish
and Azeri ones) are not applied, and there is no titlecase or case folding. ASCII
text takes a byte loop. The mappings are generated from the Unicode Character
Database 18.0.0 by `blorp/scripts/generate_case_tables.brp`, from inputs pinned
by SHA-256, into `_case_tables.brp`, which carries Unicode's licence in full.
Per direction it holds runs of code points that move by one shift, one or two
apart, and a short list of the mappings that are longer than one code point.
Use `to_ascii_lowercase` for protocol text such as header names.

`length` counts code points and `byte_length` UTF-8 bytes; both are stored, so
O(1). `string.slice(String, Int, Int) -> String` takes half-open code point
indices clamped into `0..length`, so it cannot fail and `start >= end` gives
`""`. `string.byte_slice(String, Int, Int) -> Option[String]` uses half-open
UTF-8 byte offsets: invalid bounds or an endpoint inside a scalar return None.
A valid empty or full byte slice returns Some with an independently owned
String, preserving NUL bytes and source aliases. See the
[String contracts](../../docs/README.md#string-operations).

The current [calculator](../../docs/README.md#command-line-input) and
[Float contracts](../../docs/README.md#numbers-and-operators) define deliberate conversion and arithmetic
adaptations. The legacy library, preserved at
[`standard_library/src/`](https://github.com/kablorp/blorp/blob/ee9e001c6de8911ee486fd992419bef5bc628e8b/standard_library/src/), has reference implementations for these adaptations.

A type selection also supplies only that module's local receiver functions:

```blorp
import:
    ./foo: Foo
    ./foo_ops: Foo methods
```

`Foo methods` requires the exact Foo type independently visible in the
caller. It imports no type or constructors and cannot make bare function calls
available. A module offers only the types it declares, so `int64: Int` is
rejected and `int64: Int methods` uses `int64`'s functions on Int; no module
reexports another module's types or methods. The prelude is a compiler input and
cannot be imported explicitly.

`console/output.print_error(String) -> Void` concretely adapts the host Stringable API.
It borrows its input, writes counted bytes to stderr once, and attempts LF only
following a full transfer; short writes (including EINTR) stop without retry.
The host attempts LF after short writes as well. Neither API reports delivery.

There is no shared file error type. Each `files/` module owns the error union of
its operations, and the error carries no path: the caller knows the path and
words it as `"${path}: ${error}"`. `_native_errors.brp` owns typed native error kinds
and their explicit wire encoding, and `fault`, which stops the program on a
reply a native never sends. Its encoder is exhaustive; its decoder's
inventory order and compiler variant tags do not determine wire values.
Operation decoders preserve unsupported and unknown codes as `OtherOs` with the
original code negated. `_native_errors` and the other modules whose names start
with `_` are internal, and the loader rejects a program's import of one. Blorp
has neither re-exports nor module-private imports, so their types and helpers are
public by necessity, but they are not part of the library's API and may change
without notice. (`_base` and `_library_prelude` are the exceptions: `_base` is importable
by any module, and `_library_prelude` is implicitly imported by library
modules.) The protocol decoders and encoders in the `files/`, `console/`,
`environment/`, `process` and `terminal` modules are public for the same reason:
tests bind them to literal codes, and they are not API.

### JSON

Explicitly import `json` for a pure JSON codec:

```blorp
import:
    json: Json(Null, Boolean, Number, Text, Array, Object), parse, render, integer

RESPONSE: String = render(Array([Number(integer(42)), Text("ready"), Null]))
```

`RESPONSE` is `[42,"ready",null]`. `parse(text) -> Result[Json, ParseError]`
accepts one complete JSON value with optional JSON whitespace. `Json` carries
`Null`, `Boolean(Bool)`, `Number(JsonNumber)`, `Text(String)`,
`Array(List[Json])` or `Object(Dict[String, Json])`. An object's `get` returns
`None` for an absent name and `Some(Null)` for explicit null.

`number(text) -> Result[JsonNumber, ParseError]` validates an entire number
lexeme without whitespace. `number_text(number) -> String` returns its exact
spelling; `integer(Int) -> JsonNumber` constructs one infallibly. `JsonNumber`
implements `Equatable`, `Hashable` and `Stringable` on its exact spelling, which
also gives `Json` structural equality. The number retains every decimal digit,
exponent spelling and negative zero; parsing and rendering never convert it to
Float. Thus `9007199254740993` and `1E400` survive unchanged.

`render(value) -> String` produces compact JSON, preserving object insertion
order and exact number spelling. It escapes quotation marks, backslashes and
controls, leaving other Unicode literal. Parsing decodes every JSON escape,
including UTF-16 surrogate pairs. Unpaired surrogate escapes reject: this
codec accepts Unicode scalar strings, a character-content restriction under
[RFC 8259 section 9](https://www.rfc-editor.org/rfc/rfc8259#section-9).
Duplicate decoded object names also reject, including `"a"` and `"\u0061"`
in the same object; nested objects have independent names. There are no
comments, trailing commas, non-JSON whitespace or byte order mark extensions.

`number_int(number) -> Option[Int]` is `Some` only when the whole lexeme is
an optional minus and decimal digits that fit Int64; `-0` is `Some(0)`. A
fraction or exponent makes it `None` even when the value is whole (`1.0`,
`1e3`), as does a value outside Int64 (`9223372036854775808`). It never
rounds, and `number_text` still returns the exact spelling.
`number_float(number) -> Option[Float]` is the nearest Float for any spelling,
or `None` when the value is too large for a finite Float (`1E400`).

Getters read one variant's payload: `get_boolean`, `get_number`, `get_text`,
`get_array` and `get_object` return `Some` for `Boolean`, `Number`, `Text`,
`Array` and `Object` respectively, and `None` for every other variant. None of
them converts; `Text("7").get_number()` is `None`. They make a lookup and its
expected type one chain, as in
`fields.get("age").and_then(get_number).and_then(number_int)`. `toml` has
getters of the same names, so a module that reads both formats selects one
module's getters by name and reaches the other's through a module alias, as in
`.and_then(toml_format.get_text)`, the way `parse` already works.

`ParseError` has `offset: Int`, a zero-based code point offset (so
`source.slice(offset, ...)` finds the error, and end of input is
`source.length()`), and
`kind: ParseErrorKind`. Match on the kind; `error.to_string()` and
`"${error}"` give its fixed wording, such as `expected a JSON value`, without the
offset. The kinds are `ExpectedValue`, `ExpectedNull`, `ExpectedTrue`,
`ExpectedFalse`, `ExpectedNumberDigit`, `ExpectedFractionDigit`,
`ExpectedExponentDigit`, `TrailingNumberData` (from `number` only),
`ExpectedArrayDelimiter`, `ExpectedObjectName`, `ExpectedColon`,
`ExpectedObjectDelimiter`, `DuplicateName`, `UnclosedString`,
`UnescapedControl`, `ExpectedEscape`, `ExpectedHexDigits`,
`UnpairedSurrogate`, `TrailingData` and `TooDeep`.
End-of-input errors point at byte length; a duplicate name points at its
second opening quote. An invalid present escape points at its backslash,
and a bad hex digit points at that digit. A missing escape byte at end of
input points at byte length. For example, `["é",x]` fails at byte 6 with
kind `ExpectedValue`.

Parsing rejects containers nested deeper than `MAX_NESTING_DEPTH` (512)
with `TooDeep`, at the bracket that opens too deep: `[` repeated 513 times
fails at byte 512, while 512 levels parse. This bounds the native stack
for untrusted input; real documents rarely pass a few dozen levels.
`render` does not bound depth: it uses one native frame per level of the
tree it is given, which the caller built, so a tree deeper than a few
thousand levels can exhaust the stack. Every tree from `parse` is safe. The
comment on `MAX_NESTING_DEPTH` in `json.brp` records how the limit was chosen.

Parsing rendered values reconstructs their scalar contents, container members
and exact numeric lexemes. Source whitespace and escape spelling normalize.
There is no library size or digit-count limit. Memory follows the input and
result, and parsing and rendering cost time linear in them.

### Concurrent List (`concurrent_list`)

The prelude selects `concurrently` and `ConcurrentList` (bringing its `map` and `each` methods into scope), so user modules need no import.

- `pure func concurrently(values: List[t], limit: Int) -> ConcurrentList[t]` wraps `values` with a concurrency bound `limit`. Limits below 1 act as 1.
- `func map(items: ConcurrentList[a], transform: (a) -> b) -> List[b]` runs `transform` on every item across at most `limit` worker fibers, allocating its result `List` once and preserving input order (0 allocations on an empty `List`).
- `func each(items: ConcurrentList[a], action: (a) -> Void) -> Void` runs `action` on every item across at most `limit` worker fibers for its effect, making 0 managed allocations.

Use `concurrent:` for a fixed set of heterogeneous tasks, `parallel` for pure CPU-bound pipelines over a `List`, `concurrently` for bounded impure fan-out over a `List`, and a plain `for` loop for sequential work. `ConcurrentList` offers only `map` and `each` (call `List` methods on `map`'s result), and `ConcurrentList.Underlying` is private to `concurrent_list`. Nested `concurrently` calls each enforce their own limit (so fibers multiply), and a cancelled `concurrently` still runs every element of the input (observing `cancelled() == True` once cancelled), so cooperative callbacks can exit early and returned results may be cut short. Both `map` and `each` delegate to private `scheduler`-authority natives (`concurrency.fiber_map` and `concurrency.fiber_each`) and propagate callback and element-callable permissions by dataflow at the call site.

### First

Import `first: First(Finished, Timeout)` in each module that writes a `first:`
block. `First[t]` is `Finished(t)` when a branch wins, or `Timeout` when the
deadline wins or the enclosing task is cancelled. The block cancels and joins
its losing branches before returning; a deadline chooses the result, and
does not promise that cleanup is finished at that instant. A branch may capture
a lent `Terminal` or `Listener` for at most one direct call to
`terminal.read_input`, `keys.read_events` or `tcp.serve`, outside any loop, with
pure surrounding evaluation. The main
[language reference](../../docs/README.md#waiting-for-the-first-result) owns the
block's syntax, capture rules and permissions.

`cancelled() -> Bool` is impure and needs no permission. It returns True once
an enclosing race has cancelled this task, and False off a fiber. A branch
can check it in a loop and return early. Cancellation is cooperative, so
uninterrupted computation or a non-cancellable native can delay
the race's return.

`simulate(seed: Int, body: () -> t) -> t` runs the body and its tasks on a
scheduler of their own, using a virtual clock and seeded choices between
ready tasks. It is impure and needs the body's permissions at the call.
Repeat a seed to replay a run; use different seeds to explore ties between
a deadline and a branch. See
[running concurrent work reproducibly](../../docs/README.md#running-concurrent-work-reproducibly).

### Time

`time` names a moment in civil time as well as a length of time. There is no wall
clock yet: `elapsed()` is monotonic and names no date, so an `Instant` comes from
text, a count of seconds or a civil date. Selecting `String methods` brings
`to_instant`:

```blorp
import:
    time: Instant, minutes, String methods

match "1996-12-19T16:39:57-08:00".to_instant():
    Ok(moment):
        print("${moment}")                      -- 1996-12-20T00:39:57Z
        print("${moment.plus(minutes(5))}")     -- 1996-12-20T00:44:57Z
        print("${moment.to_unix_seconds()}")    -- 851042397
    Err(error):
        print("${error}")
```

- `Instant`: a moment on the UTC timeline to the nanosecond, from
  `0000-01-01T00:00:00Z` to `9999-12-31T23:59:59.999999999Z`, without leap
  seconds. `from_unix_seconds(count)` and `to_unix_seconds()` (rounds down),
  `plus(duration)`, `minus(duration)`, `later.since(earlier)` (a `Duration`: 0
  when reversed, `INT_MAX` nanoseconds past about 292 years; for a signed
  difference subtract `to_unix_seconds`), `Equatable`, `Hashable`, `Orderable`,
  and `Stringable` as RFC 3339 in UTC with the fewest fraction digits.
- `Date`, `TimeOfDay` and `TimeOffset`: validated proleptic Gregorian civil values,
  built by `date(year, month, day)`, `time_of_day(hour, minute, second, nanosecond)`
  and `offset_minutes(count)` (`Option`; `None` out of range), with the getters
  `year`, `month`, `day`, `hour`, `minute`, `second`, `nanosecond` and
  `total_minutes`; `UTC` is the zero offset. `date.weekday()` is a `Weekday`.
  `Orderable` for `Date` and `TimeOfDay`. They write as `YYYY-MM-DD`,
  `HH:MM:SS[.fraction]` and `Z` or `+HH:MM`.
- `date.instant_at(time_of_day, offset)`, `instant.date_at(offset)` and
  `instant.time_of_day_at(offset)` convert between the two. Construction,
  conversion and arithmetic saturate at the calendar's ends, as `Duration` does;
  at an end, `date_at` and `time_of_day_at` clamp together to one moment, so they
  agree with each other. `minutes(count)` and `hours(count)` build `Duration`s.
- `to_instant` reads RFC 3339's `date-time` strictly: `T` and `Z` may be lower
  case, `-00:00` is UTC, fractions truncate past nine digits, and a space for `T`,
  a missing offset or seconds, and trailing text are refused. Second 60 is read
  only where a leap second may fall (23:59:60 UTC on a month's last day), as
  `23:59:59.999999999Z`. Errors are `InstantError` with a code point offset:
  `InvalidCharacter`, `UnexpectedEnd`, `OutOfRange(field, offset)` and
  `OutsideCalendar(offset)`, whose messages say what to write.

Not here: the wall clock, time zones and daylight saving, month and year
arithmetic, and format strings.

### TOML

Explicitly import `toml` for a pure TOML v1.0.0 codec:

```blorp
import:
    toml: Toml(Integer, Table, Text), parse, render

pure func package_config(name: String) -> String:
    render({ "package" => Table({ "name" => Text(name), "edition" => Integer(1) }) })
```

`parse(text) -> Result[Dict[String, Toml], ParseError]` parses a TOML v1.0.0
document into its top-level table. `Toml` carries `Boolean(Bool)`,
`Integer(Int)`, `Floating(Float)`, `Text(String)`,
`OffsetDateTime(Date, TimeOfDay, TimeOffset)`, `LocalDateTime(Date, TimeOfDay)`,
`LocalDate(Date)`, `LocalTime(TimeOfDay)`, `Array(List[Toml])` or
`Table(Dict[String, Toml])`. Automatic `Equatable` gives `Toml` structural
equality with IEEE 754 `Float` comparison (`nan != nan`, `-0.0 == 0.0`),
component equality on `OffsetDateTime`, and unordered `Dict` equality on
`Table`.

Getters read one variant's payload: `get_boolean`, `get_integer`,
`get_floating`, `get_text`, `get_array` and `get_table` return `Some` for
`Boolean`, `Integer`, `Floating`, `Text`, `Array` and `Table` respectively, and
`None` for every other variant. None of them converts: `Integer(1)` is not a
`Floating`, so a setting that accepts either matches both variants.

The date/time variants hold `time`'s validated civil types (see [Time](#time)),
so every constructible `Toml` value renders infallibly. `toml` keeps its own
parser: TOML's grammar is a superset of RFC 3339 (a space for `T`, local forms)
read with TOML's error positions. `time`'s `to_instant` reads strict RFC 3339.

Parsing truncates fractions beyond 9 digits without rounding, rejects a leap
second `60`, and reads both `+00:00` and `-00:00` as `UTC` (`Z`).

Parsing enforces the full TOML v1.0.0 grammar and table rules: bare/basic/literal
and dotted keys, all four string forms (basic, multiline basic with line-ending
backslash trimming, literal, multiline literal, and 3..5 closing quotes),
signed 64-bit decimal integers (`INT_MIN` to `INT_MAX`) and non-negative
`0x`/`0o`/`0b` integers up to `INT_MAX`, binary64 floats including lowercase
`inf`/`+inf`/`-inf`/`nan`/`+nan`/`-nan`, inline tables (forbidding newlines,
trailing commas, comments, and post-close extension), arrays, standard `[table]`
headers (including super-tables defined after sub-tables), and `[[array]]`
arrays of tables. Physical CRLF inside multiline strings normalizes to LF while
explicit `\r\n` escapes stay verbatim and bare CR is rejected everywhere.
Unescaped control characters `< 0x20` (other than tab) and `0x7F` (DEL) are
rejected in all strings and comments. Decimal floats that overflow binary64
reject with `FloatOverflow`.

`ParseError` carries a zero-based code point `offset` in the raw input, as
json's does, and a
`kind: ParseErrorKind`; both implement `Stringable`. The kinds are
`ExpectedKey`, `ExpectedEquals`, `ExpectedValue`, `ExpectedNewline`,
`ExpectedTableClose`, `ExpectedArrayDelimiter`, `ExpectedInlineTableDelimiter`,
`DuplicateKey`, `DuplicateTable`, `InlineTableClosed`, `NotATable`,
`StaticArrayClosed`, `UnclosedString`, `InvalidControlCharacter`,
`ExpectedEscape`, `InvalidUnicodeScalar`, `InvalidInteger`, `IntegerOverflow`,
`InvalidFloat`, `FloatOverflow`, `InvalidDateTime` and `TooDeep`.
Cumulative nesting across table headers, arrays of tables (`[[...]]` counts as
two container layers), dotted keys, inline arrays, and inline tables is bounded
at `MAX_NESTING_DEPTH` (512).

`render(table) -> String` produces sectioned TOML v1.0.0: empty tables render as
`""`, and non-empty documents end with `"\n"`. Within each section, scalar and
inline entries emit before `[section]` sub-tables and non-empty all-table
`[[section]]` arrays of tables (preserving `Dict` insertion order within each
group). Finite whole floats emit with `.0` so they round-trip as `Floating`, and
`0x7F` escapes as `\u007f`. Like `json.render`, rendering uses one native stack
frame per nesting level without bounding depth; every tree returned by `parse`
stays within `MAX_NESTING_DEPTH`.

### CSV

Explicitly import `csv` for pure CSV and TSV reading and writing:

```blorp
import:
    csv: Delimiter(Comma), render

REPORT: String = render([["name", "note"], ["Ada", "says \"hi\", twice"]], Comma)
```

`REPORT` is `name,note\r\nAda,"says ""hi"", twice"\r\n`. The format is
[RFC 4180](https://www.rfc-editor.org/rfc/rfc4180). Every function takes a
`Delimiter`, a closed union of `Comma`, `Tab`, `Semicolon` and `Pipe`, so a
delimiter is never a quote, a line break or a multi-byte character, and the
dialect is visible at each call.

`parse(text, delimiter) -> Result[List[List[String]], ParseError]` reads rows
of fields. Rows end at CRLF or LF, and the last needs no line break. A quoted
field may hold the delimiter and line breaks, which are kept as written (CRLF
stays CRLF), and a doubled `""` is one quote. Nothing is trimmed: spaces are
data, so ` "a"` is an unquoted field holding a quote, which fails. A blank
line makes no row; a row holding only `""` is one empty field. A UTF-8 byte
order mark (U+FEFF) at the very start is skipped, since Excel writes one; one
anywhere else is data.

`parse` is strict, as Go's `encoding/csv` and Rust's `csv` are, because a lenient
reader turns a broken file into wrong data without a word. A quote inside an
unquoted field, data after a closing quote, an unclosed quote, a carriage
return outside quotes with no line feed after it, and a row whose field count
differs from the first row's are all errors. A quote error in a row is
reported before its field count.

`parse_with_header(text, delimiter) -> Result[List[Dict[String, String]], ParseError]`
reads the first row as names and returns one `Dict` per later row, with keys in
header order. Names compare after unquoting, so `a` and `"a"` clash with
`DuplicateHeader`. A text with only a header, or an empty text, gives `[]`.

`render(rows, delimiter) -> String` writes each row's fields joined by the
delimiter, then CRLF. It quotes a field that holds the delimiter, `"`, CR or
LF, that begins with U+FEFF, or that is the only field of its row and empty,
and doubles each `"` inside quotes. It cannot fail, and it does not check that
rows have equal lengths. For non-empty rows of equal length,
`parse(render(rows, d), d)` is `Ok(rows)` for every delimiter. A row with no
fields renders as a bare CRLF, which `parse` skips: it is the one shape that
does not round-trip.

`render` writes fields as given. A field beginning with `=`, `+`, `-` or `@`
may run as a formula when a spreadsheet opens the file, so prefix or reject
such fields when the text comes from an untrusted source.

`ParseError` has `offset: Int`, a zero-based code point offset (so
`source.slice(offset, ...)` finds the error, and end of input is
`source.length()`; a skipped byte order mark counts), and `kind:
ParseErrorKind`. Match on the kind; `error.to_string()` and `"${error}"` give
its fixed wording, such as `quoted field has no closing quote`, without the
offset. The kinds and where each points:

| Kind | Offset |
|---|---|
| `QuoteInUnquotedField` | the quote |
| `DataAfterClosingQuote` | the character after the closing quote |
| `UnclosedQuote` | the opening quote, since it swallows the rest of the text |
| `BareCarriageReturn` | the carriage return |
| `FieldCount(expected, found)` | the start of the offending row |
| `DuplicateHeader` | the start of the second name |

To name the line in a message, count the line feeds before the offset:
`source.slice(0, error.offset).count("\n") + 1` is the error's line as an
editor numbers it, so a line break inside a quoted field counts too.

Parsing uses constant native stack and time linear in the text.

### base64 and hex

Import `base64` or `hex` to write `Bytes` as text and read it back:

```blorp
import:
    base64: Base64Error, to_base64, from_base64
    bytes: Bytes, String methods
    hex: to_hex


-- "Basic dXNlcjpzZWNyZXQ=" for user "user" and password "secret".
pure func basic_authorization(user: String, password: String) -> String:
    "Basic " + "${user}:${password}".to_bytes().to_base64()


-- The bytes a base64 text spells, in hex: "Zm9v" gives "666f6f".
pure func spelled(text: String) -> Result[String, Base64Error]:
    text
        .from_base64()
        .map(pure func(data: Bytes) -> String: data.to_hex())
```

Text becomes bytes first, with `to_bytes`, and decoded bytes become text with
`to_text`, which is `None` unless they are UTF-8.

| Function | Result |
| --- | --- |
| `to_base64(data)` | RFC 4648 section 4: `A`-`Z`, `a`-`z`, `0`-`9`, `+` and `/`, with `=` filling the last group to four characters, as HTTP Basic authentication and data URLs use it |
| `from_base64(text)` | `Result[Bytes, Base64Error]`: the bytes `to_base64` encoded |
| `to_base64_url(data)` | section 5's base64url: `-` and `_` in place of `+` and `/`, and no padding, as JSON Web Tokens use it |
| `from_base64_url(text)` | `Result[Bytes, Base64Error]`: the bytes `to_base64_url` encoded |
| `to_hex(data)` | two lowercase digits a byte, the high half first |
| `from_hex(text)` | `Result[Bytes, HexError]`: two digits a byte, in either case |

The empty data and the empty text encode each other. Each base64 decoder
accepts exactly the texts its encoder writes, so a text that decodes is the
one encoding of its bytes: line breaks, spaces, missing or extra padding,
`=` in base64url, and a last digit whose unused bits are not zero (RFC 4648,
section 3.5) are all errors. Some APIs pad base64url, as Python's
`urlsafe_b64encode` does; `from_base64_url` rejects that `=` with
`UnexpectedPadding`, so strip it first. `from_hex` is the one lenient reader,
taking either case, since standards print digests in uppercase.

An error's offset counts bytes from the start of the text. A character error
comes first, at the earliest offset, then a length error, then pad bits.
`error.to_string()` and `"${error}"` give its wording with the offset and a
hint, such as `the byte at offset 1 is not a hex digit: use 0-9, a-f or
A-F`.

| `Base64Error` | When |
| --- | --- |
| `InvalidCharacter(offset)` | a byte that is not one of the form's 64 digits, nor `=` |
| `UnexpectedPadding(offset)` | padding that does not end the text by filling its last group, at its first `=`: `=` in a group's first or second place, too many `=`, a digit after padding, or any `=` in base64url |
| `MissingPadding` | base64 whose last group has two or three digits and too few `=` |
| `InvalidLength` | a last group of one digit, whose six bits cannot hold a byte |
| `NonzeroPadBits(offset)` | the last digit sets bits past the end of the data |

| `HexError` | When |
| --- | --- |
| `InvalidDigit(offset)` | a byte that is not `0`-`9`, `a`-`f` or `A`-`F` |
| `OddLength` | every byte is a digit, but there is an odd number of them |

### SHA-1, SHA-256 and HMAC-SHA256

Import `sha256` for SHA-256 digests and HMAC-SHA256 MACs, and `sha1` for SHA-1:

```blorp
import:
    bytes: Bytes, String methods
    sha256: Sha256Digest, sha256, hmac_sha256, verify_hmac_sha256


-- `fingerprint("abc")` is
-- "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad".
pure func fingerprint(text: String) -> String:
    text.to_bytes().sha256().to_hex()


-- Whether `signature` is the MAC of `payload` under `secret`.
pure func signed(secret: Bytes, payload: Bytes, signature: Bytes) -> Bool:
    secret.verify_hmac_sha256(payload, signature)
```

Selecting the digest type reaches its functions through UFCS. Both modules are
written in Blorp from FIPS 180-4 and RFC 2104.

| Function | Result |
| --- | --- |
| `sha256(data)` | `Sha256Digest`, 32 bytes |
| `hmac_sha256(key, message)` | `Sha256Digest`: RFC 2104's MAC, for a key of any length; a key longer than 64 bytes is hashed first |
| `verify_hmac_sha256(key, message, tag)` | `Bool`: whether `tag` is that MAC, compared in constant time; a tag of another length is `False` |
| `sha1(data)` | `Sha1Digest`, 20 bytes |
| `to_hex(digest)`, `"${digest}"` | 64 or 40 lowercase hex digits |
| `to_bytes(digest)` | the 32 or 20 bytes |

A digest is built only by these functions, so its length holds by
construction, and there is no way to make one from received bytes: compare a
received MAC with `verify_hmac_sha256`, and a published checksum as hex text.
A digest's `==` compares every byte whatever the first difference, by intent
(a C compiler is not bound to keep it so); both digest types also implement
`Hashable` (delegating to `to_bytes().hash()`). `==` on `Bytes` or `String`
stops at the first difference, so it leaks where a guess went wrong: never
compare a secret, such as a received MAC, with it.

SHA-1 is broken for collision resistance. It is here for protocols that
require it, such as the WebSocket handshake (RFC 6455); use SHA-256 for
anything new. There is no streaming form yet: the whole message is one `Bytes`.

### URLs

Import `url` to take a URL apart, resolve a relative reference, or read a
query string:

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

It follows RFC 3986 strictly, not the WHATWG URL Standard that browsers
implement, so it refuses what browsers accept: a non-ASCII host
(`https://bücher.example/`; write its `xn--` form), a backslash, a space, and a
tab or newline inside the text. It has no IRIs (RFC 3987), no IDNA and no IPv6
zone identifiers (RFC 6874), and a port above 65535 is an error. Query strings
read the WHATWG `application/x-www-form-urlencoded` format, strictly: where the
standard keeps a malformed `%` and substitutes U+FFFD for invalid UTF-8, this
returns an error with its offset.

| Function | Result |
| --- | --- |
| `text.to_url()` | `Result[Url, UrlError]`: RFC 3986's `URI`, every part validated against its grammar, IPv6 and IPvFuture literals included |
| `base.resolve(reference)` | `Result[Url, UrlError]`: a `URI-reference` resolved by section 5.2's strict algorithm, dot segments removed |
| `"${url}"` | the parts joined again (section 5.3) |
| `url.path_segments()` | `Option[List[String]]`: the path split at `/`, then each segment decoded; None when a segment is not UTF-8 |
| `text.percent_encode()`, `data.percent_encode_bytes()` | every byte but `A`-`Z`, `a`-`z`, `0`-`9`, `-`, `.`, `_` and `~` as `%XX`, uppercase |
| `text.percent_decode()`, `text.percent_decode_bytes()` | `Result[String, PercentError]` and `Result[Bytes, PercentError]`; `+` stays `+` |
| `query.from_query()`, `pairs.to_query()` | the form encoding: `&` separates pairs, `+` is a space, the first `=` splits a pair |

A `Url` is built only by `to_url` and `resolve`, so every `Url` is a valid
URI. Its parts stay percent-encoded, after case normalization (the scheme
and host in lowercase, escapes' hex digits in uppercase), so `"${url}"` parses
back to an equal `Url`; decoding is the caller's, per component, since a
decoded `/` in a path segment means something else. `resolve` writes a
result with no authority and a path starting `//` with `/.` in front, so it
parses back to itself. Errors count code points from the start of the text
parsed (for `resolve`, the reference), and each error's `to_string` carries a
hint. `UrlError` and `PercentError` share `InvalidEscape`: a module importing
both writes `UrlError.InvalidEscape`.

### HTML

Explicitly import `html` to build pages in which a spliced value is shown and
never run:

```blorp
import:
    html: Html, HtmlPart, html, render


pure func order_row(id: Int, total: Int, note: Option[String]) -> Html:
    remark = match note:
        Some(text): html"<em>${text}</em>"
        None: html""

    html
        |<tr>
        |    <td><a href="/orders/${id}">${id}</a></td>
        |    <td>${total}</td>
        |    <td>${remark}</td>
        |</tr>
```

`order_row(7, 1250, Some("<b>fragile</b>")).render()` writes the note as
`<em>&lt;b&gt;fragile&lt;/b&gt;</em>`. An `Html` keeps each hole's text apart
from the literal's markup, and `render` escapes the hole for the place in the
markup where it lands. `remark` is itself `Html`, so it splices as markup
and is not escaped twice. `html"..."` is a template literal
([language README](../../docs/README.md#template-literals)), so a pipe
literal's attribute quotes need no escapes.

| Function | Result |
| --- | --- |
| `html"..."` | an `Html`: the literal's text as markup, each hole by `HtmlPart` |
| `value.to_html()` | `HtmlPart`: a `String`, `Int`, `Int32`, `UInt8`, `Float`, `Float32`, `Bool` or `Url` becomes a hole of its text; an `Html` is itself; a `List` or `Option` splices each element in order |
| `trusted_html(markup)` | `markup` as markup, with nothing escaped: the caller vouches for it |
| `left + right` | the two in order |
| `page.render()`, `"${page}"` | the `String`, each hole escaped, checked or blocked |
| `BLOCKED_HOLE` | `"BlorpBlockedHole"`, the text of a hole that no escaping makes safe |

A hole of any other type is a compile error. `trusted_html` is the only way
from a String to markup, so a search for it finds every place a program
vouches for text, such as a Markdown renderer's output.

`render` treats each hole by four rules:

1. **Everywhere,** a hole escapes `&`, `<`, `>`, `"`, `'`, `=` and the
   backtick as `&amp;`, `&lt;`, `&gt;`, `&#34;`, `&#39;`, `&#61;` and `&#96;`.
   In an unquoted attribute value, which a hole directly after `=` starts, it
   also escapes tab, LF, FF, CR and space as `&#9;`, `&#10;`, `&#12;`, `&#13;`
   and `&#32;`.
2. **`render` follows the markup to find where each hole lands,** with the
   HTML standard's tokenizer states (section 13.2.5) for text, tags and
   attributes, quoted and unquoted values, and comments. The text of
   `script`, `style`, `iframe`, `noembed`, `noframes`, `noscript`, `xmp`,
   `title` and `textarea` is raw text, which only that element's own close
   tag ends, in any case, and nothing ends `plaintext`. A hole's text moves
   the tokenizer as the browser will read it. Spliced `Html` is markup like
   any other, read where it lands, so `html"<${tag}>"` with `tag` an `Html` is
   one tag. `render` does not follow two parts of the tokenizer, so put no
   holes in such markup:
   - SVG and MathML, inside which the browser reads `title`, `style` and
     `script` differently;
   - a `<!--` inside a `script`, which keeps the script open past a
     `</script>`.
3. **A hole in a URL attribute while its scheme is still forming** (at the
   value's start, after leading spaces, or after only scheme characters) is
   checked with the value before it. It passes if it has no `:` before its
   first `/`, `?` or `#`, or if it starts with `http:`, `https:` or `mailto:`
   in any case. Anything else renders as `BLOCKED_HOLE`, and so does every
   later hole in the value: with `x = "javascript:alert(1)"`, `href="${x}"` is
   blocked, and with `x = "script:alert(1)"`, so is `href="java${x}"`. A
   scheme that holes wrote any part of is checked again at the literal `:`
   that completes it, so with `s = "data"`, every hole after `src="${s}:` is
   blocked. The URL attributes are those whose value the HTML standard
   defines as a URL: `action`, `archive`, `background`, `cite`, `classid`,
   `codebase`, `data`, `formaction`, `href`, `icon`, `longdesc`, `manifest`,
   `ping`, `poster`, `profile`, `src`, `srcset`, `usemap`, `xmlns` and
   `xlink:href`. A URL in any other attribute, such as a meta refresh's
   `content`, is not checked.

   A hole that passes, and every later URL hole, is percent-encoded in
   uppercase hex. Before any `?` or `#`, the path case encodes the bytes a
   URL may not hold: controls, space, `"`, `<`, `>`, `\`, `^`, the backtick,
   `{`, `|`, `}` and bytes from 0x80. After one, the query case encodes every
   byte but `A`-`Z`, `a`-`z`, `0`-`9`, `-`, `.`, `_` and `~`. Rule 1 applies
   to what is left, so with `x = "a b&c"`, `href="/files/${x}"` is
   `/files/a%20b&amp;c` and `href="/search?q=${x}"` is `/search?q=a%20b%26c`.
4. **A hole renders as `BLOCKED_HOLE`** where no escaping is safe:
   - in the raw text of `script`, `style`, `iframe`, `noembed`, `noframes`,
     `noscript` or `xmp`, and anywhere after `plaintext`. Even markup inside
     `noscript` is raw text, so `<noscript><iframe src="/t?id=${id}">` blocks
     `id`: build the fallback with `trusted_html` from markup you vouch for;
   - in `title` or `textarea` text where it could finish a close tag, as in
     `<title></${x}`;
   - in an `on*`, `style` or `srcdoc` attribute value;
   - in a comment;
   - in a tag or attribute name, or where one would start, as in
     `<div ${attributes}>`;
   - in a URL value whose literal text begins `javascript:`, in any case and
     after leading spaces and controls;
   - in a URL that loads code: `src` on `script`, `href` on `base`, and `href`
     or `xlink:href` on any `script`, since any https URL there runs another
     site's code. Write that URL in the literal, or vouch for it with
     `trusted_html`.

   A literal `&` before a URL attribute's scheme settles blocks the value's
   holes, and so does a literal tab or line break there: a character
   reference or a tab the URL parser removes could hide `javascript:` from the
   check. Write the start of such a URL plainly, as in `href="/a/${x}"`. A
   hole can still supply a scheme's letters before a literal `:`, as
   `href="${s}:x"` does with `s = "javascript"`, and the literal text after
   the `:` then runs as script. Write the scheme in the literal, or put the
   whole URL in one hole.

Only holes are blocked: an `Html` spliced in those places is markup its author
vouched for. The marker is plain letters, so it is inert wherever it lands,
and visible, so a blocked hole shows up in testing. It cannot be a compile
error, because a fragment's context is known only once fragments are joined.

Build a page left to right, or splice a `List` of rows: `page + row` appends
in place when `page` is not shared, so a loop of them is linear, but
`row + page` copies the page each time, so prepending in a loop is quadratic.

### SQL

Explicitly import `sql` to build queries in which a spliced value is a
parameter and never code:

```blorp
import:
    non_empty_list: NonEmptyList
    sql: DecodeError, Row, Sql, SqlPart, int, optional, sql, text


record Order {
    id: Int,
    customer: String,
    note: Option[String]
}


-- A NULL `note` is None; a NULL anywhere else is a DecodeError naming its column.
pure func decode_order(row: Row) -> Result[Order, DecodeError]:
    id ?= row.int("id")
    customer ?= row.text("customer")
    note ?= row.optional("note", text)
    Ok({ id = id, customer = customer, note = note })


pure func orders_for(customers: NonEmptyList[String], limit: Int) -> Sql:
    sql
        |SELECT id, customer, note
        |FROM orders
        |WHERE customer IN (${customers})
        |LIMIT ${limit}
```

`orders_for(non_empty_list("x' OR '1'='1", []), 20)` is the code `SELECT ... WHERE customer IN
($1) LIMIT $2` with the parameters `Text("x' OR '1'='1")` and `Integer(20)`.
A `Sql` keeps each hole apart from the code, so no value becomes SQL.
`sql"..."` is a template literal
([language README](../../docs/README.md#template-literals)).

| Function | Result |
| --- | --- |
| `sql"..."` | a `Sql`: the literal's text as code, each hole by `SqlPart` |
| `value.to_sql()` | `SqlPart`: an `Int`, `Int32`, `UInt8`, `Float`, `Float32`, `String`, `Bool` or `Bytes` is a parameter; a `Sql` is itself; an `Identifier` is a quoted name; a `NonEmptyList` or `Option` of those types splices as below |
| `trusted_sql(code)` | `code` as SQL, with nothing bound: the caller vouches for it, as for a migration read from a file |
| `identifier(name)` | `Ok(Identifier)`, for a dynamic table or column name, which `statement` writes quoted with `"` doubled; `Err(EmptyName)` or `Err(NameHoldsNul)` |
| `left + right` | the two in order |
| `query.statement(dialect)` | `Ok(Statement)` of the code and the parameters in order for `Postgres` (`$1`) or `Sqlite` (`?`), or `Err(StatementError)` |

A hole of any other type, an optional fragment or an optional identifier
included, is a compile error. So is a plain `List`, because an empty one would
write `IN ()`, which no database accepts. Its message is "`List[Int]` does not
implement SqlPart", and its help suggests `to_string()`: ignore that, and
convert the List with `to_non_empty_list()` as below. `trusted_sql` is the only
way from a String to code, so a search for it finds every place a program
vouches for text.

- **NULL.** `None` binds NULL, and `= NULL` is never true. Write `IS NULL`,
  not `= ${None}`.
- **Lists.** A list hole takes a `NonEmptyList`, so `IN ()` can never be
  written. It splices comma-separated parameters, for `IN (${ids})`. Convert a
  List with `to_non_empty_list()` and handle `None` yourself:

  ```blorp
  match excluded.to_non_empty_list():
      Some(ids): sql"SELECT id FROM orders WHERE id NOT IN (${ids})"
      None: sql"SELECT id FROM orders"
  ```

- **Fragments.** A `Sql` splices with its own parameters, and the parameters
  are numbered when `statement` writes them, so a fragment can be used twice.
- **Holes inside quotes.** `WHERE name = '${name}'` is wrong: the database
  quotes a parameter itself. `statement` scans the code and refuses a hole in
  a single-quoted string, a quoted identifier or a dollar-quoted string
  (`InsideQuotes`), or in a line or block comment (`InsideComment`). Where
  Postgres and SQLite differ it refuses: block comments nest, a line comment
  ends at a line feed only, and dollar quotes are read for both.
- **Holes that join the code beside them.** A digit right after a parameter is
  `DigitAfterHole`: `${a}0` would write `$10`, and SQLite reads `?1` as
  parameter 1. Under `Postgres`, a parameter right after a letter, digit, `_`,
  `$` or non-ASCII byte is `NameBeforeHole`: `x${a}` would write `x$1`, which
  is one name, and `x = $${a}` would write `$$1`, which opens a dollar quote.
  SQLite's `?` is its own token, so `Sqlite` has no such rule. Each
  `StatementError` holds the end of the code before the hole, and its message
  shows that code.
- **What the scanner does not read.** Postgres's `E'...'` strings, whose `\'`
  does not end the string, and SQLite's backtick and `[...]` names. A hole
  after one of those can hide inside a quote from the scanner, and the
  database then counts fewer placeholders than the `Statement` has parameters
  and fails the bind. A driver compares the database's parameter count with
  `statement.parameters.length()` and fails when they differ.
- **Dates, decimals and UUIDs** travel as `Text`, and the database infers
  their type from the query. This is unverified against Postgres.

A driver writes a statement for its database with `statement(dialect)` and
sends `code` with `parameters`:

```blorp
-- send and fail stand for the driver's own.
match query.statement(Postgres):
    Ok(written): send(written.code, written.parameters)
    Err(error): fail("${error}")
```

A driver builds a `Row` from each result row, a record of `Column`s of name
and `SqlValue` in the database's column order: `Null`, `Integer`, `Real`,
`Text`, `Boolean` or `Binary`. A program reads one with `int`, `float`, `text`,
`boolean` and `bytes`, each `Result[_, DecodeError]`, and
`optional(row, name, reader)`, which turns NULL into None. A `DecodeError`
names the column: `MissingColumn`, `DuplicateColumn` (alias one of them, as
`SELECT a.id AS a_id`), `NullColumn` (read it with `optional`) and
`WrongType(name, held, wanted)`, whose message reads `column "id" holds Text,
but int reads Integer`. A duplicated name is an error only when it is read.
A module that imports the readers cannot use `int`, `text` and the rest as
local binding names.

#### Databases

The module writes statements for Postgres and SQLite, and for no other
database. Each database reads placeholders, quoted names, strings and comments
its own way, so a statement is right only for the database it was written for.
MySQL's documentation, for one, says it reads `"status"` as a string by
default, so `WHERE "status" = ?` compares the text `status`, and that a
backslash escapes inside it, which lets a name such as `x\" OR 1=1 -- ` end
the string and run as code. `Dialect` is a closed union for that reason: a
driver for another database adds its variant, and every `match` on `Dialect`
then has to say how that database quotes a name, spells a placeholder and is
scanned.

- A driver takes a `Sql` and calls `statement` itself with its own dialect. It
  never accepts a `Statement` from a program, whose code and parameters could
  disagree.
- The database's parameter limit applies to the whole statement: Postgres
  accepts 65,535 (its protocol counts them in 16 bits), and SQLite 32,766
  unless its build sets another limit. A large `NonEmptyList` can pass them,
  so check `statement.parameters.length()`.
- Decide how a `Bool` binds and reads back: databases differ, and `Boolean` is
  one `SqlValue` for all of them.

### IP addresses

Import `network/ip_address` to read an IPv4 or IPv6 address from text, or to
write one:

```blorp
import:
    network/ip_address: IpAddress, to_ip_address


-- "::ffff:192.0.2.1" and "0:0:0:0:0:ffff:c000:201" read as the same address,
-- which writes as "::ffff:192.0.2.1".
pure func peer_text(text: String) -> String:
    match text.to_ip_address():
        Some(address): "${address}"
        None: "not an IP address: ${text}"
```

`text.to_ip_address()` is `Option[IpAddress]` and reads the whole text, with no
surrounding whitespace, brackets or sign. An `IpAddress` is built only by it or
by a constant (`LOOPBACK_IPV4`, `LOOPBACK_IPV6`, `ANY_IPV4`, `ANY_IPV6`), so
every `IpAddress` is valid.

| Form | Accepted |
| --- | --- |
| IPv4 | four decimal parts of one to three digits, 0 to 255, separated by `.`; a part with a leading zero (`010`) is refused, since some readers take it as octal (RFC 6943, section 3.1.1), but `0` is fine |
| IPv6 | RFC 4291, section 2.2: eight groups of one to four hex digits in either case, leading zeros allowed |
| `::` | stands for one or more zero groups, at most once; `::` alone is the zero address |
| IPv4 tail | the last 32 bits as an IPv4 address (`::ffff:129.144.52.38`), in the last position only |
| refused | a zone (`fe80::1%en0`), a prefix length, a port, brackets, `:::`, a fifth hex digit, and anything else |

`"${address}"` writes dotted decimal for IPv4, and RFC 5952's canonical form for
IPv6: lowercase, no leading zeros in a group, and `::` for the longest run of two
or more zero groups, the first when two runs tie. A lone zero group is written
`0`. An IPv4-mapped address (`::ffff:0:0/96`) is written with an IPv4 tail
(section 5), so `::ffff:c000:201` writes as `::ffff:192.0.2.1`. Writing an
address and reading the text gives back an equal address.

Addresses compare with `==`. An IPv4 address never equals an IPv6 address, even
an IPv4-mapped one. An `IpAddress` is `Hashable`, so it can key a `Dict` or a
`Set`, such as a server's set of peers.

### Media types

Import `media_type` to read a `Content-Type`, write one, or name the type of a
file:

```blorp
import:
    media_type: to_media_type


-- The `boundary` that splits a multipart/form-data upload, or None when the
-- content type is another or does not parse.
pure func upload_boundary(content_type: String) -> Option[String]:
    match content_type.to_media_type():
        Err(_): None
        Ok(media):
            if (media.main_type == "multipart").and(media.subtype == "form-data"):
                media.get_parameter("boundary")
            else:
                None
```

It follows RFC 9110 section 8.3.1 strictly: `type "/" subtype` and then
`;name=value` parameters, each value a token or a quoted string. It refuses
whitespace beside `/` or `=`, whitespace before or after the text, as in `text/plain; `
(a field value has none, section 5.5), octets above 0x7F in a quoted string (obsolete
text), and a parameter name given twice (RFC 6838, section 4.3). An empty
parameter, as in `text/plain;`, is accepted because the grammar allows it.

| Function | Result |
| --- | --- |
| `text.to_media_type()` | `Result[MediaType, MediaTypeError]`: type and subtype lowercased, parameter names lowercased, values unquoted and as written |
| `"${media}"` | `type/subtype`, then each parameter as `;name=value` with no space; a value is quoted unless it is a non-empty token, with `\` before each `"` and `\` |
| `media.get_parameter(name)` | `Option[String]`: the value of the parameter, its name matched without regard to ASCII case |
| `extension.media_type_for_extension()` | `Option[MediaType]`: the type in common use for an extension written without its dot, as `path`'s `extension` returns it, matched without regard to ASCII case |

A `MediaType` is built only by `to_media_type` and `media_type_for_extension`,
and writing one and parsing the text gives back an equal value. `==` compares
values exactly, so `charset=UTF-8` and `charset=utf-8` differ; compare a value
ignoring case where its parameter allows it. Errors count code points, and each
`to_string` carries a hint: `InvalidCharacter(offset)`, `UnexpectedEnd`,
`UnclosedQuote(offset)` and `RepeatedParameter(offset)`.

The extension table holds the types in IANA's media type registry, each with
its registered reference (checked 2026-12-08), and three more: `wav` is
`audio/wav`, `webm` is `video/webm` and `tar` is `application/x-tar`. IANA
registers no type for those formats, but these are the types in common use.
Any other extension gives `None`, `""` and `.html` included. A server then
sends `application/octet-stream` or no `Content-Type` (RFC 9110, section 8.3).
The types carry no parameters; a text type's `charset` is the server's to add.

### TCP

Import `network/tcp` to connect to a TCP port, or to listen on one. A scope lends
the socket to its body and closes it when the body returns, whether the body
succeeds or fails, as `with_reader` lends a file. The scopes need `Network`; the
operations on a lent socket need nothing more.

```blorp
import:
    bytes: to_bytes, to_text
    network/ip_address: LOOPBACK_IPV4
    network/tcp:
        Connection,
        ConnectError,
        Received(Chunk, NothingYet, EndOfInput, Cancelled),
        finish_sending,
        receive,
        send,
        with_connection
    time: seconds


-- Sends `request` to the server on `port` of this machine, and returns the
-- first part of its answer.
func ask(port: Int, request: String) -> Result[String, String]:
    with_connection(
        LOOPBACK_IPV4,
        port,
        seconds(5),
        func(connection: Connection) -> Result[String, String]: exchange(connection, request),
        pure func(error: ConnectError) -> String: "cannot connect: ${error}"
    )


func exchange(connection: Connection, request: String) -> Result[String, String]:
    _ ?= connection.send(request.to_bytes(), seconds(5)).map_err(
        pure func(error) -> String: "cannot send: ${error}"
    )

    connection.finish_sending()

    match connection.receive(seconds(5)):
        Ok(Chunk(data)): data.to_text().to_result("the answer is not UTF-8")
        Ok(NothingYet): Err("no answer within 5 seconds")
        Ok(EndOfInput): Err("the server closed without answering")
        Ok(Cancelled): Err("cancelled before an answer came")
        Err(error): Err("cannot receive: ${error}")
```

A program calls `ask` inside `allow Network:`.

To serve, give `serve_at` a handler. It accepts each connection and runs the
handler on it in a fiber of its own, at most `limit` handlers at once, and closes
the connection when the handler returns. A connection beyond the limit waits in
the listener's queue until a handler ends.

However large `limit` is, every `serve` in the process together runs at most
`connection_ceiling()` handlers at once, and they take turns for places under it,
first come, first served. At the ceiling, each `serve` that waits for a place holds
the one connection it has accepted, and the rest wait in the listener's queue; a
`serve` cancelled while it waits closes that connection unserved. The ceiling is
what the process's limits on descriptors and, on Linux, memory mappings
allow, less 128 connections' worth kept for everything else, and at least 1. It is
taken once, at the first `serve` or the first call to `connection_ceiling()`.

Keep handlers light. The 128 connections' worth covers a handler's own modest
work, such as a file read, and a handler's own outgoing connections come out of
it too: past it, a connect or a fetch fails softly with `OutOfResources`. A
handler that starts fibers of its own, or blocking work other than `tcp`'s, can
still exhaust the process. Memory is the program's to bound: each connection
reserves 8 MiB of address space, which is committed only as it is touched,
and what a handler keeps is its own, as [HTTP servers](#http-servers) shows for
a request.

```blorp
import:
    network/ip_address: LOOPBACK_IPV4
    network/tcp: Connection, Received(Chunk), receive, send, serve_at
    time: seconds


-- Sends back the first bytes each client sends.
func echo(connection: Connection) -> Void:
    match connection.receive(seconds(5)):
        Ok(Chunk(data)):
            sent = connection.send(data, seconds(5))
            void
        _:
            void


func main() -> Int:
    allow Network, Console:
        match serve_at(LOOPBACK_IPV4, 8080, 100, echo):
            Ok(_):
                0
            Err(error):
                print_error("cannot serve: ${error}")
                1
```

`serve_at` returns once its task is cancelled and every handler has returned, so
this program serves until it is stopped. To stop serving, make the call that
opens the listener, here `serve_at`, a branch of a `first:` block, which cancels
it when another branch finishes: `termination`'s `wait_for_termination()`
finishes at SIGTERM or Ctrl-C, as [HTTP servers](#http-servers) shows. The
`serve_at` call needs `Network` and whatever the handler needs, as a call of the
handler would. A failed accept never stops the server: one the system expects,
such as a client that reset before it was accepted, is retried at once, and one
that runs out of descriptors or memory is retried after a pause that starts at
5 ms and doubles to 1 second.

| Function | What it does |
| --- | --- |
| `with_connection(address, port, timeout, body, on_error)` | connects, waiting at most `timeout`, and runs `body` with the `Connection` |
| `with_listener(address, port, body, on_error)` | listens on `port` and runs `body` with the `Listener`; `ANY_IPV4` listens on every IPv4 interface |
| `with_listener_on_any_port(address, body, on_error)` | the same on a free port the system chooses, which `local_port` reads: the shape for a test |
| `serve_at(address, port, limit, handler)` | listens on `port` and serves it with `handler`; an `Err` is a `ListenError` |
| `serve(listener, limit, handler)` | serves a lent `Listener`, as on a port the system chose; a `limit` below 1 is 1 |
| `connection_ceiling()` | the most handlers every `serve` in the process runs at once, which never changes once taken |
| `receive(connection, timeout)` | waits at most `timeout` for bytes, and returns up to 64 KiB of them |
| `send(connection, data, timeout)` | sends every byte of `data` within `timeout`, one deadline for the whole send; a send is never cancelled |
| `finish_sending(connection)` | tells the peer no more bytes will come (a TCP FIN); receiving goes on |
| `discard_input(connection, timeout)` | reads and drops what the peer still sends, until it finishes or `timeout` passes |
| `local_port(listener)`, `peer_address(connection)`, `peer_port(connection)` | the port listened on, and the peer connected to, which never fail |

`receive` says what it found:

- `Chunk(data)`: at least one byte.
- `NothingYet`: nothing arrived within the timeout. The connection is still open.
- `EndOfInput`: the peer finished sending. A message cut off by it is not whole.
- `Cancelled`: the task was cancelled while waiting. Bytes already buffered come
  first, as `Chunk`s, and `Cancelled` is never the peer's end, so a reader of
  messages must not take it, or `EndOfInput`, for the end of one.

Ports are `Int`s. A scope refuses one outside 1 to 65535 with `InvalidPort`,
since 0 means "any port" only to `with_listener_on_any_port`. Each error has an
exact union, as the file modules' do, and its `Stringable` text says what to do:

| Union | Variants |
| --- | --- |
| `ListenError` | `InvalidPort`, `AddressInUse`, `AddressNotAvailable` (not an address of this machine), `PermissionDenied` (EACCES or denied by a permission check), `OutOfResources` (no descriptor), `OtherOs(Int)` |
| `ConnectError` | `InvalidPort`, `Refused`, `Unreachable`, `TimedOut`, `Cancelled` (the task was cancelled while connecting), `PermissionDenied` (denied by a permission check), `OutOfResources` (no descriptor or memory to connect with), `OtherOs(Int)` |
| `ConnectionError` | `Reset` (the peer reset or closed the connection), `TimedOut` (a send did not finish in time), `OutOfResources` (no descriptor or memory to wait with), `OtherOs(Int)` |

`OtherOs` keeps the platform's errno number. Inside a `concurrent:` block, a
connect, receive, send, discard or accept waits on the shared readiness poller
(`kqueue` on macOS, `epoll` on Linux) without holding a helper thread per
connection; if the poller cannot open or grow, the call fails with
`OutOfResources` (or backs off, for `serve`) and the program goes on.

Every socket is close-on-exec, so a program `process` starts does not inherit
it. A listener sets `SO_REUSEADDR`, so a restarted server can listen at once, and
an IPv6 listener `IPV6_V6ONLY`, so `ANY_IPV6` means the same on macOS and Linux:
to serve IPv4 and IPv6, listen twice. A send to a peer that has gone is `Reset`,
never `SIGPIPE`. Connections set `TCP_NODELAY`, so a small send goes out at once.

### Names

Import `network/dns` to turn a name into addresses. `lookup` asks the system's
resolver, so it gives what `/etc/hosts`, mDNS, a VPN's resolver and DNS give every
other program on the machine, in the order the system says to try them (RFC 6724),
each address once. It needs `Network`.

```blorp
import:
    network/dns: lookup
    network/tcp: ConnectError, Connection, with_connection
    time: seconds


-- Connects to the first address of `name`, and runs `body` on the connection.
func connect_to(
    name: String,
    port: Int,
    body: (Connection) -> Result[String, String]
) -> Result[String, String]:
    match lookup(name, seconds(5)):
        Ok(found):
            with_connection(
                found.head,
                port,
                seconds(5),
                body,
                pure func(error: ConnectError) -> String: "${error}"
            )
        Err(error):
            Err("cannot look up ${name}: ${error}")
```

A program calls `connect_to` inside `allow Network:`.

An address's own text, such as `127.0.0.1` or `::1`, is that address, and needs no
lookup. A link-local IPv6 address, which needs an interface to be reached, is left
out, since an `IpAddress` names none. The result is a `NonEmptyList`, and a name
with no usable address is `NotFound`.

A name is letters, digits, `-`, `_` and `.`, at most 253 bytes, and a name
with non-ASCII letters is written in its `xn--` form. Any other text is
`InvalidName`, and the system never sees it. So is a name whose last label is a
number, such as `2130706433`, `0x7f.1` or `127.1`: the system reads each as
127.0.0.1, which a program that refuses `127.0.0.1` by its name would miss. The
WHATWG URL Standard reads such a host as an address too.

The system's own lookup cannot be cancelled, and took 5 s on macOS and 10 s on
glibc when no server answered. So `lookup` runs it on a thread of its own, and
leaves at its `timeout` (`TimedOut`) or when its task is cancelled (`Cancelled`),
whichever comes first, while that thread goes on to the system's answer and then
ends. At most 256 lookups run at once, each abandoned one included until the
system gives up on it; one more is `OutOfResources`, so a name server that does
not answer cannot pile up threads. Inside `simulate` a lookup still asks the real
system, and its timeout counts real time, not the virtual clock, as a socket's wait
does.

| Union | Variants |
| --- | --- |
| `LookupError` | `InvalidName`, `NotFound` (no such name, or no address this machine can use; on macOS also when it is offline), `Unavailable` (the name service did not answer, or failed; a later try may work), `TimedOut`, `Cancelled`, `PermissionDenied` (denied by a permission check), `OutOfResources` (256 lookups are running, or no descriptor, memory or thread is left), `OtherOs(Int)` |

`OtherOs` keeps the platform's errno number.

### HTTP requests

Import `network/http` to turn the bytes a connection has delivered into a request.
It reads in two steps, so a server can act between them: `read_request_head` reads
the request line and header section, and `read_body_part` reads the content one
part at a time.
The module is pure and opens no socket: it also writes the answer, as `Bytes` (see
"Writing a response", below), and has the client's half (see "A client's half",
below).

```blorp
import:
    bytes: Bytes, String methods
    network/http:
        read_request_head,
        read_body_part,
        response_status,
        DEFAULT_LIMITS,
        RequestHead,
        ReadOutcome(Complete, Incomplete, Rejected),
        BodyPart(Content, End)


-- What a server would log for the request that begins at `start` in the bytes it has,
-- or None while it waits for more.
pure func describe(received: Bytes, start: Int, previously_received: Int) -> Option[String]:
    secured = False

    match received.read_request_head(start, previously_received, secured, DEFAULT_LIMITS):
        Complete(head, used): Some("${head.method} ${head.target} (${used} bytes)")
        Incomplete: None
        Rejected(rejection): Some("${rejection.response_status().code}: ${rejection}")


-- What a server would log once the chunks a connection delivers make a head, or a
-- rejection; it passes each call the length at the previous `Incomplete`, which is
-- the request's `start` (here 0) before the first.
pure func describe_arrivals(chunks: List[Bytes]) -> Option[String]:
    var received = "".to_bytes()
    var previously_received = 0
    var result: Option[String] = None

    for chunk in chunks:
        received = received + chunk
        result = describe(received, 0, previously_received)

        if result.is_some():
            break

        previously_received = received.length()

    result


-- The whole content of a request whose bytes after the head, which ended at `start`,
-- have all arrived. The buffer is never sliced: each part is read at an offset. Each is
-- read once, so it is always the part's first call, whose hint is its own start.
pure func content_of(head: RequestHead, received: Bytes, start: Int) -> Option[Bytes]:
    var content = "".to_bytes()
    var offset = start
    var result: Option[Bytes] = None
    var reading = True

    while reading:
        match received.read_body_part(offset, offset, head.framing, content.length(), DEFAULT_LIMITS):
            Complete(Content(part), used):
                content = content + part
                offset = offset + used
            Complete(End(_), _):
                result = Some(content)
                reading = False
            Incomplete:
                reading = False
            Rejected(_):
                reading = False

    result
```

`describe` of `"GET /hello?name=blorp HTTP/1.1\r\nHost: example.com\r\n\r\n".to_bytes()`
with 0 and 0 gives `GET http://example.com/hello?name=blorp (53 bytes)`; without the
`Host` line it gives `400:` and `MissingHost`'s hint.

Each step reads `received` from an offset, `start`, and gives `Complete(value, used)`,
`Incomplete` or `Rejected(fault)`: a `Rejection` from the head step and a `MessageFault`
from the body step. `used` counts from `start`, so the next
step begins at `start + used`: a server keeps one buffer and one offset, and nothing
is sliced or copied but a part's own content. (`Bytes.slice` copies, so slicing the
rest of a buffer per part is quadratic in the body; with a thousand-byte chunks, or
pipelined requests, offsets are the way.) A server calls a step again, with more
bytes, after `Incomplete`. Feeding a message one byte at a time gives `Incomplete`
until the result the whole message gives. The body step reports a fault at the byte
that makes it certain, and each limit at the first byte past it, except in the fields
after a chunked body, whose faults wait as a head's do (below).

The head step reads a head from its start whenever it parses, so it takes a hint,
`previously_received`: the length `received` had at the previous call for this request
that gave `Incomplete`, and `start` on the request's first call. A server resets it to
`start` for each new request, since the bytes after the previous request were never
scanned for this head; a hint below `start` or above `received.length()` is taken as
`start`. With the hint, a head that arrives a byte at a time costs each call only the
last three bytes and the new ones. The whole parse runs when a bare CR or LF arrives,
when the section's CRLF CRLF arrives, or when the head passes its bound (the method,
target and header section limits, and the request line's 12 fixed bytes). So the
head's faults and limits are reported then, not at their first bytes (a request line's
fault is not reported at its CRLF: `GET /\r\n`, an HTTP/0.9 request, is `Incomplete`
and `GET /\r\n\r\n` is `InvalidMessage(InvalidStartLine)`; a server's timeout ends the first), and
waiting stays bounded: 9,000 bytes of target with no CRLF are `Incomplete` until the
bound is passed. The hint decides only when the parse runs, never its result: `start`
is always correct, only slower (a 16 KiB head fed a byte at a time costs about 3 s of
CPU with it and about 0.1 s with the true length), and a wrong hint can only delay the
answer until the section ends or the bound is passed.

The body step takes the same hint, reset to `start` for each part, for the fields that
may follow a chunked body's last chunk. They are parsed, and their faults reported, when
a bare CR or LF arrives, when their section ends, or when it passes
`header_section_bytes`. Pass the true length here too: with `start`, each call scans the
section again from its first byte.

| Function | Result |
| --- | --- |
| `received.read_request_head(start, previously_received, secured, limits)` | `ReadOutcome[RequestHead, Rejection]`: the request line and the header section, read from `start`; `previously_received` is the hint above; `secured` says whether the connection used TLS, which only the server knows, and makes the target URI `https` |
| `received.read_body_part(start, previously_received, framing, content_read, limits)` | `ReadOutcome[BodyPart, MessageFault]`, read from `start`, with the hint above: the next `Content(bytes)`, a whole chunk or a whole `Content-Length` body, or `End(trailer fields)`; `content_read` is the content bytes the earlier parts held; a request with no content gives `End` at once with 0 bytes used |
| `head.is_server_wide()` | `Bool`, a function of the target: `OPTIONS *`, or `OPTIONS` with an absolute-form target whose path is empty, which is the one case where the target's path is empty |
| `head.get_field(name)` | `Option[String]`: the first value of a field, its name matched without regard to ASCII case |
| `head.get_field_values(name)` | `List[String]`: every value, in order |
| `response_status(rejection)` | `Status`: the code to answer, in its `code` field |

A `RequestHead` holds the `Method` as written (methods are case-sensitive: `GET`,
`HEAD`, `POST`, `PUT`, `PATCH`, `DELETE` and `OPTIONS` are constants, and `to_method`
makes any other token but `CONNECT`), the
target URI as a `Url` (the `Host` joined to an origin-form target, as RFC 9112
section 3.3 says), the `Version` (`HTTP/1.x` for x above 1 reads as 1.1), every
field in order with repeats, the body's `Framing` (`NoBody`, `Length(n)` or
`Chunked`), `expects_continue` (an HTTP/1.1 request with `100-continue` and
content, which is neither `NoBody` nor `Length(0)`) and `persistent`. A field name
is lowercased and its value has no surrounding whitespace. A value byte from 0x80
to 0xFF becomes the code point of the same number (ISO-8859-1), so no byte is
lost. `Host` is kept as written, percent-encoded (`a%2Fb` stays so): a server that
decodes it must validate the result again. Each code point is one byte, so to
recover UTF-8 text from a value, as a `Content-Disposition` filename may hold,
write the code points as bytes and decode them:

```blorp
pure func utf8_of(value: String) -> Option[String]:
    value
        .codepoints()
        .map(pure func(code: Int) -> UInt8: code.to_uint8().get_or(0))
        .from_list()
        .to_text()
```

A server answers `expects_continue` with `100 Continue` or a final
status before it reads the body.

The reader is strict, and every strictness is a fault. A fault only a request has is
a `Rejection`; one a request shares with a response is a `MessageFault`, which a
`Rejection` holds as `InvalidMessage(fault)`, so `read_body_part` gives it directly
and a server writes `InvalidMessage(fault).write_rejection(now)`. `response_status`
maps a rejection to a code (every rejection also closes the connection, because the
content may be unread, RFC 9112 section 9.3). The table names the faults by their
own names, `InvalidMessage` ones included:

| Code | Reasons |
| --- | --- |
| 400 | `InvalidStartLine`, `InvalidTarget`, `BareLineEnd`, `WhitespaceBeforeField`, `FoldedLine`, `InvalidFieldName`, `WhitespaceBeforeColon`, `InvalidFieldValue`, `MissingHost`, `RepeatedHost`, `InvalidHost`, `InvalidContentLength`, `RepeatedContentLength`, `ConflictingLengths`, `TransferEncodingInHttp10`, `InvalidTransferEncoding`, `InvalidChunk`, `ChunkLineTooLong` |
| 413 | `BodyTooLarge` |
| 414 | `TargetTooLong` |
| 417 | `UnsupportedExpectation` |
| 431 | `HeaderSectionTooLarge` |
| 501 | `MethodTooLong`, `ConnectNotImplemented`, `UnsupportedTransferCoding` |
| 505 | `UnsupportedVersion` |

The choices that stop request smuggling and response splitting: each line ends
in CRLF (a bare CR or LF is refused, in a value too); a field line that starts
with whitespace, or a space before the colon, is refused; `Transfer-Encoding`
with `Content-Length`, two `Content-Length` fields even with equal values, a
`Content-Length` that is not digits, and any `Transfer-Encoding` that does not
end in `chunked` once and alone are refused, and so is `Transfer-Encoding` in an
HTTP/1.0 request. The `Host` field is validated alone, as the authority of
`scheme://host/`, before it is joined to the target, so a `Host` of
`a.example/admin?` cannot change `/x` into `/admin`. A length, in decimal or in
hexadecimal, is compared with `body_bytes` as its digits are read, so a numeral too
large for `Int` is refused before it can wrap. Two leniencies remain, because
the RFCs say a recipient should or must: one empty line before the request line is
skipped (a second is `InvalidStartLine`, so a peer cannot send empty lines
forever), and empty elements in a list field (`chunked,`, `, close`) are skipped.
Anything else strict RFC 9112 refuses is refused.

`Limits` sets how far the reader goes: `method_bytes` (501), `target_bytes` (414),
`header_section_bytes` (431; it counts the empty line before the request line, and
each trailer section), `header_fields` (431: the fields in one header, trailer or
interim section, 100 by default; 0 allows none), `body_bytes` (413; 0 allows no content) and
`chunk_line_bytes` (400: a chunk's size digits and extensions together, up to the
CR; 1,024 by default). `DEFAULT_LIMITS` allows a request line of 8,000 bytes, a 16
KiB header section of 100 fields and 1 MiB of content; change one limit with
`{ DEFAULT_LIMITS | body_bytes = 10_000_000 }`, and pass the same limits to both
steps. The body step checks a limit as bytes arrive; the head step, and the body step
for a trailer section, when the parse runs (above). A limit below 0 acts as 0. A chunk
size is its value, so leading zeros are any number within `chunk_line_bytes`, as in
`Content-Length`. A bare CR or LF outside the content is `BareLineEnd`, in the chunked
body as in the head. Trailer fields never govern framing, and a server must not merge
`Content-Length`, `Transfer-Encoding` or `Host` from them into the head (RFC 9110,
section 6.5.1); the reader returns them as read.

#### Writing a response

`write_response` turns a `Response` (a `Status`, fields and the body) into a
`WrittenResponse`, the `head` and the `content` of an HTTP/1.1 response to the request
an `Exchange` describes; the content is the response's body as framed. Send the head,
then the content: kept apart, the content is not copied to follow the head. An `Exchange` holds the request's head, whether its
content was read (`body_read`), and whether the server is closing (`closing`). The
server sends the bytes, and closes the connection when `keeps_connection(exchange)`
is False. `now` is the current time, written as the `date` field, or None for a
server without a clock, which must not write one (RFC 9110, section 6.6.1).
`http_server` passes the system's wall clock.

```blorp
import:
    bytes: Bytes, String methods
    network/http:
        read_request_head,
        read_body_part,
        write_response,
        write_rejection,
        to_field,
        DEFAULT_LIMITS,
        GET,
        HEAD,
        OK,
        NOT_FOUND,
        NOT_IMPLEMENTED,
        Exchange,
        Field,
        RequestHead,
        Rejection(InvalidMessage),
        Response,
        ReadOutcome(Complete, Incomplete, Rejected),
        BodyPart(Content, End)


-- The page's fields. A field from a literal is still an Option, so say what to send
-- if it were refused: here, none.
HTML_FIELDS: List[Field] = match to_field("Content-Type", "text/html; charset=utf-8"):
    Some(field): [field]
    None: []


-- A page at /, 404 elsewhere, and 501 for a method other than GET and HEAD, which a
-- general-purpose server must answer (RFC 9110, section 9.1).
pure func respond(head: RequestHead) -> Response:
    if (head.method != GET).and(head.method != HEAD):
        { status = NOT_IMPLEMENTED, fields = [], body = "".to_bytes() }
    else if head.target.path == "/":
        { status = OK, fields = HTML_FIELDS, body = "<p>Hello from Blorp</p>\n".to_bytes() }
    else:
        { status = NOT_FOUND, fields = [], body = "".to_bytes() }


-- Reads the content to its end, then answers; None while more bytes are due.
pure func answer_after_head(received: Bytes, head: RequestHead, start: Int) -> Option[Bytes]:
    var offset = start
    var content_read = 0
    var result: Option[Bytes] = None
    var reading = True

    while reading:
        match received.read_body_part(offset, offset, head.framing, content_read, DEFAULT_LIMITS):
            Complete(Content(part), used):
                offset = offset + used
                content_read = content_read + part.length()
            Complete(End(_), _):
                exchange = { head = head, body_read = True, closing = False }
                written = respond(head).write_response(exchange, None)
                result = Some(written.head + written.content)
                reading = False
            Incomplete:
                reading = False
            Rejected(fault):
                result = Some(InvalidMessage(fault).write_rejection(None))
                reading = False

    result


-- The bytes to send for `received`, or None while more are due.
pure func answer_for(received: Bytes) -> Option[Bytes]:
    match received.read_request_head(0, 0, False, DEFAULT_LIMITS):
        Incomplete: None
        Rejected(rejection): Some(rejection.write_rejection(None))
        Complete(head, used): answer_after_head(received, head, used)
```

For `GET / HTTP/1.1\r\nHost: example.com\r\n\r\n`, `answer_for` gives

```text
HTTP/1.1 200 OK\r\ncontent-type: text/html; charset=utf-8\r\ncontent-length: 24\r\n\r\n<p>Hello from Blorp</p>\n
```

`HEAD /` gives the same head and no content; `GET /missing` gives
`HTTP/1.1 404 Not Found\r\ncontent-length: 0\r\n\r\n`; `POST /` gives `501` the same
way; and a request without `Host` gives
`HTTP/1.1 400 Bad Request\r\ncontent-length: 0\r\nconnection: close\r\n\r\n`.

| Function | Result |
| --- | --- |
| `response.write_response(exchange, now)` | `WrittenResponse`: a final response's `head` (status line, `date` when `now` is `Some`, the response's fields, the framing fields and an empty line) and its `content`, which is empty for `HEAD`, 204, 205 and 304 |
| `rejection.write_rejection(now)` | `Bytes`: the rejection's `response_status`, no content, `content-length: 0` and `connection: close`, for any method; the server closes after sending it, and logs `"${rejection}"` |
| `CONTINUE_RESPONSE` | `Bytes`: `HTTP/1.1 100 Continue` and an empty line, for a request whose `expects_continue` is True, before its content is read |
| `exchange.keeps_connection()` | `Bool`: the request allows it, its content was read or it had none, and the server is not `closing` |
| `to_field(name, value)` | `Option[Field]`: a field to send, its name lowercased; None for a name that is not a token, a value with a control character, a non-ASCII character or leading or trailing space or tab, and the names the writer owns |
| `to_status(code)` | `Option[Status]`: any code from 200 to 599 |
| `to_http_date(moment)` | `String`: IMF-fixdate such as `Sun, 06 Nov 1994 08:49:37 GMT`, for `last-modified` and similar fields |

The writer decides what the protocol makes easy to get wrong, so a handler cannot:

- **A `Status` is a final status, 200 to 599.** The constants are the registered
  codes' phrases in upper snake case (`OK`, `NOT_FOUND`, `URI_TOO_LONG`, ...), 44 of
  them, and `to_status` builds any other code (`451` is written with an empty phrase,
  and its space). Import only the constants a program uses, since names such as
  `FOUND` and `GONE` are short. The one interim response is `CONTINUE_RESPONSE`'s. 305,
  306, 418 and 426 have no constant (426 needs `upgrade`, which the writer owns).
  Some statuses need a field the writer cannot check: `405` needs `allow`, `401`
  `www-authenticate`, `407` `proxy-authenticate` and `206` `content-range`.
- **Framing:** `204` and `304` carry no `content-length` and no content; `205`
  carries `content-length: 0` and no content; a response to `HEAD` carries the
  length of the body and none of it, so pass the body a `GET` would send, for both
  methods; any other carries its body's length and the body.
- **The connection:** `connection: close` when `keeps_connection` is False, which
  includes a response written before the request's content was read, and a `closing`
  server (one that does not keep connections, is shutting down, or answers `408`);
  `connection: keep-alive` to an HTTP/1.0 request that keeps the connection; none
  for HTTP/1.1.
- **Fields:** the writer owns `content-length`, `transfer-encoding`, `connection`,
  `upgrade` and `date`: `to_field` refuses them, and a `Response` that holds one, as
  one copied from a request's head, has it dropped. Other hop-by-hop fields of a
  request, such as `te` and `keep-alive`, are written as given, so don't copy a
  request's fields wholesale. Field names go out lowercase, as `curl -i` shows
  them. A value goes out a byte per code point, so a request's `obs-text` byte is
  written back as itself.
- **The version** is always `HTTP/1.1`, also to an HTTP/1.0 request.

Not here: chunked or streamed responses written, trailers, interim
responses but `100` written, HTTP/2, `CONNECT`, reading an HTTP date, cookies, compression
and content negotiation.

#### A client's half

A client writes a request and reads the head of the reply; both are pure, over
`Bytes`. The caller owns the socket.

```blorp
import:
    bytes: Bytes, String methods
    network/http:
        write_request,
        read_response_head,
        to_fields,
        find_field,
        is_success,
        GET,
        DEFAULT_LIMITS,
        ReadOutcome(Complete, Incomplete, Rejected)
    url: to_url


-- The bytes of `GET /status` with one field, or None when the URL, the field or the
-- scheme is bad.
pure func request_for(text: String) -> Option[Bytes]:
    match (text.to_url(), to_fields([("accept", "text/plain")])):
        (Ok(url), Some(fields)): write_request(GET, url, fields, "".to_bytes())
        _: None


-- Whether a reply's head says the server did what was asked, and its media type.
pure func describe_reply(received: Bytes) -> Option[String]:
    match received.read_response_head(0, 0, GET, DEFAULT_LIMITS):
        Complete(head, _):
            kind = head.fields.find_field("Content-Type").get_or("no type")
            Some("${head.status} success=${head.status.is_success()} ${kind}")
        Incomplete:
            None
        Rejected(fault):
            Some("refused: ${fault}")
```

| Function | Result |
| --- | --- |
| `write_request(method, url, fields, body)` | `Option[Bytes]`, None unless the URL is `http` or `https`, with a host and no user info: an HTTP/1.1 request that closes its connection after the reply: the request line in origin-form (an empty path is `/`; the fragment and user info are not written), `host` from the URL (its port left out when it is the scheme's default), `user-agent: blorp` unless a field gives one, the fields in order, `content-length` when there is content or the method is `POST`, `PUT` or `PATCH`, `connection: close`, and the content |
| `received.read_response_head(start, previously_received, method, limits)` | `ReadOutcome[ResponseHead, ResponseFault]`: the final response's head, read from `start`, after any interim (1xx) responses; `method` is the request's, since a response to `HEAD` has no content; `previously_received` is the hint of `read_request_head` |
| `to_fields(pairs)` | `Option[List[Field]]`: the fields these (name, value) pairs make, in order, or None when `to_field` refuses one of them; it does not say which |
| `fields.find_field(name)` | `Option[String]`: the first value of a field, its name matched without regard to ASCII case; `head.get_field(name)` is the same on a `RequestHead` |
| `status.is_success()` | `Bool`: a 2xx status. A 404 is a reply, so a client checks this before it trusts the content |
| `to_method(text)` | `Option[Method]`: any token but `CONNECT`, case kept; `GET`, `HEAD`, `POST`, `PUT`, `PATCH`, `DELETE` and `OPTIONS` are constants |

A `Status` prints as its status line without the version, `404 Not Found`, and as the
bare code when it has no registered phrase. A `ResponseHead` holds the `status`, the
`fields` in order with repeats, and the content's `ResponseFraming`: `Framed(framing)`,
which `read_body_part` reads as for a request, or `UntilClose`, when the reply has
neither a length nor `chunked`, so its content is every byte until the server closes
the connection (the caller limits it). The content starts at `start + used`.

The reader skips interim responses (`100`, `103` and the like), which count together
against one `header_section_bytes`, so a server cannot send them for ever. A `101` is
`UnexpectedUpgrade`, since this library never asks for an upgrade. A reply to `HEAD`,
a `204` and a `304` have no content, whatever their length fields say. A reply with
`Content-Length` and `Transfer-Encoding`, or repeated `Content-Length` fields, is
refused as a request is. Two leniencies, as RFC 9112 requires of a client: a status
line may leave out the space before an empty reason (`HTTP/1.1 200`), and a folded
line (section 5.2) is read as one field, its folds as single spaces; a request
refuses a fold (`FoldedLine`). A reply that is not HTTP/1.x, such as an HTTP/2 one,
is `InvalidMessage(InvalidStartLine)`, whose text says the first line is not a start
line, and not that a request line is bad.

Nothing a caller passes to `write_request` can add a line to the request. A `Method`
is a token, so it holds no space or line end; a `Url` holds no space, control
character or non-ASCII byte, and `%0D%0A` stays text; a `Field` has a token name and a
value with no CR or LF. `Method`, `Url` and `Field` are `private_create` types that
only their module's functions build, so no program can write one with a line end in
it. The writer owns `host`, `content-length`, `connection` and the framing fields, and
drops a caller's own.

### HTTP servers

Import `network/http_server` to serve HTTP/1.1 on a connection. `http_handler`
turns your `answer` function into the `(Connection) -> Void` that a serving
function runs on each connection; it reads each request whole with `network/http`,
calls `answer` once per request, writes the response, and keeps the connection
open for the next request when HTTP allows, including a pipelined one.

**Clients you do not trust.** The settings bound what one client can hold. A
connection keeps its place for at most `request_timeout` until a request is whole,
its first request included; `idle_timeout` between requests; and `send_timeout` for
a response it does not read; then half a second while the server closes. A client
that keeps sending valid requests keeps its place, and nothing limits the connections
from one address. So choose `limit` from memory (below), lower `idle_timeout` to what
your clients need, and when clients may be hostile, put the server behind a reverse
proxy that buffers whole requests and caps the connections from each address.

```blorp
import:
    bytes: String methods
    first: First(Finished)
    network/http: OK, Response
    network/http_server: DEFAULT_SERVER_SETTINGS, Request, http_handler
    network/ip_address: LOOPBACK_IPV4
    network/tcp: ListenError, serve_at
    termination: wait_for_termination


func answer(request: Request) -> Response:
    { status = OK, fields = [], body = "hello\n".to_bytes() }


func main() -> Int:
    allow Network, Clock, Process:
        public = http_handler(DEFAULT_SERVER_SETTINGS, answer)

        outcome: First[Result[Void, ListenError]] = first:
            Ok(wait_for_termination())
            serve_at(LOOPBACK_IPV4, 8080, 64, public)

        match outcome:
            Finished(Err(_)): 1
            _: 0
```

This serves until SIGTERM, as a supervisor sends, or Ctrl-C: either stops the
serve, which drains as **Stopping** below says, and the program returns 0. A
second signal ends it at once.

- **A `Request`** holds the `head` (method, target, fields, framing), the whole
  `body` and the `peer`'s address. The handler answers with the whole `Response`:
  there are no streamed bodies yet.
- **Settings** are a record, changed by record update:
  `{ DEFAULT_SERVER_SETTINGS | idle_timeout = seconds(5) }`. `idle_timeout` is how long
  a kept connection waits for its next request's first byte, `request_timeout` how
  long a request may take to arrive (one deadline for its head and body together; for
  a connection's first request it starts at the accept, so a client that sends nothing
  holds its place for `request_timeout`, not `idle_timeout`),
  `send_timeout` how long one response's send may take, `limits` how large a request
  may be, and `on_rejection` is called with each refused request, after its answer.
- **Memory:** a connection that holds a whole request can use up to about 64 KB of
  its own, three times `limits.header_section_bytes` for its head, twice
  `limits.body_bytes` while its body arrives, and 192 KiB of pipelined requests not
  yet read: about 2.4 MB with `DEFAULT_LIMITS`, so about 2.4 GB at a `limit` of 1,000.
  The response `answer` makes comes on top. Choose `limit` from the memory the server
  can spare: `connection_ceiling()` bounds descriptors and mappings, not memory.
- **A refused request** gets the status its `Rejection` names, such as 413 for a
  body over `limits.body_bytes`, with `connection: close`. A request that times out
  or is cut off mid-way is closed with no answer.
- **`Expect: 100-continue`:** the handler sends `100 Continue` before it reads the
  body, unless the declared length is over `limits.body_bytes`, which is answered 413
  at once.
- **Closing** finishes sending, then reads what the client still sends for half a
  second, so that the server's reset does not destroy the last response.
- **Stopping:** make the call that opens the listener, such as `serve_at`, a
  branch of a `first:` block, with `wait_for_termination()` as the other, as
  above. Once another branch finishes, a connection that
  has read a whole request still gets its answer, with `connection: close`, and
  one waiting for a request, or partway through one, is closed with no answer.
  The branch returns once every handler has.
- **Every final response carries a `date`,** refusals included: the system's wall
  clock as the response is written. `100 Continue` has none.
- **`answer` may be impure,** and runs across `BLORP_THREADS` carrier threads
  (one per online processor by default). A long computation ties up one carrier
  until it waits — stalling other connections only at `BLORP_THREADS=1` or when
  every carrier is busy — so data-parallel pure work still belongs in `parallel`
  or a pure task. The handler reads the clock, so the program allows `Clock` as
  well as `Network`.
- **No state is shared between requests:** each call of `answer` sees only its own
  request, until channels arrive.

### HTTP clients

Import `network/http_client` to fetch over HTTP/1.1, as `http` below. `get(url)`
sends a `GET` and follows up to 10 redirects; `send(request)` makes one exchange
and never follows; `send_following(request, limit)` follows up to `limit`. All three
return `Result[HttpResponse, HttpError]`. **A 404 is an `Ok`:** `Err` means there
is no response, so check `response.status.is_success()` before you use the body.

```blorp
-- Checks many pages at once: `blorp run links.brp URL URL ...`
import:
    console/output: print
    list: List methods
    network/http_client as http
    url: to_url


func status_line(text: String) -> String:
    match text.to_url():
        Err(error):
            "${text}: ${error}"
        Ok(url):
            match http.get(url):
                Ok(response): "${text}: ${response.status}"
                Err(error): "${text}: ${error}"


func main(arguments: List[String]) -> Int:
    allow Clock, Console, Network:
        lines = arguments
            .drop(1)
            .concurrently(8)
            .map(status_line)

        for line in lines:
            print(line)

    0
```

Anything else is a record update of `http_request(method, url)`, which has no
fields and no body, a 30-second `timeout` and a 16 MiB `max_body_bytes`:

```blorp
import:
    bytes: String methods
    network/http: Field, POST
    network/http_client as http: HttpError, HttpResponse, http_request
    time: seconds
    url: Url


func send_order(url: Url, fields: List[Field]) -> Result[HttpResponse, HttpError]:
    request = { http_request(POST, url) |
        fields = fields,
        body = "{\"size\": \"large\"}".to_bytes(),
        timeout = seconds(5)
    }

    http.send(request)
```

Make `fields` once with `to_fields([("content-type", "application/json")])`, which is
`None` when a name or value cannot be written, and read one from a response with
`response.fields.find_field("Content-Type")`, which ignores case. Import them, and
`response.status.is_success()`'s `is_success`, from `network/http`:
`network/http: find_field, is_success, to_fields`.

- **One deadline.** `timeout` covers the name's lookup, connecting, sending and
  receiving, and, for `send_following`, every redirect together.
- **One exchange per connection:** the request says `connection: close`. A
  `user-agent: blorp` is added unless the request has one.
- **Addresses.** A name with several addresses is tried in the system's order,
  and only a failure to connect moves to the next. Once connected, the server may
  have acted on the request, so it is never sent twice: `TimedOut` and `Closed` do
  not say whether it did, and a program whose request must not repeat checks before it
  tries again.
- **Redirects** are 301, 302, 303, 307 and 308 with a `location`. 303 becomes a
  `GET`, and so does a `POST` answered 301 or 302; 307 and 308 keep the method and
  the body, to another origin too: a body can hold a password, so send one only
  where every redirect may see it. To another scheme, host or port, only `accept`, `accept-encoding`,
  `accept-language`, `content-type` and `user-agent` travel, so a new field, such as
  a vendor's `x-api-key`, is dropped by default. A redirect from `https` to `http`
  is not followed, nor is one to a URL with user info, which is `InvalidUrl`. Past
  the limit, the last redirect is returned as it came.
- **Bodies** are read whole: by length, chunked, or until the server closes. More
  than `max_body_bytes` is `ResponseTooLarge`; a hostile server cannot make the client
  hold more. The client never asks for compression.
- **Headers** may take 64 KiB, with the status line and any interim responses, and the
  fields after a chunked body 16 KiB, with at most 100 fields in a section. More is
  `ResponseHeadersTooLarge`. These limits cannot be changed.
- **`https` is TLS 1.3, written in Blorp. No one outside the project has audited it.**
  Until someone has, do not use it for passwords, payments or anything else whose
  exposure would cost you. Plain `http` does not use it.
- **On macOS the system judges the server's certificate. On Linux Blorp does,** by the
  list of root certificate authorities that the machine keeps. Without one, an `https`
  URL, or a redirect to one, is `NoRoots` before any lookup. Images for containers often
  leave it out, so install it:

  ```sh
  apt-get install ca-certificates         # Debian, Ubuntu
  apk add ca-certificates                 # Alpine
  dnf install ca-certificates             # Fedora, RHEL
  zypper install ca-certificates-mozilla  # openSUSE
  ```

  The list is the first of these files that can be read, and `SSL_CERT_FILE` is not:

  ```text
  /etc/ssl/certs/ca-certificates.crt
  /etc/pki/tls/certs/ca-bundle.crt
  /etc/ssl/ca-bundle.pem
  /etc/pki/tls/cacert.pem
  /etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem
  /etc/ssl/cert.pem
  ```
- **A revoked certificate may be accepted** until it expires, and whoever stole its key
  can pose as that server until then. Linux never checks, as Go and curl do not, and
  macOS refuses only those that it has heard of.
- **Linking.** On macOS a program that imports this module needs
  `-framework Security -framework CoreFoundation`, even if it only fetches plain
  `http`. `blorp run` passes them.
- **What `https` speaks.** TLS 1.3 only, with ChaCha20-Poly1305 or AES-128-GCM, and
  X25519 or P-256 key exchange, to a server that signs with ECDSA (P-256 or P-384) or
  RSA-PSS. The client offers ChaCha20 and X25519 first; a server that wants P-256 asks for
  it, which costs a round trip. A server that has none of these is `HandshakeFailed`, and
  so is a port that speaks plain `http`, or a server that cannot prove that it holds its
  certificate's key. A session is not resumed, and the client has no certificate of its
  own to show.
- **A certificate that does not pass is `CertificateRefused`,** with its fault, and that
  server has been sent no request. After a redirect, the servers before it had theirs, so
  a `POST` may have been acted on. `Expired` can also mean that this machine's clock is
  wrong, and `Untrusted` that the server leaves out an intermediate certificate, which a
  browser fetches and Blorp does not. No setting skips the check.
- **A local server with a certificate of your own** needs the machine to trust it. On
  macOS the first command makes one that is accepted: it must name the host, be for a
  server, and last at most 825 days. The second has your account trust it, in your other
  programs too:

  ```sh
  openssl req -x509 -newkey rsa:2048 -nodes -days 365 -keyout local.key -out local.pem \
      -subj /CN=localhost -addext subjectAltName=DNS:localhost -addext extendedKeyUsage=serverAuth
  security add-trusted-cert -p ssl -s localhost -k ~/Library/Keychains/login.keychain-db local.pem
  ```

  `-s` limits the trust to that one host, which must be the URL's and a name in the
  certificate. Keep `-s`: a certificate like this one can often sign others, and without
  `-s` whoever holds its key could pose as any site to those programs.
  `security remove-trusted-cert local.pem` ends the trust.

  On Debian or Ubuntu, with `ca-certificates` installed:

  ```sh
  openssl req -x509 -newkey rsa:2048 -nodes -days 365 -keyout local.key -out local.pem \
      -subj /CN=localhost -addext subjectAltName=DNS:localhost \
      -addext extendedKeyUsage=serverAuth -addext basicConstraints=critical,CA:FALSE
  sudo cp local.pem /usr/local/share/ca-certificates/local.crt
  sudo update-ca-certificates
  ```

  Every program on the machine then trusts it, but with `CA:FALSE` only for its own
  names: without that, whoever holds `local.key` could pose as any site. To end the
  trust, run `sudo rm /usr/local/share/ca-certificates/local.crt` and
  `sudo update-ca-certificates --fresh`.
- **Waiting.** A cancelled task's lookup, connect, certificate check and receive end with
  `Cancelled`: at once when nothing is arriving, and by the timeout at the latest
  while bytes keep coming, since bytes already buffered are read first. A send does not, since `tcp.send` cannot be cancelled, so a stalled
  upload holds its task until the timeout. The request is written whole before the
  response is read, so a server that answers at length without reading can stall
  both until the timeout. On Linux the certificate check is Blorp's own work, not a
  wait: it takes 1 to 10 ms at `-O2`, and up to a quarter of a second under `blorp run`,
  occupying one carrier thread while it runs (stalling other tasks only at
  `BLORP_THREADS=1` or when all carriers are busy).
- **Permissions.** A fetch needs `Network(network/http_client.send)` (or coarse
  `Network`) and `Clock`: `send` is a checkable `Network` gateway that `get` and
  `send_following` inherit on every request and redirect, and a permission denial
  returns `HttpError.PermissionDenied`. A program's tests need
  neither: `mock http.send = answered:` replaces the exchange, and `get` and
  `send_following` go through it. A mock sees the URL's host, not the address it
  resolves to, so it cannot stop a name that points at a private address.

### WAV

Explicitly import `wav` for pure RIFF/WAVE decoding and encoding (not in the
prelude, zero OS dependency):

```blorp
import:
    wav: WavAudio, WavError, decode, duration, encode_float32, encode_pcm16, frame_count, wav_audio
```

`WavAudio` holds `sample_rate: Int`, `channels: Int`, and interleaved
`samples: List[Float32]` normalized to `[-1.0, 1.0]` (`frame * channels + channel`).
It is a `private_create record`: other modules read its fields and compare it with `==`, but
build one only with `wav_audio` or `decode`, so every value has 1 to 65535 channels, a sample
rate of 1 to 4294967295 Hz and a whole number of frames.

| Function | Contract |
| --- | --- |
| `wav_audio(sample_rate: Int, channels: Int, samples: List[Float32]) -> Result[WavAudio, WavError]` | Builds audio, or returns `InvalidChannelCount` (not 1 to 65535), `InvalidSampleRate` (not 1 to 4294967295) or `MisalignedData` (a partial frame) |
| `decode(data: Bytes) -> Result[WavAudio, WavError]` | Decodes RIFF/WAVE PCM (8/16/24/32-bit), IEEE float32, and `WAVE_FORMAT_EXTENSIBLE` (`0xFFFE`) PCM/float streams; skips unknown chunks respecting RIFF word-alignment padding and stops after the first `data` chunk |
| `encode_pcm16(audio: WavAudio) -> Result[Bytes, WavError]` | Writes a canonical 44-byte header + 16-bit signed PCM payload; `NaN` becomes `0`, non-NaN values (including `±inf`) clamp to `[-1.0, 1.0]`, scale by 32768 as `decode` does and clamp to `-32768..32767`, so a decoded PCM16 file encodes back to the same samples |
| `encode_float32(audio: WavAudio) -> Result[Bytes, WavError]` | Writes a canonical 44-byte header + 32-bit IEEE float payload preserving every sample's exact `Float32` bit pattern |
| `frame_count(audio: WavAudio) -> Int` | Complete multi-channel frames |
| `duration(audio: WavAudio) -> Duration` | Playback duration, saturating at `INT_MAX` nanoseconds |

Decoding bounds every chunk strictly by `min(data.length(), 8 + riff_size)`
using overflow-safe subtraction, rejects duplicate `fmt ` chunks before `data`,
and for `WAVE_FORMAT_EXTENSIBLE` requires `chunk_size >= 40`, `cbSize >= 22`,
`valid_bits_per_sample <= bits_per_sample` (with `0` meaning full container
width), and the standard PCM or IEEE float `SubFormat` GUID (striding and
normalizing by the container `bits_per_sample`). Encoding validates every width-dependent RIFF
header bound by division before multiplying so wrapping `Int` arithmetic cannot
bypass 16-bit `block_align` (`<= 65535`) or 32-bit `byte_rate` / container
size (`<= 4294967295`) limits.

`WavError` is a fixed union implementing `Stringable` with actionable bounds
messages: `TruncatedHeader`, `NotRiffWave`, `MissingFmtChunk`,
`DuplicateFmtChunk`, `MissingDataChunk`, `TruncatedData`,
`UnsupportedFormat(Int)`, `UnsupportedBitDepth(Int)`, `InvalidSampleRate(Int)`,
`InvalidChannelCount(Int)`, `MisalignedData`, and `TooLarge`.

### The file modules

The filesystem library is one module per operation under `files/`; import each
explicitly. Every operation takes a `Path` and returns a union that holds only
the failures that operation can cause (races count: another process can swap a
directory in during the call). A union is the error: there is no separate kind
type, no error record and no helper over errors. `OtherOs(Int)` keeps the
platform's errno, which differs between macOS and Linux, and every decoder
turns a code its union does not name into `OtherOs` of the code negated, so a
disagreement between the runtime and the library is visible and never a crash.
The native codes are named in `src/common/codegen/runtime/fs.brp`. The language
README's [I/O overview](../../docs/README.md#effects-and-io) shows where the library
fits beside `print` and the other effects, and
[FILESYSTEM_DECISIONS.md](../../docs/FILESYSTEM_DECISIONS.md) records why it is shaped
this way. The text of a variant is fixed (`"no such file"`, `"permission
denied"`), never `strerror` text.

| Module (`files/…`) | Operations | Error | Variants |
| --- | --- | --- | --- |
| `read` | `Reader`, `read_text`, `read_bytes`, `fold_lines`, `with_reader`, `read_chunk` | `ReadError` | `NotFound` `PermissionDenied` `NotADirectory` `IsADirectory` `FileTooLarge` `InvalidUtf8` `OtherOs` |
| `write` | `Writer`, `write_text`, `write_bytes`, `with_atomic_writer`, `write_all` | `WriteError` | `NotFound` `PermissionDenied` `AlreadyExists` `NotADirectory` `IsADirectory` `DirectoryNotEmpty` `NotARegularFile` `ReadOnlyFilesystem` `NoSpace` `FileTooLarge` `OtherOs` |
| `entry` | `entry_kind`, `Entry`, `EntryKind` | `EntryError` | `PermissionDenied` `OtherOs` |
| `list` | `list_directory` | `ListError` | `NotFound` `PermissionDenied` `NotADirectory` `InvalidUtf8` `OtherOs` |
| `create_directory` | `create_directory`, `create_directories` | `CreateDirectoryError` | `NotFound` `PermissionDenied` `AlreadyExists` `NotADirectory` `ReadOnlyFilesystem` `NoSpace` `OtherOs` |
| `remove_file` | `remove_file` | `RemoveFileError` | `NotFound` `PermissionDenied` `NotADirectory` `IsADirectory` `ReadOnlyFilesystem` `OtherOs` |
| `remove_directory` | `remove_directory` | `RemoveDirectoryError` | `NotFound` `PermissionDenied` `NotADirectory` `DirectoryNotEmpty` `ReadOnlyFilesystem` `OtherOs` |
| `remove_tree` | `remove_directory_tree` | `RemoveTreeError` | `NotFound` `PermissionDenied` `NotADirectory` `IsADirectory` `DirectoryNotEmpty` `ReadOnlyFilesystem` `CrossesDevices` `ChangedDuringRemoval` `OtherOs` |
| `rename` | `rename` | `RenameError` | `NotFound` `PermissionDenied` `NotADirectory` `IsADirectory` `DirectoryNotEmpty` `ReadOnlyFilesystem` `NoSpace` `CrossesDevices` `OtherOs` |
| `temporary_directory` | `with_temporary_directory` | `TemporaryDirectoryError` | `NotFound` `PermissionDenied` `NotADirectory` `IsADirectory` `DirectoryNotEmpty` `ReadOnlyFilesystem` `NoSpace` `CrossesDevices` `ChangedDuringRemoval` `InvalidPrefix` `OtherOs` |

`Union.Variant` names a variant through its union, so two unions that both have
a `NotFound` can be imported together:

```blorp
import:
    files/read: ReadError, read_text
    path: Path

-- A missing file is no failure here; any other result stays.
func settings(path: Path) -> Result[String, ReadError]:
    result = path.read_text()
    match result:
        Err(ReadError.NotFound): Ok("")
        _: result
```

A caller that mixes operations writes its own error union and wraps with a
`match` or a lambda (a constructor is not a function value).

- `read_text(path) -> Result[String, ReadError]` reads to end of file, so a
  file that changes size is read as it is, and validates UTF-8. A directory is
  `IsADirectory`; interrupted `open` and `read` calls are retried. A FIFO
  blocks until its writer closes. There is no size limit: reading `/dev/zero`
  exhausts memory and the allocation aborts, an infrastructure exception.
- `read_bytes(path) -> Result[Bytes, ReadError]` reads the file as `read_text`
  does, with the same open and read rules, errors and limits, and never fails
  on content, so `InvalidUtf8` is not an outcome. The bytes are returned as
  they are, NUL included.
- `write_text(path, text) -> Result[Void, WriteError]` replaces the file
  atomically: the text goes into a new file beside the target, named
  `.blorp-tmp-<pid>-<counter>`, which is flushed and then renamed over the
  target, so readers see the old contents or the new, never a mix, even after
  a crash. The flush orders the contents before the rename (`fsync` on Linux,
  `F_BARRIERFSYNC` on macOS, falling back to `fsync` where the file system
  lacks it); it does not force them to stable storage, and a failed flush is
  never retried. An `Err` before the rename leaves the target unchanged and
  removes the new file; an `Err` after it, which only the directory flush can
  give, means the target holds the old contents or the new. A symlink is
  written through: its final target is replaced in that target's own
  directory and the link stays a link. A dangling link is `NotFound` and
  creates nothing; a loop is `OtherOs`. A replaced file keeps its mode and,
  where permitted, its owner and group, or its group alone; a new file gets
  0666 narrowed by the umask. A read-only file is `PermissionDenied`, though
  `rename` alone would replace it. A path ending in `/` names a directory,
  which is never written: it is `IsADirectory` when it names one or a link to
  one, `NotADirectory` when it names anything else, and `NotFound` when
  nothing is there; any other failure to look it up is reported as for any
  path. Limits:
  - a hard link to the old file keeps the old contents;
  - extended attributes and ACLs are not copied;
  - a link re-pointed between resolving it and the rename is not detected;
  - a writable file in a directory this process cannot write is
    `PermissionDenied`, because the new file is created in that directory;
  - a crash can leave a hidden `.blorp-tmp-*` file beside the target;
  - a busy executable (ETXTBSY) or a bind-mounted target (EBUSY) is
    `OtherOs`;
  - a directory without read permission gives an `Err` after a rename that
    succeeded, because the directory flush opens it for reading;
  - writing past `RLIMIT_FSIZE` raises SIGXFSZ, which ends the process unless
    the program ignores that signal; a library does not change signal
    dispositions.
- `write_bytes(path, data: Bytes) -> Result[Void, WriteError]` writes the bytes
  exactly, NUL and 0xFF included, and replaces the file as `write_text` does:
  the same atomicity, modes, limits and errors.
- `entry_kind(path) -> Result[Option[EntryKind], EntryError]` uses `lstat`, so
  a link is never followed. A missing path, or a file used as a directory, is
  `Ok(None)`; there is no `exists` that returns a Bool. `EntryKind` is `File`,
  `Directory`, `Symlink` or `Other`.
- `list_directory(path) -> Result[List[Entry], ListError]` lists a directory,
  sorted by name bytes, with `.` and `..` omitted. An `Entry` is a `name`, a
  String, and its own `EntryKind`, so a link in the listing is `Symlink`; a
  link given as the path is followed. A name that is not UTF-8 makes the whole
  listing `InvalidUtf8`, and an entry removed while the directory is read is
  left out.
- `create_directory(path)` makes one directory whose parent exists. An existing
  path of any kind is `AlreadyExists` and a missing parent `NotFound`;
  `missing/` creates `missing`, while `file/` for an existing file is
  `NotADirectory` on macOS and `AlreadyExists` on Linux.
  `create_directories(path)` makes each missing component. It succeeds on an
  existing directory, a link to one, or `/`, and when another process creates
  a component first. It fails with `NotADirectory` for a file in the middle
  and `AlreadyExists` for a file or dangling link at the end.
- `remove_file(path)` removes a file or link, never what a link names; a
  directory is `IsADirectory` on both platforms. `remove_directory(path)`
  removes an empty directory; one with entries is `DirectoryNotEmpty`.
  `rename(source, destination)` replaces a file, or an empty directory, at the
  destination. A file renamed onto a directory is `IsADirectory` (`EISDIR`), a
  destination directory with entries is `DirectoryNotEmpty`, and a different
  device is `CrossesDevices`. The error does not say which path is at fault:
  the caller has both.
- `remove_directory_tree(path)` removes a directory and everything in it,
  never through a link and never past the device it starts on. Only a real
  directory is a root: a file or a link, even to a directory, is
  `NotADirectory`, after trailing slashes are stripped. A final `.` or `..` is
  `OtherOs` before any system call, and a missing path is `NotFound`. A mount
  point inside the tree, a root that is a mount point and `/` are
  `CrossesDevices`; a bind mount of the same file system is entered and
  emptied, as by `rm -rf`. `ChangedDuringRemoval` means another process moved
  a directory during the walk. The first failure stops the walk and what was
  removed stays removed. An empty root that cannot be searched (mode 0400) is
  `PermissionDenied`, and so is a child that cannot be opened (mode 000)
  unless it is empty.
- `with_temporary_directory(parent, prefix, body, on_error)` makes a fresh
  directory (mode 0700) directly in `parent`, runs `body(directory)` with its
  `Path` and removes the directory and its contents before returning. `body`
  is `scoped`, so it may capture a lent `Reader` or `Writer`. `prefix`
  is a String; one that contains a NUL or a `/` is `InvalidPrefix`, and macOS
  replaces every trailing `X`. It is generic in the body's error type:
  `on_error` turns its own `TemporaryDirectoryError`, for creating and removing
  alike, into that type (`pure func(error: TemporaryDirectoryError) -> String:
  "${error}"` for a `String` error). The converter must be pure, so a plain
  `func` lambda is rejected. The result is the body's `Err`, else the
  removal's `Err`, else the body's `Ok`, so a body error hides a failed
  removal. A failed removal does not name the directory; the body was given
  its path. A signal, `abort()` or a stack overflow can still leave the
  directory behind.
- `with_reader(path, body, on_error)` opens a file under `read_bytes`'s rules,
  lends a `Reader` synchronously to `body: scoped (Reader) -> Result[t, e]`,
  closes it once and returns the body's result. The pure `on_error` converts
  an open `ReadError` into `e`. Read-only close failures are ignored. No public
  constructor, projection or close operation exists. Reader values cannot
  escape through results, storage, generic arguments or retained callbacks;
  owned data returned by the body remains valid after close.
- `read_chunk(reader)` returns `Result[Option[Bytes], ReadError]`: `None` at
  EOF (or when the calling task is cancelled while waiting on a non-regular
  file), otherwise a nonempty chunk of at most 64 KiB, possibly shorter. A
  FIFO's EOF is final: there the reader lets go of the FIFO, so a later writer
  finds no reader, and every later `read_chunk` returns `None` at once. A
  regular file's is not: bytes appended after it are read.
  Chunks have no character or line boundaries, and invalid UTF-8 is ordinary
  byte data. EINTR retries; each short nonempty read is returned immediately.
- `with_atomic_writer(path, body, on_error)` lends a `Writer` synchronously to
  `body: scoped (Writer) -> Result[t, e]`, with the same path resolution,
  symlink, mode, ownership, atomic replacement and durability limits as
  `write_bytes`. The pure `on_error` converts begin or finish `WriteError`
  into `e`. Body `Err` discards output and preserves the body error even if
  cleanup fails. Body `Ok` publishes only after successful writes, file flush
  and close, then returns the body's value. A directory flush error may occur
  after the rename has published the replacement. Writer has the same loan
  restrictions as Reader and no public close or commit operation.
- `write_all(writer, data)` returns `Result[Void, WriteError]`, writing the
  complete Bytes before returning. EINTR retries and short writes complete;
  zero progress is an OS I/O error. Empty data on a healthy writer succeeds
  without a system write. The first error is sticky: later writes, including
  empty writes, return it without writing, and catching it cannot make the
  scope publish a partial replacement.
- `fold_lines(path, initial, step, on_error)` folds `step` over a file's lines
  in order, reading a block at a time, so memory follows the longest line and
  never the file. It is generic in the fold's accumulator `t` and error `e`:
  `step: scoped (t, String) -> Result[t, e]` takes the accumulator and the next line,
  and `on_error` converts this library's own `ReadError`, as in
  `with_temporary_directory`. A line ends at LF and one CR just before it is
  removed; a last line without LF counts and an empty file has no lines. The
  first `Err` from `step` stops reading and is the result. A failure to open or
  read is the result too: a directory is `IsADirectory`, a line that is not
  UTF-8 is `InvalidUtf8`, and a failed read returns none of its block's lines,
  though the steps already taken stay taken. The file is opened as `read_text`
  opens it and closed before `fold_lines` returns on every path the program
  controls; no descriptor reaches the caller, so none can be closed twice or
  read after its close. A FIFO blocks until a line arrives or its writer
  closes. `step` borrows its accumulator, so appending to a List in `step`
  copies it on every line; to collect every line, use `read_text`.

  ```blorp
  import:
      files/read: ReadError, fold_lines
      path: Path
      string: String methods

  union ScoreError:
      Unreadable(ReadError)
      NotANumber(String)

  pure func add_score(total: Int, line: String) -> Result[Int, ScoreError]:
      match line.parse_int():
          Some(score): Ok(total + score)
          None: Err(NotANumber(line))

  -- "3\r\n4\n5" gives Ok(12). "3\nx\n5" gives Err(NotANumber("x")), and the
  -- fold stops reading at "x". A missing file gives Err(Unreadable(NotFound)).
  func total_score(path: Path) -> Result[Int, ScoreError]:
      fold_lines(path, 0, add_score, pure func(error: ReadError) -> ScoreError: Unreadable(error))
  ```

The runtime C is tested by
`test/test_common/test_codegen/test_runtime/fs_suite.test.brp`, and the examples
`test/test_compile/fixtures/files/read.brp`, `lines.brp`, `write.brp` and
`directories.brp` run the library through ordinary mains. The harness runs `lines.brp` with at
most 256 open descriptors, so a fold that left its file open would fail its
1,000 early stops and 300 failed reads on every machine.

### Paths

`Path` is a union with one private variant over a String spelling: never empty
and never holding NUL. `to_path(text)` is the only way to make one and returns `Err(Empty)` or
`Err(ContainsNul)` (`PathError`, with fixed text) otherwise; nothing else is
checked and nothing is normalized. Only ASCII `/` separates components, and
these functions do no filesystem access, symlink resolution, case folding or
Unicode normalization. A string literal never becomes a `Path`.

Equality is byte-wise on the spelling, so `a//b` and `a/b` are different paths,
and so are the NFC and NFD spellings of one name. `Path` is `Stringable` (its
spelling), `Equatable` and `Hashable` (byte equality of the spelling). It is not
`Addable` (combine paths with `join`) or `Orderable`. Its functions are lexical:

- `join(base, child)` puts `child` under `base`, even when `child` is absolute:
  `/a` and `/b` give `/a/b`. This is not Rust's or Python's join, where an
  absolute child replaces the base, and it does not clean: exactly one `/`
  joins the parts, the base's trailing separators (root stays `/`) and the
  child's leading ones are dropped, and `..`, `.` and repeated separators
  inside either part stay as written. A child of only separators gives the
  base. A caller that wants the other behaviour asks `is_absolute` first.
- `join_segment(base, segment) -> Result[Path, SegmentError]` appends one
  validated entry name under `base` with `join`'s junction semantics, rejecting
  empty strings (`Empty`), NUL bytes (`ContainsNul`), `/` (`ContainsSeparator`)
  and `.` or `..` (`DotSegment`), in that order. `SegmentError` is a fixed `Stringable` union.
- `normalize(path)` removes empty and `.` components and resolves `..` against
  a preceding ordinary component. Leading relative parents survive; absolute
  paths cannot move above root. It never gives an empty spelling: a relative
  path that cancels completely is `.`, and root is `/`.
- `parent(path)` is total: `a` is `.` and `/` is `/`. It ignores trailing
  separators and keeps interior spelling.
- `name(path)` is the last component ignoring trailing separators (`a/b/` is
  `b`); `None` for `/`, `.` and `..`.
- `stem(path)` and `extension(path)` split the name at its last dot that does
  not begin it: `x.test.brp` is `x.test` and `brp`, `.hidden` has no extension,
  `a.` has the empty extension, and `...` has stem `..` and the empty extension. Both are `None` where `name` is.
- `is_absolute(path)` is true when the spelling starts with a separator.
- `ends_in_separator(path)` is true when the spelling ends with a separator: `a/`
  and `/` do, `a` does not. Such a path names a directory.
- `is_within(path, root)` compares components, never bytes; both must be
  absolute or both relative, `.` components and repeated separators are
  ignored, and a `..` after the root's components makes the answer `False`
  because nothing is resolved. Lexical only: it does not resolve symlinks, so
  it is not a sandbox check.

### Glob

Explicitly import `glob` for pure path glob matching (not in the prelude):

```blorp
import:
    glob: Glob, GlobError, compile, matches, matches_glob
```

- `compile(pattern: String) -> Result[Glob, GlobError]` validates and compiles a
  pattern once. `Glob` implements `Equatable`, `Hashable`, and `Stringable` on
  its original pattern spelling.
- `matches(glob: Glob, text: String) -> Bool` matches `text` iteratively in
  O(P * S) worst-case time with constant C stack (no exponential backtracking).
- `matches_glob(text: String, pattern: String) -> Result[Bool, GlobError]`
  compiles `pattern` and matches `text` in one call.

Syntax and semantics:

- Only ASCII `/` separates segments (an escaped `\/` in a pattern also acts as a
  literal `/` separator); absolute patterns match only absolute paths and
  relative patterns match only relative paths.
- `*` matches zero or more non-`/` Unicode scalars within a non-empty segment
  (including leading `.`). Empty segments from a trailing or repeated `/` only
  match an empty pattern segment (such as `a/b/` or `a/**/`) or `**`, never `*`,
  so `a/**/*` matches only strict non-empty descendants of `a`.
- `?` matches exactly one non-`/` Unicode scalar.
- `**` must occupy an entire segment and matches zero or more path segments
  (`a/**` matches `a`, `a/`, `a/b`, and `a/b/c`; use `a/**/*` for strict
  descendants).
- `[...]` matches one non-`/` scalar against literals and inclusive scalar
  ranges (`[a-z]`), negated by `[!...]` or `[^...]`, with literal leading or
  trailing `-` and `\` escapes (`\*`, `\?`, `\[`, `\]`, `\-`, `\\`).
- `GlobError` is a fixed `Stringable` union carrying the zero-based UTF-8 byte
  offset: `UnclosedClass(Int)`, `EmptyClass(Int)`, `ReversedRange(Int)`,
  `TrailingEscape(Int)`, and `InvalidDoubleStar(Int)`.

### Argument parser

Explicitly import `argument_parser` for a pure, zero-permission command-line
parser (not in the prelude). Each argument is a typed handle, usually a
constant; the parser is built from the handles, and the parsed arguments are
read back through them:

```blorp
import:
    argument_parser as cli:
        ArgumentError,
        ArgumentParser,
        ArgumentParserBuilder,
        Flag,
        ParseOutcome,
        ParsedArguments,
        Repeated,
        SpecificationError,
        Valued

VERBOSE: Flag = cli.flag("verbose", "show detailed progress").short("v")
LEVEL: Valued[Int] = cli.int_option("level", "compression level, 0 to 9")
EXCLUDE: Repeated[String] = cli.repeated_string_option("exclude", "skip matching paths")
TARGET: Valued[String] = cli.positional("target", "root directory")

pure func pack_parser() -> Result[ArgumentParser, SpecificationError]:
    cli
        .argument_parser("pack", "Bundle files.")
        .with_flag(VERBOSE)
        .with_valued(LEVEL)
        .with_repeated(EXCLUDE)
        .with_valued(TARGET)
        .build()
```

Pass `args.drop(1)` (without `argv[0]`) to `parser.parse(arguments)`, then read
`found.is_set(VERBOSE)`, `found.value(LEVEL).get_or(6)` and
`found.values(EXCLUDE)`. A misspelled handle does not compile, and
`--level x` fails in `parse` with `InvalidValue`.

- **Handles are constants; builders are not.** A builder holds each option's
  value check as a closure over its handle's converter, and a constant cannot
  hold a capturing closure, so build the parser in a function.
- **`build` checks once.** It returns the first `SpecificationError`, a bug in
  the program; a test can call `pack_parser().is_ok()`. Only an
  `ArgumentParser` has `parse` and `help_text`.
- **A handle never added reads as absent:** `is_set` gives `False`, `value`
  gives `None` and `values` gives `[]`. A required positional still reads as
  an `Option`, because a handle can be read from a parser it was never added
  to.
- **Read with the handles the parser was built from.** A reader finds values
  by name and kind (flag, single value, repeated values). A handle of another
  kind reads as absent: `flag("level")` gives `False` for a `--level 3`. One of
  the same kind reads the same text through its own converter:
  `int_option("level")` gives `None` for a `--level abc` that
  `string_option("level")` accepted.

| Handle | Made by | Added with | Read with |
| --- | --- | --- | --- |
| `Flag` | `flag(long, help)` | `with_flag` | `is_set -> Bool` |
| `Valued[t]` | `string_option`, `int_option`, `float_option(long, help)`; `custom_option(long, help, expects, convert)`; `positional`, `optional_positional(name, help)` | `with_valued` | `value -> Option[t]` |
| `Repeated[t]` | `repeated_string_option`, `repeated_int_option(long, help)`; `repeated_custom_option(long, help, expects, convert)`; `variadic_positional(name, help)` | `with_repeated` | `values -> List[t]` |

| Function | Contract |
| --- | --- |
| `short(handle, name)` | Gives an option the short name `-name`; `build` rejects one on a positional. It is the one method of the `ShortNamed` trait, which every handle type implements, because a module cannot define two functions with one name. Calling it needs no import of `ShortNamed`. |
| `custom_option` and `repeated_custom_option(long, help, expects, convert)` | `convert: pure (String) -> Option[t]` reads the text; `None` is `InvalidValue`. `expects` names the accepted text in help and messages, as `app\|lib\|auto`. |
| `argument_parser(program, summary) -> ArgumentParserBuilder` | New builder with built-in `-h`/`--help`. |
| `build(builder) -> Result[ArgumentParser, SpecificationError]` | Checks names, short names and positional order once. |
| `help_text(parser) -> String` | Deterministic `usage:` / `arguments:` / `options:` text (always listing `-h, --help`), without a trailing newline. Options show their value type: `<TEXT>`, `<INT>`, `<FLOAT>` or `expects`. |
| `parse(parser, arguments) -> Result[ParseOutcome, ArgumentError]` | Interleaved options and positionals, `--` end-of-options, lone `"-"` as a positional, bundled short flags with a trailing value option, and unconditional option value consumption (e.g. `--delta -5`). Every option value is checked against its handle. `-h`/`--help` before `--` (except as an option's value) returns `Ok(HelpRequested(parser.help_text()))`. A single-value option given twice is `DuplicateOption`. |

`ParseOutcome` is either `Parsed(ParsedArguments)` or `HelpRequested(String)`.
`SpecificationError` is a `Stringable` union (`EmptyOptionName`,
`InvalidOptionName(String)`, `InvalidShortName(String)`, `ReservedHelpName`,
`DuplicateName(String)`, `DuplicateShortName(String)`, `EmptyPositionalName`,
`ShortNameOnPositional(String)`, `RequiredAfterOptional(String)`,
`PositionalAfterVariadic(String)`). Options and positionals share one
namespace of names. `ArgumentError` is a `Stringable` union
(`UnknownOption(String)`, `MissingValue(String)`, `UnexpectedValue(String)`,
`DuplicateOption(String)`, `InvalidValue(option, text, expects)`,
`MissingPositional(String)`, `UnexpectedPositional(String)`).

### testing

A file whose name ends in `.test.brp` has `testing` in scope without an import.
Each check returns a `Result`, so that `assert` ends the test with its failure
or skip reason:

```blorp
pure test "a third":
    assert testing.expect_close(1.0 / 3.0, 0.333, 0.001)
```

- `expect_equal(actual, expected)` shows both values when they differ. Write
  `assert actual == expected` instead where the source already says which is which.
- `expect_close(actual, expected, tolerance)` passes when two `Float` values differ
  by at most `tolerance`. NaN is close to nothing.
- `expect_none(option)` shows the value that was there.
- `expect_err(result)` gives the error, or fails when there is none.
- `fail(message)` fails.
- `skip(reason)` returns a skip (`Result[Void, TestStop]`) for `assert` to end
  the current test as skipped, reported as `[SKIP]` under `--verbose` and
  counted separately from passed and failed tests.

A [`test func`](../../docs/README.md#test-functions-test-func) that makes checks of its own
returns `Result[Void, TestFailure]` (or `Result[Void, TestStop]` if it may skip),
and a test asserts its result. It can use `?=`, which a test cannot, as in
`error ?= testing.expect_err(parsed)`:

```blorp
import:
    testing: TestFailure


pure test func expect_refused(text: String, reason: String) -> Result[Void, TestFailure]:
    error ?= testing.expect_err(parse_order(text))
    assert error == reason
    Ok(void)


pure test "an order needs a quantity":
    assert expect_refused("fig", "write an item and a quantity"), "only an item"
```

`TestFailure { message, detail, location }` is what a failed check holds. `detail`
is the lines below the message. `assert` and `?=` add their `where:` line to
`detail`, and fill `location` in when the failure first passes through one.
`TestStop` (`Failed(TestFailure) | Skipped(String)`) is returned by tests and by
`test func`s that may skip.

## Process execution

`process` runs a program, waits for it and keeps what it printed. A program
that should share this terminal instead, as a shell does, is `run` in `terminal`
(below). Neither is in the prelude (`src/common/launch/launch.brp`, under
`blorp run` and `blorp test`, imports both). [PROCESS_DECISIONS.md](../../docs/PROCESS_DECISIONS.md)
records the design and its decisions.

```blorp
import:
    process:
        Command, Exit(Exited, Signaled, Cancelled), Captured, CaptureError, FindProgramError,
        OutputError, command, capture, output, find_program
    path: Path

union CommitError:
    GitMissing(FindProgramError)
    GitFailed(OutputError)

func current_commit(repository: Path) -> Result[String, CommitError]:
    git: Path ?= find_program("git").map_err(pure func(error: FindProgramError): GitMissing(error))
    output({ command(git, ["rev-parse", "HEAD"]) | directory = Some(repository) })
        .map_err(pure func(error: OutputError): GitFailed(error))
```

Each operation has its own error union, and none holds the program or the
directory: the caller has its `Command`. A caller that mixes operations writes
its own error type, as `CommitError` does; a constructor is not a function
value, so the wrapping is a `match` or a lambda.

- `command(program, arguments)` builds a `Command`; change its `directory`,
  `environment` (`Some` sets a variable, `None` removes it, the rest is
  inherited) and `stdin` (`None` is `/dev/null`) by record update. `program` is
  a `Path`, such as the one `find_program` returns, and `directory` an
  `Option[Path]`. There is no shell and no PATH search, and every argument is
  literal. A relative program is found from `directory`. Deadlines are written
  with a `first:` block and `timeout(...)` rather than a field on `Command`.
- `capture(command)` returns `Ok` of a `Captured` record (`exit`, `stdout`,
  `stderr`) for every way the child can end: `Exited(status)`, `Signaled(signal)` or
  `Cancelled`; its error is a `CaptureError`. `output(command)` returns stdout
  after `Exited(0)`, `CaptureFailed(error)` when `capture` failed, and
  otherwise `Unsuccessful(captured)` in an `OutputError`, so `?=` over `output` stops a sequence
  at the first failure with everything the command printed.
- The child never outlives the call: when it exits or the calling task is
  cancelled, its process group is killed and only what is already buffered is
  read, so a grandchild holding a pipe open cannot hang the call. In a task that
  is already cancelled, `capture` starts no child and returns
  `Ok({ exit = Cancelled, stdout = "", stderr = "" })` immediately (and
  `output` returns `Err(Unsuccessful(...))`). A process that left the group,
  through `setsid` for example, is outside this guarantee, and at most 16 MiB
  more of its output per stream is read.
- `stdin` is written while both outputs are read; a child that exits without
  reading it is not an error. SIGPIPE is blocked in the calling thread while
  writing and the SIGPIPE a write raised is consumed. The first guarded write
  also installs a handler that does nothing, over the default only, so no
  SIGPIPE ends the program; a launched program starts with the default.
- Output must be UTF-8: otherwise the error is `StdoutNotUtf8(exit)` or
  `StderrNotUtf8(exit)`. After `Signaled` or `Cancelled`, up to three bytes of a
  character cut off at the end of a stream are dropped first.
- `CaptureError` has no program in it. `InvalidVariableName` (an empty name
  or one with `=`) and `ContainsNul` (in an argument or the environment; a
  `Path` holds none) are found before any system call. A directory the child cannot
  enter is `DirectoryFailed(cause)`. `NotExecutable` is ENOEXEC, such as a
  script without `#!`; every other launch failure is `LaunchFailed(cause)`. A
  cause is a `SystemCallError`: `NotFound`, `PermissionDenied`, `NotADirectory`
  or `OtherOs(errno)`, so a missing program is `LaunchFailed(NotFound)`.
- SIGCHLD must keep its default disposition, which a Blorp program cannot
  change. If foreign code has changed it, `capture` is
  `LaunchFailed(OtherOs(ECHILD))` before anything starts.
- `find_program(name)` returns the first absolute PATH entry holding a regular
  file of that name the process may execute, as "entry/name". Empty and
  relative entries, and entries that are not UTF-8, are skipped, so the current
  directory is never searched. It returns a `Path`, or a `FindProgramError`:
  `NotOnPath`, which a name that is empty or contains `/` is without a search,
  `NameContainsNul`, or `PermissionDenied`.
- A reply from the runtime that the library cannot decode is a defect in the
  runtime, not an outcome: the program prints
  "blorp: process runtime defect: ..." and aborts.
- `exit.succeeded()` is `Exited(0)`. Every error union is `Stringable`
  with fixed text and no program or directory: `Unsuccessful` is "exited 2"
  followed by the child's stderr, and `DirectoryFailed(cause)` is "cannot
  enter the directory: <cause>". A `SystemCallError` is worded like the `files/` errors
  words the errno.

### Running a program on this terminal

`terminal` is `run`: the child gets this process's terminal, as with
`system(3)`, Python's `subprocess.run` and Go's `cmd.Run` with inherited descriptors.
It is a module of its own because its `RunExit` and `RunError` use variant names
(`Exited`, `ContainsNul`) that `process`'s unions already hold; a file that uses
both qualifies one set, as `Exit.Exited(status)` beside `RunExit.Exited(status)`.
`blorp run` and `blorp test` need exactly this: the user's program runs on the user's
terminal and gets its Ctrl-C, and the caller survives it.

```blorp
import:
    terminal:
        INTERRUPT_SIGNAL, RunExit(Exited, Signaled, Cancelled), RunError, terminal_command, run, exit_interrupted
    path: Path

-- How a program that ran another one ends: the child's status, or by SIGINT
-- itself, so that a shell running it in a loop stops too.
func exit_status(ended: RunExit) -> Int:
    match ended:
        Exited(status):
            status
        Signaled(signal):
            if signal == INTERRUPT_SIGNAL:
                exit_interrupted()
            128 + signal
        Cancelled:
            128 + 9

func run_suite(suite: Path) -> Result[RunExit, RunError]:
    run({ terminal_command(suite, []) | environment = { "BLORP_LEAK_CHECK" => Some("strict") } })
```

- `terminal_command(program, arguments)` builds a `TerminalCommand` with the
  `program`, `arguments`, `directory` and `environment` of a `Command`, which mean
  the same here; there is no `stdin` text.
- `run(command)` returns `Ok(Exited(status))`, `Ok(Signaled(signal))` or
  `Ok(Cancelled)` when the child ends; every `RunExit` is `Ok`. Its error is a
  `RunError`: `CaptureError` without the UTF-8 variants, with the same checks,
  the same causes and the same text, and `TerminalHeld`. There is no shell and
  no PATH search, and a relative program is found from `directory`.
- Inside a terminal scope (`with_raw_mode`, `with_alternate_screen` or
  `with_screen_modes`), `run` is `Err(TerminalHeld)` before
  anything starts, since the child would get the raw terminal; `exit_interrupted`
  gives the terminal back before it raises SIGINT. Conversely, entering any
  terminal scope while another task's `terminal.run` child is running fails with
  `TerminalError.ChildRunning`.
- The child keeps this process's stdin, stdout, stderr and process group, so
  its output appears as it is written, it reads the real stdin, and Ctrl-C, Ctrl-\
  and Ctrl-Z reach both it and this process. With no terminal (a pipe, a file, CI)
  it reads and writes what this process would, and a signal to this process's group
  reaches it too.
- SIGINT and SIGQUIT are ignored in this process from just before the child starts until it
  ends, then restored: the one disposition the process API changes. The child
  starts with each as it was here, so one ignored by a shell's background job stays ignored. Ctrl-C
  ends only the child, and `run` returns `Ok(Signaled(INTERRUPT_SIGNAL))`; Ctrl-\ is
  `Signaled(3)`. A caller that runs programs in turn must stop at
  `Signaled(INTERRUPT_SIGNAL)` as a shell does, and once it has cleaned up end with
  `exit_interrupted`: it flushes stdout and stderr as `run` does, resets SIGINT to its default
  and raises it, so a shell loop around the caller stops as well. It returns only if
  SIGINT cannot end the process, as when a parent left it blocked across exec; the
  caller then returns 130. A signal sent to this process alone, such as SIGTERM, is
  not intercepted: this process ends and the child runs on.
- What this process printed before the call comes before what the child prints, on a
  pipe as on a terminal: stdout and stderr are flushed before the child starts.
  Stdout's flush runs under the SIGPIPE guard `capture` uses, so a reader that has gone
  does not end this process: the child still starts, and stdout is closed at exit
  under the same guard, so this process ends with its own status.
  Input this process read ahead and did not consume is not the child's.
- On normal exit, nothing is killed afterwards: a process the child started and
  left running goes on. If the calling task is cancelled while waiting (for
  example by `first:` with `timeout(...)`), `run` sends `SIGKILL` to the child's
  own PID only—leaving grandchildren and the shared process group untouched—and
  returns `Ok(Cancelled)`. In a task already cancelled, `run` starts no child
  and returns `Ok(Cancelled)` immediately. SIGCHLD must keep its default
  disposition, as for `capture`.
