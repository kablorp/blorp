# Roadmap

Open and upcoming work only. Remove entries as soon as they ship; record
lasting architectural choices in [`DECISIONS.md`](DECISIONS.md).

## Active and Near-Term

- **HTTP server load overhead (`network/http_server`):** Confirm on a quiet
  machine that `serve_http` stays within 2% of its instructions per request
  before `serve_http_streamed`; then route `packages/routing` by request head.
- **WebSocket connections (`network/websocket`):** Add the connection loop on
  top of the handshake and frame codec.
- **Audio input (`audio`):** Add microphone capture (`AudioInput` primitives,
  CoreAudio/ALSA capture backend, and `audio/input` API).
- **Binary floats (`binary`):** Add IEEE 754 `Float` / `Float32` readers and
  writers alongside the existing integer codecs.
- **Terminal UI screen buffer (`terminal/`):** Add retained screen diffing
  (`TU-D`) once cell representation overhead is measured.
- **Tooling dependency awareness:** Teach `blorp lsp` and `blorp doc` to read
  `[dependencies]` from `blorp.toml`, and consider `requires_blorp` compiler
  version bounds for `.blorpkg` archives.

## Language and Interop

- **C FFI (`foreign func`):** Application-only C interop (`private foreign func
  ... = "symbol"`, `foreign:` stanza, no-unwinding contract) for user programs.
- **Pattern ergonomics:** Match guards (`Exited(code) if code != 0`),
  whole-value bindings while destructuring, and record patterns by field name.
- **Text and binary types:** `Char` type (literals/patterns already reserved in
  grammar) and Erlang-style `Bytes` binary pattern matching.
- **Compile-time bounds and numeric performance:** Checked range types
  (`..#N`), `Float32` SIMD reductions (`sum`/`dot`), and hoisting copy-on-write
  sharing checks out of tight loops.
- **Error-collecting propagation:** Optional form of `?=` that accumulates
  multiple errors, plus deciding where `?=` may appear inside expressions.

## Compiler, Tests, and CI

- **Compile speed:** Skip lexing and parsing unused standard library bodies
  until referenced; finish `label_solving` pre-checks; keep GitHub Actions
  `linux-amd64-gcc` within target runtime budget.
- **Ownership and codegen:** Field/payload moves out of uniquely owned records
  and unions, borrowed arm inputs on `.get` matches, optional `static` C
  functions, and constant-stack recursive union cleanup without the
  one-self-payload restriction.
- **LSP improvements:** Document formatting, richer hover signatures,
  project-wide references, and filtering `private_create` fields from foreign
  record literal completions.
- **Test driver & library polish:** Replace process sharding with
  `workers.WorkerGroup` in the test driver; binary capture & streaming in
  `process`; `files/` text streaming adapters; `postgres` `LISTEN`/`NOTIFY`
  (`on readable`) and timestamp typed parameters; `private_create` census
  across stdlib records.
