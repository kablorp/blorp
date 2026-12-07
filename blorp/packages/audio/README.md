# `audio` package

OS-native audio output playback over a lock-free single-producer/single-consumer
(SPSC) ring buffer. Uses CoreAudio (`AudioUnit`) on macOS and dynamically loaded
ALSA (`libasound.so.2`, which routes through PipeWire/PulseAudio on modern
desktops) on Linux, with zero third-party C dependencies.

## Permissions & lent resource

Opening an audio output requires `allow AudioOutput:`. All operations on the
lent `AudioOutput` handle use `resource` authority and require **no** ambient
permissions (not even `Clock`):

- `AudioOutput` is a Policy 1 lent resource (`resource union AudioOutput`): it
  cannot escape its `with_output` callback and cannot enter `concurrent:` tasks.
- Calling `with_output` or `play_frames` without `allow AudioOutput:` (or inside
  `disallow AudioOutput:`) is a compile-time error.

## Public API (`import: audio`)

### Configuration

- `fixed record AudioConfig { sample_rate: Int, channels: Int, buffer_frames: Int }`
  - `sample_rate`: requested Hz in `8000..384000` (actual rate is reported by `output.config()`).
  - `channels`: `1..8` (1 = mono, 2 = stereo; actual always matches requested).
  - `buffer_frames`: ring buffer capacity in frames, `1..1048576` (rounded up to a power of two `>= 64`).
  - Implements `Equatable`, `Hashable`, and `Stringable` (`"48000 Hz, 2 ch, 2048 frames"`).
- `DEFAULT_AUDIO_CONFIG: AudioConfig` — `48000` Hz, `2` channels, `2048` buffer frames.
- `pure func frames_for_duration(format: AudioConfig, span: Duration) -> Int`
  - Overflow-safe conversion of a `time.Duration` to whole frames at `format.sample_rate`.
  - Non-positive durations or sample rates return `0`; results beyond `INT_MAX` saturate at `INT_MAX`.

### Errors

- `fixed union AudioError` (implements `Equatable` and `Stringable`):
  - `NoDevice` — `"no audio device available"`
  - `PermissionDenied` — `"audio device permission denied"`
  - `UnsupportedConfig` — `"unsupported audio configuration (sample rate 8000..384000, channels 1..8, buffer frames 1..1048576)"`
  - `DeviceBusy` — `"audio device is busy"`
  - `BackendError(Int)` — `"audio backend error (<code>)"` (losslessly carries CoreAudio `OSStatus` or negative ALSA error codes)

`AudioError` reports open-time failures. Post-open disconnects are observed
without panicking through `is_connected(output)`.

### Opening & one-shot playback

- `func with_output(requested: AudioConfig, body: scoped (AudioOutput) -> result) -> Result[result, AudioError]`
  - Opens the default output device, calls `body(output)`, and closes the device
    promptly when `body` returns **without** draining. Call `output.drain()`
    inside `body` if you want queued audio to finish playing before close.
- `func play_frames(requested: AudioConfig, samples: List[Float32]) -> Result[Void, AudioError]`
  - One-shot helper that opens an output, streams all complete frames via
    `write_frames`, calls `drain`, and closes.

### Stream operations (interleaved `Float32`, frame units)

All sample lists use interleaved `Float32` samples normalized to `[-1.0, 1.0]`
(`frame * channels + channel`), while counts returned by frame queries and
`push_frames` are measured in **frames**:

- `func config(output: AudioOutput) -> AudioConfig` — negotiated `sample_rate`, `channels`, and rounded power-of-two `buffer_frames`.
- `func writable_frames(output: AudioOutput) -> Int` — frames currently pushable without waiting.
- `func queued_frames(output: AudioOutput) -> Int` — frames currently queued for playback.
- `func underruns(output: AudioOutput) -> Int` — cumulative hardware callback underrun count.
- `func is_connected(output: AudioOutput) -> Bool` — `True` while the output device remains connected and running.
- `func push_frames(output: AudioOutput, samples: List[Float32]) -> Int` — non-blocking push; returns complete frames accepted (ignores trailing partial frames; returns `0` when full or disconnected).
- `func write_frames(output: AudioOutput, samples: List[Float32]) -> Void` — O(N) zero-copy streaming write across ring buffer refills; stops cleanly without hanging if disconnected or paused.
- `func drain(output: AudioOutput) -> Void` — waits until `queued_frames(output) == 0`; returns immediately if disconnected or paused.
- `func pause(output: AudioOutput) -> Void` — outputs silence without closing the stream.
- `func resume(output: AudioOutput) -> Void` — resumes consuming queued frames after `pause`.
- `func clear(output: AudioOutput) -> Void` — drops all queued frames immediately.

#### `clear()` asynchronous space reclamation

`clear()` is strictly lock-free SPSC (zero mutex on the audio thread): it
records a `clear_target` at the current write cursor so `queued_frames(output)`
immediately drops to `0`, and the audio callback skips those frames on its next
render pass. `writable_frames(output)` continues to reflect the consumer's read
cursor until the next hardware audio callback advances `read_frames` past
`clear_target` and reclaims the ring buffer space asynchronously.

## Platform linking

`blorp run` detects audio usage and passes the platform link flags
automatically (`-framework AudioToolbox` on macOS, `-ldl` on Linux). When
linking `blorp compile` output manually with `cc`, pass `-framework AudioToolbox`
on macOS or `-ldl` on Linux alongside `-lm -lpthread`.

## Manual demos

The demos under `examples/` open real OS audio hardware and are therefore
compile-checked only by `make -C blorp test` (never executed in CI). Run them
manually with `blorp run`:

```bash
blorp/build/blorp run blorp/packages/audio/examples/tone.brp
blorp/build/blorp run blorp/packages/audio/examples/streaming_arpeggio.brp
blorp/build/blorp run blorp/packages/audio/examples/play_wav.brp
blorp/build/blorp run blorp/packages/audio/examples/play_wav.brp path/to/file.wav
```
