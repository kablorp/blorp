# Scripts

This directory holds the shell entrypoints for building, testing, and releasing
Blorp:

| Script | Purpose |
| --- | --- |
| `blorp-compiler-bootstrap` | Resolves, verifies, and runs the pinned Blorp seed. |
| `ci` | Runs Linux CI jobs in Docker locally or on a remote Docker host (`--host`). |
| `ci-image/Dockerfile` | The Ubuntu 26.04 image used by Linux CI jobs and pinned Linux seed builds. |
| `blorp-fixpoint` | Proves the compiler reproduces its own C. |
| `blorp-seed-build` | Builds the compiler at one commit as a seed: A emits compiler C, and B linked from it must emit identical C. |
| `blorp-seed-qualify` | Qualifies a seed for this target: `blorp-seed-build`, then component and e2e suites under B. |
| `cached-link` | Reuses a compiled test compiler or driver binary when C input, command, and toolchain match. |
| `target-triple` | Prints the native release target, such as `aarch64-apple-darwin`. |
| `install.sh` | Installs the latest released `blorp` binary for the host platform. |

## Validating a change

[`blorp/AGENTS.md`](../blorp/AGENTS.md) ("Which gates a change runs") defines
which suites run before review and after landing. A change to `scripts/ci`
runs `bash blorp/test/test_scripts/test_ci_status.sh` (against a fake Docker),
a change to `scripts/install.sh` runs `bash blorp/test/test_scripts/test_install.sh`,
and a change to `scripts/blorp-compiler-bootstrap`, `blorp/Makefile`, or
`blorp/bootstrap.env` runs `bash blorp/test/test_bootstrap/test_bootstrap.sh`.

`scripts/ci` runs Linux jobs in containers built from `ci-image/Dockerfile`:
`linux-arm64-clang`, `linux-arm64-gcc`, `linux-amd64-gcc-components`,
`linux-amd64-gcc-platform`, `linux-amd64-gcc-language`, `tsan`, and `bootstrap`
(plus `seed-arm64` and `seed-amd64` with `--release`). Each job
archives the tested commit with `git archive`, mounts the local seed store
(`~/blorp-seeds`, or `BLORP_CI_SEED_STORE`) read-only, and mounts
`~/blorp-link-cache` read-write for `cached-link`. Deleting `~/blorp-link-cache`
is always safe and costs one rebuild per lane. Records live under `build/ci/`,
and `scripts/ci status` lists recorded and active containerized runs.

After each push to `main`, `.github/workflows/after-landing.yml` runs the
after-landing Linux jobs, builds each target's seed via `scripts/blorp-seed-build`,
and publishes `blorp-seed-<commit12>` on GitHub when every job passes.
`.github/workflows/retry-unstarted.yml` reruns that run once when its only
failures are jobs GitHub found no machine for.
`.github/workflows/blorp.yml` and `.github/workflows/benchmarks.yml` run on
manual `workflow_dispatch`.

## Blorp seed build

`make -C blorp` (or `make -C blorp compiler`) runs `scripts/blorp-compiler-bootstrap`
to generate compiler C from the pinned seed in `blorp/bootstrap.env`, then links
`blorp/build/blorp` (diagnostics off) and `blorp/build/blorp-test` (diagnostics
on). Output paths, `BLORP_CC`, `TEST_COMPILER_FLAGS`, `TEST_COMPILER_LTO_FLAGS`,
and `TEST_COMPILER_LIBRARIES` accept overrides.

`scripts/blorp-compiler-bootstrap` validates the repository, immutable
`blorp-seed-<12hex>` tag, full source commit, and all three SHA-256 digests in
`blorp/bootstrap.env`. Cache defaults to `$XDG_CACHE_HOME/blorp/seed` or
`$HOME/.cache/blorp/seed` (overridable via `BLORP_COMPILER_BOOTSTRAP_CACHE_DIR`);
cached bytes are rehashed before every use. `--print-path` resolves and verifies
without executing; `--print-id` prints the validated manifest identity without
downloading.

## Blorp fixpoint

`scripts/blorp-fixpoint --prove` builds A from the pinned seed, A builds B, B
builds C, and verifies B/C compiler-C identity plus A/B fixture parity. Exit
codes: `0` pass, `1` stage failure, `2` setup failure. Artifacts stay under
`blorp/build/fixpoint/`.

## Rotating the seed pin

Before emitting compiler C, the seed builds `blorp/scripts/embed_library.brp`
into `blorp/build/generated/embedded_library.brp`, and `blorp-seed-build c`
writes commit metadata into `blorp/build/generated/build_stamp.brp`. To rotate
the pin, update `BLORP_BOOTSTRAP_TAG`, `BLORP_BOOTSTRAP_SOURCE_COMMIT`, and all
three SHA-256 digests in `blorp/bootstrap.env` together from a published
`after-landing.yml` release's `SHA256SUMS`, then run the bootstrap, fixpoint,
and test gates against the new pin.
