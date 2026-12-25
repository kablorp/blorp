# Scripts

This directory holds the shell entrypoints for building and proving Blorp:

| Script | Purpose |
| --- | --- |
| `blorp-compiler-bootstrap` | Resolves, verifies and runs the pinned Blorp seed. |
| `ci` | Runs the Linux CI jobs in Docker, here or on another machine. |
| `land` | Lands a reviewed commit: before-landing jobs, pushes, after-landing CI, and on-demand seed releases on mac-studio. |
| `ci-image/Dockerfile` | The Ubuntu 26.04 image every Linux CI job runs in; the pinned Linux seeds were linked in it. |
| `blorp-fixpoint` | Proves the compiler reproduces its own C. |
| `blorp-seed-build` | Builds the compiler at one commit as a seed: A emits the compiler's C, and B, linked from it, must emit it again. |
| `blorp-seed-qualify` | Qualifies the compiler at one commit as a seed for this machine's target: `blorp-seed-build`, then the suites under B. |
| `target-triple` | Prints the native release target, such as `aarch64-apple-darwin`. |

## Validating a change

[`blorp/AGENTS.md`](../blorp/AGENTS.md), "Which gates a change runs", says
which suites a change runs before review, what `scripts/land` runs when it
lands, and when `scripts/blorp-fixpoint --prove` and
`bash blorp/test/test_bootstrap/test_bootstrap.sh` run; it owns the rest of
the validation rules too. A change to `scripts/ci`'s or `scripts/land`'s
`status` runs `bash blorp/test/test_scripts/test_ci_status.sh`, which starts
`scripts/ci` against a fake Docker.

`scripts/ci` runs the Linux jobs, each in its own container made from
`ci-image/Dockerfile` as the tested commit has it: `make -C blorp test` on
arm64 with Clang and with GCC and on amd64 with GCC, the ThreadSanitizer
suites, and the bootstrap shell test. The seed jobs, `seed-arm64` and
`seed-amd64`, run `blorp-seed-qualify` and keep its seed and provenance in
the run's record. By default it runs the before-landing jobs: the two
arm64 lanes, without the language fixtures (`make -C blorp
test-e2e-language`), and the ThreadSanitizer suites. `--after` runs only
what before-landing skipped: `test-e2e-language` on both arm64 lanes
(reusing the cached test compiler and driver), full `make test` on
`linux-amd64-gcc`, and `bootstrap` (without re-running `tsan` or the seed
jobs). `--release` runs `seed-arm64` and `seed-amd64`. A job gets the commit through
`git archive` and builds the compiler from the pinned seed, which it reads,
with no network, from the seed store of the machine that runs Docker.
The test lanes and the ThreadSanitizer job also mount that machine's
`~/blorp-link-cache` read-write, where `cached-link` keeps the test
compilers and drivers they build: a later job that builds one from the same
C with the same command and image copies it instead
([`TEST_SPEED_PLAN.md`](../docs/TEST_SPEED_PLAN.md), T7). The image's
user, uid 1001, must be able to write it, as Docker Desktop on macOS allows.
Deleting the folder is always safe; it costs one rebuild per lane.
`--host NAME` runs the jobs on that machine's Docker over ssh, and `--job
NAME` picks jobs; `scripts/ci --help` has the rest. Each run records its
logs, `summary.txt` and `status` under `build/ci/`, and `scripts/ci status`
lists them, with the jobs that machine's Docker is running now under their
runs: every container is labelled with its run and job, so a run started from
another checkout, as a landing's before-landing run on mac-studio is, is
listed as running where its containers are.

`scripts/land` lands a reviewed commit from its worktree; `scripts/land
--help` has its steps. It stops on a failed after-landing run of `main`, on
a worktree with changes, and on a commit that does not contain mac-studio's
`main`. It runs the before-landing jobs, natively here and with
`scripts/ci` on mac-studio, pushes the commit to `main` on mac-studio and
on `origin`, fast-forwards `main` here, and starts `scripts/land after` on
mac-studio, detached, to run `scripts/ci --after`. `scripts/land release`
starts an on-demand seed qualification run (`scripts/ci --release`) on
mac-studio and, when both seed jobs pass, publishes the release
`blorp-seed-<commit12>` in `~/blorp-releases/` there and tags the commit
in mac-studio's clone. `scripts/land status` lists every run mac-studio is
doing, before-landing runs included, so it says whether mac-studio is busy
before a timed measurement; `scripts/land rerun` starts an after-landing run
again.

While mac-studio is unreachable, `.github/workflows/after-landing.yml` runs
`scripts/ci --after`'s jobs on GitHub after every push to `main`
([`CI_PLAN.md`](../docs/CI_PLAN.md), L6a). Beside them it builds the
commit's seeds with `blorp-seed-build`, and when every job has passed it
publishes the release `blorp-seed-<commit12>` on GitHub (L6b). The other
GitHub workflows, `.github/workflows/blorp.yml` and
`.github/workflows/benchmarks.yml`, run only on manual `workflow_dispatch`;
a manual run of `blorp.yml` runs the four test lanes and ThreadSanitizer.

The Makefile's explicit component selection (`COMPONENT_SOURCES` in
`blorp/test/driver/driver.brp`; `TARGET_COMPONENT_SOURCES=<paths>` overrides
it) runs the test files, one program per listed directory (its phase), with C11
`-O0` linking and strict native memory checks.
The Blorp test driver that `make` builds runs it and the e2e selection, as
`TEST_SHARDS` drivers at once, each with a share of the cases.
The native e2e selection runs the real-main cases and process-runtime
lifecycle checks through ordinary Blorp TestSuites, with exact output, strict
accounting and ASan/UBSan checks. The test targets use the already-built test
compiler, `blorp/build/blorp-test`. Every `*.test.brp` file is selected and run; the
full component run fails on one that `COMPONENT_SOURCES` does not list.

## Blorp seed build

`make -C blorp` (or the explicit `compiler` target) uses
`scripts/blorp-compiler-bootstrap` to generate compiler C through a pinned
Blorp seed's direct CLI, then links it twice at `-O0`: the `blorp` command,
`blorp/build/blorp` (`BLORP_COMPILER`), with memory diagnostics disabled, and
the test compiler, `blorp/build/blorp-test` (`BLORP_TEST_COMPILER`), with them
enabled. `test-compiler` generates once and links only the test compiler.
`link-test-compiler` still links an explicitly supplied C path for fixpoint
stages. The test targets run only `BLORP_TEST_COMPILER`: e2e checks the strict
allocation report on every compile, which only a diagnostic link prints, and
the two builds never share a path. Output paths, `BLORP_CC`,
`TEST_COMPILER_FLAGS` and `TEST_COMPILER_LIBRARIES` accept Make command-line
overrides. `TEST_COMPILER_LTO_FLAGS`, which `scripts/ci` sets to `-flto=auto`
for its GCC jobs, also comes from the environment. Recipes run one at a time, because `compiler` and `test-compiler`
both link the test compiler and the test targets run compiled programs.

The resolver uses the real `blorp/bootstrap.env` pin, recorded when the pin
last changed. The pinned `blorp-seed-e8fad17d6300`'s two Linux digests come
from `mac-studio`'s seed release (`scripts/land release`, published in
`~/blorp-releases/blorp-seed-<commit12>/`, linked in `ci-image` per
[`CI_PLAN.md`](../docs/CI_PLAN.md), C4) and its macOS digest was qualified
natively with `scripts/blorp-seed-qualify`; all three emit identical
compiler C. Later releases come from `after-landing.yml`, with all three
seeds (L6b). The seed store, `~/blorp-seeds` on this project's
machines, holds all three seeds and their provenance in the resolver's cache
layout, `<repo>/<tag>/<target>/<digest>/blorp`; point
`BLORP_COMPILER_BOOTSTRAP_CACHE_DIR` at it. The resolver validates the full
source commit, matching immutable `<family>-seed-<12hex>` tag and all three
SHA-256 values. When its cache lacks the seed it downloads
`<family>-<target>` from that release, and it rehashes cached bytes before
every use.
The release family is one named value in the resolver, `seed_release_family`. It
is `blorp`, the family `after-landing.yml` publishes.
The separate cache defaults to `$XDG_CACHE_HOME/blorp/seed` or
`$HOME/.cache/blorp/seed`; `BLORP_COMPILER_BOOTSTRAP_CACHE_DIR`
is its only explicit override. Relative cache paths resolve from the repository
root. Release identity cannot be overridden through environment variables.
Before running the seed the resolver prints one line to stderr, such as
`Blorp bootstrap: seed blorp-seed-0bb93894dcf2 (cached)` (or `downloaded`), so a
build log shows which seed built the compiler.
`--print-path` verifies the seed without running it; `--print-id` validates and
prints the repository, tag and source commit without downloading it. Other
arguments are forwarded unchanged from the repository root.
The cache was `$XDG_CACHE_HOME/blorp/blorp2-bootstrap` before the rename to Blorp; that
directory is no longer read and can be deleted.

The `example` target uses the newly built `blorp` command. `test` builds the test
compiler and runs its explicit self-hosted component and native e2e selections;
`test-target-components` uses an already-built test compiler.
Run the isolated behavioral shell tests with
`bash blorp/test/test_bootstrap/test_bootstrap.sh`; they use fake transport,
seed and C compiler tools, including quoted paths and parallel target requests.
It is one of two sanctioned shell tests, with `test_ci_status.sh` for
`scripts/ci`: the resolver and recipes it covers are shell tooling. Cold/warm
clean-checkout qualification uses the actual published seed assets.

## Blorp fixpoint

`scripts/blorp-fixpoint` builds **A** from the pinned seed, A builds **B**,
B builds **C**, and C compiles the source again, all linked at `-O0` through
`test-compiler`/`link-test-compiler`. `--prove` requires B/C source-C identity
and A/B exit/stdout/stderr/emitted-C parity for every fixture. It exits 0 for
that bounded proof, 1 at a failed stage, and 2 for setup failure. Full resource
qualification is DEFERRED; a successful fixpoint result claims only the named
stages. The component and native e2e suites do not run under B here:
`make -C blorp test` runs them with A's test compiler, and
`blorp-seed-qualify` runs them with B in the seed jobs. The script's
`--help` shows how to run them with a local B.
`--frontier` reports the first failed rung of the same ladder and exits 0
except for setup failures. The old per-file parse inventory is
DEFERRED because its filesystem driver is unported; the actual seed/A loader
still parses the compiler source.
Artifacts, hashes and explicit coverage status stay under
`blorp/build/fixpoint/`. See `--help` for the current rungs.

## Rotating the seed pin

Before the compiler C, the same seed builds `blorp/scripts/embed_library.brp`,
whose output `blorp/build/generated/embedded_library.brp` holds the standard
library the compiler embeds. Both are Make file targets, so they are rebuilt only
when the library or the generator changes; `blorp-seed-build` runs the
target before reference A.
`blorp/bootstrap.env` names the seed release and its three SHA-256 values.
Rotate the tag, source commit and all three digests together, to a release
that `after-landing.yml` published on GitHub: its `SHA256SUMS` holds the
three digests, and every target in it emitted the same compiler C. Then
install all three seeds in `~/blorp-seeds`.

The seed is driven as `compile INPUT --library-root DIR -o OUTPUT` by
`generate-compiler` and the generator target in `blorp/Makefile`, the seed step of
`blorp-seed-build`, and the fake seed in `blorp/test/test_bootstrap/test_bootstrap.sh` (its
two seed argument lists). A change to the seed's command line moves those with the pin.

The seed qualification's fixture parity step deliberately accepts only exit 0 and 1
for a fixture: an exit 4 (a fault in blorp) or 2 or 3 fails the step.
A pin change runs all three gates against the new pin before it lands, as
`blorp/AGENTS.md` ("Which gates a change runs") requires for `bootstrap.env`.
