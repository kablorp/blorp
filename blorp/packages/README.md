# Blorp first-party packages

First-party packages hold trusted OS-facing device libraries (such as audio
playback) that need per-platform native backends and conditional system linking
without enlarging `blorp/standard_library/` or non-device binaries.

First-party packages are intentionally self-contained so that they **may move
out of this repository or be versioned separately in the future**.

## Hard boundaries

- **One-way dependency:** `blorp/standard_library/` can **never** import from
  `blorp/packages/`. The compiler rejects any such import at load time.
- **No `_base` or internal stdlib access:** Package modules receive
  `prelude.brp` implicitly and may import public standard library modules and
  public modules of other packages. They cannot import `_base`, `_`-prefixed
  internal standard library modules, or user modules.
- **Domain-isolated builtins:** Only trusted files under `<pkg>/src/` may
  declare `builtin(...)`, and each package may declare only its own domain's
  builtins (never standard-library OS primitives).
- **No ambient permission grants:** Package modules cannot use `allow` or
  `disallow`; callers grant narrow device permissions in application code.

## Package layout

Users import packages in the same bare namespace as standard library modules
(`import: audio: ...`). Each package lives in its own folder under
`blorp/packages/<pkg>/`:

| Path | Role | Import path |
| --- | --- | --- |
| `<pkg>/README.md` | Package documentation | — |
| `<pkg>/src/<pkg>.brp` | Trusted entry module (`PackageModule`) | `import: <pkg>` |
| `<pkg>/src/<sub>.brp` | Trusted public submodule (`PackageModule`) | `import: <pkg>/<sub>` |
| `<pkg>/src/_<name>.brp` | Trusted internal module (`InternalPackageModule`) | Relative inside `<pkg>/src/` only |
| `<pkg>/examples/*.brp` | Untrusted manual demos (`UserModule`) | Excluded from embedding; never run by `make -C blorp test` |

Package imports omit `src/` (`audio`, `audio/input` — never `audio/src/...` or
`audio/audio`). Only `<pkg>/src/**/*.brp` is embedded into the `blorp` binary
by `blorp/scripts/embed_library.brp`.

## Packages

| Package | Topic | Permissions |
| --- | --- | --- |
| [`audio`](audio/README.md) | OS-native audio output playback (CoreAudio on macOS, ALSA via `dlopen` on Linux); microphone capture (`audio/input`) planned | `AudioOutput` (`AudioInput` planned) |
