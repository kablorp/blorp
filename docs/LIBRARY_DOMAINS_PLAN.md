# Rounding out the library: web services, games, terminal UIs and audio

Status: approved, 2026-12-02. A direction: each step lands through its own
plan, and `NEXT.md` says which have landed.
- **Revision 1,** 2026-12-01: the map of today's library and plans, an
  order, and decisions LD1 to LD6.
- **Revision 2,** 2026-12-02, at Keith's word ("we had something for all
  of these in the previous standard library"): the legacy library
  inventoried, and LD7 added.
- **Revision 3,** 2026-12-02: Keith accepted LD1 to LD7 as recommended, and
  set two rules: no third-party code, and no dimensions (see "Decisions").
  LD5's push model is written out.
- **Revision 4,** 2026-12-02: Keith adopted LD8, devices through
  first-party FFI adapters outside the standard library.
- **Revision 5,** 2026-12-02: nothing here waits for dimensions ("Scope and
  non-goals").
- **Revision 6,** 2026-12-02: LD9, the way out of Blorp.
- **Revision 7,** 2026-12-02: `BYTES_PLAN.md` proposes foundation 2, and
  corrects step 2: W6's float bits need compiler labels before W5's L2.
- **Revision 8,** 2026-12-02: LD5's C sketch names its symbols for its
  module, as `FFI_PLAN.md` proposes (FX4).
- **Revision 9,** 2026-12-03: Keith's C5 amendment (`PERMISSIONS_PLAN.md`)
  supersedes LD8's FFI-adapter placement for first-party devices and restricts
  `foreign func` to application code (see "Decisions").
- **Revision 10,** 2026-12-08: Keith's rule for where HTTP uses resources:
  only for streaming bodies and held connections (see "Decisions").

Each domain gets its own plan, reviewed for soundness and ergonomics,
before its first landing. Written against origin/main `0f7c79c9c`.

## Problem

Blorp should be able to write four kinds of program: web services and
networking, games, terminal UIs (TUIs) and audio. Today's library can write
none of them in full.

| A program that tries to | Today |
| --- | --- |
| answer HTTP on port 8080 | No module opens a socket, and `foreign` has no declaration form. |
| read `PORT`, or the time of day | No environment variables, and only a monotonic clock. |
| move a cursor with the arrow keys | `read_input` returns `Typed(Bytes)`, undecoded (`terminal.brp:226`). |
| draw coloured text | No styling, and no character-cell buffer. |
| wait for a key and for background work at once | A `first:` branch is a task, and `Terminal` is a resource that "a concurrent task cannot use" (`CONCURRENCY_PLAN.md`). |
| play a sound | No device, and no sample type until Float32 lands. |

The legacy covered the rest, but read no raw keys and played sound only
through raylib.

## Background

**Rules already decided that bind every domain:**
- **"As much as possible in Blorp. The OS appears only behind small C
  adapters"** (Keith, 2026-11-27), and **no third-party dependencies** for
  the window (G34, 2026-11-30).
- **No third-party code anywhere in this effort** (Keith, 2026-12-02; see
  "Decisions").
- **No dimensions:** sizes in types are not part of this effort (Keith,
  2026-12-02).
- **The FFI** (`GAMES_PLAN.md` W2): impure, Lists copied both ways, CBOR
  results, and a call that runs inline on its carrier and returns promptly
  (G10).
- **Concurrency** (`CONCURRENCY_PLAN.md`): no resources in concurrent
  tasks (decision 6), a required bound on `concurrently` (`FIBERS_PLAN.md` decision 8), no
  `concurrent for` (decision 10), and landings 7 and 8 only for a named
  workload.
- **The library's pattern for the OS** (`PROCESS_DECISIONS.md`,
  `FILESYSTEM_DECISIONS.md`): one runtime native per operation with an
  exact error union, resources lent through `with_` scopes, and the
  `system_job` table.

### The legacy library

The retired compiler's library, as of `01af568c7` (2026-09-02), is in
`standard_library/src/` and `pkg/` at that commit. Read a module with
`git show 01af568c7:standard_library/src/net/tcp.brp`. Its design notes are
`docs/CONCURRENCY_AND_RESOURCES.md` and `docs/GUIDE.md` at the same commit.

**How it reached the OS:**
- **Every operation was a compiler builtin** in one 41,666-line runtime C
  file, with a reactor thread that parked fibers on sockets over kqueue,
  epoll or `poll`.
- **Third-party libraries** came through `pkg/` (zlib, sqlite3, OpenSSL)
  and raylib (a window, input and sound). Neither comes back.

**What it had, by domain,** with its verdict under LD7:

| Legacy module | Lines | What it offered | Verdict |
| --- | ---: | --- | --- |
| `net/tcp` | 545 | scoped listeners and streams; typed `Port`, `IpAddress` and `DnsName`; a source of accepted connections | redesign the natives; keep the typed endpoints |
| `net/udp`, `net/dns` | 227, 55 | datagrams; `resolve` | redesign |
| `net/tls` | 188 | sessions, only in a runtime built with OpenSSL | not ported (LD3) |
| `net/websocket`, `pkg/net/websocket` | 215, 492 | a client: sessions in C, frames and handshake in Blorp | port the Blorp half, later |
| `net/http`, `net/url`, `net/mime` | 337, 263, 183 | pure HTTP/1.1 messages over Bytes; RFC 3986 URLs; MIME types | port |
| `pkg/net/http_client`, `pkg/net/smtp` | 367, 317 | clients over TCP | port after sockets |
| `hash`, `crypto_random`, `uuid` | 194, 58, 208 | SHA-1, SHA-2, MD5, CRC-32 and HMAC as C builtins; random bytes; UUID v4 | port, in Blorp |
| `time`, `log`, `system` | 712, 342, 291 | a wall clock, calendar and RFC 3339; text and JSON logs; `getenv` | port; natives for the clock and environment |
| `terminal` | 547 | pure ANSI styling and colours, tables, a progress bar | port, beside today's raw mode |
| `tui` | — | known only from its removal fixture, which calls `parse_escape` | rewrite, as W6's key decoder |
| `dsp`, `fft` | 1,262, 310 | filters, oscillators, envelopes, saturation, convolution, notes and scales, mixing; a radix-2 FFT. All on `Float[#N]` arrays | port, over `List[Float32]` |
| raylib's sound | runtime C | playing generated waves | a reference adapter (LD5, LD8) |
| `geometry`, `physics`, `noise` | 1,434, 360, 197 | vectors, shapes, rays, a BVH, cameras; integrators and collisions; Perlin noise | port, for games |
| raylib's window | runtime C | window, drawing, input | a reference adapter (W3, LD8) |
| `stream`, `channel` | 358, 456 | lazy streams and resource sources; channels with `select` | replaced by `concurrently`, landing 6 and `first:` |
| `int16`, `uint16`, `uint32` and others | about 100 each | sized numbers | W5 brings Int32 and Float32; the rest wait for a need |
| `codec`, `toml`, `yaml`, `xml`, `csv`, `html` | — | formats | LD6 |
| `pkg/compress`, `pkg/crypto`, `pkg/sqlite` | — | bindings to zlib, CommonCrypto or OpenSSL, and sqlite3 | never as bindings; in Blorp on a named need |

## The map

Gaps are what neither exists (`standard_library/README.md`) nor is
planned, with the legacy precedent in brackets.

- **Terminal UIs.** Raw mode, `read_input` and `terminal_size` exist. The
  alternate screen (`TERMINAL_INPUT_PLAN.md` landing B), a key decoder and
  `print_inline` (`GAMES_PLAN.md` W6) and half-block pixels (W9) are
  planned. Gaps:
  - styled text [`terminal`], and a character-cell buffer that sends only
    what changed;
  - display width, for wide and combining characters;
  - mouse input and bracketed paste;
  - a `Resized` input, from SIGWINCH, as `Resumed` arrives;
  - keys and other work at once (LD4).
- **Web services and networking.** `json`, `files` and `process` exist;
  landings 5, 6 and 8 are planned. Gaps:
  - sockets and DNS [`net/tcp`, `net/udp`, `net/dns`];
  - URLs, HTTP/1.1 messages, a server and a client [`net/url`, `net/http`,
    `pkg/net/http_client`];
  - base64 and hex; SHA-1, SHA-256 and HMAC [`hash`];
  - environment variables, and a UTC wall clock with RFC 3339 [`system`,
    `time`];
  - draining on SIGTERM: proposed, it cancels `main`'s scope;
  - TLS (LD3); later, WebSockets, HTTP/2 and databases.
- **Audio.** Float32 (W5) and the FFI (W2) are planned. Gaps:
  - an output device: a reference adapter over CoreAudio and ALSA (LD5,
    LD8);
  - WAV in Blorp;
  - synthesis, filters, mixing and the FFT [`dsp`, `fft`];
  - later, input, compressed formats and MIDI devices.
- **Games.** `GAMES_PLAN.md` covers numbers, time, the terminal, the
  window, drawing and the FFI. Gaps beyond it:
  - vectors, collision and noise [`geometry`, `physics`, `noise`];
  - audio and UDP, above, and gamepads.

### Shared foundations

| Foundation | Status | Needed by |
| --- | --- | --- |
| 1. Int32 and Float32 | W5, in progress | audio, games |
| 2. A Bytes toolkit and one `binary` module: an in-place builder, search, slices that copy, and offsets | `BYTES_PLAN.md`, approved; the toolkit landed | all four |
| 3. Fibers, `first:`, timers and cancellation | landing 5, approved | TUIs, web, games |
| 4. Channels | landing 6 | TUIs, web, games |
| 5. Resources in concurrent work | conflicts with decision 6 (LD4) | TUIs, web, games |
| 6. Readiness I/O | landing 8, on demand; the legacy reactor is a reference | web |
| 7. The FFI, then `blorp run` and `blorp test` before F3 | W2 needs its own plan; `RUN_AND_TEST_PLAN.md` | audio, games |
| 8. Environment variables, wall clock, termination | gaps | web |
| 9. A real-time thread owned by C | in the audio adapter (LD5) | audio, games |

## Proposed order

1. **In flight, unchanged:** W5, landing 5, and terminal landing B.
2. **Pure work, beside step 1,** needing no runtime or compiler change:
   - new: the Bytes toolkit and one `binary` module (`BYTES_PLAN.md`), then
     `cbor` (F0); the types programs hand to adapters, a `Frame` and a
     sample block (LD8). The exception is W6's `to_bits` and
     `float_from_bits`, which `binary`'s floats and `cbor` use: their labels
     must reach the compiler before W5's L2 rotation;
   - ported from the legacy: styling; hashes, base64 and UUIDs; URLs,
     MIME types and HTTP messages; the calendar and RFC 3339; `geometry`,
     `physics` and `noise`;
   - rewritten: the key decoder;
   - after W5's L3: `dsp` and `fft` over `List[Float32]`.
3. **Small natives:** environment variables, and the wall clock.
4. **Landing 6, channels, with LD4's rules.** A first version of TUIs is
   complete here.
5. **Two tracks, beside each other:**
   - **Networking:** socket and DNS natives on the scheduler, from the
     legacy's typed surface; a server and a client; landing 8 once a
     benchmark shows the blocking pool's limit; draining on SIGTERM. HTTP
     uses resources only for streaming bodies and held connections
     (Keith, 2026-12-08, "Decisions"). Its plan is
     [`NETWORKING_PLAN.md`](NETWORKING_PLAN.md), approved on 2026-12-09.
   - **The FFI** (F0 to F3), then the reference adapters for audio and
     the window, outside the library (LD8).
6. **Later, each on a named need:** TLS (LD3), WebSockets, SMTP, audio
   input, gamepads, landing 7, and LD6's other formats.

**Why:** step 2 serves all four domains with no runtime work.

## LD1 to LD9

**LD1. Which domain comes first.**
- (a) TUIs, then networking, with audio on the games track after the FFI.
- (b) Networking first. (c) Audio first, pulling the FFI forward.
- **Decided:** (a): TUIs are the smallest; networking drives landings 6
  and 8.

**LD2. Where the OS boundary sits.**
- (a) **Split by one rule:**
  - an operation that blocks or must be cancellable is a runtime native in
    `system_job`, as `files` and `process` are: sockets, DNS, every wait;
  - a platform API that returns promptly, such as the audio device, is a
    `foreign func` adapter (G9; LD8 places it).
- (b) All natives, as the legacy did. (c) All FFI, against G10.
- **Decided:** (a): every wait stays under the scheduler.

**LD3. TLS, given no third-party code.**
- (a) **No TLS for now.** A service serves plain HTTP behind a proxy that
  ends TLS. HTTPS clients wait.
- (b) Vendoring TLS, or (c) OpenSSL on Linux: third-party code.
- (d) **TLS in Blorp,** as Go wrote its own: cryptography that must run in
  constant time.
- **Decided:** (a). An HTTPS client later means (d) or no TLS on Linux, a
  decision of its own.
- **Amended 2026-12-14:** Keith chose HTTPS for clients on macOS only,
  through Secure Transport, the platform's own interface
  (`HTTP_CLIENT_PLAN.md`, HC1). On Linux it waits for (d). Servers stay (a).
- **On hold 2026-12-15:** that interface has faults that our code cannot repair.
  [`TLS_PLAN.md`](TLS_PLAN.md) does (d) for clients, approved on 2026-12-15.

**LD4. How a lent resource takes part in concurrent work.**
- **The problem:** decision 6 blocks a TUI that waits for keys and
  messages at once, and a server that hands each connection to its own
  handler. The legacy moved each accepted connection into one child task
  (`for ... concurrently(limit:)` over a `ResourceSource`).
- (a) **Two narrow rules,** keeping decision 6 for general tasks:
  - a `first:` branch may be one call on a lent resource, as a channel
    branch is one operation. `read_input`'s losing wait already consumes
    nothing ("Cancelling natives"), so only the check rejects it today;
  - the legacy's fan-out as a library function: each accepted connection
    is opened inside its own fiber, under a bound as `concurrently` has,
    and lent to the handler there.
- (b) **Bring back `ResourceSource`,** which needs resources that move,
  where today's are only lent.
- (c) Relax decision 6. (d) Connections as aliasing handles.
- **Decided:** (a), after a soundness review against what decision 6
  protects. (b) is reconsidered if a second resource source appears.

**LD5. How audio reaches the device.**
- (a) **Push:** C owns the device's thread and a ring buffer, and Blorp
  writes samples ahead of it ("The push model", below).
- (b) **Callback:** Blorp runs on the real-time thread, which needs
  exported functions ("not planned" in `GAMES_PLAN.md`) and allocates where
  nothing may wait.
- **Also:** ALSA's libasound is Linux's own audio interface, as libX11 is
  its display interface. The legacy played sound only through raylib.
- **Decided:** (a), with ALSA.

### The push model

**Two threads, one ring, and no Blorp on the device's thread** (the C is
under "Code").
- **The device's thread belongs to C.** On macOS, CoreAudio calls the
  adapter's render callback on its own real-time thread. On Linux, the
  adapter starts a thread that fills a block and hands it to
  `snd_pcm_writei`, which waits for room there, never on a Blorp carrier.
  Such a thread never calls Blorp and shares only the ring, so foreign
  calls stay on one carrier (G10); one the adapter starts blocks every
  signal, leaving them to Blorp's threads. The FFI plan adds this to "The
  contract for C".
- **The ring** holds `float` samples, interleaved by channel. Two counters
  say how many were ever written and ever read, and each side moves only
  its own, so one producer and one consumer need no lock.
- **Writing:** `write_samples` hands a `List[Float32]` to a foreign
  function, which copies what fits and returns the count at once (G10). If
  some did not fit, the library sleeps on the scheduler and offers the
  rest, so other fibers keep running.
- **Playing:** each time the device asks, C copies what the ring holds,
  and fills any shortfall with zeros. It never allocates, locks or calls
  Blorp, as a real-time thread requires.
- **Latency** is what sits in the ring: about 20 ms queued plays about
  20 ms late. A missed refill plays a short silence (principle 1).
- **Mixing and effects** are pure Blorp; C only moves samples.
- **The scope:** the adapter's `with_audio_output` lends an `AudioOutput`,
  a handle in a `resource union` (G7), and closes the device when its body
  returns.

**LD6. How much belongs in the standard library.**
- (a) **Port what these four domains use** (the inventory), and other
  formats only on a named need. Compression, encryption and storage come
  back only in Blorp. Frameworks, widget toolkits and engines stay out
  until Blorp has packages.
- (b) The legacy's whole breadth. (c) Primitives only.
- **Decided:** (a).

**LD7. How the legacy modules come back.**
- (a) **Port the algorithms and their tests; redesign every OS boundary
  and API shape to today's rules:**
  - exact error unions, not `String` errors;
  - `Duration`, not milliseconds in an Int;
  - `with_` scopes, not `with` bindings;
  - `match` to read unions;
  - `List[Float32]`, not `Float[#N]`, since dimensions are not part of
    this effort;
  - hashes written in Blorp rather than as builtins, unless measurement
    says otherwise.

  Each port is a small landing with the usual review and gates.
- (b) Revive the legacy APIs as they were. (c) Design afresh.
- **Decided:** (a): the algorithms are the legacy's value.

**LD8. Where device libraries live.**
- **The problem:** a window or audio device needs a C backend per
  platform, hardware that CI lacks, and system packages to build. The rest
  of the library is one POSIX implementation: about 180 of the runtime's
  7,362 lines differ by platform, half of them by CPU.
- (a) In the standard library, as `GAMES_PLAN.md` W3 assumed.
- (b) **The split:**
  - the library holds every algorithm, the types programs hand to adapters
    (a `Frame`, sample blocks), and the portable OS services that need the
    scheduler: files, processes, the console, the terminal, time and
    sockets;
  - devices (windows, audio, gamepads, the GPU) come through `foreign func`
    adapters outside it. We write reference adapters under G34 and the
    no-third-party rule, kept in this repository outside
    `standard_library/` as modules a program copies in, until Blorp has
    packages.
- (c) The FFI only, with no adapters from the project.
- **Considered:** Roc's platforms, whose host program owns `main`. Go
  draws the line as (b).
- **Decided:** (b). The terminal stays: one implementation, tested on a
  pty, and `read_input` must park and be cancelled, as a socket read must
  (G10). Microsoft Windows would port the whole runtime, not move one
  module.

**LD9. The way out of Blorp** (Keith, 2026-12-02).
- **The rule:** the runtime's natives are the standard library's way out;
  `foreign func` is the only way out a program or its dependencies
  control.
- **The guarantee:** Blorp values change only through Blorp code, data
  crosses only as validated copies of plain types (`GAMES_PLAN.md` W2), and
  Blorp code stays memory-safe while foreign code keeps within its own
  memory.
- **Its check:** `check` rejects a `builtin(...)` body outside the standard
  library. Today a user module may bind `console.write`.
- **The compiler's nine builtin bodies** (`evaluate.brp`, `emit.brp`) move
  to public library functions: `bytes`' `to_bytes` and `to_text`, W5 L3's
  `wrapped_to_uint8`, and `STRING_PLAN.md` L3's String functions. The check
  lands after them, moves about 120 test files' builtins into test library
  roots, and updates `blorp/AGENTS.md`'s Scope.

## Code

Sketches for the decisions, not settled spelling. Each domain plan settles
names with parser and ergonomics input.

**LD4 (a), a TUI's event loop.** Today the `Key` branch is rejected with
"terminal is a resource, so a concurrent task cannot use it":

```blorp
union Event:
    Key(TerminalInput)
    Loaded(Option[Page])


-- Waits for a key, a page from a background loader, or a quiet quarter second.
func next_event(terminal: Terminal, pages: Channel[Page]) -> First[Event]:
    first:
        timeout(milliseconds(250))
        Key(terminal.read_input(seconds(60)))    -- one call on a lent resource
        Loaded(pages.receive())                  -- one channel operation
```

**LD4 (a), a server.** The legacy wrote it as a loop over a resource
source (`docs/GUIDE.md` at `01af568c7`, "`with` Resource Scopes"):

```blorp
func serve_until_timeout() -> Result[Void, TcpError]:
    http_port ?= Tcp.port(8080)
    with listener ?= Tcp.listen_loopback(IPv4, http_port, 128):
        ignored ?= Tcp.set_timeout(listener, 1000)
        for conn in Tcp.connections_stop_on_error(listener) concurrently(limit: 128):
            _ = Tcp.stream_local_port(conn)
        Ok(void)
```

The same shape today, as a library function that opens each connection in
its own fiber; `route` stays pure, testable with no socket:

```blorp
-- Serves until SIGTERM, with at most 1,000 connections open.
func main() -> Int:
    match serve(any_interface(IPv4, 8080), 1000, answer):
        Ok(_): 0
        Err(error):
            print_error("error: ${error}")
            1


-- Runs on each connection's own fiber, which lends it the connection.
func answer(connection: Connection) -> Void:
    match connection.read_request(seconds(30)):
        Ok(request): connection.write_response(route(request))
        Err(_): void


pure func route(request: Request) -> Response:
    match request.path:
        "/health": text_response(200, "ok")
        _: text_response(404, "not found")
```

**LD5 (a), the adapter's write.** The foreign call returns at once, and the
wait is the scheduler's:

```blorp
-- Hands the device every sample, sleeping while its buffer is full.
func write_samples(output: AudioOutput, samples: List[Float32]) -> Void:
    var rest = samples
    while rest.is_empty().not():
        taken: Int = native_queue(output.handle(), rest)    -- foreign: copies what fits
        rest = rest.slice(taken, rest.length())
        if rest.is_empty().not():
            sleep(milliseconds(5))
```

**LD5 (a), the adapter's two halves,** in C:

```c
#include <stdatomic.h>
#include <stdint.h>

// One producer (the Blorp carrier) and one consumer (the device's thread).
typedef struct {
    float *samples;             // interleaved by channel, from malloc at open
    int64_t capacity;           // in samples, a power of two
    _Atomic int64_t written;    // samples ever written: only the producer stores it
    _Atomic int64_t read;       // samples ever read: only the device's thread stores it
    _Atomic int64_t underruns;  // device requests that found too few samples
} audio_output_ring;

// Foreign (`native_queue`): the List[Float32] arrives as a fresh float * and a
// length, and the handle as an int64_t (G7). Copies what fits, returns the count
// at once, and never waits.
int64_t audio_output_queue(int64_t output, float *data, int64_t length) {
    audio_output_ring *ring = ring_of(output);
    int64_t written = atomic_load_explicit(&ring->written, memory_order_relaxed);
    int64_t read = atomic_load_explicit(&ring->read, memory_order_acquire);
    int64_t room = ring->capacity - (written - read);
    int64_t taken = length < room ? length : room;
    for (int64_t index = 0; index < taken; index++) {
        ring->samples[(written + index) & (ring->capacity - 1)] = data[index];
    }
    // Release: the device's thread sees the samples before the new count.
    atomic_store_explicit(&ring->written, written + taken, memory_order_release);
    return taken;
}

// The device's thread: CoreAudio's render callback calls it, and on Linux the
// adapter's thread calls it before each snd_pcm_writei. No allocation, no lock,
// no Blorp.
static void fill(audio_output_ring *ring, float *out, int64_t wanted) {
    int64_t read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    int64_t written = atomic_load_explicit(&ring->written, memory_order_acquire);
    int64_t available = written - read;
    int64_t given = wanted < available ? wanted : available;
    for (int64_t index = 0; index < given; index++) {
        out[index] = ring->samples[(read + index) & (ring->capacity - 1)];
    }
    for (int64_t index = given; index < wanted; index++) {
        out[index] = 0.0f;  // an underrun is silence, never a fault
    }
    if (given < wanted) {
        atomic_fetch_add_explicit(&ring->underruns, 1, memory_order_relaxed);
    }
    // Release: the producer may reuse these slots only after they were copied.
    atomic_store_explicit(&ring->read, read + given, memory_order_release);
}
```

## Scope and non-goals

- **This document lands nothing.** It sets direction and order.
- **The owning plans keep their areas** (games, terminal input,
  concurrency); this document adds requirements to them.
- **No third-party code,** linked or vendored (see "Decisions").
- **No dimensions:** sizes in types (principle 14, `CTFE_PLAN.md`'s sizes
  half) are not part of this effort, and nothing here waits for them
  (Keith, 2026-12-02):
  - they change no layout, and cannot type a convolution or an FFT;
  - small math types are `fixed record`s; fixed-length bytes (digests,
    addresses, UUIDs) are unions with a private variant; frames, cells,
    sample blocks and buffers are sized at run time anyway;
  - the legacy's `vector`, `matrix`, `tensor` and `parallel_` modules,
    which need them, are not ported, and no type here is named `Vector` or
    `Index`, which that design reserves.
- **No device modules in the standard library** (LD8).
- **Not proposed:** the GPU, Microsoft Windows, a package manager,
  databases, HTTP/2, frameworks (LD6), raylib, and the legacy's neural amp
  model.

## Risks and unknowns

- **The legacy ran on the retired compiler;** ports prove behaviour again.
- **The blocking pool's limit:** until landing 8, each blocked socket read
  holds a helper thread. The networking plan's first spike measures it.

## Dependencies

- **Float32:** W5's L1b, L2 and L3, before `dsp`, `fft` and audio.
- **Landings 5 and 6,** for networking and TUI event loops.
- **The CLI landing,** then F3, before anyone builds an adapter.

## Acceptance criteria

- [x] Keith's answers to LD1 to LD9 are recorded below, with their dates.
- [x] `NEXT.md` has an entry that points here.
- [ ] Each domain that LD1 starts has its own plan, reviewed for soundness
      and ergonomics, before its first landing.

## Decisions

**Keith, 2026-12-02,** on revision 2: "Agree." LD1 to LD7 are accepted as
recommended. He added two rules:
- "We will not include any third party code like we did previously with
  `pkg/`."
  - **Read as:** our code uses only the platform's own interfaces: the C
    library, system calls, AppKit, CoreAudio, libX11 and ALSA. No vendored
    source, and no linked library such as zlib, SQLite or OpenSSL, even
    where the OS ships one.
  - **So:** LD3's (b) and (c) are out, and LD6's compression, encryption
    and storage come back only in Blorp.
- "Adding dimensions should not be part of this effort." Sizes in types
  stay out; the legacy's `Float[#N]` code is ported over Lists (LD7).

He asked for the push model to be explained: "The push model", under LD5.

**Keith, 2026-12-02,** after questions on per-platform C, windows, the
rest of the library, Roc and Go: "Yes, adopt it": LD8 (b), with the
terminal and sockets in the library.

**Keith, 2026-12-02:** "FFI is the way out that users can control. Yes,
builtin can only be used in the standard library. That needs to be
checked" (LD9). Then, on the compiler's builtins: "Use library
functions".

**Keith, 2026-12-03 (`PERMISSIONS_PLAN.md`, C5 — amends LD8 and LD9):**
"`foreign func` MUST be defined in application code" (forbidden in
dependencies, because C in dependencies runs against the grain of
permissions). First-party device libraries (windows, audio, gamepads, the
GPU) will instead be core Blorp builtin libraries—avoiding FFI List-copying
latency and exposing narrow device permissions (such as `Window` and
`Audio`) with Policy 1 lent resources. Conditional runtime emission and
linking keep non-device programs free of platform device libraries.

**Keith, 2026-12-08:** "What are we doing about treat http locations as
resources? Should we only do that for streaming?" On the recommendation
below, which follows the file modules' split, he said "Yes, record it".
The decision is the split; the examples illustrate it, and a future
networking plan names the functions and chooses any size limit.
- **A location is a value.** A `Url`, like a `Path`, is plain data, and so
  are HTTP requests and responses (`WEB_FOUNDATIONS_PLAN.md`, landing 5).
- **A whole-body exchange is a plain impure call,** as `read_bytes` is:
  nothing stays open after it returns, and no resource is lent.
- **Streaming is a lent resource in a `with_` scope,** as `with_reader` and
  `with_atomic_writer` are, closed on every exit. A large download or an
  upload, for example, is read or written in chunks through it. The
  existing resource rules apply unchanged, LD4's included.
- **A held connection is the same case:** a server's accepted connection,
  as in LD4 (a)'s server, is lent within a scope, never returned as a
  value.

**Keith, 2026-12-09,** on the calendar port's three decisions, chose the
recommendation on each:
- **C1 (a):** an `Instant` is seconds and a nanosecond, years 0000 to 9999.
- **C2 (a):** move `Date`, `Time` and `TimeOffset` from `toml` into `time`, and
  rename `Time` to `TimeOfDay`.
- **C3 (a):** accept second 60 where a leap second may fall, read as
  `23:59:59.999999999Z`; refuse it elsewhere.

## LD9's check (2026-12-25)

**Status:** both landings are landed (2026-12-25; records below): landing 1,
the test migration, and landing 2, the check. D1 is decided. A local
prototype on `c97a12e1b` measured what the check breaks.

**Problem.** A user module may still declare a pure builtin body.
`resolve_function` in `src/common/analysis/check/signatures.brp` refuses only
impure ones (`ImpureBuiltinInUserModule`):

```blorp
pure func my_length(text: String) -> Int:
    builtin("string.codepoint_length")

func main() -> Int:
    my_length("héllo")   -- compiles, and exits with 5
```

A wrong label's help (`BUILTIN_LABEL_HELP`, `src/common/syntax/parse.brp`)
lists all of the runtime's 200 or so labels, which teaches user code to bind
them.

**The compiler's own builtins.** `src/common/codegen/evaluate/evaluate.brp`
declares eight `host_*` builtin bodies:
- `string.to_bytes` and `bytes.to_text`, added by `CTFE_PLAN.md` L3 on
  2026-11-29;
- Float's and Float32's `floor`, `ceil` and `round`, added by L5 on
  2026-12-21.

`blorp/AGENTS.md`'s Scope permits a compiler module to declare a builtin body.
LD9 said on 2026-12-02 that the compiler's builtins move to library functions
("Use library functions"). L5 added six after that, because nothing checked.
The compiler is a user program, so the check refuses all eight. The test
driver imports compiler source, so it stops building too.
- `host_to_bytes` and `host_to_text` become `text.to_bytes().to_list()` and
  `data.from_list().to_text()`, which are `bytes`' public functions.
- The six roundings are decision D1 below.

**The rule.** `check` accepts a `builtin(...)` body only in standard library,
foundation and first-party package modules; dependency modules are refused
already. One variant, `BuiltinOutsideStandardLibrary(operation)`, replaces
`ImpureBuiltinInUserModule`. A library module may declare any builtin; a
foundation or first-party package module only a pure one; a user module or test
file none:

```
error: builtin "string.codepoint_length" can only be declared in the standard library
help: call the standard library function that provides it
```

The parser's help for an unknown label stops listing labels, and
`BUILTIN_LABEL_HELP` goes. The parser cannot tell user code from library code,
so the help is the same for both.

**What the prototype breaks.** The prototype is the check plus `evaluate` on
library functions, run on macOS.
- **Components:** 341 tests in 52 suites. 32 of the suites declare 117
  primitives in their own sources. The other 20 fail only through constants in
  `blorp/test/support`, which holds 45 declarations in 10 modules, some of them
  already in library modules.
- **Platform e2e:** 41 tests in 4 suites. Three runtime suites declare
  primitives in their probes. `console.test.brp` fails its allocation ceiling
  by 6 (see D1).
- **Language e2e:** 11 tests in 9 suites:
  - seven fixtures that declare primitives;
  - the mock of a builtin function;
  - `int32/reject_bit_signature`'s contract diagnostic;
  - three allocation ceilings, each exceeded by 6.

**Test migration.** A program's root must be a user module (`seal_program`,
`src/common/analysis/assemble.brp`). So a test that needs a primitive puts it
in a library module beside its root:
- `blorp/test/support/module_input.brp` gains
  `TestOperations { declarations, selection }` and
  `parse_with_operations(body, operations)`. The declarations go in a library
  module, and the test prelude selects them, so test bodies keep naming them
  unchanged.
- The support constants (`UPDATE_DECLARATIONS`, `INTEGER_OPERATIONS` and the
  rest) become `TestOperations`.
- Expected spans that counted the declarations before the body shift.
- The e2e fixtures call library functions, and the mock test mocks a library
  builtin function.
- The contract diagnostic moves to one of the test library roots under
  `test/test_compile/*_inputs/library/`, which already exist.

**D1, the compiler's Float roundings. Decided (a) by Keith, 2026-12-25:
"Publish them (a)".** The library kept its Float-valued
roundings private and exposed only `floor`, `ceiling` and `round` to `Int`.

- **(a), chosen:** Make the library's six Float-valued roundings public, and have
  `evaluate` call them:

  ```blorp
  -- float64.brp, private today
  ---
  Rounds `value` toward negative infinity and keeps it a `Float`: whole
  values, infinities, NaN and `-0.0` come back unchanged.
  ---
  pure func floor_float(value: Float) -> Float:
      builtin("float.floor")

  -- evaluate.brp
  (Floor, [FloatConstant(value)]):
      FloatConstant(value.floor_float()).in_float_format(format, Float64Format, span)
  ```

  It is one implementation, the same primitive at compile time and run time.
  It costs about 30 lines of docstrings and six new public functions. The four
  e2e allocation ceilings the prototype failed were each exceeded by exactly
  6, most likely by the six new exports; that is not yet confirmed apart from
  the check.
- **(b)** Add no API. `evaluate` derives each rounding from the public one
  that returns an `Int`:

  ```blorp
  -- A Float of magnitude below 2^52 rounds to an exact Int; one at or above
  -- it, an infinity or NaN is whole already. Rounding never changes a nonzero
  -- value's sign, and copysign gives a zero result the operand's sign, as C's
  -- floor, ceil and round do.
  private pure func whole_float(value: Float, rounded: pure (Float) -> Int) -> Float:
      if value.is_finite().and(value.abs() < FLOAT_WHOLE_BOUND):
          rounded(value).to_float().copysign(value)
      else:
          value
  ```

  Float32 gets a twin with a 2^23 bound. That is about 20 lines in `evaluate`,
  with no library change and no allocation change. It is a second derivation
  of C's roundings. The constant oracle in `calls.test.brp` checks every
  rounding against run time, edge cases included.

**Landings.**
1. **Test migration.** It preserves semantics: every test that declares a
   primitive does so in a library module, and production does not change.
2. **The check.** This landing carries the check, `evaluate` on library
   functions, the parser's help, and the docs: `blorp/AGENTS.md`'s Scope,
   `docs/README.md`'s builtin paragraphs, `CTFE_PLAN.md`'s pointer and
   `NEXT.md`.

**Ceilings.**
- **Landing 1:** no production lines. Test lines are reported, with rewritten
  and new lines kept apart.
- **Landing 2:**
  - production at most +40 net;
  - self-compile fixed-input allocations: no increase;
  - instructions: at most +0.05%;
  - e2e compile-allocation ceilings unchanged under D1 (b), or raised by 6
    with this evidence under (a).

**Landing 1 record (2026-12-25).**
- **Shape.** `blorp/test/support/module_input.brp` has
  `TestOperations { declarations, selection: List[String] }` and
  `parse_modules_with_operations`. The library module imports the base types
  (`LIBRARY_BASE_IMPORT`), and the prelude selects `selection` from it; an
  empty selection declares without selecting, for the contract rejections.
  Each support helper and its one `_with` form share a private core that takes
  `Option[TestOperations]`. The reduced base keeps its fixed layout, so its
  library is at `OPERATIONS_POSITION = 5`, against
  `ONE_ROOT_OPERATIONS_POSITION = 1` for a one-root program.
- **Size.** 77 files under `blorp/test`, +1,776 / −791, of which
  `blorp/test/support` is +384 / −50. Production is unchanged, so self-compile
  cost is unchanged and was not measured.
- **What changed in what tests prove:**
  - `float32/native_ops` observes the Float32 roundings through the
    Int-returning `floor`, `ceiling` and `round`, because the Float32-valued
    ones are private, so a saturating `truncate` would mask an out-of-range or
    NaN result. Interpolating an `Int` doesn't allocate, so the expected run-time
    allocations went from 30 to 24 (Keith, 2026-12-25: "Yes, dropping
    allocations sounds good").
  - `option_input/all.brp`'s 32 local `parse_N` declarations became one
    `parse_int` wrapper and 32 direct call sites. Its `check_imported`, which
    became identical to `check_parse_int`, was removed.
  - The mock e2e mocks the library's `list.length`.
  - `int32`'s contract diagnostic is asserted in
    `test_compile/native_inputs/library/wrong_signatures.brp`.
  - The constant oracle reaches `list.slice` through the library's `slice`,
    which is the same primitive. It now reaches `to_bytes` and `to_text`
    through `Bytes`.
- **Review:** approve with fixes, with 3 major and 4 minor findings, all
  fixed:
  - `child_expressions`' hand-kept count;
  - the duplicate fixture check;
  - the `native_ops` comment;
  - one helper family;
  - named positions;
  - the `int32` comment;
  - the commit message.
- **Gates** (macOS, on this tree):
  - `format-check`, the components and `test-e2e-language` pass.
  - `test-e2e-platform` fails only `system_job_suite`'s `cancelled_send`, which
    fails the same way on `main` since `efd7d51d7`. This change leaves that suite
    and its probe as `main` has them. With the probe from before that commit,
    the suite passed three runs of three.
- **With the prototype check on,** five e2e compile-allocation ceilings fail,
  and landing 2 inherits them: four by 6 (`console.test.brp:303`,
  `float32.test.brp:50`, `data.test.brp:340` and `:426`), and `native_ops` by
  94. Under D1 (a) these come from the published roundings. Under (b) they are
  to be measured again.

**Landing 2 record (2026-12-25).**
- **Shape.** `BuiltinOutsideStandardLibrary(operation)` replaces
  `ImpureBuiltinInUserModule`; `resolve_function`'s `None:` arm asks the
  builtin's effect: an impure one needs a library module, a pure one anything
  but user code or a test file (`is_readonly_module`). The audio package's
  restricted builtins keep their own path. `evaluate` lost its eight `host_*`
  bodies and calls `bytes`' `to_bytes`, `to_list`, `from_list` and `to_text`
  and the six published roundings, which now have docstrings and are in the standard
  library README's Float and Float32 contracts. The parser's help for an unknown
  label is "only the standard library declares builtin operations; call the
  standard library function that provides it", and a missing quoted label gets
  the help the interpolation case already had; `BUILTIN_LABELS` and
  `BUILTIN_LABEL_HELP` are gone.
- **Tests.** `test_check/builtin_outside_library.test.brp` asserts the exact
  message, help and span for a user module declaring a pure builtin (the
  `my_length` program) and an impure one, and for a test file declaring either.
  `permissions.test.brp` proves a library module may declare a pure builtin,
  and `packages.test.brp` a first-party package module. The old impure-message
  tests, three tests that copied the 200-label help and the grammar
  conformance tests assert the new texts. `float32/native_ops` calls
  `floor_float32`, `ceiling_float32` and `round_float32` directly again, so
  its run-time allocations are back to 30, as before landing 1; the constant
  oracle in `calls.test.brp` passes unchanged.
- **Size.** Production (`blorp/src` and `blorp/standard_library`, docstrings
  and README included): +90 / -88, net +2, against the ceiling of +40. Tests:
  +212 / -72 under `blorp/test`.
- **Self-compile cost** (this Mac, Apple M4, macOS 26.7.1, arm64; base
  `84196f979`, candidate `27eb126ac`, this change before its rebase onto
  `f8bef25d8`, which adds the `sql` module and no compiler source;
  measured before review shortened the role check by two lines;
  `blorp/scripts/self-compile-cost origin/main HEAD --fixed-input candidate`,
  11 rounds, the candidate's source as the fixed input because the base's
  `evaluate` is refused by the new check). Raw samples:
  `build/ld9-landing2-cost2/`.

  | | base | candidate | change |
  |---|---|---|---|
  | fixed input allocations | 20,440,425 | 20,440,425 | +0.0000% |
  | fixed input peak heap, bytes | 307,877,541 | 307,877,541 | +0.0000% |
  | fixed input instructions, median of 11 | 20,725,551,046 | 20,726,828,699 | +0.0062% |
  | own source allocations | 20,450,864 | 20,440,425 | -0.0510% |
  | own source instructions, median of 11 | 20,806,157,165 | 20,792,489,059 | -0.0657% |

  The fixed-input C is identical (`bf4008b2a72e2d4b` on both sides). The
  deleted help constant was a compile-time constant, so it moved neither fixed
  input count; own source shrinks by the eight bodies and the label list.
  Ceilings: allocations no increase, instructions at most +0.05%: met.
- **E2e compile-allocation ceilings.** The five the prototype failed (by 6,
  and `native_ops` by 94, on `c97a12e1b`) hold on this base, and none was
  raised. The e2e driver's measured counts with this change, against main's
  ceilings, and the room left:

  | fixture | measured | ceiling | room |
  |---|---|---|---|
  | `console_inline` | 62,958 | 64,494 | 1,536 |
  | `float32_values` | 79,486 | 81,414 | 1,928 |
  | `record_update_owned_updates` | 62,087 | 63,570 | 1,483 |
  | `tuple_scrutinees` | 115,736 | 137,437 | 21,701 |
  | `float32_native_ops` | 78,846 | 81,649 | 2,803 |

  The cause of the prototype's
  increases is confirmed. Compiling the same fixtures with the same compiler
  against three library roots, `main`'s `float64.brp` and `float32.brp`, only
  the `private` removals, and this change's (with docstrings):

  | fixture | main | `private` removed | with docstrings |
  |---|---|---|---|
  | `console/inline` | 62,773 | 62,778 | 62,784 |
  | `float32/values` | 79,306 | 79,312 | 79,318 |
  | `record/update/owned_updates` | 61,901 | 61,907 | 61,913 |
  | `tuple/scrutinees` | 115,553 | 115,559 | 115,565 |

  Removing `private` adds 5 or 6 allocations, and the six docstrings 6, so the
  six public functions cost +11 or +12 in all, inside the ceilings' room. These
  counts run 168 to 174 below the driver's for the same fixtures, which the
  driver compiles through its own harness. That gap was not traced; only the
  differences between this table's columns are used.
- **Review:** approve with fixes, with 0 blockers, 0 major, 3 minor and
  3 nits. Fixed: this record; the role predicate is `is_readonly_module`,
  which names "not user code"; `blorp/AGENTS.md`'s wrap; and
  `PACKAGES_AUDIO_PLAN.md`'s stale item. Left as they are: the unknown-label
  help is the same for a library author, since the parser cannot tell the two
  apart; and the check's help names the library function, with no route for a
  primitive the library does not expose yet.
- **Gates** (macOS, on the final commit): `make -C blorp`, `test-compiler`,
  `format-check`, `test-target-components`, `test-e2e-platform` and
  `test-e2e-language` all pass.

## Measurements

### The calendar port

Step 2's "calendar and RFC 3339": `time` gains `Instant`, `Weekday`, the civil
types moved from `toml`, and `to_instant`. Host and base: this Mac, base
`8b5c76bbf`, the candidate's own test compiler (`blorp/build/blorp-test`) with
the base library tree (`git archive`) or the candidate's as `--library-root`, under
`BLORP_LEAK_CHECK=strict`. Logs are under `build/libtime/` in the worktree.

- **Library lines:** `time.brp` 181 to 1,146 (+965), `toml.brp` 2,805 to
  2,518 (-287): net +678, under the 720 ceiling. Tests: `test_time.brp` 70 to
  1,098, `test_toml.brp` 1,103 to 1,034.
- **Line ceiling, a coordinator correction (2026-12-09).** The brief set
  the net growth of `time.brp` plus `toml.brp` at 600 lines, estimated from
  uncompiled sketches (about 390 new lines, times the 1.5 that earlier
  library landings measured). The first complete draft measured +699
  (`time.brp` 181 → 1,167, `toml.brp` 2,805 → 2,518), and the implementer
  stopped there, as the rules require. The coordinator's growth audit found
  no bloat: about 160 lines of types, error unions and messages, about 240
  of day arithmetic, conversions and saturation, and about 310 for the
  strict RFC 3339 scanner, which the estimate had put at 150. The one
  inconsistency, explicit `Equatable` impls on the moved types where the
  new types rely on the derived `==`, was removed. The ceiling became 720,
  with 20 lines left for review fixes.
- **Tests:** `test_time.brp` has 35 tests (7 before), `test_toml.brp` 4 as before
  with only its imports, the rename and the moved civil-type tests changed.
- **Hello world** (`effects/hello.brp`): 55,334 allocations on both libraries.
- **Importers,** compile allocations, base to candidate: `toml/round_trip`
  541,686 to 556,976 (+2.8%); `wav/round_trip` 178,977 to 197,880 (+10.6%);
  `terminal/input` 123,141 to 142,210 (+15.5%); `clock/frames` 77,335 to 96,238
  (+24.4%); `jobs/many_captures` 197,853 to 216,927 (+9.6%); `jobs/overlap`
  167,811 to 186,715 (+11.3%); `process/run_exit_interrupted` 142,337 to
  161,411 (+13.4%); `process/run_terminal` 139,968 to 159,042 (+13.6%);
  `declaration_bounds/index` unchanged. Every rise is about +19,000 allocations,
  the cost of checking the calendar's roughly 960 lines once in any program that
  imports `time` (or `process`, `terminal`, `wav` or `keys`, which do), whether
  or not it uses them. `toml` programs already paid for the civil types, so
  they pay only the scanner. The rise is largest in relative terms for the
  smallest programs. The coordinator checked where it lands: `clock/frames`'s
  generated C is byte-identical on both libraries, so nothing new is emitted;
  the imports `time` gained (`string`, `uint8`, `order`) add 52 allocations,
  since programs load them already. The rest is the front end loading and
  checking the calendar's declarations, which `docs/README.md` documents
  ("every declaration of every loaded module is checked, used or not").
  The design keeps the calendar in `time` (C2); the compiler follow-up that
  would remove the cost is `NEXT.md`'s "Checking cost follows the library,
  not the program".
- **E2e ceilings.** Three e2e compile-allocation ceilings failed the first
  gate by that same cost, and were reset by each suite's rule (measured plus
  15%, the terminal one rounded up to ten): `clock/frames` 84,831 to 110,877
  (measured 96,414), `audio/invalid_config` 98,861 to 130,685 (measured
  113,639), and the terminal-input program 133,660 to 142,450 (measured
  142,449).
- **Gate:** `make -C blorp test` on `291dd0d3e`: 5,182 passed, 3 failed, the
  three ceilings above (`make-test.log`). With them reset: 5,185 passed, 0
  failed (`make-test-final.log`). Rebased onto `fad5e43d3`, whose two new
  commits change the fiber runtime and the CI seed, not the library: 5,201
  passed, 0 failed (`make-test-rebased.log`), `jobs/child_mask`, a new
  `process` importer, within its ceiling.
- **Self-compile cost** (`self-compile-cost 8b5c76bbf 291dd0d3e --rounds 5`,
  `self-compile-cost.log`): fixed input allocations +0.0000% (ceiling
  +0.05%), instructions -0.066% (+0.3%), byte-identical C; own source
  allocations +0.121% and instructions +0.134%, the compiler being one more
  program that imports `time` (19,856 allocations). The brief also set a
  +0.1% ceiling on own-source allocations; `blorp/AGENTS.md` says that row
  grows with the source and is reported, not held, so the brief's figure was
  a mistake and binds nothing. The review fixes after it change only
  comments, two hash expressions' constants, docs and test ceilings, and the
  rebase brings in no library or checker change, so it was not rerun.
- **Mutations,** each reverted (`mutations.txt`, `mutN.log`): 1a century rule out
  of `is_leap_year`; 1b `/100` out of the day arithmetic's `days_before_year`;
  2 truncating division for the floor; 3 second 60 accepted everywhere; 4 a
  missing offset accepted; 5 rounding the tenth fraction digit; 6 saturation out
  of `normalized`; 7 the overflow guard out of `since`; 8 the carry out of
  `normalized`; 9 the upper-end check out of parsing. Each fails the tests about
  its subject: 1a the leap-year and field-range tests, 1b the day-count,
  round-trip and weekday tests (and everything built on them), 3 the leap-second
  test, 4 the refusals, 5 the accepted forms, 6 the saturation and clamp tests,
  7 the `since` saturation test, 8 the carry and saturation tests, 9 the
  calendar's-ends test.
- **Misuse:** `seconds(at)` with a `TimeOfDay` reads `argument type does not match
  the parameter type`, help `use an expression of type Int here`; the method form
  `at.seconds()` reads `no method seconds for TimeOfDay is in scope`. Both name
  the problem.

Implementer decisions:
- **One equality rule.** Fixed unions get `==` derived, and `Hashable` accepts it,
  so the module writes no `Equatable` impl for `Instant`, `Date`, `TimeOfDay`,
  `TimeOffset`, `Weekday`, `DateTimeField` or `InstantError`. `Date`'s,
  `TimeOfDay`'s and `TimeOffset`'s explicit impls, which only compared every
  field, were dropped in the move for that reason.
- **Order of faults.** `to_instant` reports the first fault left to right, each
  field's range right after its digits. A second 60 is judged last, after the
  offset, since it depends on the moment in UTC; `OutsideCalendar` is judged
  before it, because that moment must be inside the calendar to name its date.
  Digits given with a leap second are replaced by its last nanosecond.
- **Unreachable fallbacks.** Conversions that build a civil value from an
  already-clamped count use `get_or` with the epoch's date or midnight, as
  other modules do for unreachable `None`s.
- **Tuples.** Tests use helper functions for valid civil values, since the
  compiler allows tuples of at most four elements.

### The csv module

A new pure `csv` module (RFC 4180, a closed `Delimiter` union, strict
reading).

- **Lines:** `csv.brp` 534, `csv.test.brp` 336 with 38 tests.
- **Line ceiling, a coordinator correction (2026-12-21).** The brief set
  `csv.brp` at 500 lines, estimated from an uncompiled sketch. The first
  complete draft measured 546, and the implementer stopped there, as the rules
  require. The growth audit found about 200 lines of blank lines, comments and
  the docstrings `blorp doc --check` requires, and about 20 lines of real
  duplication: the start of the two parse functions, and a private union that
  restated `Option[ParseError]`. Both were removed. The ceiling became 535.
  The final file is 534 lines.
- **Bites:** 12 planted faults, one at a time, each caught by named tests and
  then reverted (`build/csv/bites.log`): doubled quote kept twice, byte order
  mark not skipped, byte order mark skipped at later row starts, CR left
  unquoted by `render`, `UnclosedQuote` at the end of the text, byte offsets
  instead of code points, ragged rows accepted, blank line read as a row, lone
  empty field unquoted, duplicate header accepted, leading U+FEFF left
  unquoted by `render`, `FieldCount` at the end of the row.
