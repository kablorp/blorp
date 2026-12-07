# First-Party Packages (`blorp/packages/`) and Audio

Plan revision 2, 2026-12-05, written against `origin/main` `1096a64af`.
Implements the trusted first-party package mechanism (`PERMISSIONS_PLAN.md`,
C5; amending `LIBRARY_DOMAINS_PLAN.md` LD8/LD9) with `audio` as the first
package, alongside a pure `wav` module in `blorp/standard_library/`.

**Status:** approved, 2026-12-05. Revision 1 underwent independent soundness
review (9 blockers, 7 should-fixes, 1 nit) and ergonomics review (4 blockers,
5 should-fixes, 4 nits); revision 2 passed round-2 soundness verification with
0 blockers and all 4 final should-fixes and 1 nit folded in. Keith approved all
three minor trade-offs on 2026-12-05 (`1. ok`, `2. BackendError(Int)`,
`3. unified WavError`).

---

## Problem

Blorp has a portable standard library (`blorp/standard_library/`), static
capability permissions (`allow Console:`, `FileRead`, `Terminal`, etc.), and
contiguous `List[Float32]` and `Int32` (W5). It still has no place for
OS-facing device modules (audio, windows, gamepads, GPU) that:

1. Need per-platform OS backends and conditional system linking that must stay
   out of `blorp/standard_library/` and out of non-device binaries.
2. Need trusted `builtin(...)` declarations and narrow device permissions
   (`AudioOutput`, `AudioInput`) without exposing `builtin(...)` to arbitrary
   user code or dependencies, and without third-party C libraries (SDL/Raylib).
3. Must remain self-contained so they can move out of this repository or be
   versioned separately later, while guaranteeing that
   `blorp/standard_library/` can never import from them.

Today, decoding WAV files or playing audio cannot be written at all, and there
is no `blorp/packages/` trust or module boundary in the compiler.

A first program after W0–P2b reads like this:

```blorp
import:
    audio: AudioOutput, DEFAULT_AUDIO_CONFIG, with_output
    files/read: read_bytes
    path: to_path
    wav: decode


func play_file(file_name: String) -> Result[Void, String]:
    file ?= file_name
        .to_path()
        .map_err(pure func(error): "bad path: ${error}")

    raw ?= file
        .read_bytes()
        .map_err(pure func(error): "read failed: ${error}")

    clip ?= raw
        .decode()
        .map_err(pure func(error): "bad wav: ${error}")

    config = {
        DEFAULT_AUDIO_CONFIG |
        sample_rate = clip.sample_rate,
        channels = clip.channels
    }

    with_output(
        config,
        func(output: AudioOutput) -> Void:
            output.write_frames(clip.samples)
            output.drain()
    ).map_err(pure func(error): "audio failed: ${error}")


func main() -> Int:
    allow FileRead, AudioOutput, Console:
        match play_file("chime.wav"):
            Ok(_):
                0
            Err(message):
                print_error(message)
                1
```

*(With the optional `play_frames` helper, the `with_output` call collapses to
`play_frames(config, clip.samples)`.)*

---

## Settled Decisions (Keith, 2026-12-05)

1. **Location & creation:** First-party packages live under `blorp/packages/`,
   created alongside the first package (`audio`) — never as an empty folder.
   `blorp/packages/README.md` explains that these packages may move out of this
   repository or be versioned separately and states the one-way isolation rule.
2. **One-way boundary:** `blorp/standard_library/` can **never** import from
   `blorp/packages/`.
3. **Trusted first-party boundary:** `blorp/packages/` is the only place
   outside `blorp/standard_library/` permitted to declare `builtin(...)`, and
   each package may declare only its own domain's builtins (never stdlib OS
   primitives). Packages cannot write `allow` or `disallow`.
4. **Bare namespace, per-package directories:** Users import packages in the
   same bare namespace as standard library modules (`import: audio: ...`). Each
   package is a self-contained folder under `blorp/packages/<pkg>/`:
   - `blorp/packages/<pkg>/README.md` — package docs;
   - `blorp/packages/<pkg>/src/<pkg>.brp` — trusted entry module (`import: <pkg>`);
   - `blorp/packages/<pkg>/src/<sub>.brp` — trusted public submodule (`import: <pkg>/<sub>`);
   - `blorp/packages/<pkg>/src/_<name>.brp` — trusted internal module (importable only within `<pkg>/src/`);
   - `blorp/packages/<pkg>/examples/*.brp` — untrusted (`UserModule`) manual demo programs, excluded from compiler embedding and never executed by `make -C blorp test`.
5. **Prelude, no `_base`:** Package modules receive `prelude.brp` implicitly
   (no cycle is possible because `standard_library/` cannot import from
   `packages/`) and **cannot** import `_base`, `_`-prefixed internal
   standard-library modules, or user modules.
6. **Own thin OS-native audio backend:** Zero third-party C code. CoreAudio
   (`AudioUnit` output / `AudioQueue` input) on macOS and ALSA `"default"` PCM
   (which routes through PipeWire/PulseAudio on modern desktops) on Linux, over
   a lock-free SPSC ring buffer owned by C (LD5).
7. **Hybrid OS linking:** On macOS, `#include <AudioToolbox/AudioToolbox.h>`
   with conditional `-framework AudioToolbox` passed by `blorp run` and the e2e
   test harness only when `emit` reports audio is used. On Linux,
   `dlopen("libasound.so.2", RTLD_NOW)` inside `AUDIO_BACKEND_RUNTIME` (with
   `-ldl` on Linux when audio is used) so headless CI and non-audio machines
   need no `libasound2-dev` headers or `-lasound` flag and degrade cleanly to
   `Err(NoDevice)`.
8. **Separate audio permissions:** `AudioOutput` (playback) and `AudioInput`
   (microphone capture), mirroring `FileRead` / `FileWrite`.
9. **Symmetric output + capture design, incremental delivery:** Design
   `AudioOutput` and `AudioInput` symmetrically up front; ship `AudioOutput`
   first (`audio`) and add `AudioInput` incrementally (`audio/input`).
   Non-blocking `push_frames` / `pull_frames` are infallible for now (returning
   `0` / `[]` once disconnected, paired with `is_connected`).
10. **Pure `wav` in `standard_library/`:** Pure WAV decoding/encoding belongs
    in `blorp/standard_library/wav.brp` (zero OS dependency), shipping as its
    own small independent landing.
11. **Silent CI, runnable manual demos:** `make -C blorp test` never opens
    hardware audio devices and never plays sound; runnable manual audio demos
    live in `blorp/packages/audio/examples/` (compile-checked only by tests,
    run manually via `blorp run`).

---

## Architecture: `blorp/packages/`

### 1. Module roles (`blorp/src/common/syntax/source.brp`)

Extend `ModuleKind` so every policy rule is enforced by exhaustive matching
instead of string/path heuristics:

```blorp
fixed union ModuleKind:
    FoundationTypesModule
    FoundationPreludeModule
    FoundationMethodsModule
    LibraryModule
    InternalLibraryModule
    PackageModule
    InternalPackageModule
    UserModule
```

Role predicates (one authoritative place):
- `is_standard_library(role)`: `FoundationTypesModule | FoundationPreludeModule | FoundationMethodsModule | LibraryModule | InternalLibraryModule`
- `is_library_module(role)`: `LibraryModule | InternalLibraryModule` *(unchanged — keeps `traits.brp:700`'s foundation orphan-rule exemption and stdlib OS builtins in `signatures.brp:1311` strictly inside `standard_library/`)*
- `is_package_module(role)`: `PackageModule | InternalPackageModule`
- `is_readonly_module(role)`: `is_standard_library(role).or(is_package_module(role))` *(used by `lsp/server.brp:1116, 1160, 1220, 1657`, `check/render.brp:364, 1546`, and `check/permissions.brp:4348, 4366`)*

Automatic invariants preserved without special cases:
- **Orphan protection (`traits.brp:700`):** Packages cannot orphan-implement
  traits for `_base` types (only for their own types such as `AudioError` and
  `AudioConfig`).
- **Lazy body checking (`bodies.brp:4102`, `check.brp:165, 179`):** Programs
  importing a package check only the package functions they actually reach,
  while `test_whole_packages.brp` checks every body and audits every
  `builtin(...)` authority across all embedded packages.

### 2. Why `blorp/packages/<pkg>/src/` is the strict trust root

Classifying a normalized path under `packages_root` (`load.brp`):
- Reject overlapping `library_root` and `packages_root` (either root equal to
  or a directory prefix of the other) at `library_layout` construction time.
- A path under `packages_root` gets `PackageModule` / `InternalPackageModule`
  **only** if its relative path matches `<pkg>/src/<rest>.brp`, where:
  - `<pkg>` is a nonempty lowercase ASCII identifier segment (`[a-z][a-z0-9_]*`,
    never starting with `_`, never `.` or `..`);
  - the second segment is literally `src`;
  - `<rest>.brp` is nonempty and ends in `.brp`.
- If any segment in `<rest>` starts with `_`, the role is
  `InternalPackageModule`; otherwise `PackageModule`.
- Any file outside `<pkg>/src/` (including `<pkg>/examples/*.brp` and helpers
  beside `src/`) is classified as `UserModule` and can never declare
  `builtin(...)`. Examples always import the package via bare `import: audio`
  (never relative `../src/audio`).

### 3. Import admission matrix (`blorp/src/common/analysis/load/load.brp`)

The loader derives each package module's owning package name `<pkg>` from its
normalized path under `packages_root` (stored cleanly alongside its role or
projected via `package_name(layout, path) -> Option[String]`):

| Importer \ Target | `_base` | `LibraryModule` | `InternalLibrary` | `PackageModule` | `InternalPackage` (`<target_pkg>`) | `UserModule` |
| --- | --- | --- | --- | --- | --- | --- |
| `standard_library` | ok | ok | ok | **REJECT** | **REJECT** | **REJECT** |
| `packages` (`<pkg>`) | **REJECT** | ok | **REJECT** | ok | ok **only if `<pkg> == <target_pkg>`** | **REJECT** |
| `UserModule` | ok | ok | **REJECT** | ok | **REJECT** | ok |

Relative imports (`./`, `../`) inside a package resolve against the importing
file's normalized path and pass through the exact same `module_role` +
`import_diagnostic` check, closing every `../` escape into another package's
internals, `_base`, `_native_errors`, or user code.

Exact diagnostics:
- Standard library importing from `packages/`:
  - `error: the standard library cannot import from first-party packages`
  - `help: move shared pure logic into standard_library/ instead`
- Package importing `_base`:
  - `error: package modules cannot import _base`
  - `help: remove this import; package modules receive the prelude automatically`
- Package importing `_`-prefixed internal stdlib module:
  - `error: internal standard library modules cannot be imported`
  - `help: use a public standard library module instead`
- User module or another package importing `_`-prefixed internal package module of `<pkg>`:
  - `error: internal package modules cannot be imported`
  - `help: use a public module of package \`<pkg>\` instead`
- Package importing user module:
  - `error: package modules cannot import user modules`
  - `help: move shared code into the package or pass it as a function argument`
- Redundant entry import (`import: audio/audio`):
  - `error: redundant package entry import audio/audio`
  - `help: import audio directly instead of audio/audio`
- Disk-layout leak (`import: audio/src/input` when package `audio` exists):
  - `error: package imports omit \`src/\``
  - `help: write \`audio/input\` instead of \`audio/src/input\``

### 4. Bare import resolution, collision checks, embedding, build & LSP

For a bare `LibraryImport` with segments `[first, ...rest]`:
1. Compute the standard-library stem `<library_root>/<first>/.../<last>`.
2. Compute the package candidate (when `packages` root is active):
   - `[pkg]`: stem `<packages_root>/<pkg>/src/<pkg>` — run `stem_is_ambiguous`
     on this stem too (rejecting `<pkg>/src/<pkg>.brp` beside `<pkg>/src/<pkg>/`)
     before resolving to `<packages_root>/<pkg>/src/<pkg>.brp`.
   - `[pkg, "src", ...tail]` when package `<pkg>` exists -> targeted diagnostic
     above (`package imports omit src/`).
   - `[pkg, pkg]` when package `<pkg>` exists -> redundant entry diagnostic.
   - `[pkg, sub, ...]` -> `<packages_root>/<pkg>/src/<sub>/.../<last>.brp` with
     `stem_is_ambiguous` on each segment inside `src/`.
3. **Top-level collision check:** If `<first>` exists in **both**
   `standard_library` (as `<first>.brp` or `<first>/`) and `packages` (as
   `<first>/src/`), reject immediately:
   - `error: module name \`<first>\` exists in both the standard library and packages`
   - `help: rename the package or standard library module so bare imports are unambiguous`
   `embed_library.brp` runs the same collision check at compiler build time.
4. **Selection & missing-package help:** If `<first>` exists in `packages` (and
   not `standard_library`), load from `packages`. Otherwise load from
   `standard_library`; if the layout uses `NoPackages` and `<first>` matches an
   embedded package name (or any bare import fails under `LibraryDirectory` +
   `NoPackages`), append to the help:
   `"pass --packages-root DIRECTORY to enable packages alongside --library-root"`.
5. **Embedding (`blorp/scripts/embed_library.brp`, `blorp/Makefile`, `test_bootstrap.sh`):**
   - `embed_library` gains an optional `--packages PACKAGES_ROOT` flag
     (`usage: embed_library LIBRARY_ROOT OUTPUT [--packages PACKAGES_ROOT]`).
   - It writes `EMBEDDED_LIBRARY_PATHS` / `embedded_library_file` (unchanged
     for `standard_library/`) AND `EMBEDDED_PACKAGE_PATHS` /
     `embedded_package_file` (empty `[]` / `None` when `--packages` is omitted
     or empty, so P0 lands cleanly before `blorp/packages/` exists on disk).
   - Under `PACKAGES_ROOT`, `embed_library` walks ONLY `<pkg>/src/**/*.brp`
     (ignoring `README.md` and `examples/`) and **rejects any `Symlink`** (file
     or directory) inside `<pkg>/src/` so embed and disk loading cannot diverge.
   - Update `test_embed_library.brp` for the 2 constants / 2 functions, and
     update `test_bootstrap.sh:100` to accept `[ "$#" -ge 2 ] && [ -d "$1" ]`
     plus a test covering `--packages`.
   - In P2b, `blorp/Makefile` updates `$(EMBEDDED_LIBRARY)` prerequisites to
     include `$(shell test -d packages && find packages \( -path 'packages/*/src' -o -path 'packages/*/src/*' \) \( -type d -o -name '*.brp' \))`,
     passes `--packages blorp/packages`, and adds `blorp/packages` to
     `FORMAT_ROOTS` (`Makefile:121`).
6. **CLI, Harness, Fixpoint & Layout:**
   - `PackagesSource`: `EmbeddedPackages | PackagesDirectory(String) | NoPackages`.
   - `blorp compile` and `blorp run` gain `--packages-root DIRECTORY`:
     - Neither flag -> `EmbeddedLibrary` + `EmbeddedPackages`.
     - `--library-root DIR` alone -> `LibraryDirectory(DIR)` + `NoPackages` (so
       minimal custom test libraries stay isolated).
     - `--packages-root DIR` -> `PackagesDirectory(DIR)`.
   - `blorp/test/driver/harness.brp` (for full-library e2e compiles) and
     `scripts/blorp-fixpoint` pass `--packages-root blorp/packages` when
     `blorp/packages` exists, so `fixtures/audio/*` resolve in both local
     `make test` and 7-job CI Seed fixpoint qualification.
7. **LSP & VS Code (`server.brp`, `protocol.brp`, `editor/vscode/extension.js`):**
   - Embedded package paths display as `<packages>/<pkg>/src/...`.
   - Add `package_relative_path(layout, path)` in `load.brp` and the
     `blorp-package:///` URI scheme in `protocol.brp`.
   - Update `server.brp:1116, 1160, 1220, 1657` to check `is_readonly_module()`,
     route `blorp-package:///` in `workspace/textDocumentContent` (`server.brp:566-588`)
     to `embedded_package_file`, advertise `"blorp-package"` in `server.brp`'s
     `initialize` `workspace.textDocumentContent.schemes` capability, and
     register `{ scheme: 'blorp-package', language: 'blorp' }` in
     `editor/vscode/extension.js:20, 65`.
8. **Implicit imports (`assemble.brp:779`):**
   - `UserModule | PackageModule | InternalPackageModule` -> `PreludeSource`
   - `LibraryModule | InternalLibraryModule` -> `MethodsSource` (except `_methods` members)
   - Foundation modules -> `NoSource`

### 5. Builtin domain isolation (`signatures.brp`, `permissions.brp`, `render*.brp`)

- **Strict domain separation (no cross-domain escalation):**
  - Keep `signatures.brp:1311` (`None` / `ImpureEffect(_)`) strictly
    `module.role.is_library_module()` so **no package can ever declare stdlib
    OS builtins** (`fs.*`, `process.*`, `terminal.*`, `console.*`, `clock.*`).
  - Gate package builtins exclusively via explicit `RestrictedBuiltin` variants:
    `AudioNative` requires `module.role.is_package_module()` **and** owning
    package name `"audio"` (carried in `ParsedModuleRow.package_name: Option[String]`).
    - Diagnostic for `BuiltinRestricted(AudioNative)`:
      `error: audio builtin "${label}" is private to first-party package \`audio\``
      `help: import \`audio\` or \`audio/input\` instead of declaring this builtin directly`
  - Update `ImpureBuiltinInUserModule` (`render.brp:1405`) to mention
    `"only in the standard library or its owning first-party package"`.
- **Permission blocks in libraries & packages (`permissions.brp`, `render_permissions.brp:421`):**
  - Reject `allow`/`disallow` whenever `role.is_readonly_module()`.
  - Keep `${word}` intact and distinguish role:
    - Library module: `` "library modules cannot use `${word}`" `` (preserves all existing `test_permissions` assertions!).
    - Package module: `` "package modules cannot use `${word}`" `` / help: `"move \`${word}\` to application code; packages declare their operations and callers grant permissions"`.
- **Non-editable diagnostics (`render.brp:364, 1546`):** Use `is_readonly_module()` so trait/callback hints never tell users to edit package signatures.

---

## Architecture: `blorp/packages/audio`

### 1. Permissions (`blorp/src/common/syntax/permissions.brp`, `parse.brp`)

Add `AudioOutput` and `AudioInput` to `Permission`, `ALL_PERMISSIONS`, and
`PermissionSet` (`audio_output: Bool`, `audio_input: Bool`):
- `with_output` (and `play_frames`) requires `AudioOutput` via
  `audio.open_output`; all operations on the lent `AudioOutput` use `resource`
  authority (Policy 1 — **never** leaking ambient `Clock` permission).
- `with_input` requires `AudioInput` via `audio.open_input`; all operations on
  the lent `AudioInput` use `resource` authority.
- In `parse.brp:2841`, generate the unknown-permission list from
  `ALL_PERMISSIONS` and add a targeted Rule-7 hint when a user guesses `Audio`
  or `audio`:
  - `help: audio playback and capture have separate permissions; write AudioOutput for playback or AudioInput for capture`
- Naming note: naming both the permission and the lent resource `AudioOutput` /
  `AudioInput` follows `allow Terminal:` + `resource union Terminal`
  (`standard_library/terminal.brp:238`); permissions live in a closed syntactic
  namespace with zero clash.

### 2. Public API (`blorp/packages/audio/src/audio.brp` and v2 `input.brp`)

```blorp
-- blorp/packages/audio/src/audio.brp (v1: Landing P2b)
import:
    time: Duration

fixed record AudioConfig {
    sample_rate: Int,     -- requested Hz (8000..384000), e.g. 48000
    channels: Int,        -- 1 (mono) .. 8, typically 1 or 2; actual always matches requested
    buffer_frames: Int    -- ring capacity in frames (1..1048576; rounded up to power of two >= 64)
}

DEFAULT_AUDIO_CONFIG: AudioConfig = {
    sample_rate = 48000,
    channels = 2,
    buffer_frames = 2048
}

implements Stringable for AudioConfig:
    pure func to_string(value: Self) -> String:
        "${value.sample_rate} Hz, ${value.channels} ch, ${value.buffer_frames} frames"

implements Hashable for AudioConfig: ...

-- Overflow-safe conversion of a Duration to frame count at config.sample_rate
-- (negative durations give 0).
pure func frames_for_duration(config: AudioConfig, span: Duration) -> Int

-- Exact open-time error union (post-open disconnects are observed via is_connected()).
fixed union AudioError:
    NoDevice
    PermissionDenied
    UnsupportedConfig
    DeviceBusy
    BackendError(Int)

implements Stringable for AudioError:
    pure func to_string(value: Self) -> String:
        match value:
            NoDevice: "no audio device available"
            PermissionDenied: "audio device permission denied"
            UnsupportedConfig: "unsupported audio configuration (sample rate 8000..384000, channels 1..8, buffer frames 1..1048576)"
            DeviceBusy: "audio device is busy"
            BackendError(code): "audio backend error (${code})"

-- Policy 1 lent resource: cannot escape with_output or enter concurrent tasks.
resource union AudioOutput:
    private Underlying(Int)

-- Scoped callback (valid Blorp syntax: inferred type parameter, no `func` keyword,
-- `scoped` so callers can nest inside with_input / with_reader / with_raw_mode).
-- Closes promptly on exit without draining; call output.drain() to wait for queued audio.
func with_output(
    requested: AudioConfig,
    body: scoped (AudioOutput) -> result
) -> Result[result, AudioError]

-- Convenience one-shot helper: opens output, streams all complete frames, drains, and closes.
func play_frames(requested: AudioConfig, samples: List[Float32]) -> Result[Void, AudioError]

-- All stream operations use `resource` authority (no ambient permission needed).
-- Unit contract: `samples` is interleaved Float32 (`frames * channels` samples);
-- frame queries and push_frames's return count are in frames.
func config(output: AudioOutput) -> AudioConfig
func writable_frames(output: AudioOutput) -> Int
func queued_frames(output: AudioOutput) -> Int
func underruns(output: AudioOutput) -> Int
func is_connected(output: AudioOutput) -> Bool
func push_frames(output: AudioOutput, samples: List[Float32]) -> Int
func pause(output: AudioOutput) -> Void
func resume(output: AudioOutput) -> Void
func clear(output: AudioOutput) -> Void

-- O(N) zero-copy streaming write (uses native offset + resource wait; requires no Clock).
-- Stops cleanly without hanging if the device disconnects or is paused.
func write_frames(output: AudioOutput, samples: List[Float32]) -> Void

-- Waits until queued_frames(output) == 0; returns immediately if disconnected or paused.
func drain(output: AudioOutput) -> Void
```

```blorp
-- blorp/packages/audio/src/input.brp (v2: Landing P3, symmetric capture)
import:
    ./audio: AudioConfig, AudioError

resource union AudioInput:
    private Underlying(Int)

func with_input(
    requested: AudioConfig,
    body: scoped (AudioInput) -> result
) -> Result[result, AudioError]

func config(input: AudioInput) -> AudioConfig
func readable_frames(input: AudioInput) -> Int
func overruns(input: AudioInput) -> Int
func is_connected(input: AudioInput) -> Bool
func pull_frames(input: AudioInput, max_frames: Int) -> List[Float32]
func pause(input: AudioInput) -> Void
func resume(input: AudioInput) -> Void
func clear(input: AudioInput) -> Void
func read_frames(input: AudioInput, frame_count: Int) -> List[Float32]
```

**Why `audio/input` is a sibling module:** Blorp allows one function of a name
per module, while UFCS dispatches same-named methods from separate modules by
receiver type. Putting `AudioInput` in `audio/input.brp` lets callers importing
both `audio` and `audio/input` call `out.config()`, `in.config()`, `out.pause()`,
`in.pause()`, `out.clear()`, `in.clear()`, `out.is_connected()`, and
`in.is_connected()` without clashes.

### 3. Compiler IR, Builtin Labels & C Runtime (`runtime/audio.brp`)

#### Compiler IR representation (P1)
Instead of cramming non-`Result` operations and `List[Float32]` into
`SystemOperation`, add a dedicated `AudioOperation` enum wired explicitly
through `syntax.brp` (`AudioBuiltin(AudioOperation)`), `builtins.brp`
(`AudioCall(AudioOperation)`, `AudioOpenOutput(DesignatedResult[VariantInstanceId])`,
`AudioIsConnected(DesignatedBool[VariantInstanceId])`, and
`AudioWaitOutput(DesignatedBool[VariantInstanceId])`),
`signatures.brp` (`RestrictedBuiltin.AudioNative`), `specialize.brp`, `lower`,
`own`, `verify`, `evaluate.brp` (unhosted), `permissions.brp:runtime_op_as_parsed`,
and `emit.brp` (`needs_posix = True` whenever any audio op is used):

| Label | Authority | Signature | Blocking class |
| --- | --- | --- | --- |
| `audio.open_output` | `AudioOutput` | `(Int, Int, Int) -> Result[Int, Int]` | Blocking OS open |
| `audio.close_output` | `resource` | `(Int) -> Void` | Blocking OS stop/join |
| `audio.output_sample_rate` | `resource` | `(Int) -> Int` | InPlace (atomic/const) |
| `audio.output_channels` | `resource` | `(Int) -> Int` | InPlace (atomic/const) |
| `audio.output_buffer_frames` | `resource` | `(Int) -> Int` | InPlace (atomic/const) |
| `audio.writable_frames` | `resource` | `(Int) -> Int` | InPlace (atomic) |
| `audio.queued_frames` | `resource` | `(Int) -> Int` | InPlace (atomic) |
| `audio.underruns` | `resource` | `(Int) -> Int` | InPlace (atomic) |
| `audio.is_connected` | `resource` | `(Int) -> Bool` *(carries `DesignatedBool`)* | InPlace (atomic) |
| `audio.push_frames` | `resource` | `(Int, List[Float32], Int) -> Int` *(handle, samples, frame_offset)* | InPlace (lock-free copy) |
| `audio.wait_output` | `resource` | `(Int) -> Bool` *(carries `DesignatedBool`; waits <= 5 ms for ring room; returns `True` whenever `connected && !paused` even if the 5 ms wait elapsed before a hardware callback freed space, and `False` only when `!connected || paused` or stale handle)* | Blocking wait |
| `audio.drain_output` | `resource` | `(Int) -> Void` *(waits until queued == 0 or disconnected/paused)* | Blocking wait |
| `audio.pause_output` | `resource` | `(Int) -> Void` | InPlace (atomic) |
| `audio.resume_output` | `resource` | `(Int) -> Void` | InPlace (atomic) |
| `audio.clear_output` | `resource` | `(Int) -> Void` | InPlace (atomic) |

*(Every audio builtin is impure `func`. `audio.is_connected` and
`audio.wait_output` carry `DesignatedBool[VariantInstanceId]` and emit via
statement dispatch, never `c_callable`.)*

#### Modular C runtime emission (`blorp/src/common/codegen/runtime/audio.brp`)
Split into **three** composable fragments so `invalid_config.brp` never sees an
incomplete `struct blorp_l_0_f32` and `audio_suite.brp` tests the ring buffer
with zero `-framework AudioToolbox` flag:
1. **`AUDIO_RING_RUNTIME`** (pure C11, self-includes `<stdlib.h>`, `<stdint.h>`,
   `<stdatomic.h>`, `<string.h>`, `<pthread.h>`, `<time.h>`):
   - Lock-free SPSC ring buffer using unsigned **`_Atomic uint64_t`** counters
     (`written_frames`, `read_frames`, `clear_target`, `underruns`) for UB-free
     power-of-two mask arithmetic (`(written + f) & mask`).
   - Config validation (`sample_rate` in `8000..384000`, `channels` in `1..8`,
     `buffer_frames` in `1..1048576` -> `Err(UnsupportedConfig)` outside those
     ranges; `buffer_frames` rounded up to power of two `>= 64`).
   - Generation-tagged handle table (capacity `64`, handle id =
     `(int64_t)(((uint64_t)gen << 8) | (uint64_t)slot)` with `gen` wrapped in
     `[1, (uint64_t)(INT64_MAX >> 8)]` so shifting stays strictly unsigned and
     UBSan-clean, returning `DeviceBusy` (`4`) when full). The table mutex is
     held **only** to claim/detach a slot pointer — never across blocking OS
     open/stop/join! Stale handles fail safely (no-op / `0` / `False`) with
     zero ABA risk.
   - `blorp_audio_ring_push_raw(ring, const float *data, int64_t sample_count, int64_t frame_offset)`
     (checks `frame_offset >= 0`, ignores trailing partial frames, copies up to
     `room` frames, releases `written_frames`).
   - `blorp_audio_ring_fill(ring, float *dest, int64_t wanted)` (checks
     `clear_target` first to advance `read_frames`, zero-fills when paused,
     copies available frames + zero-fills underruns + increments `underruns`,
     releases `read_frames`).
   - `clear()` contract: sets `clear_target = written_frames` (`release`).
     `queued_frames()` immediately reads `0` (`written - max(read, clear_target)`),
     while `writable_frames()` stays `capacity - (written - read)` until the
     consumer advances `read_frames` past `clear_target` (documenting clearly
     that space reclamation is asynchronous on the next audio callback; strictly
     SPSC, zero mutex on the audio thread).
2. **`AUDIO_BACKEND_RUNTIME`** (`#ifdef __APPLE__` / `#elif defined(__linux__)` / `#else`):
   - **macOS (`AudioToolbox`):**
     - `#include <AudioToolbox/AudioToolbox.h>` (verified **0 warnings** under
       full `PROCESS_POSIX_PRELUDE` + `-std=c11 -Wall -Wextra -Werror -pedantic`
       on `Darwin 25.6.0 arm64` / `Apple clang 21.0.0`).
     - Open `kAudioUnitType_Output` / `kAudioUnitSubType_DefaultOutput`; set
       interleaved float32 `StreamFormat` on `Input` scope element 0;
       `AudioUnitInitialize`; query back `StreamFormat` and **verify**
       `actual.mChannelsPerFrame == requested.channels` and
       `!(actual.mFormatFlags & kAudioFormatFlagIsNonInterleaved)` **before**
       allocating `out->samples` (failing with `UnsupportedConfig` otherwise).
     - In `render_callback`: verify `io_data && io_data->mNumberBuffers == 1 &&
       io_data->mBuffers[0].mData && (size_t)io_data->mBuffers[0].mDataByteSize
       >= (size_t)wanted * (size_t)channels * sizeof(float)` before writing.
     - Register `AudioUnitAddPropertyListener` on
       `kAudioOutputUnitProperty_IsRunning`: inside the listener, query
       `UInt32 is_running = 0` via `AudioUnitGetProperty(unit,
       kAudioOutputUnitProperty_IsRunning, kAudioUnitScope_Global, 0,
       &is_running, &size)` and store `connected = 0` (`release`) **only** when
       `is_running == 0` (ignoring the `is_running == 1` start notification).
       In `close_output`, call `AudioUnitRemovePropertyListenerWithUserData`
       **before** `AudioOutputUnitStop` -> `AudioUnitUninitialize` ->
       `AudioComponentInstanceDispose` -> `free`.
     - Map known CoreAudio `OSStatus` errors explicitly
       (`kAudioFormatUnsupportedDataFormatError` -> `3` `UnsupportedConfig`,
       `kAudioHardwareBadDeviceError` -> `1` `NoDevice`); pass any other code
       losslessly as `BackendError(code)`.
   - **Linux (`dlopen("libasound.so.2", RTLD_NOW)`):**
     - `#include <dlfcn.h>` and `#include <signal.h>`.
     - Guard one-time `dlopen`/`dlsym` init with `pthread_once`; load function
       pointers via `memcpy(&fn, &sym, sizeof fn)` (strictly ISO C11
       `-Wpedantic` clean).
     - Open `"default"` PCM with **`SND_PCM_NONBLOCK`**, set
       `SND_PCM_ACCESS_RW_INTERLEAVED`, native-endian `SND_PCM_FORMAT_FLOAT`,
       exact `channels` (fail `UnsupportedConfig` if hardware differs), nearest
       `sample_rate`, and bounded period (`256` frames) / buffer (`1024` frames)
       sizes. Close `pcm` on every error path and map `-EINVAL` ->
       `UnsupportedConfig`, `-EBUSY` -> `DeviceBusy`, `-EACCES`/`-EPERM` ->
       `PermissionDenied`, `-ENOENT`/`-ENODEV` -> `NoDevice`.
     - Spawn worker thread with all signals blocked (`pthread_sigmask` before
       `pthread_create`, restored in caller after).
     - Worker loop (prevents `pthread_join` deadlock!): check
       `atomic_load(&stop, acquire)` on every iteration, fill `256` frames via
       `blorp_audio_ring_fill`, and loop writing remaining frames via
       `snd_pcm_writei`:
       - on `-EAGAIN`: call `snd_pcm_wait(pcm, 20)` (routing any negative
         return through the same `-EINTR`/`-EPIPE`/`-ESTRPIPE`/`-ENODEV`
         recovery path below) and re-check `stop`;
       - on `-EINTR`: retry immediately;
       - on `-EPIPE`: call `snd_pcm_prepare` and retry;
       - on `-ESTRPIPE`: loop `snd_pcm_resume`, sleeping 10 ms between `-EAGAIN`
         while checking `stop`, falling back to `snd_pcm_prepare`;
       - on `-ENODEV` or fatal error: store `connected = 0` (`release`) and exit
         the worker loop cleanly.
     - `close_output`: store `stop = 1` (`release`) -> `pthread_join` (guaranteed
       prompt return within <= 20 ms without touching `snd_pcm_t` concurrently!)
       -> `snd_pcm_drop` + `snd_pcm_close` -> `free`.
   - **Other platforms:** `open_output` returns `NoDevice` (`1`).
   - **P3 Capture (`AudioInput`) symmetry note:** On capture, roles reverse
     (OS thread is producer writing `written_frames`, Blorp is consumer writing
     `read_frames`, so `clear()` advances `read_frames` directly without
     `clear_target`). macOS `AudioQueueNewInput` allocates 4 buffers, gates
     re-enqueue on `!atomic_load(&stopping, acquire)`, and calls synchronous
     `AudioQueueStop(q, true)` before `AudioQueueDispose(q, true)` + `free`.
3. **`audio_push_frames_runtime(native_lists.float32s)`** (emitted **after
   `aggregates`** ONLY when `AudioPushFrames` is reached, mirroring
   `string_to_bytes_runtime` at `emit.brp:5659`): a 5-line adapter unwrapping
   `struct blorp_l_0_f32 *` and forwarding `(list->values, list->length, offset)`
   to `blorp_audio_ring_push_raw`.

**Closed error protocol (`blorp/packages/audio/src/_protocol.brp`):**
- `1`: `NoDevice`
- `2`: `PermissionDenied`
- `3`: `UnsupportedConfig`
- `4`: `DeviceBusy`
- Any other code (`code <= 0` or `code > 4`): `BackendError(code)` (losslessly
  carries both negative ALSA/`OSStatus` codes and positive CoreAudio FourCC
  codes like `1718449215`!).

### 4. Conditional Link Flags (`emit.brp`, `generate_c.brp`, `run_command.brp`, `harness.brp`)

- `emit` tracks `audio_output: Bool` (and `audio_push_frames: Bool`) in
  `RuntimeRequirements`.
- `generate_c.brp` adds `fixed record LinkRequirements { audio: Bool }`,
  `record GeneratedProgram { c_source: String, links: LinkRequirements }`, and
  `generate_program_with_release` (`generate_c_with_release` stays a wrapper).
- When `links.audio` is `True` (and **only** when `True`, keeping every
  non-audio `.c` file byte-identical):
  - `emit` prepends `/* blorp-link-macos: -framework AudioToolbox */` on line 1.
  - `blorp run` runs `uname -s` (only when `links.audio` is `True`) and appends
    `-framework AudioToolbox` on `Darwin` and `-ldl` on `Linux`.
  - `blorp/test/driver/harness.brp` inspects line 1 of generated e2e `.c` files
    and appends `-framework AudioToolbox` on `Darwin` and `-ldl` on `Linux`.
  - `blorp/README.md` and `blorp help compile` document `-framework AudioToolbox`
    on macOS (and `-ldl` on older Linux) for manual `blorp compile` + `cc`,
    noting that `blorp run` handles platform link flags automatically.

---

## Pure `wav` (`blorp/standard_library/wav.brp`)

Zero compiler changes, zero OS dependency, zero prelude cost (explicit import
`import: wav: ...`):

```blorp
import:
    _base: Int, UInt8, Int32, Float32, String, List, Bool, Option, Result, Stringable
    binary: Bytes methods
    bytes: Bytes, from_list, to_list
    float32: Float32 methods, float32_from_bits
    int: Int methods
    time: Duration, nanoseconds

private_create record WavAudio {
    sample_rate: Int,
    channels: Int,
    samples: List[Float32]    -- interleaved, normalized [-1.0, 1.0]
}

fixed union WavError:
    TruncatedHeader
    NotRiffWave
    MissingFmtChunk
    DuplicateFmtChunk
    MissingDataChunk
    TruncatedData
    UnsupportedFormat(Int)    -- tag other than 1 (PCM), 3 (IEEE float), or 0xFFFE PCM/float extensible
    UnsupportedBitDepth(Int)  -- outside 8/16/24/32 PCM or 32 IEEE float
    InvalidSampleRate(Int)
    InvalidChannelCount(Int)
    MisalignedData
    TooLarge

implements Stringable for WavError: ...   -- actionable messages with exact bounds

pure func wav_audio(sample_rate: Int, channels: Int, samples: List[Float32]) -> Result[WavAudio, WavError]
pure func decode(data: Bytes) -> Result[WavAudio, WavError]
pure func encode_pcm16(audio: WavAudio) -> Result[Bytes, WavError]
pure func encode_float32(audio: WavAudio) -> Result[Bytes, WavError]
pure func frame_count(audio: WavAudio) -> Int
pure func duration(audio: WavAudio) -> Duration
```

**Exact parsing & encoding rules (safe on arbitrary untrusted `Bytes`):**
- All RIFF integers are read with `binary`'s checked `Bytes` readers
  (`uint16_le_at`, `uint32_le_at`, ...), and a missing read is an explicit
  `Err`; writes use `binary`'s `append_*_le`.
- Header requires `>= 12` bytes (`"RIFF"` + `riff_size >= 4` + `"WAVE"`).
  Set `limit = min(data.length(), 8 + riff_size)`.
- Walk chunks from offset 12 while `offset + 8 <= limit`:
  - Validate **`chunk_size <= limit - (offset + 8)`** (strictly bounded by
    RIFF `limit`, overflow-safe subtraction; else `Err(TruncatedData)`).
  - `fmt `: reject duplicate `fmt ` before `data` (`Err(DuplicateFmtChunk)`);
    require `chunk_size >= 16`; support tag `1` (PCM 8/16/24/32), tag `3`
    (IEEE float 32), and **`0xFFFE` (`WAVE_FORMAT_EXTENSIBLE`)** when
    `chunk_size >= 40`, `cbSize >= 22`, `valid_bits_per_sample == 0 ||
    valid_bits_per_sample <= bits_per_sample` (else `UnsupportedBitDepth`), and
    its 16-byte `SubFormat` GUID matches standard PCM or IEEE float — always
    striding and normalizing by the `bits_per_sample` container width (samples
    are MSB-aligned per Microsoft's `WAVE_FORMAT_EXTENSIBLE` spec). Validate
    `channels >= 1`, `sample_rate >= 1`, and
    `block_align == channels * (bits_per_sample / 8)` (`MisalignedData`).
  - `data`: requires prior `fmt ` (`MissingFmtChunk`), `chunk_size % block_align == 0`
    (`MisalignedData`), decodes samples and stops after the first `data` chunk.
  - Unknown chunks (`JUNK`, `LIST`, `INFO`, `fact`, etc.): skip
    `chunk_size + (chunk_size % 2)` clamped to `limit`.
- Decode normalization:
  - PCM 8-bit unsigned (`0..255`): `(u8.to_int() - 128).to_float32() / 128.0`
  - PCM 16-bit signed (`-32768..32767`): `s16.to_float32() / 32768.0`
  - PCM 24-bit signed (sign-extended): `s24.to_float32() / 8388608.0`
  - PCM 32-bit signed: `s32.to_float32() / 2147483648.0`
  - IEEE float 32-bit: exact via `float32_from_bits(u32_le)`
- Encode header & sample bounds (`encode_pcm16` / `encode_float32`):
  - `wav_audio` owns the width-independent limits: `1 <= channels <= 65535`,
    `1 <= sample_rate <= 4294967295`, `samples.length() % channels == 0`.
    The encoders then validate by division **before** multiplying (Blorp `Int`
    wraps mod 2^64):
    **`channels <= 65535 / bytes_per_sample`** (`InvalidChannelCount`, then
    compute `block_align = channels * bytes_per_sample`),
    **`sample_rate <= 4294967295 / block_align`** (`InvalidSampleRate`, then
    compute `byte_rate = sample_rate * block_align`), and
    `samples.length() <= (4294967295 - 36) / bytes_per_sample` (`TooLarge`).
  - `encode_pcm16`: `NaN -> 0`; clamp every non-NaN value (including `+inf -> 1.0`,
    `-inf -> -1.0`) to `[-1.0, 1.0]`; scale by 32768, as decoding does,
    `(clamped * 32768.0).round()`, clamped to `[-32768, 32767]`, so a
    decoded PCM16 file encodes back to the same samples; written with
    `binary`'s `append_int16_le`.
  - `encode_float32`: exact `sample.to_bits()` written with `binary`'s
    `append_int32_le`.
- `frame_count`: `samples.length() / channels`.
- `duration`: `seconds(frames / rate) + nanoseconds((frames % rate) * 10^9 / rate)`;
  the remainder is below the rate (at most 2^32 - 1), so the product stays
  below `INT_MAX`, and `seconds` saturates.

---

## Staged Landings & Ceilings

Each landing rebases onto `origin/main`, passes independent `code-reviewer`,
full `make -C blorp test`, and (for compiler/bootstrap/package landings) 7-job
branch CI including 3-platform Seed fixpoint proof.

| Landing | Scope | Production line ceiling | Self-compile cost ceiling |
| --- | --- | --- | --- |
| **W0** *(done)* | `standard_library/wav.brp` + `test_wav.brp` + `wav/round_trip.brp` e2e + `standard_library/README.md` + `test_permissions_audit.brp` (49 -> 50) | library `<= +400` net (`+400`); compiler `+0` | fixed-input C identical, allocs `+0`, insns `+0.0592%`; `effects/hello.brp` `+0` allocs |
| **P0** *(done)* | Compiler `blorp/packages/` mechanism (`ModuleKind`, `is_readonly_module`, `load.brp`, `assemble.brp`, `signatures.brp`, `permissions.brp`, `render*.brp`, `embed_library.brp`, `test_embed_library.brp`, `test_bootstrap.sh`, CLI `--packages-root`, `harness.brp`, `scripts/blorp-fixpoint`, LSP `blorp-package:///` + `editor/vscode/extension.js`, `blorp/README.md`) | compiler `<= +960` net (`+940`; raised from `+450` estimate by Keith 2026-12-06) | fixed-input C identical, allocs `+0`, insns `+0.0439%`, stage-2 C identical & `+0` allocs; `effects/hello.brp` `+0` allocs |
| **P1** *(done)* | Compiler `AudioOutput`/`AudioInput` permissions + `parse.brp` hint, `AudioOperation` IR & 15 `audio.*` output builtins (`AudioNative` gated to package `"audio"`), modular `AUDIO_RING_RUNTIME` + `AUDIO_BACKEND_RUNTIME` + post-`aggregates` `audio_push_frames_runtime`, `LinkRequirements` + conditional `-framework AudioToolbox` / `-ldl` in `blorp run` & `harness.brp`, direct-C `audio_suite.brp`, `blorp/README.md` | compiler `<= +980` net (`+967`; revised from `+700` after growth audit, Keith 2026-12-06) | fixed-input C identical, allocs `+0`, insns `-0.0384%`, stage-2 C identical & `+0` allocs; `effects/hello.brp` `+0` allocs |
| **P2a** *(done)* | Seed rotation (`blorp/bootstrap.env` pinned to `blorp-seed-f77c1758cadd`, commit `ce6291b31`) | `bootstrap.env` only (`+5 −5`) | `test_bootstrap.sh` + `scripts/blorp-fixpoint --prove` + `make test` + 7-job CI |
| **P2b** *(done)* | Create `blorp/packages/README.md`, `blorp/packages/audio/README.md`, `blorp/packages/audio/src/{audio,_protocol}.brp`, `blorp/packages/audio/examples/{tone,streaming_arpeggio,play_wav}.brp`, `blorp/Makefile` (`--packages` + `find` prereqs + `FORMAT_ROOTS`), `test_packages/` + silent `audio` e2e + compile-only demo checks + `NEXT.md` | packages `<= +320` net (`+313`, excluding `examples/`); compiler `+0` | fixed-input C identical & `+0` allocs (`+0.0380%` insns), stage-2 C identical & `-0.0183%` insns; `effects/hello.brp` `+0` allocs (`--library-root`), `+31` allocs embedded default (`packages_active` activation), C identical |
| **P3a** *(done)* | Incremental `AudioInput` capture compiler builtins + C11 capture ring & CoreAudio `AudioQueueNewInput` / ALSA capture runtime + direct-C capture tests (`AudioDirection`/`AudioBooleanOperation` IR, 13 `audio.*` input builtins, direction-tagged handle table, `audio_pull_frames_runtime`, `native_jobs.brp` input wait shapes, `README.md`, `grammar.ebnf`) | compiler `<= +400` net (`+365`) | fixed-input C identical, allocs `+0`, insns `-0.0106%`, stage-2 C identical & `+0` allocs (`-0.0085%` insns); `effects/hello.brp` `+0` allocs |
| **P3b** | Seed rotation + `blorp/packages/audio/src/input.brp` + `examples/record_playback.brp` + silent `audio/input` e2e & package tests | package `<= +220` net; compiler `+0` | fixed-input C identical, hello world `+0` allocs |

---

## Testing Strategy & Mutation Oracles

### Tier 1 — Automated Tests in `make -C blorp test` (100% silent, zero hardware)

1. **W0 (`wav`):**
   - Unit tests (`test_standard_library/test_wav.brp`): decode PCM 8/16/24/32,
     IEEE float32, and `WAVE_FORMAT_EXTENSIBLE` PCM/float; encode PCM16 &
     float32 (including negative samples, `±inf`, `NaN`); `frame_count` &
     `duration`; unknown chunk skipping + odd pad bytes; duplicate `fmt `;
     oversized `chunk_size = 0xFFFFFFFF`; trailing bytes past `riff_size`;
     `block_align > 65535` and `byte_rate > 0xFFFFFFFF` encode rejections; and
     exact `WavError.to_string` checks.
   - E2E (`fixtures/wav/round_trip.brp`): synthesize pure `List[Float32]` sine
     wave, encode/decode PCM16 and float32 under ASan/UBSan + strict leak check.
   - **Mutation oracles:** drop RIFF odd-pad-byte step -> odd-sized `JUNK` test
     fails; drop `block_align <= 65535` check -> `channels = 40000` encode test
     fails.
2. **P0 (`blorp/packages/`):**
   - Load/check/LSP tests covering the entire import matrix, overlapping roots,
     symlinks under `src/`, `examples/` classified as `UserModule`, `allow`/
     `disallow` in packages (`"package modules cannot use \`allow\`"`), stdlib
     builtins still banned in packages, bare-name collision (in both
     `embed_library` and `load.brp`), `audio/audio`, `audio/src/input`,
     `NoPackages` `--packages-root` hint, and LSP `blorp-package:///` virtual
     document serving.
   - **Mutation oracle:** remove `is_standard_library` -> `PackageModule`
     rejection -> stdlib-imports-package test fails.
3. **P1 (`AudioOutput`/`AudioInput` + `AUDIO_*_RUNTIME` + linking):**
   - Permission tests: `AudioOutput` and `AudioInput` parse, format, propagate,
     never satisfy each other, and `allow Audio:` emits the Rule-7 hint.
   - Builtin/emit tests: all 15 `audio.*` labels rejected in `UserModule`,
     `standard_library/`, and non-`audio` packages; `AUDIO_RING_RUNTIME` /
     `AUDIO_BACKEND_RUNTIME` / `audio_push_frames_runtime` / header link
     comment emitted strictly on demand (verifying `open_output` alone compiles
     without `struct blorp_l_0_f32`).
   - Direct-C runtime suite (`test_runtime/audio_suite.brp`, zero hardware,
     compiles `AUDIO_RING_RUNTIME` only with zero framework flags): push/fill
     wrap-around, `frame_offset`, partial trailing frames, `writable_frames`,
     `queued_frames`, race-free `clear_target`, `pause`/`resume`, underrun
     zero-fill, config bounds (`buffer_frames` `0`, `1`, `1048576`, `1048577`),
     generation-tagged stale handle safety, full handle table (`DeviceBusy`),
     and a 2-thread SPSC stress test with a simulated C consumer thread.
   - **Mutation oracles:** drop `clear_target` in `fill()` -> clear test fails;
     relax `AudioNative` to `is_library_module` -> stdlib rejection fails.
4. **P2b (`blorp/packages/audio`):**
   - Whole-package check + permission audit (`test_packages/`).
   - Silent e2e (`fixtures/audio/invalid_config.brp`): compiles, links real
     `-framework AudioToolbox` on macOS and `-ldl` on Linux, runs under
     ASan/UBSan + strict leak check, asserts `Err(UnsupportedConfig)` for
     invalid configs without ever opening OS audio hardware; 0 leaks.
   - Rejection e2e: missing `allow AudioOutput:`, `disallow AudioOutput:`, and
     lent `AudioOutput` escaping callback or entering `concurrent:`.
   - Compile-only check on `blorp/packages/audio/examples/*.brp` (never runs).

### Tier 2 — Runnable Manual Demos (`blorp/packages/audio/examples/`, NOT run by `make test`)

1. **`tone.brp`** — plays a 0.5 s 440 Hz stereo sine wave with fade-in/out
   envelope via `with_output` + `write_frames` + `drain`, printing `config()`
   and `underruns()`.
2. **`streaming_arpeggio.brp`** — non-blocking frame loop using
   `writable_frames()` + `push_frames()`, demonstrating `pause()`, `resume()`,
   and `clear()`.
3. **`play_wav.brp`** — decodes a `.wav` path from CLI args (or a generated
   in-memory stereo `.wav` when run with no args) via `standard_library/wav` and
   plays it via `play_frames` / `with_output`.
4. **`record_playback.brp`** *(added in P3)* — records 2 seconds via
   `audio/input`'s `with_input` (`allow AudioInput:`), optionally saves a `.wav`,
   and plays it back via `audio.with_output` (`allow AudioOutput:`).

---

## Settled Trade-Offs (Keith, 2026-12-05: `1. ok`, `2. BackendError(Int)`, `3. unified WavError`)

1. **`with_output` signature & `play_frames` helper:** `with_output` returns
   `Result[result, AudioError]` directly (no `on_error` adapter lambda since
   close and stream ops are infallible), closes promptly without blocking,
   pairs with explicit `output.drain()`, and provides the 4-line
   `play_frames(config, samples)` one-shot helper.
2. **`AudioError.BackendError(Int)`:** Reflects CoreAudio `OSStatus` / ALSA
   backend codes rather than POSIX `errno`.
3. **Unified `WavError`:** Keeps decode+encode pipelines composable with `?=`
   without `.map_err` (12 variants total).

---

## W0 results

**Provenance**
- Host: `Darwin 25.6.0 arm64`
- C compiler: `Apple clang version 21.0.0 (clang-2100.3.34.2)`
- Pinned seed: `blorp-seed-5f58c6a59213` (`5f58c6a59213d7b597a4516b43b32708bb07a357`)
- Base revision: `87fb558e8` (`87fb558e855ab458bdfbe19adf25a25be3ac7697`)
- Self-compile command: `blorp/scripts/self-compile-cost 87fb558e8 HEAD --rounds 3` (measured on `99f47428c`, with `+0` changes under `blorp/src/`)
- Raw samples directory: `blorp/build/self-compile-cost/87fb558e8-99f47428c/run-09r77hy0`

**Self-compile cost (`--rounds 3`, `-O2` default)**

| Metric | Base (`87fb558e8`) | Candidate | Delta |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | `15,515,805` | `15,515,805` | `+0` (`+0.0000%`) |
| Fixed-input peak heap (bytes) | `225,163,150` | `225,163,150` | `+0` (`+0.0000%`) |
| Fixed-input instructions (median of 3) | `15,514,652,902` | `15,523,833,064` | `+0.0592%` |
| Own-source allocations | `15,515,805` | `15,516,654` | `+849` (`+0.0055%`) |
| Own-source peak heap (bytes) | `225,163,149` | `225,199,940` | `+36,791` (`+0.0163%`) |
| Own-source instructions (median of 3) | `15,511,153,892` | `15,524,282,853` | `+0.0846%` |

- Fixed-input C identity: **identical** (`base 1831080389957575`, `candidate 1831080389957575`).
- Raw instruction samples (`run-09r77hy0/fixed-input-instructions.txt`):
  - base: `15,512,838,990`, `15,514,652,902`, `15,515,486,379`
  - candidate: `15,544,952,709`, `15,523,833,064`, `15,512,936,390`
- Raw instruction samples (`run-09r77hy0/own-source-instructions.txt`):
  - base: `15,511,153,892`, `15,519,302,910`, `15,506,466,080`
  - candidate: `15,520,030,117`, `15,530,755,592`, `15,524,282,853`

**Matched non-WAV fixture check (`blorp/test/test_compile/fixtures/effects/hello.brp`)**
- Base `87fb558e8` `--library-root`: `48,110` allocs (`0` leaked), peak heap `1,845,705` bytes
- Candidate `--library-root`: `48,110` allocs (`0` leaked, **`+0` allocs**), peak heap `1,845,048` bytes
- Emitted C SHA-256: **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`)

**E2E fixture compile ceiling (`blorp/test/test_compile/fixtures/wav/round_trip.brp`, 3 serial runs)**
- Compile allocations: `150,276`, `150,275`, `150,275` (median `150,275` -> `+15%` ceiling `172,817`)
- Compile retired instructions: `266,304,332`, `247,014,307`, `246,941,967` (median `247,014,307` -> `+15%` ceiling `284,066,454`)
- Runtime strict leak check: `17` allocs, `17` releases, `0` leaked, `0` bytes (under ASan + UBSan)

**Line counts**
- Production: `blorp/standard_library/wav.brp` `+400` net (ceiling `<= +400`); `blorp/src/` `+0`
- Documentation: `blorp/standard_library/README.md` `+38`; `blorp/PACKAGES_AUDIO_PLAN.md` W0 results update
- Tests (`+966 / -2`): `test_standard_library/test_wav.brp` `+818`, `test_compile/fixtures/wav/round_trip.brp` `+101`, `test_compile/wav.brp` `+38`, `test/driver/driver.brp` `+7`, `test_standard_library/test_permissions_audit.brp` `+2 / -2`

**Mutation oracles (both verified failing before restoring)**
1. Dropped RIFF odd-pad-byte step (`+ chunk_size % 2`) in `decode`: `test_wav` failed `unknown chunks, odd pad byte and stop after first data` (1 of 13 failed).
2. Dropped `channels > UINT16_MAX / width` bound in `header`: `test_wav` failed `encode rejections and overflow bounds` (1 of 13 failed).

**Code review**
- Independent review returned 0 blockers, 2 should-fixes (`TruncatedData.to_string()` wording, full W0 results provenance in this plan), and 3 nits (`encoding_of` container width before `valid > bits` check, short-circuit `size < 40` before reading `cbSize` in `parse_tag`, and documenting `mask = 2^29` in `duration`); all 5 folded into the landing commit and re-gated with `make -C blorp test`.

---

## P0 results

**Approved production budget revision**
- Original ceiling: `<= +450` net lines (uncompiled sketch estimate; growth-audit trigger).
- Initial implementation reached `+1,040` net lines across `blorp/src/` + `blorp/scripts/` and triggered a growth audit.
- Three clean cuts removed `-102` net lines (bringing production net growth to `+938`):
  1. Shared `is_package_identifier` in `blorp/src/common/utils/text.brp` (removed duplication between `load.brp` and `embed_library.brp`).
  2. Deduplicated `LibraryFile`/`PackageFile` virtual-document arms in `blorp/src/lsp/server.brp` (`ReadonlyFile(VirtualDocument)`) and inlined single-use `roots_overlap` in `load.brp`.
  3. Removed unrequested runtime disk-time symlink walk (`check_package_no_symlinks` / `package_symlink_diagnostic`) from `load.brp` (symlink rejection belongs in `embed_library.brp`, matching `standard_library/`).
- Revised ceiling: **`<= +960` net lines** (`blorp/src/` + `blorp/scripts/`), approved by Keith on 2026-12-06.

**Provenance**
- Host: `Darwin 25.6.0 arm64` (macOS 26.7.1, Build 25G241)
- C compiler: `Apple clang version 21.0.0 (clang-2100.3.34.2)`
- Pinned seed: `blorp-seed-5f58c6a59213` (`5f58c6a59213d7b597a4516b43b32708bb07a357`)
- Base revision: `ce6c59de2` (`origin/main`, after W0)
- Measured code revision: `5edd80a3a` (subsequent review polish added `+2` lines on the `pkg/src/pkg` diagnostic path in `load.brp`, `start > 0` in `embed_library.brp`, `LSP_HELP` wording, docs, and tests, with zero hot-path or runtime-allocation impact)
- Self-compile command: `blorp/scripts/self-compile-cost ce6c59de2 HEAD --rounds 3 --stage2 --output blorp/build/p0-self-compile-cost`
- Raw samples directory: `blorp/build/p0-self-compile-cost`

**Self-compile cost (`--rounds 3 --stage2`, `-O2` default)**

| Metric | Base (`ce6c59de2`) | Candidate (`5edd80a3a`) | Delta |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | `15,516,656` | `15,516,656` | `+0` (`+0.0000%`) |
| Fixed-input peak heap (bytes) | `225,203,791` | `225,205,791` | `+2,000` (`+0.0009%`) |
| Fixed-input instructions (median of 3) | `15,464,635,092` | `15,471,418,425` | `+0.0439%` |
| Own-source allocations | `15,516,656` | `15,631,547` | `+114,891` (`+0.7404%`) |
| Own-source peak heap (bytes) | `225,203,790` | `226,528,626` | `+1,324,836` (`+0.5883%`) |
| Own-source instructions (median of 3) | `15,462,185,083` | `15,576,660,877` | `+0.7404%` |
| Stage-2 allocations | `15,516,656` | `15,516,656` | `+0` (`+0.0000%`) |
| Stage-2 peak heap (bytes) | `225,203,794` | `225,203,794` | `+0` (`+0.0000%`) |
| Stage-2 instructions (median of 3) | `15,457,149,069` | `15,459,370,770` | `+0.0144%` |

- Fixed-input C identity: **identical** (`base 5109f37e30a40b38`, `candidate 5109f37e30a40b38`).
- Stage-2 fixed-input C identity: **identical** (`base 5109f37e30a40b38`, `candidate 5109f37e30a40b38`).
- Raw instruction samples (`blorp/build/p0-self-compile-cost/fixed-input-instructions.txt`):
  - base: `15,474,664,108`, `15,464,635,092`, `15,461,938,455`
  - candidate: `15,485,527,765`, `15,471,418,425`, `15,467,091,550`
- Raw instruction samples (`blorp/build/p0-self-compile-cost/own-source-instructions.txt`):
  - base: `15,458,144,504`, `15,462,693,694`, `15,462,185,083`
  - candidate: `15,572,254,853`, `15,587,877,483`, `15,576,660,877`
- Raw instruction samples (`blorp/build/p0-self-compile-cost/stage-2-instructions.txt`):
  - base: `15,485,701,173`, `15,457,024,695`, `15,457,149,069`
  - candidate: `15,471,382,585`, `15,459,256,920`, `15,459,370,770`

**Matched non-package fixture check (`blorp/test/test_compile/fixtures/effects/hello.brp`)**
- Compilers linked identically with `clang -O1 -DBLORP_MEMORY_DIAGNOSTICS=1` from `own-source-base.c` (`ce6c59de2`) and `own-source-candidate.c` (`5edd80a3a`):
  - Embedded default: base `48,131` allocs (`0` leaked, peak `1,758,448` B) -> candidate `48,131` allocs (`0` leaked, **`+0` allocs**, peak `1,758,784` B); C SHA-256 **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`).
  - `--library-root blorp/standard_library`: base `48,110` allocs (`0` leaked, peak `1,845,247` B) -> candidate `48,110` allocs (`0` leaked, **`+0` allocs**, peak `1,845,583` B); C SHA-256 **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`).

**Line counts**
- Production (`blorp/src/` + `blorp/scripts/`): **`+1,228 / -288` (`+940` net**, ceiling `<= +960`):
  - `load.brp` `+543`, `embed_library.brp` `+164`, `lsp/server.brp` `+57`, `compile_command.brp` `+39`, `utils/text.brp` `+27`, `run_command.brp` `+25`, `lsp/protocol.brp` `+22`, `syntax/source.brp` `+17`, `lsp/lsp_command.brp` `+14`, `assemble.brp` `+12`, `render_permissions.brp` `+11`, `permissions.brp` `+8`, `errors.brp` `+1`, `render.brp` `+0`, `lsp/tokens.brp` `+0`.
- Tests (`blorp/test/`): `+2,276 / -158` (`+2,118` net), including new `blorp/test/test_common/test_analysis/test_load/test_packages.brp` (`+1,157`), expanded `test_server.brp`, `test_tokens.brp`, `test_protocol.brp`, `test_command_line.brp`, `cli.brp`, `test_embed_library.brp`, `test_source.brp`, `test_text.brp`, `test_bootstrap.sh`, `harness.brp`, and mechanical `append_module` / `load_program*` signature updates.
- Docs, editor & tooling: `blorp/README.md` (`+63 / -43`), `editor/vscode/extension.js` (`+2`), `scripts/blorp-fixpoint` (`+8 / -2`), and this plan update.

**Mutation oracle (verified failing before restoring)**
- Removed `is_standard_library()` -> `PackageModule` rejection in `blorp/src/common/analysis/load/load.brp` (`import_diagnostic`): `test_packages.brp` failed `import admission matrix rejects every forbidden edge for bare and relative imports` (1 of 9 failed; both bare and relative stdlib-imports-package checks reported `expected load failure [the standard library cannot import from first-party packages], but succeeded`). Restored cleanly and verified 9/9 passing.

**Code review**
- Independent review returned 0 blockers, 2 should-fixes (`pkg/src/pkg` help suggesting `pkg` rather than redundant `pkg/pkg` + test case; mentioning first-party packages in Permissions/LSP README sentences and updating `load_program_with_sources` signature), and 3 nits (`has_library_suffix` `start > 0` for bare `.brp` + test case; mentioning embedded packages in `LSP_HELP` and `cli.brp`; `_ ?=` cleanup in `test_packages.brp`); all 5 folded into the landing commit and re-gated across all three local gates below.

**Gates (final commit)**
- `bash blorp/test/test_bootstrap/test_bootstrap.sh`: exit 0 (`39 tests passed`).
- `scripts/blorp-fixpoint --prove`: exit 0 (`seed == a == b == c` SHA-256 `6f85e6a2d407ba20291ebe1bd31f47543ef5851dcd922591943198cd232169ca`, `831/831` maintained fixtures identical under A and B; log: `blorp/build/p0-fixpoint.log`).
- `make -C blorp test`: exit 0 (`format-check` clean, `4,691` `[PASS]`, `0` `[FAIL]`, `0` ceiling failures, `0` leaks; log: `blorp/build/p0-final-review-test.log`).

---

## P1 results

**Approved production budget revision**
- Original ceiling: `<= +700` net lines in `blorp/src/` (uncompiled sketch estimate; growth-audit trigger).
- Initial compiled, canonically formatted implementation reached `+997` net lines (`+500` in `runtime/audio.brp` for the 3-platform C11/CoreAudio/ALSA runtime plus `+497` across 14 compiler files for `AudioOutput`/`AudioInput` permissions, 15 `audio.*` builtins, and `LinkRequirements`) and stopped for a growth audit.
- Clean cuts (`-30` net lines after adding named `<alsa/pcm.h>` ABI constants, `-(int64_t)ENOMEM` OOM errors, `uint8_t` Void C ABI, and leading newline for `#include` in `AUDIO_RING_RUNTIME`) brought production net growth to **`+967` net lines**:
  1. Collapsed repeated macOS and Linux `blorp_audio_open_output` cleanup paths into single `goto fail;` blocks and unified handle lookup/detach into `blorp_audio_slot_get` in `blorp/src/common/codegen/runtime/audio.brp`.
  2. Unified `append_system_call` and `AudioOpenOutput` emission into shared `append_result_call` in `blorp/src/common/codegen/emit/emit.brp`.
- Revised ceiling: **`<= +980` net lines** in `blorp/src/`, approved by Keith on 2026-12-06.

**Provenance**
- Host: `Darwin 25.6.0 arm64` (macOS 26.7.1, Build 25G241)
- C compiler: `Apple clang version 21.0.0 (clang-2100.3.34.2)`
- Pinned seed: `blorp-seed-5f58c6a59213` (`5f58c6a59213d7b597a4516b43b32708bb07a357`)
- Base revision: `c84a3d245` (`origin/main`, after `toml` and `private_create`)
- Measured code revision: `d115d7fc6` (subsequent commit amendment updates only this plan results section; `blorp/src/`, `blorp/standard_library/`, `blorp/test/`, `blorp/README.md`, and `blorp/grammar.ebnf` are byte-identical to `d115d7fc6`)
- Self-compile command: `blorp/scripts/self-compile-cost c84a3d245 HEAD --rounds 3 --stage2 --output blorp/build/p1-self-compile-cost`
- Raw samples directory: `blorp/build/p1-self-compile-cost`

**Self-compile cost (`--rounds 3 --stage2`, `-O2` default)**

| Metric | Base (`c84a3d245`) | Candidate (`d115d7fc6`) | Delta |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | `15,661,523` | `15,661,523` | `+0` (`+0.0000%`) |
| Fixed-input peak heap (bytes) | `227,052,134` | `227,052,134` | `+0` (`+0.0000%`) |
| Fixed-input instructions (median of 3) | `15,636,274,209` | `15,630,273,858` | `-0.0384%` |
| Own-source allocations | `15,661,523` | `15,752,342` | `+90,819` (`+0.5799%`) |
| Own-source peak heap (bytes) | `227,052,133` | `228,203,686` | `+1,151,553` (`+0.5072%`) |
| Own-source instructions (median of 3) | `15,679,442,519` | `15,729,591,607` | `+0.3198%` |
| Stage-2 allocations | `15,661,523` | `15,661,523` | `+0` (`+0.0000%`) |
| Stage-2 peak heap (bytes) | `227,052,137` | `227,052,137` | `+0` (`+0.0000%`) |
| Stage-2 instructions (median of 3) | `15,626,971,220` | `15,631,443,014` | `+0.0286%` |

- Fixed-input C identity: **identical** (`base a6372cbb4b7c4892`, `candidate a6372cbb4b7c4892`).
- Stage-2 fixed-input C identity: **identical** (`base a6372cbb4b7c4892`, `candidate a6372cbb4b7c4892`).
- Raw instruction samples (`blorp/build/p1-self-compile-cost/fixed-input-instructions.txt`):
  - base: `15,664,043,321`, `15,636,274,209`, `15,631,338,016`
  - candidate: `15,641,071,739`, `15,628,365,904`, `15,630,273,858`
- Raw instruction samples (`blorp/build/p1-self-compile-cost/own-source-instructions.txt`):
  - base: `15,626,178,421`, `15,679,574,940`, `15,679,442,519`
  - candidate: `15,724,401,156`, `15,729,591,607`, `15,782,173,043`
- Raw instruction samples (`blorp/build/p1-self-compile-cost/stage-2-instructions.txt`):
  - base: `15,635,052,330`, `15,626,971,220`, `15,625,508,907`
  - candidate: `15,638,815,144`, `15,630,268,223`, `15,631,443,014`

**Matched non-audio fixture check (`blorp/test/test_compile/fixtures/effects/hello.brp`)**
- Compilers linked identically with `clang -O1 -DBLORP_MEMORY_DIAGNOSTICS=1` from `own-source-base.c` (`c84a3d245`) and `own-source-candidate.c` (`d115d7fc6`):
  - Embedded default: base `48,131` allocs (`0` leaked, peak `1,758,837` B) -> candidate `48,131` allocs (`0` leaked, **`+0` allocs**, peak `1,758,845` B); C SHA-256 **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`).
  - `--library-root blorp/standard_library`: base `48,110` allocs (`0` leaked, peak `1,845,525` B) -> candidate `48,110` allocs (`0` leaked, **`+0` allocs**, peak `1,845,533` B); C SHA-256 **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`).

**Line counts**
- Production (`blorp/src/`): **`+1,016 / -49` (`+967` net**, ceiling `<= +980`):
  - `runtime/audio.brp` `+495`, `emit.brp` `+114`, `builtins.brp` `+101`, `syntax.brp` `+67`, `signatures.brp` `+36`, `parse.brp` `+31`, `run_command.brp` `+29`, `generate_c.brp` `+26`, `permissions.brp` (syntax) `+22`, `specialize.brp` `+21`, `permissions.brp` (check) `+14`, `render.brp` `+7`, `errors.brp` `+2`, `compile_command.brp` `+2`, `evaluate.brp` `+0`.
- Tests (`blorp/test/`): **`+1,629 / -51` (`+1,578` net)**, including new `test_audio_builtins.brp` (`+676`), `fixtures/audio_test.c` (`+418`), `audio_suite.brp` (`+300`), `fixtures/audio_backend_probe.c` (`+33`), `harness.brp` (`+29`), `test_runtime_effects.brp` (`+44`), permission/LSP/CLI/grammar updates.
- Documentation & grammar: `blorp/README.md` (`+16 / -10`), `blorp/grammar.ebnf` (`+11 / -2`), and this plan update.

**Mutation oracles (both verified failing before restoring)**
1. Dropped `clear_target` handling in `blorp_audio_ring_fill` (`runtime/audio.brp`): direct-C `audio_test` failed `clear_target_is_race_free_and_skips_cleared_frames` (`Assertion failed: (dest[i] == 2.0f), file audio_test.c, line 179`, exit `134`). Restored cleanly.
2. Relaxed `AudioNative(_)` in `signatures.brp` to allow `module.role.is_library_module()`: `test_audio_builtins.brp` failed `all 15 audio.* builtins are rejected in UserModule, standard_library, and non-audio packages` (`expected check rejection [audio builtin "audio.open_output" is private to first-party package \`audio\`], but succeeded`, 1 of 6 failed). Restored cleanly.

**Code review**
- Independent review returned 0 blockers, 2 should-fixes (`blorp/README.md` builtin authority list / `audio` package note, `blorp/grammar.ebnf` 15 `audio.*` labels + comment), and 3 nits (NaN-safe + PCM/float/32-bit CoreAudio format check, unsigned cast on Linux ALSA rate bounds, commit-message wording); all 5 folded in and re-gated.

**Gate (final commit)**
- `make -C blorp test`: exit 0 (`format-check` clean, `4,749` `[PASS]`, `0` `[FAIL]`, `0` ceiling failures, `0` leaks; log: `blorp/build/p1-rebase-test.log`).

---

## P2a / P2b results

**P2a (seed rotation)**
- Commit `ce6291b31` (`ce6291b3154eb7869f4ff1291bb130f7557fa3f5`, rebased onto `57fd748a6`): pinned `blorp/bootstrap.env` (`+5 / -5`) to `blorp-seed-f77c1758cadd` (`f77c1758caddf98d8d3e09c86dac4e3e04f8b9ee`, carrying P0 + P1).

**P2b provenance**
- Host: `Darwin 25.6.0 arm64` (macOS 26.7.1, Build 25G241)
- C compiler: `Apple clang version 21.0.0 (clang-2100.3.34.2)`
- Pinned seed: `blorp-seed-f77c1758cadd` (`f77c1758caddf98d8d3e09c86dac4e3e04f8b9ee`)
- Base revision: `ce6291b31` (`ce6291b3154eb7869f4ff1291bb130f7557fa3f5`, P2a on `57fd748a6`)
- Measured code revision: `914e13022` (`914e130222cce2da0519a95d50bb31a33b5e953c`; subsequent commit amendment updates only `blorp/PACKAGES_AUDIO_PLAN.md` and `blorp/NEXT.md`; `blorp/src/`, `blorp/standard_library/`, `blorp/packages/`, `blorp/Makefile`, and `blorp/test/` are byte-identical to `914e13022`)
- Self-compile command: `blorp/scripts/self-compile-cost ce6291b31 HEAD --rounds 3 --stage2 --output blorp/build/p2b-self-compile-cost`
- Raw samples directory: `blorp/build/p2b-self-compile-cost`

**Self-compile cost (`--rounds 3 --stage2`, `-O2` default)**

| Metric | Base (`ce6291b31`) | Candidate (`914e13022`) | Delta |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | `15,845,107` | `15,845,107` | `+0` (`+0.0000%`) |
| Fixed-input peak heap (bytes) | `229,088,478` | `229,088,478` | `+0` (`+0.0000%`) |
| Fixed-input instructions (median of 3) | `15,831,204,621` | `15,837,222,972` | `+0.0380%` |
| Own-source allocations | `15,845,107` | `15,846,120` | `+1,013` (`+0.0064%`) |
| Own-source peak heap (bytes) | `229,088,477` | `229,181,516` | `+93,039` (`+0.0406%`) |
| Own-source instructions (median of 3) | `15,825,803,286` | `15,829,672,312` | `+0.0244%` |
| Stage-2 allocations | `15,845,107` | `15,845,107` | `+0` (`+0.0000%`) |
| Stage-2 peak heap (bytes) | `229,088,481` | `229,088,481` | `+0` (`+0.0000%`) |
| Stage-2 instructions (median of 3) | `15,880,052,428` | `15,877,141,959` | `-0.0183%` |

- Fixed-input C identity: **identical** (`base 8b9a57c3ea65aabf`, `candidate 8b9a57c3ea65aabf`).
- Stage-2 fixed-input C identity: **identical** (`base 8b9a57c3ea65aabf`, `candidate 8b9a57c3ea65aabf`).
- Raw instruction samples (`blorp/build/p2b-self-compile-cost/fixed-input-instructions.txt`):
  - base: `15,839,976,599`, `15,831,204,621`, `15,826,316,151`
  - candidate: `15,852,667,512`, `15,828,122,830`, `15,837,222,972`
- Raw instruction samples (`blorp/build/p2b-self-compile-cost/own-source-instructions.txt`):
  - base: `15,822,603,355`, `15,825,803,286`, `15,832,992,354`
  - candidate: `15,828,443,242`, `15,842,447,734`, `15,829,672,312`
- Raw instruction samples (`blorp/build/p2b-self-compile-cost/stage-2-instructions.txt`):
  - base: `15,881,144,529`, `15,880,052,428`, `15,872,092,947`
  - candidate: `15,885,402,349`, `15,864,253,915`, `15,877,141,959`

**Matched non-audio fixture check (`blorp/test/test_compile/fixtures/effects/hello.brp`)**
- Compilers linked identically with `clang -O1 -DBLORP_MEMORY_DIAGNOSTICS=1` from `own-source-base.c` (`ce6291b31`) and `own-source-candidate.c` (`914e13022`):
  - `--library-root blorp/standard_library`: base `48,132` allocs (`0` leaked, peak `1,845,554` B) -> candidate `48,132` allocs (`0` leaked, **`+0` allocs**, peak `1,845,554` B); C SHA-256 **identical** (`a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`).
  - Embedded default: base `48,153` allocs (`0` leaked, peak `1,758,843` B) -> candidate `48,184` allocs (`0` leaked, `+31` allocs / `+0.0644%`, peak `1,758,843` B; `+0` peak bytes, C SHA-256 **identical** `a174f9c7cbe4f1a65028bc1e24393165c64b582c9078967faf316caeb5048777`). The `+31` allocs is the one-time activation of `EmbeddedPackagesLayout`'s `packages_active` check now that `EMBEDDED_PACKAGE_PATHS` is non-empty (`load.brp:765`); zero package code is added to `prelude.brp`.

**E2E fixture compile ceilings (3 warm serial runs + 15%, rounded up)**
- New `fixtures/audio/invalid_config.brp`: `85,966` allocs -> ceiling `98,861`; warm instructions `176,164,226`, `176,323,826`, `175,956,592` (max `176,323,826`) -> ceiling `202,772,400`; runtime strict leak check: `20` allocs, `20` releases, `0` leaked, `0` bytes under ASan + UBSan.
- Re-derived moved e2e ceiling (`concurrency/generic_tasks.brp`, previously `52,529` allocs / `128,251,928` insns with only `45` allocs of headroom after `877c5f8d4`; `harness.brp` now passes `--packages-root blorp/packages` once `blorp/packages/` exists on disk, adding `+154` allocs): measured `52,638` allocs and warm instructions `128,006,587`, `127,811,755`, `127,844,355` -> ceilings `60,534` allocs / `147,207,576` insns.

**Line counts**
- Compiler (`blorp/src/`): **`+0 / -0` (`+0` net)**.
- Production packages (`blorp/packages/audio/src/*.brp`): **`+313 / -0` (`+313` net**, ceiling `<= +320`):
  - `_protocol.brp` `+69`, `audio.brp` `+244`.
- Manual demos (`blorp/packages/audio/examples/*.brp`): **`+278 / -0`**: `tone.brp` `+62`, `streaming_arpeggio.brp` `+117`, `play_wav.brp` `+99`.
- Build (`blorp/Makefile`): **`+3 / -3` (`+0` net)**.
- Tests (`blorp/test/`): **`+1,069 / -8` (`+1,061` net)**: `test_packages/test_audio_package.brp` `+538`, `test_compile/audio.brp` `+397`, `test_compile/fixtures/audio/invalid_config.brp` `+93`, `test_bootstrap/test_bootstrap.sh` `+21 / -4`, `driver/selection.brp` `+9 / -2`, `driver/driver.brp` `+7`, `test_driver/test_selection.brp` `+3 / -1`, `test_compile/concurrency.brp` `+1 / -1`.
- Documentation: `blorp/packages/README.md` `+46`, `blorp/packages/audio/README.md` `+100`, `blorp/NEXT.md` `+19 / -17`, and this plan results update.

**Mutation oracles (both verified failing before restoring)**
1. Replaced split whole-seconds/sub-second math in `frames_for_duration` (`audio.brp`) with naive `ns * rate / NANOSECONDS_PER_SECOND`: `test_audio_package.brp` failed `frames_for_duration handles normal, zero, negative, and overflow-safe durations` (and embedded-package freshness). Restored cleanly.
2. Leaked `Clock` into `drain` (`audio.brp`) via `sleep(nanoseconds(0))`: `test_audio_package.brp` failed `whole first-party packages check and match exact permission audit` (`audio/src/audio.brp:play_frames: expected [AudioOutput], got [Clock, AudioOutput]`, `audio/src/audio.brp:drain: expected [], got [Clock]`). Restored cleanly.

**Code review**
- Independent review returned 0 blockers, 0 should-fixes, and 4 nits (`load.package_relative_path` in `test_audio_package.brp`, `else if is_public:` fail-closed audit fallback, `format` parameter name and plain `O(N)` in `audio/README.md`, and `-path 'packages'` in `blorp/Makefile`); all 4 folded in, rebased onto `ce6291b31`, and re-gated across all four local gates below.

**Gates (final code commit `914e13022`)**
- `make -C blorp format-check`: exit 0 (includes `blorp/packages` in `FORMAT_ROOTS`).
- `bash blorp/test/test_bootstrap/test_bootstrap.sh`: exit 0 (`40 tests passed`, including `packages/*/src` vs `packages/*/examples` Makefile prerequisite checks).
- `scripts/blorp-fixpoint --prove`: exit 0 (`seed == a == b == c` SHA-256 `304da35621b530b8969581db7ca3bf1429954780ce26d214557ea5ec7bfd9db2`, `845/845` maintained fixtures identical under A and B; log: `blorp/build/p2b-rebase-fixpoint.log`).
- `make -C blorp test`: exit 0 (`format-check` clean, `4,810` `[PASS]`, `0` `[FAIL]`, `0` ceiling failures, `0` leaks, 100% silent; log: `blorp/build/p2b-rebase-test.log`).

---

## WAV fixes results (2026-12-08)

`WavAudio` became a `private_create record` built by `wav_audio`, and `wav.brp`
reads and writes through `binary` instead of its own list arithmetic.

**Provenance**
- Host: `Darwin 25.6.0 arm64`; C compiler `Apple clang version 21.0.0 (clang-2100.3.34.2)`.
- Base: `d2ee6d390`. Measured on commit A as first written (`5b26da340`, checked
  reads and appenders) and the tip that followed it (`5c5b4332c`), both on the base.
  They landed rebased onto `43e2a3e1f`, a parser change, with `wav.brp`, its tests
  and the probe unchanged.
- Probe: encode then decode 10 s of 44.1 kHz stereo (882,000 samples) with
  `blorp compile both.brp -o cand.c`, then
  `clang -O2 -DBLORP_MEMORY_DIAGNOSTICS=0 -w cand.c -o cand -lm -lpthread`, run five times
  serially under `/usr/bin/time -l`. The probe programs are in the main checkout's
  ignored `blorp/build/wav-fixes/`.

**Speed (retired instructions)**
- Base: 178.1M median of 5, 7.62 MB peak footprint.
- Commit A: 198.84M, 199.40M, 198.04M, 198.05M, 197.71M; median 198.0M (+11.2%); 7.57 to 7.62 MB.
- Tip: 197.94M, 197.86M, 197.77M, 197.66M, 197.89M; median 197.86M (+11.1%); 7.62 MB.
- Split (encode-only probe): encode is unchanged, 123.1M on base and 123.5M on commit A.
  Decode went from about 55M to 74.5M (+35%).
- Ceiling correction, made by the coordinator under the standing budget delegation:
  old 196M, new 200M. The cost comes from fix 3 as approved: checked reads through
  `binary` cost more per sample than the unchecked list read, and the original +10%
  estimate did not account for that. The tip is within the new ceiling.

**Round-trip compile ceiling** (`test/test_compile/wav.brp`): measured 179,569 allocations
against the old ceiling 172,817 (more of `binary` is compiled in). Reset to 206,504
(measured + 15%); the allocation count is deterministic. Commit A alone measures
182,026 with the same compiler (the tip's `blorp-test` with commit A's library), so the
reset lands in commit A, which first exceeds the old ceiling.

**Oracle break.** With the sample reader made to fall back to a 0 sample on a
missing read instead of returning `TruncatedData`, all 14 `test_wav.brp` cases at
commit A still passed. The read cannot be reached: `chunk_size` is bounded by the RIFF limit,
which is at most `data.length()`, and `size` is a multiple of `block_align`, so
every sample read lies inside the data. The checked read is the explicit error
path at the read site, not behaviour a test can reach.

**Tests.** Commit A adds "decode reads stop at the RIFF limit". It passes on base
too: commit A is a refactor, so it is a regression guard, not a failing-first test.
Commit B turns the invalid literals into `wav_audio` rejection tests (exact variants
and `to_string` text, the 65535 and 65536 channel and the 4294967295 and 4294967296
rate boundaries, a partial frame) and adds a `duration` case at rate 4294967295.

**Review.** Land with fixes: no blockers or majors. Fixed: two stale notes in
this plan, and the compile-ceiling reset moved into commit A, where the `binary`
reads that raise the cost arrive. Declined nits: `parse_tag` and `parse_extensible`
read their fields before testing `size`, because `?=` cannot run inside an `if`
block (the reads are bounds-checked, and the result is discarded when `size`
fails, with the same `TruncatedData`); the unreachable `truncated` path in
`wav_data` stays, as the explicit error fix 3 asks for; and the test helpers
stay as they are.

**Found, not done.** `binary`'s `read_little` reads byte by byte with `fits` and
`get_or`, which costs about 20M instructions per 882,000 16-bit reads. Speeding it
up (for example a specialised 16-bit reader) is a separate change to `binary`.

---

## P3a results

**Provenance**
- Host: `Darwin 25.6.0 arm64` (macOS 26.7.1, Build 25G241)
- C compiler: `Apple clang version 21.0.0 (clang-2100.3.34.2)`
- Pinned seed: `blorp-seed-43e2a3e1f6f4` (`43e2a3e1f6f4c27993eb679acc8777739d8b3fbc`)
- Base revision: `ee1011ca5` (`ee1011ca5c129d67439bbc6aa40ec77f0016b705`)
- Measured code revision: `c5d7bfe35` (`c5d7bfe358adfa289d0f72eac9de3bc19ebd0ada`; subsequent commit amendment updates only this plan results section; `blorp/src/`, `blorp/standard_library/`, `blorp/test/`, `blorp/README.md`, and `blorp/grammar.ebnf` are byte-identical to `c5d7bfe35`)
- Self-compile command: `blorp/scripts/self-compile-cost ee1011ca5 HEAD --rounds 3 --stage2 --output blorp/build/p3a-self-compile-cost`
- Raw samples directory: `blorp/build/p3a-self-compile-cost`

**Self-compile cost (`--rounds 3 --stage2`, `-O2` default)**

| Metric | Base (`ee1011ca5`) | Candidate (`c5d7bfe35`) | Delta |
| --- | ---: | ---: | ---: |
| Fixed-input allocations | `16,355,405` | `16,355,405` | `+0` (`+0.0000%`) |
| Fixed-input peak heap (bytes) | `237,796,327` | `237,796,327` | `+0` (`+0.0000%`) |
| Fixed-input instructions (median of 3) | `16,475,206,440` | `16,473,453,454` | `-0.0106%` |
| Own-source allocations | `16,355,405` | `16,391,855` | `+36,450` (`+0.2229%`) |
| Own-source peak heap (bytes) | `237,796,326` | `238,290,630` | `+494,304` (`+0.2079%`) |
| Own-source instructions (median of 3) | `16,476,132,849` | `16,515,441,092` | `+0.2386%` |
| Stage-2 allocations | `16,355,405` | `16,355,405` | `+0` (`+0.0000%`) |
| Stage-2 peak heap (bytes) | `237,796,330` | `237,796,330` | `+0` (`+0.0000%`) |
| Stage-2 instructions (median of 3) | `16,473,463,101` | `16,472,061,443` | `-0.0085%` |

- Fixed-input C identity: **identical** (`base 920ad7ff06d36766`, `candidate 920ad7ff06d36766`).
- Stage-2 fixed-input C identity: **identical** (`base 920ad7ff06d36766`, `candidate 920ad7ff06d36766`).
- Raw instruction samples (`blorp/build/p3a-self-compile-cost/fixed-input-instructions.txt`):
  - base: `16,488,767,932`, `16,475,206,440`, `16,472,864,361`
  - candidate: `16,488,151,932`, `16,469,668,243`, `16,473,453,454`
- Raw instruction samples (`blorp/build/p3a-self-compile-cost/own-source-instructions.txt`):
  - base: `16,473,868,085`, `16,476,132,849`, `16,478,384,140`
  - candidate: `16,512,976,114`, `16,515,441,092`, `16,516,247,923`
- Raw instruction samples (`blorp/build/p3a-self-compile-cost/stage-2-instructions.txt`):
  - base: `16,484,223,800`, `16,473,463,101`, `16,470,943,155`
  - candidate: `16,480,619,381`, `16,472,061,443`, `16,467,880,528`

**Matched non-audio fixture check (`blorp/test/test_compile/fixtures/effects/hello.brp`)**
- Compilers linked identically with `clang -O1 -DBLORP_MEMORY_DIAGNOSTICS=1` from `own-source-base.c` (`ee1011ca5`) and `own-source-candidate.c` (`c5d7bfe35`):
  - `--library-root blorp/standard_library`: base `55,335` allocs (`0` leaked, peak `2,238,158` B) -> candidate `55,335` allocs (`0` leaked, **`+0` allocs**, peak `2,238,158` B, `+0` peak B); C SHA-256 **identical** (`70812aa42fd57bd3b4f44f410aa83956c44f3e97d068e79cbe4e8b1f2128bc70`).
  - Embedded default: base `55,389` allocs (`0` leaked, peak `2,132,661` B) -> candidate `55,389` allocs (`0` leaked, **`+0` allocs**, peak `2,132,661` B, `+0` peak B); C SHA-256 **identical** (`70812aa42fd57bd3b4f44f410aa83956c44f3e97d068e79cbe4e8b1f2128bc70`).

**Line counts**
- Production (`blorp/src/`): **`+586 / -221` (`+365` net**, ceiling `<= +400`):
  - `runtime/audio.brp` `+270`, `syntax.brp` `+49`, `builtins.brp` `+24`, `emit.brp` `+16`, `runtime/native_jobs.brp` `+15`, `syntax/permissions.brp` `+0`, `evaluate.brp` `+0`, `check/permissions.brp` `-2`, `check/signatures.brp` `-2`, `specialize.brp` `-5`.
- Tests (`blorp/test/`): **`+902 / -54` (`+848` net)**:
  - `test_audio_builtins.brp` `+327`, `fixtures/audio_test.c` `+300`, `audio_suite.brp` `+200`, `fixtures/audio_backend_probe.c` `+19`, `test_runtime_effects.brp` `+2`, plus 5 hardcoded builtin label count/help tests (`+0` net).
- Documentation & grammar: `blorp/README.md` (`+3 / -3`), `blorp/grammar.ebnf` (`+8 / -1`), and this plan update.

**Mutation oracles (both verified failing before restoring)**
1. Removed `blorp_audio_table[slot].is_input == is_input` direction guard in `blorp_audio_slot_get` (`runtime/audio.brp`): direct-C `audio_test` failed `cross-direction handle rejection and stale input handle safety` (`Assertion failed: (blorp_audio_input_sample_rate(h_out) == 0), function case_cross_direction_handle_rejection, file audio_test.c, line 558`, killed by signal 6). Restored cleanly.
2. Removed `r->xruns` overrun increment in `blorp_audio_ring_capture_raw` (`runtime/audio.brp`): direct-C `audio_test` failed `capture ring overruns, pause drops without overrun, immediate clear_input, and wait_input` (`Assertion failed: (blorp_audio_overruns(h) == 1), function case_capture_overruns_pause_clear_and_wait, file audio_test.c, line 505`, killed by signal 6). Restored cleanly.

**Cross-platform C11 syntax verification**
- Verified `-std=c11 -Wall -Wextra -Werror -pedantic` across all 9 direction × OS combinations (`out_only`, `pull_only`, `both` × macOS CoreAudio, Linux ALSA mock `-U__APPLE__ -D__linux__ -DESTRPIPE=86`, and `#else` fallback `-U__APPLE__ -U__linux__`): 0 warnings, 0 errors.

**Code review**
- Independent review returned 0 blockers, 0 should-fixes, and 2 nits (`#define BLORP_AUDIO_NEED_OUTPUT 1` assertion on `open_only` in `test_audio_builtins.brp`; guarding `atomic_store_explicit(&be->stopping, 1, ...)` inside `if(be&&be->queue)` on `blorp_audio_open_input`'s `fail:` path in `runtime/audio.brp` so `s` `calloc` OOM never stores to an uninitialized `_Atomic int`); both folded in and re-gated.

**Gate (final commit)**
- `make -C blorp test`: exit 0 (`format-check` clean, `5,105` `[PASS]`, `0` `[FAIL]`, `0` leaks, 100% silent — including `system_job_suite.brp` compiling every audio output/input fiber job under `-Werror` and `audio_suite.brp`; log: `blorp/build/p3a-rebase5-test.log`).
- Direct-C ThreadSanitizer check (`-fsanitize=thread -fno-sanitize-recover=all`): all 12 `audio_test.c` cases (including both 2-thread SPSC playback and capture stress tests) passed with 0 data races.
