# Blorp standard library

Run `blorp doc <module>` (or `blorp doc ./blorp/standard_library`) for full API
signatures, types, and contracts directly from each module's source docstrings.
Run `blorp doc --check ./blorp/standard_library` to verify links and docs.

## Index

Modules are grouped by topic, not by effect. A module may mix `pure func` and
impure `func` declarations; the signature states purity and `guarded by` clauses
state required OS permissions.

| Module | Topic | Purity | Permissions |
| --- | --- | --- | --- |
| `_base` | builtin types, core traits, arithmetic traits, `MathError` | pure | none |
| `prelude` | implicit import of user modules (base types, core traits, `Dict`, `max`/`min`, `parallel`, `debug`, `print*`) | mixed | `Console` (`print*`) |
| `_library_prelude` | implicit import of library modules (`Option`/`Result`/`Bool` methods) | pure | none |
| `bool`, `int32`, `int64`, `uint8`, `uint32`, `float32`, `float64` | scalar, bit, and Boolean operations | pure | none |
| `bytes`, `string`, `binary` | byte buffers, code-point strings, fixed-width integer codecs | pure | none |
| `list`, `dict`, `set`, `non_empty_list`, `sorted_list`, `option`, `result`, `order` | collections, absence, failure, and ordering | pure | none |
| `debug` | `debug.log` (elided in `--release`) and `debug.to_string` | pure | none |
| `display_width` | Unicode terminal column widths (`display_width`, truncate/pad) | pure | none |
| `json`, `toml`, `csv` | RFC 8259 JSON, TOML v1.0.0, RFC 4180 CSV | pure | none |
| `decimal` | exact fixed-point numbers with six decimal places, for money, with literals checked while compiling (`Decimal`, `decimal"19.99"`, `parse_decimal`, `multiplied`, `divided`, `rounded`) | pure | none |
| `dotenv` | `.env` parsing (`parse`, `load`) without mutating process env | mixed (`load`) | `FileRead` (`load`) |
| `base64`, `hex`, `sha1`, `sha256`, `sha512` | RFC 4648 encodings, FIPS 180-4 digests, HMAC | pure | none |
| `gzip` | RFC 1952 gzip data read into `Bytes` with a required limit on its length (`from_gzip`); no compression | pure | none |
| `password` | PBKDF2-HMAC-SHA-256 password hashing and verification | mixed (`hash_password`) | `Random` |
| `jwt` | HS256 JSON Web Tokens with required expiry | pure | none |
| `uuid` | RFC 9562 UUIDs (`uuid4`, `uuid7`, `to_uuid`) | mixed (`uuid4`, `uuid7`) | `Random`; `Clock` (`uuid7`) |
| `url`, `media_type`, `html`, `sql` | RFC 3986 URLs, RFC 9110 media types, `html"..."` and `sql"..."` templates | pure | none |
| `multipart` | RFC 7578 `multipart/form-data` bodies, as a browser uploads a file, read into parts (`to_form_parts`) | pure | none |
| `log` | structured JSON lines to standard error | impure | `Console`, `Clock` |
| `metrics` | counters, gauges and histograms in the Prometheus text format 0.0.4 (`to_exposition`) | pure | none |
| `certificates` | system trust store and TLS 1.3 certificate verification | mixed | `Certificates`, `Clock` |
| `network/ip_address` | IPv4/IPv6 addresses (`IpAddress`, `to_ip_address`) | pure | none |
| `network/dns` | cancellable system DNS lookup | mixed | `Network` |
| `network/tcp` | scoped TCP connections/listeners and bounded `serve`/`serve_at` | mixed | `Network` |
| `network/tls` | nonce-safe TLS 1.3 client sessions over TCP | mixed | `Network`, `Clock`, `Random` |
| `network/http` | RFC 9112 HTTP/1.1 request/response codecs | pure | none |
| `network/cookie`, `network/cors`, `network/forwarded` | RFC 6265 cookies/signed cookies, Fetch CORS, trusted `x-forwarded-for` | pure | none |
| `network/cookie_jar` | RFC 6265 client cookie jar, host-only (`stored`, `to_cookie_field`) | pure | none |
| `network/rate_limit` | basic per-process token bucket for each client address (`basic_ip_rate_limiter`, `admit`); not authoritative | pure | none |
| `network/websocket` | RFC 6455 upgrade answer with required allowed origins (`upgrade_response`) and frame codec (`read_frame`, `to_frame_bytes`); no connection loop | pure | none |
| `network/http_server` | HTTP/1.1 servers (`serve_http`, `serve_http_at`, `serve_http_streamed`) | impure | `Clock`, `Network` (`*_at`) |
| `network/http_test` | zero-permission in-memory HTTP server testing | mixed | none directly |
| `network/http_client` | HTTP/1.1 and HTTPS client with redirects and deadlines | mixed | `Network`, `Certificates`, `Clock`, `Random` |
| `wav` | RIFF/WAVE audio codec | pure | none |
| `audio` | OS-native audio output playback (CoreAudio / ALSA) | mixed | `AudioOutput` |
| `path`, `glob`, `argument_parser` | logical paths, compiled path globs, typed CLI argument parser | pure | none |
| `parallel_list`, `workers`, `service`, `channel`, `first` | parallel list ops, bounded `WorkerGroup`, declared `service` steps, channel ends, `first:` races and `simulate` | mixed | none directly (deadlines need `Clock(time.sleep)`) |
| `random`, `time` | cryptographic/PRNG randomness; `Duration`, calendar, wall/monotonic clocks | mixed | `Random`; `Clock` |
| `testing` | `assert` helpers (`expect_equal`, `skip`, etc.) in `*.test.brp` files | pure | none |
| `console/` | standard streams: `output`, `read_line`, `read_exact` | impure | `Console` |
| `files/` | filesystem operations, one module per operation | mixed | `FileRead`, `FileWrite` |
| `environment/` | `current_directory` and `variables` | mixed | `Environment` |
| `process` | child process capture and `find_program` | mixed | `Process` |
| `terminal/` | `input` (raw mode/alt screen/size), `keys`, `style`, `run` | mixed | `Terminal`; `Process` (`run`) |
| `termination` | `wait_for_termination` for SIGTERM / SIGINT | impure | `Process` |

## Conventions

- **Internal modules:** `_base` is publicly importable. Every other module with a
  `_`-prefixed path segment (`_launch`, `_sha256`, `network/_tls`, etc.) is
  internal and rejected by the loader if imported from user code.
- **No implicit coercion:** Payload extractors use `get_*` (e.g. `json.get_text`,
  `toml.get_integer`) and return `Option` without converting types.
- **Code points vs. bytes:** `String.length` and `String.slice` count Unicode
  code points; byte-level operations use explicit `byte_*` names.
- **Console vs. terminal vs. process:** `console/` operates on standard streams
  (piped or interactive); `terminal/` manages the controlling TTY; `process`
  captures child output while `terminal/run.run` hands over the terminal.
- **Official standalone packages:** `postgres`, `routing`, and `yaml` live in
  [`packages/`](../../packages/README.md) rather than the embedded standard
  library.

### The file modules

The filesystem API is split into one module per operation under `files/`
(`read`, `write`, `entry`, `list`, `create_directory`, `remove_file`,
`remove_directory`, `remove_tree`, `rename`, `temporary_directory`). Every
operation takes a `Path` and returns a dedicated error union with fixed,
platform-independent wording plus `OtherOs(Int)` for unmapped errnos.

`files/write` (`write_text`, `write_bytes`, `atomic_writer`) replaces files
atomically: a symlinked target keeps the link, file mode is preserved, existing
hard links keep their prior contents, and devices/FIFOs are refused. See
`blorp doc files/read` and `blorp doc files/write` for full contracts, and
[`docs/README.md`](../../docs/README.md#effects-and-io) for the effects overview.
