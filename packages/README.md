# Official Blorp packages

Pure-Blorp packages maintained in this repository and distributed as standalone,
content-addressed `.blorpkg` archives rather than bundled into the `blorp`
binary. A project can import them only when declared under `[dependencies]` in
its `blorp.toml`.

| Package | Version | License | Full permissions | Release tag |
| --- | --- | --- | --- | --- |
| [`postgres`](postgres/README.md) | `0.0.1` | MIT | `Network(network/tcp.connection)`, `Certificates(certificates.system_trust)`, `Clock(time.elapsed, time.now, time.sleep)`, `Random(random.random_bytes)` | [`postgres-v0.0.1`](https://github.com/kablorp/blorp/releases/tag/postgres-v0.0.1) |
| [`routing`](routing/README.md) | `0.0.1` | MIT | None (pure) | [`routing-v0.0.1`](https://github.com/kablorp/blorp/releases/tag/routing-v0.0.1) |
| [`yaml`](yaml/README.md) | `0.0.1` | MIT | None (pure) | [`yaml-v0.0.1`](https://github.com/kablorp/blorp/releases/tag/yaml-v0.0.1) |

## Quick install snippets (`blorp.toml`)

Each published GitHub Release attaches `<package>-<version>.blorpkg`,
`SHA256SUMS`, and the authoritative copy-pasteable `blorp.toml` snippet in its
release notes. For `0.0.1` on `main`:

### `postgres`

```toml
[dependencies]
postgres = { from = "https://github.com/kablorp/blorp/releases/download/postgres-v0.0.1/postgres-0.0.1.blorpkg", hash = "sha256:a153fc696e580bbfa518e0a87ccaf4ff8e18ff3981dbae955d5a6436849b3e65", restrict_to = ["Network(network/tcp.connection)", "Certificates(certificates.system_trust)", "Clock(time.elapsed, time.now, time.sleep)", "Random(random.random_bytes)"] }

[programs.app]
main = "src/main.brp"
dependencies = ["postgres"]
restrict_to = ["Network(network/tcp.connection)", "Certificates(certificates.system_trust)", "Clock(time.elapsed, time.now, time.sleep)", "Random(random.random_bytes)"]
```

### `routing`

```toml
[dependencies]
routing = { from = "https://github.com/kablorp/blorp/releases/download/routing-v0.0.1/routing-0.0.1.blorpkg", hash = "sha256:cb2cd9613ec16281ff075d830f7ed3a6e1bc61d987b53b024537d68b540ad4ce" }

[programs.app]
main = "src/main.brp"
dependencies = ["routing"]
```

### `yaml`

```toml
[dependencies]
yaml = { from = "https://github.com/kablorp/blorp/releases/download/yaml-v0.0.1/yaml-0.0.1.blorpkg", hash = "sha256:70c1e554081494183a963a2708aa6c7ec04a232c3e42c6797f4e06b39a5be77e" }

[programs.app]
main = "src/main.brp"
dependencies = ["yaml"]
```

After adding the dependency to `blorp.toml`, fetch and verify it once into the
shared package cache (`~/.cache/blorp/packages`, overridable via
`BLORP_PACKAGE_CACHE`), then compile, run, and test strictly offline:

```sh
blorp dep install
blorp run --program app
```

## Versioning

This policy applies to the official packages in this repository (`blorp dep`
itself accepts any strict `MAJOR.MINOR.PATCH` version for third-party packages):

- **Pre-`0.1.0` (`0.0.x`):** Until the Blorp compiler reaches `0.1.0` (while
  compiler builds stay `0.0.1.dev` / commit-stamped seeds), official packages
  use `0.0.x`, starting at `0.0.1`.
- **Increment `x` on every release:** Each release — breaking or non-breaking —
  bumps `x` (`0.0.1` -> `0.0.2` -> `0.0.3`). There is no stability guarantee
  before `0.1.0`; because `blorp.toml` pins an exact release URL and `sha256:`
  digest, newer releases never silently break existing consumers.
- **Independent per package:** Each official package advances at its own pace
  (for example, `postgres` can be `0.0.4` while `yaml` is still `0.0.1`).
- **Immutable releases:** Published tags and GitHub Releases are never modified
  or replaced once cut.
- **Compiler compatibility:** Packages are decoupled from compiler version
  numbers until Blorp cuts numbered `0.1.0+` releases; each GitHub Release's
  notes record the exact Blorp source commit SHA it was checked and packed
  against.
- **After `0.1.0`:** Once Blorp reaches `0.1.0`, official packages will move to
  `0.y.z` (`y` for breaking changes, `z` for non-breaking changes), and
  standard SemVer from `1.0.0` onward.

## Publishing a release

1. Bump `[packages.<name>].version` in `packages/<name>/blorp.toml`
   (incrementing `x` in `0.0.x` while pre-`0.1.0`) and update the example URL
   in `packages/<name>/README.md` first (`README.md` is hashed into the
   archive; `blorp.toml` and `tests/` are not).
2. Verify locally inside `packages/<name>/` with `blorp test`,
   `blorp dep check`, and `blorp dep pack --out-dir ../../dist`.
3. Update the version and `sha256:` snippet in this catalog (living outside
   `packages/<name>/`, editing this file does not change any package hash).
4. Trigger [`.github/workflows/publish-package.yml`](../.github/workflows/publish-package.yml)
   via `workflow_dispatch` (or push tag `<name>-v<version>`). The workflow checks
   the package, verifies the archive digest against `sha256sum`, and creates an
   immutable GitHub Release `<name>-v<version>` (`--latest=false`, preserving
   compiler seed releases as `latest`).
