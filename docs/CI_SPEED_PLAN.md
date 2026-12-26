# Make the GitHub CI jobs faster, and bound each one

Status: measured and planned on 2026-12-26. Landing 1, a measured time bound
on every job, is routine and lands with this plan. The speedups, D1 to D6,
are Keith's to decide; each comes with its YAML and its measured or
estimated saving.

Keith, 2026-12-26: "We started running CI in github again. I want to make
sure our jobs are running much faster than before. Today job length needs to
have some upper bound; but we need to get it to be significantly faster than
it is today." On 2026-12-24 he set the cap: 8 minutes a job to start, 5 as
the goal ([`CI_PLAN.md`](CI_PLAN.md), L6a).

## Problem

GitHub runs `.github/workflows/after-landing.yml` on every push to `main`
(CI_PLAN, L6a and L6b). It is already much faster than the GitHub CI that ran
until the suspension, but its slowest job, amd64's `make test`, is about
twice the cap, and the bounds on its jobs were guesses (30, 10, 10 and 5
minutes), not measurements.

**Before: the GitHub CI of 2026-12-08 and 09** (`Blorp` workflow, 30 passing
runs, 48111928303 to 48248256289):

| Job | Runner | Median | Range |
| --- | --- | ---: | ---: |
| Seed, aarch64 Linux | ubuntu-24.04-arm | 32.3 min | 21.7–33.5 |
| Seed, aarch64 macOS | macos-15 | 25.9 | 22.4–36.3 |
| Seed, x86-64 Linux | ubuntu-24.04 | 20.8 | 20.0–31.4 |
| Linux ARM64 Clang | ubuntu-24.04-arm | 19.9 | 13.8–20.9 |
| Linux x64 GCC | ubuntu-latest | 18.6 | 14.7–22.5 |
| macOS ARM64 Clang | macos-15 | 15.7 | 11.5–18.4 |
| Linux x64 Clang | ubuntu-latest | 15.6 | 12.0–19.6 |
| Linux x64 Clang ThreadSanitizer | ubuntu-latest | 3.4 | 2.6–8.0 |
| Seed publish | ubuntu-latest | 0.5 | 0.5–0.6 |

A run took 53.1 minutes (median; 44.8 to 84.4) and about 153 minutes of
runner time.

**Today: `after-landing.yml`** (18 runs on `main`, 51791707658 to
51904643836, 2026-12-25 and 26; passing jobs only, reruns counted once):

| Job | Runner | Median | Range | Bound until now |
| --- | --- | ---: | ---: | ---: |
| `linux-amd64-gcc` (all of `make test`) | ubuntu-24.04 | 15.1 min | 11.6–19.8 | 30 |
| `linux-arm64-clang` (language fixtures) | ubuntu-24.04-arm | 4.6 | 3.2–4.8 | 30 |
| `linux-arm64-gcc` (language fixtures) | ubuntu-24.04-arm | 3.5 | 2.4–4.0 | 30 |
| `compiler-c` | ubuntu-24.04 | 1.4 | 1.1–1.9 | 10 |
| `seed`, aarch64 Linux | ubuntu-24.04-arm | 1.2 | 0.9–1.4 | 10 |
| `seed`, x86-64 Linux | ubuntu-24.04 | 1.2 | 0.8–1.4 | 10 |
| `bootstrap` | ubuntu-24.04-arm | 0.7 | 0.6–0.8 | 30 |
| `seed`, aarch64 macOS | macos-15 | 0.6 | 0.5–0.9 | 10 |
| `publish` | ubuntu-24.04 | 0.4 | 0.2–1.2 | 5 |

A run that passed on its first attempt took 15.2 minutes (median; 13.3 to
20.3) and about 29 minutes of runner time. Only `linux-amd64-gcc` is over the
cap. Separately, the macOS seed job waited for a runner for 2.5 minutes
(median; up to 10.1), and in 4 of the 18 runs GitHub cancelled it unstarted
after 15 minutes ("The job was not acquired by Runner of type hosted even
after multiple attempts"), which fails the run until someone reruns it.

The raw numbers are in the main checkout's `build/ci-speed/`: `runs/`
(GitHub's job and step timings for every run), `jobs.json`,
`today-table.txt`, and `measure1/` and `measure2/` (the timestamped job
records below).

## Background

- **Runners.** Every Linux job runs `scripts/ci` in the CI image
  (`scripts/ci-image/Dockerfile`: Ubuntu 26.04, GCC 15.2, clang 21.1.8),
  built on the runner at the start of the job. GitHub's free runners for a
  public repository have 4 CPUs and 16 GB. The arm64 runners were all
  Neoverse-N2; the amd64 runners varied: AMD EPYC 9V45, Intel Xeon 6975P-C
  and 6973P-C. The amd64 job's range, 11.6 to 19.8 minutes, follows the CPU
  it gets.
- **Where `make test` comes from.** `scripts/ci`'s job script builds the
  test compiler (the seed writes `blorp.c`, then one C compile at `-O2`; GCC
  adds `-flto=auto`), then runs the format check, the components, and the
  two e2e groups, each with four shard drivers
  ([`TEST_SPEED_PLAN.md`](TEST_SPEED_PLAN.md), T4a). A passing job's log
  stays inside the runner; only a failed job uploads its record.
- **Precedent.** TEST_SPEED_PLAN measured and decided most per-suite levers
  (T1 to T8). T6 rejected splitting the compiler's C into several files: on
  GCC, `-flto=auto` already builds the one file on every core, and Clang has
  no equivalent. T7's cache of linked test compilers works on mac-studio but
  never hits on GitHub: each runner builds its own image, whose Docker ID is
  new each time, and the ID is part of the cache key.

## Where the time goes

A measurement branch, `ci-speed-measure`, ran the after-landing jobs with
every log line timestamped (runs 51907225021 and 51909003305). It never
lands. On amd64, an EPYC 9V45 runner, `make test` took 745 s:

| Phase | Seconds | Notes |
| --- | ---: | --- |
| The seed writes the compiler's C | 9 | |
| Link the test compiler, GCC `-flto=auto` | 67 | 73 on a Xeon |
| Format check, build the driver | 4 | |
| Components | 277 | shards ended after 107, 162, 202 and 277 s |
| Platform e2e: prepare | 56 | one driver builds every program first |
| Platform e2e: shards | 258 | shards ended after about 135 to 254 s |
| Language e2e: prepare and shards | 72 | |

Before that, the job builds the image (about 42 s) and copies the commit in.

- **The groups run one after another,** each on four cores: 663 of the 745
  s are tests that do not depend on each other once the test compiler and
  the driver exist.
- **The shards are uneven.** A component shard runs every fourth program,
  so whichever shard draws the formatter's and the checker's programs ends
  last: 277 s against the mean's 187.
- **The arm64 lanes mostly build.** `linux-arm64-clang` spends 132 of its
  220 s linking the test compiler on one core, for 66 s of language
  fixtures; `linux-arm64-gcc` spends 70 of its 164.
- **Clang at `-O1` does not help.** Linking the test compiler at `-O1`
  instead of `-O2` took 122 s instead of 132, and the fixtures 5 s longer.
- **The image** takes 22 to 45 s to build in each of the six Docker jobs of a
  run.

## Proposed solution

### Landing 1: a measured bound on every job (routine; lands with this plan)

Each job's `timeout-minutes` becomes its slowest passing run on `main` since
the workflow began, plus a quarter and at least two minutes, rounded up to
the minute. The matrix job takes its bound from each entry.

| Job | Slowest run | Bound |
| --- | ---: | ---: |
| `linux-amd64-gcc` | 19.8 | 25 |
| `linux-arm64-clang` | 4.8 | 7 |
| `linux-arm64-gcc` | 4.0 | 6 |
| `bootstrap` | 0.8 | 3 |
| `compiler-c` | 1.9 | 4 |
| `seed` (each target) | 1.9 | 4 |
| `publish` | 1.2 | 4 |
| `benchmarks.yml` (dispatch only; run 51909268151) | 8.9 | 12 |
| `blorp.yml` (dispatch only; run 51909265557) | PENDING | PENDING |

**When a job reaches its bound.** A probe on the measurement branch (run
51909003397: a 1-minute bound, a 150 s sleep) showed what GitHub does:

- it cancels the running step and marks the job `cancelled`, with the
  annotation "The job has exceeded the maximum execution time of 1m0s";
- steps under `if: failure()` are skipped, while `if: cancelled()` and
  `if: always()` still run;
- the run is not a success, so `publish` does not release a seed.

So the record upload, today `if: failure()`, becomes `if: failure() ||
cancelled()`, or a timed-out job would leave no log. And a timed-out run is a
failure to fix, not a cancellation to rerun: CI_PLAN's L6a step 3, which
reruns a cancelled run, now says so. The bound counts only the time a job
runs; a job waiting for a runner, as the macOS seed does, is not bounded by
it.

The bounds are re-measured with each speedup below, so that the cap, not
today's slowest job, becomes the bound once every job is within it.

### Decisions for Keith, ranked by saving

#### D1. Run amd64's `make test` as three jobs at once (measured)

The components, the platform e2e and the language e2e become three jobs on
three runners, each building its own test compiler. In run 51909003305 the
three took 6.8, 8.0 and 3.1 minutes side by side, so amd64's tests ended
after 8.0 minutes instead of 12.9 to 19.8. They cost about 5 more minutes of
runner time a run (two more images and test compiler builds). On mac-studio
the same three jobs would run as three containers at once.

Current, `.github/workflows/after-landing.yml` and `scripts/ci`:

```yaml
          - { job: linux-amd64-gcc, runner: ubuntu-24.04, timeout: 25 }
```

```bash
    "linux-amd64-gcc linux/amd64 gcc test"
after_landing_jobs="linux-arm64-clang linux-arm64-gcc linux-amd64-gcc bootstrap"
    test) make -C blorp test ;;
```

Proposed (bounds from run 51909003305, re-set after five runs on `main`):

```yaml
          # make test's three groups at once (docs/CI_SPEED_PLAN.md, D1).
          - { job: linux-amd64-gcc-components, runner: ubuntu-24.04, timeout: 9 }
          - { job: linux-amd64-gcc-platform, runner: ubuntu-24.04, timeout: 10 }
          - { job: linux-amd64-gcc-language, runner: ubuntu-24.04, timeout: 6 }
```

```bash
    # make test's three groups as jobs of their own, which run at once.
    "linux-amd64-gcc-components linux/amd64 gcc components"
    "linux-amd64-gcc-platform linux/amd64 gcc e2e-platform"
    "linux-amd64-gcc-language linux/amd64 gcc e2e-language"
after_landing_jobs="linux-arm64-clang linux-arm64-gcc linux-amd64-gcc-components linux-amd64-gcc-platform linux-amd64-gcc-language bootstrap"
    components) make -C blorp test-compiler && make -C blorp format-check test-target-components ;;
    e2e-platform) make -C blorp test-compiler && make -C blorp test-e2e-platform ;;
    e2e-language) make -C blorp test-compiler && make -C blorp test-e2e-language ;;
```

Coverage is unchanged: the same targets run on the same image and compiler.
Recommendation: yes. It is the largest measured saving and needs no new
mechanism.

#### D2. Retry the macOS seed job when GitHub cannot find a runner (measured)

4 of 18 runs failed only because the macOS seed job was never started. A
small workflow reruns such a run's failed jobs once, and only when every
failed job is `cancelled` without a step run:

```yaml
name: Retry unstarted jobs
on:
  workflow_run:
    workflows: [After landing]
    types: [completed]
permissions:
  actions: write
jobs:
  retry:
    if: github.event.workflow_run.conclusion == 'failure' && github.event.workflow_run.run_attempt == 1
    runs-on: ubuntu-24.04
    timeout-minutes: 3
    env:
      GH_TOKEN: ${{ github.token }}
      GH_REPO: ${{ github.repository }}
      RUN: ${{ github.event.workflow_run.id }}
    steps:
      - name: Rerun a run whose only failures never started
        run: |
          # A job GitHub never gave a runner is cancelled with no steps; a
          # job cancelled at its timeout has steps, and counts as a failure.
          failures=$(gh api "repos/$GH_REPO/actions/runs/$RUN/jobs" --jq \
            '[.jobs[] | select(.conclusion == "failure"
              or (.conclusion == "cancelled" and (.steps | length) > 0))] | length')
          if [ "$failures" = 0 ]; then gh run rerun "$RUN" --failed; fi
```

It saves the landing that would stop on the red run and the person who
reruns it; the retried run publishes about 15 minutes later. The
alternative, building the macOS seed only when a rotation needs it, takes
macOS out of every run but adds a step to each rotation. Recommendation:
the retry.

#### D3. Split the platform e2e across two runners (estimated)

After D1 the platform job is the longest, at 8.0 minutes: 85 s to build, 66
s to prepare and 284 s of shards on that runner. Running eight shards on two
runners instead of four on one would make each about 5.6 minutes, if the
shards split evenly, which they do not yet (D4). The Makefile's shard loop
would take which of several machines it is:

```make
# Which of several machines runs this group, as INDEX/COUNT: each runs
# TEST_SHARDS drivers, and together they run TEST_SHARDS × COUNT shards.
TEST_MACHINE := 0/1
```

```make
	BLORP_LEAK_CHECK=strict "$(TEST_DRIVER)" $(1) "$$((first + index))/$$total" "$$@"
```

Each machine still prepares every program, so the 66 s is paid twice.
Recommendation: after D1 and D4, if the platform job is still over 5
minutes.

#### D4. Even shards (estimated; needs per-program times first)

Shards take every fourth program or case, so their ends spread from 107 to
277 s in the components and from 135 to 254 s in the platform e2e. Shards
that claim the next program when they finish would end near the mean:
about 190 s for the components (−87 s) and about 200 s for the platform
shards (−55 s). It would also shorten every lane here, macOS's included.
It is a change to the test driver, which TEST_SPEED_PLAN owns (T4b plans
`concurrently` in place of the shard processes), and its first step is the
per-program times that the driver does not print yet. Recommendation: the
times now, the balancing in T4b.

#### D5. Keep the image and the linked test compilers between runs (partly measured)

Save the built image to GitHub's cache, keyed by the Dockerfile's hash and
the architecture, and load it instead of building it. A loaded image keeps
its Docker ID, so T7's link cache (`~/blorp-link-cache`) can be cached too
and hits whenever the compiler's C is unchanged: in 13 of the last 30
landings. Loading takes PENDING s against a 22 to 45 s build. A hit saves the
test compiler's link: 67 to 73 s on amd64, 132 s on `linux-arm64-clang` and
70 s on `linux-arm64-gcc`.

```yaml
      - name: Restore the CI image
        id: image
        uses: actions/cache/restore@v5
        with:
          path: ${{ runner.temp }}/blorp-ci.tar.zst
          key: blorp-ci-${{ runner.arch }}-${{ hashFiles('scripts/ci-image/Dockerfile') }}
      - name: Load the CI image
        if: steps.image.outputs.cache-hit == 'true'
        run: zstd -d -c "$RUNNER_TEMP/blorp-ci.tar.zst" | docker load
      - name: Restore linked test compilers
        uses: actions/cache@v5
        with:
          path: ~/blorp-link-cache
          key: link-${{ matrix.job }}-${{ github.sha }}
          restore-keys: link-${{ matrix.job }}-
```

The image then changes only when the Dockerfile does, so apt updates wait
for an edit to it; the seeds, which are linked in the image, become more
reproducible for that. Cost: two cache steps per job and a save job when the
Dockerfile changes, against about a minute on the hit runs. Recommendation:
after D1.

#### D6. No after-landing run for a commit CI does not test (measured)

7 of the last 30 landings changed only `docs/`, `benchmarks/` or Markdown,
which no job reads. Leaving them out saves the whole run, about 29 minutes
of runner time each, and their seeds would equal their parent's:

```yaml
on:
  push:
    branches: [main]
    paths-ignore: ['docs/**', 'benchmarks/**', '*.md']
```

It shortens no job. Recommendation: Keith's call on runner time.

#### Also found

- **`blorp.yml` no longer runs on arm64 Linux.** Dispatched once (run
  51909265557), its ARM64 job failed in 21 s: the pinned arm64 seed, linked
  in the Ubuntu 26.04 image, needs a newer glibc than the runner's Ubuntu
  24.04. Its other lanes duplicate `scripts/ci`'s on older compilers.
  Recommendation: remove it, a decision for Keith.
- **Larger GitHub runners** are paid, so they are not proposed.

## Scope and non-goals

Landing 1 touches only the three workflows and the CI docs. The speedups
touch `.github/workflows/`, `scripts/ci` and, for D3 and D4,
`blorp/Makefile` and `blorp/test/driver/`. The before-landing jobs, which
run on this Mac while mac-studio is unreachable, are not in scope, though
D4 would shorten them too.

## Risks and unknowns

- **One sample each.** D1's 8.0 minutes is one run on one CPU model; the
  amd64 runners vary by about 1.7 times. Its bounds are set wide and
  re-measured after five runs on `main`.
- **The bounds can cancel a slow but healthy job** on an unusually slow
  runner. The quarter and two-minute margin covers the range measured so far;
  a job cancelled at its bound shows the annotation above.

## Acceptance criteria

- **Landing 1:** every job in `.github/workflows/` has a `timeout-minutes`
  from the tables above; a check run of `after-landing.yml` on a branch passes
  every job within its bound; the probe run 51909003397 shows the behaviour
  described.
- **Each speedup:** a before and after table of its jobs from runs on
  `main`, at least five after it lands, in this file.

## Release strategy

One landing per decision, in the order D1, D2, D5, then D3 and D4 after
per-program times. While mac-studio is unreachable each lands by hand
(CI_PLAN, L6a), after a check run of the changed workflow on a branch.

## Results

PENDING
