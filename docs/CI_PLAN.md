# Run CI in Docker, land with one script, qualify after landing

Status: approved by Keith on 2026-12-09 ("Approve all"), every decision as
recommended; he settled D2 himself the same day. The plan answers a
soundness review's 6 major and 6 minor findings. L1 to L5 have landed
(see [L1 results](#l1-results), [L2 results](#l2-results),
[L3 results](#l3-results), [L4 results](#l4-results) and
[L5 results](#l5-results)). On 2026-12-14 Keith approved trimming `--after`
to skip `tsan` and already-run arm64 before-landing suites and moving seed
qualification and release publishing to on-demand `scripts/land release`
(`scripts/ci --release`). On 2026-12-23 `scripts/land status` began to list
every run mac-studio is doing, before-landing runs included (see [Status lists
every run](#status-lists-every-run)). On 2026-12-24, with mac-studio
unreachable, the after-landing jobs moved to GitHub's hosted runners (see
[L6a](#l6a-after-landing-jobs-on-github)), and the same workflow began to
publish every landed commit's seed release on GitHub (see
[L6b](#l6b-seed-releases-on-github)). `origin` is GitHub again; where
this plan says GitLab, it describes `origin` as it was on 2026-12-09.

## Problem

GitHub suspended the project's account on 2026-12-09. Since then:

- **Nothing runs CI.** The Linux lanes (x64 and ARM64, Clang and GCC), the
  ThreadSanitizer job and the Seed job, which qualified and published a seed
  after every push to `main`, ran only on GitHub's runners. A landing has
  one gate, `make -C blorp test` on macOS.
- **No seed can be fetched.** The bootstrap downloads each target's pinned
  seed from a GitHub release, and those answer 404. No Linux seed was cached
  anywhere, so no Linux machine could build the compiler.
- **Landing is by hand.** A task lands by merging to `main` here, then
  `git push mac-studio main` and `git push origin main`, where `origin` is
  now GitLab. mac-studio's remote is a fresh clone, `~/blorp`, set to
  accept pushes to its checked-out `main` (D2, decided).

CI was also slow before the suspension. At `334d30d43`, before
TEST_SPEED_PLAN's T1, a landing's run took about 45 minutes: the test jobs
(the slowest 18.8 minutes), then the Seed jobs (the slowest 25.3). e2e ran
seven times per landing, and the landing waited for all of it.

Keith asked for CI that runs locally "(and potentially remote), but always
run via docker", made faster, "potentially not running e2e tests very
often". He then sketched a land script:

1. offer a rebase onto `mac-studio/main`;
2. test the task's branch;
3. merge to local `main` and create a release;
4. push both to mac-studio;
5. queue an e2e run for afterward, adding "Not sure how we'd find out about
   failures."

## Background

**Measured with the C1 image, Ubuntu 26.04,** at `79643505a`, on
mac-studio's Docker (18 CPUs, 48 GB), the three lanes at once. Each lane
built its compiler from the stored seed, mounted read-only with no network,
and got the source by `docker cp` of `git archive`, which is C2's mechanism.
Logs are in `build/ci-2026-12-09/` in the main checkout.

| Phase | arm64 clang 21 | arm64 GCC 15 | amd64 clang 21 |
| --- | ---: | ---: | ---: |
| Build the compiler from the seed | 73 s | 106 s | 115 s |
| Build the test driver | 20 s | 36 s | 27 s |
| Format check | 2 s | 3 s | 3 s |
| Components | 269 s, TOML crash | 382 s, pass | 389 s, TOML crash |
| e2e | 324 s, pass | 328 s, pass | 1,983 s, pass |

- **GCC 15.2 and clang 21 build everything under `-Werror`,** and every lane
  passed e2e. The clang lanes' one failure is the TOML stack overflow the
  containers found. At `7b2ca33b2`, which fixed it, the arm64 clang lane
  passes everything in 636 s: compiler 64 s, driver 18 s, format 2 s,
  components 252 s, e2e 299 s.
- **The image needs `libclang-rt-dev` and `python3`,** for clang's sanitizer
  runtimes and the allocation-site suite. The first run lacked both.
- **amd64 compiles at about native speed, but its e2e takes six times as
  long.** e2e starts thousands of processes, which the emulation slows:
  300 starts of `/bin/true` take 2.6 s in an amd64 container, 0.08 s in an
  arm64 one.
- **ThreadSanitizer passes on arm64 Linux** (85 s, Ubuntu 24.04 on the M4),
  though the workflow's comment says it needs x86-64.
- **For comparison,** the native macOS `make test` took 811 s in
  TEST_SPEED_PLAN's T1 results, with a cold e2e of 592 s.

The e2e phase by suite, arm64, 324 s:

| Group | Suites | Time |
| --- | --- | ---: |
| Language fixtures | surface, calls, records, control flow, strings, lists, operators, dict, Float32, Int32, TOML, WAV, debug, permissions | 195 s |
| Platform | the runtime C suites, the `blorp` command, current directory, and the compiled fs, concurrency, fiber and process suites | 98 s |
| Memory layout | release, static objects, strings, peak heap, allocation sites, reuse, recursive unions | 3 s |

**The compiler's C is portable.** Platform differences in the runtime are
preprocessor branches. The macOS seed and a Linux build of the same
compiler emit byte-identical C for `blorp/src/main.brp` and the embedded
library. The same C can still behave differently: stack size, libc
formatting, undefined behaviour, and each C compiler's warnings.

**The Linux seeds, rebuilt.** The macOS seed pinned for
`blorp-seed-43e2a3e1f6f4` is cached. Its C, linked as the Seed job links a
seed (Ubuntu 24.04, clang 18.1.3), gives Linux seeds that rebuild their own
C byte for byte and relink to the same digest. They do not match the
digests pinned in `bootstrap.env`: GitHub's runners linked with a toolchain
that differed in some detail. They are stored with their C and provenance
in `~/blorp-seeds` here and on mac-studio, in the bootstrap cache's layout.
A verified cache hit writes nothing, so containers mount the store
read-only.

## Proposed solution

Every Linux job runs in one pinned image (C1), started by one script (C2),
here or on mac-studio. Landing runs a short set of jobs before the merge
and the rest after it (C3). After landing, the Seed job's qualification
runs as before and publishes a release (C4). A land script does the steps
in order (C5).

### C1. One image

`scripts/ci-image/Dockerfile`:

```dockerfile
# The one environment for every Linux CI job: here, on mac-studio, or on a
# hosted runner. Built per platform on whichever Docker daemon runs the job,
# and tagged by this file's hash, so a change here rebuilds it.
FROM ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8
# clang and GCC are the two C compilers the lanes test, and libclang-rt-dev
# holds clang's sanitizer runtimes, which the test driver links. python3 runs
# blorp/scripts/allocation-sites for its e2e suite; gdb is for a failed run's
# backtrace. Nothing a job runs needs the network.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        binutils clang gcc gdb libc6-dev libclang-rt-dev make python3 \
    && rm -rf /var/lib/apt/lists/*
RUN useradd --create-home ci
USER ci
WORKDIR /home/ci
```

Ubuntu 26.04 ships clang 21 and GCC 15.2, the GCC that GitHub's runners had
moved to (D1). Apt packages move between image builds, so every job logs its
compiler versions.

### C2. One CI script: `scripts/ci`

```sh
scripts/ci                                 # the before-landing jobs, for HEAD, here
scripts/ci --host mac-studio               # the same, on mac-studio's Docker
scripts/ci --host mac-studio --after main  # the after-landing jobs, for main
scripts/ci --job linux-arm64-gcc           # one job
scripts/ci status                          # this machine's runs and running jobs
```

- **What it tests is a commit.** `git archive <commit>` is streamed into a
  created container with `docker cp -` and lands at `/src`, owned by root.
  The job copies it into its home and works there. Nothing is bind-mounted
  from the checkout, so a job never writes the host's `blorp/build`, and a
  remote daemon works exactly like the local one. An archive has no `.git`,
  so the job receives the commit as `BLORP_CI_COMMIT` for its provenance.
- **The compiler is built from the seed** by the ordinary
  `make -C blorp test-compiler`. The seed store is mounted read-only as the
  bootstrap's cache (`BLORP_COMPILER_BOOTSTRAP_CACHE_DIR`). It is the
  `~/blorp-seeds` of the machine that runs Docker, so its absolute path is
  read from that machine.
- **The jobs:**

  ```bash
  # name               platform     C compiler  runs
  JOBS=(
      "linux-arm64-clang linux/arm64 clang      test"
      "linux-arm64-gcc   linux/arm64 gcc        test"
      "linux-amd64-gcc   linux/amd64 gcc        test"
      "tsan              linux/arm64 clang      tsan"
      "bootstrap         linux/arm64 clang      bootstrap"
      "seed-arm64        linux/arm64 clang      seed"
      "seed-amd64        linux/amd64 clang      seed"
  )
  ```

  - `test` is `make -C blorp test`, or the part of it C3 runs before
    landing.
  - `tsan` is `test-compiler` then `test-runtime-tsan`.
  - `bootstrap` is `blorp/test/test_bootstrap/test_bootstrap.sh`.
  - `seed` is C4's qualification.
- **The jobs of a run start together,** each in its own container. There is
  no cap: a VM that runs out of memory fails its job with exit 137, and the
  run reports it.
- **A run's record** is a folder: a log per job, compiler versions first;
  `summary.txt` with each job's result and time; and `status`, which is
  `running`, `passed` or `failed`. A run here writes it to
  `build/ci/<commit12>/`. The script exits nonzero when a job failed.
- **`--host <name>`** sets `DOCKER_HOST=ssh://<name>`, which replaces the
  removed `scripts/docker-gate`'s snapshot commits and remote checkout.

The macOS jobs are native `make` targets, since Docker cannot run macOS.

### C3. Before landing and after landing

Following Keith's outline, the language fixtures move after landing:

| Run | Jobs |
| --- | --- |
| Before landing, on the branch's tip; the landing waits | macOS, native: format check, components, platform e2e. `linux-arm64-clang` and `linux-arm64-gcc`: format check, components, platform e2e. `tsan`. |
| After landing, on mac-studio; nothing waits | Every job in C2's table, with all of e2e. |

This changes what guards a landing:

- The components, which compile and check programs through every phase, still
  run before landing on every lane.
- The 14 language-fixture suites no longer guard landing on any platform. A
  regression that only a fixture shows lands, and the after-landing run
  reports it later (D4). That covers wrong emitted C, and also a GCC warning
  on emitted C or a platform difference in behaviour.
- The fixtures stop running on macOS in CI altogether. A developer's
  `make -C blorp test` still runs them.
- After landing, clang e2e runs under the seed jobs' compiler B, as the Seed
  job did. GCC e2e runs under the test lanes' compiler, on both platforms.

The driver names its two groups. Today `run_native_suites` in
`blorp/test/driver/driver.brp` runs 46 suites in one list. It becomes two
explicit lists, not derived from names or folders, and each group gets a
target:

```make
# The e2e suites whose results can differ by platform or C compiler: runtime
# C and the natives that call the OS. Every lane runs them before landing.
test-e2e-platform: build-test-driver
	... "$(TEST_DRIVER)" e2e-platform ...

# The language fixtures: the C the compiler emits, which is the same on every
# platform. They run after landing.
test-e2e-language: build-test-driver
	... "$(TEST_DRIVER)" e2e-language ...

# Both groups: what `make test` runs, unchanged.
test-e2e: test-e2e-platform test-e2e-language
```

**Time before landing.** The GCC lane is the slower arm64 one: 106 + 36 +
3 + 382 s, plus about 100 s of platform e2e, so about 10.5 minutes. The
macOS jobs take about 46 + 15 + 158 s plus their platform e2e, which L4
measures. Both run at once. Before, a landing took the local `make test`
(13.5 minutes cold) plus 45 minutes of GitHub CI.

**Time after landing.** The slowest jobs run under Rosetta. The amd64 clang
lane took 42 minutes, and `linux-amd64-gcc` should be about the same.
`seed-amd64` is not measured. On GitHub's native runners the Seed job took
up to 25 minutes, and its e2e under Rosetta adds about 28 minutes more than
native, so it may approach an hour (D6).

### C4. Seed qualification and releases

**Now (L6b, 2026-12-24).** A release, `blorp-seed-<commit12>`, holds a seed
for each target, the compiler C they were linked from, and `SHA256SUMS`.
`.github/workflows/after-landing.yml` publishes one on GitHub after every
push to `main` whose jobs all pass. Reference A, built from the pinned
seed, emits the compiler's C once; each target links that C as B, and B
must emit the same C. Nothing else runs under B: the after-landing jobs are
the tests. [L6b](#l6b-seed-releases-on-github) has the details, and the
rest of this section describes the qualification that releases used before.

On GitHub, until 2026-12-09, every push to `main` ran the Seed job on three
targets and published the qualified seeds as release
`blorp-seed-<commit12>`. These steps were in
`.github/workflows/blorp-seed.yml`, which L6b removes:

1. build reference A from the pinned seed;
2. A emits the compiler's C, linked as B (normal, diagnostic, and with ASan
   and UBSan);
3. B reproduces that C byte for byte;
4. A and B agree on every fixture;
5. strict accounting under the sanitized B, and a sanitized smoke program;
6. the components and all of e2e under the diagnostic B;
7. provenance;
8. the normal B and the gzipped C as the seed.

Steps 1 to 8 move, unchanged, from the workflow's YAML into
`scripts/blorp-seed-qualify`, which takes the commit and a work folder. The
`seed` jobs run it in the image. It replaces nothing else:
`scripts/blorp-fixpoint` stays a local tool, as it is today. Since L6b,
steps 1 to 3 without B's diagnostic and sanitized builds are
`scripts/blorp-seed-build`, which the qualification runs first.

A release is what the Seed job published, made the same way. From
2026-12-14 `scripts/land release` made one on demand, and when its seed
jobs passed it wrote three things on mac-studio:

- the two Linux seeds and the C into `~/blorp-releases/blorp-seed-<commit12>/`,
  about 30 MB;
- the run's record;
- the tag `blorp-seed-<commit12>` on the landed commit (D7).

The darwin seed is qualified natively here, by the same script, only when
a rotation needs it. A rotation then re-pins `bootstrap.env` to a release
and copies its seeds into the store.

The rebuilt Linux seeds become the pinned ones, relinked once in the C1
image (D3).

### C5. One land script: `scripts/land`

Run from the task's worktree, with its branch reviewed and squashed:

1. **Is main green?** It reads the latest after-landing run on mac-studio.
   On `failed` it prints the failed jobs and their logs, then stops, unless
   `--fixes blorp-seed-<commit12>` names the failure this landing fixes
   (D8). On `running`, it says so and goes on. A run whose recorded process
   is gone while its status says `running` counts as `died`, which is a
   failure. If mac-studio cannot be reached, the landing stops.
2. **Is the branch on top of main?** It runs `git fetch mac-studio`. If the
   branch does not contain `mac-studio/main`:
   - on a terminal, it asks "Rebase onto mac-studio/main?", runs the rebase,
     and stops at a conflict;
   - without a terminal, as when an agent runs it, it stops and prints the
     command.
3. **Is the tree the commit?** The worktree must be clean, so the jobs test
   the commit that lands.
4. **Before landing.** The macOS jobs here and `scripts/ci --host mac-studio`
   run at once on the branch's tip. Any failure stops the landing.
5. **Push.** `git push mac-studio <commit>:refs/heads/main`, then the same
   to `origin`, which is GitLab now. Git refuses a push that is not a
   fast-forward. If another landing reached mac-studio first, the script
   says to run it again from step 2. mac-studio is pushed first because the
   after-landing run starts there. If the GitLab push fails after that, the
   script says so, and the next landing's push carries the commit.
6. **Merge.** It fast-forwards `main` in the main checkout to the commit.
   - That checkout must have `main` checked out.
   - Git refuses if uncommitted edits there touch the same files. The
     landing has then happened on mac-studio, and the script says so; the
     next landing's fetch brings local `main` up.
   - Pushing before merging is the reverse of Keith's outline. A refused
     push then leaves nothing to undo.
7. **After landing.** Over ssh it starts the after-landing run on mac-studio
   itself, detached with `nohup`, so this Mac sleeping does not stop it. The
   run records into `~/blorp-ci/<commit12>/` there, along with its process
   id. The script prints that folder and `scripts/ci status`, and does not
   wait.

There is no lock: of two landings at once, step 5 refuses the second, and
it stops with a message.

**Finding out about failures.** A failed run is seen in three places:

- `scripts/ci status` lists the recorded runs, with died runs marked, and
  the runs its Docker is running now (see [Status lists every
  run](#status-lists-every-run));
- the next landing stops on it, so nothing lands on top of a red `main`
  unseen;
- a flaky job is retried by running `scripts/ci --host mac-studio --after
  <commit>` again, which records a new run.

## Code

The examples above are the new code. The existing code that moves is the
Seed workflow's steps (`.github/workflows/blorp-seed.yml:90-311`), unchanged
in behaviour, into `scripts/blorp-seed-qualify`. One step changes: its
`git rev-parse` provenance takes the commit from the caller.

## Scope and non-goals

- **Parallel cases inside a lane** (TEST_SPEED_PLAN's T4) stays as Keith
  chose it, `concurrently` in the driver after concurrency landing 5. It
  would pay well here: the components, on one CPU, are the largest part of
  a lane.
- **Sharding a lane across containers** is not proposed. Each shard would
  link its own compiler and driver, and T4 is the chosen route.
- **The macOS seed's qualification** runs only at a rotation. Each landing
  still runs the macOS jobs before it lands.
- **No queue:** two landings close together give two after-landing runs at
  once, and mac-studio has the CPUs for that.
- **GitLab as host.** GitLab, now `origin`, could run the same jobs in GitLab
  CI and host seeds as release files. Either would be its own decision,
  after this plan's scripts exist (L6).

## Risks and unknowns

- **Unmeasured:** `seed-amd64`'s time, and the macOS platform e2e. Each
  owning landing measures it first. If `seed-amd64` exceeds 90 minutes, D6
  is revisited before L5.
- **Apt drift:** a rebuilt image can bring a new compiler version. The
  versions are logged, and a lane that breaks after an image rebuild points
  there first.
- **Docker Desktop's memory:** the jobs share the VM, and a job killed for
  memory fails with exit 137. That is reported, not retried.

## Dependencies

- **The TOML fix,** without which no clang lane passes, landed as
  `7b2ca33b2`.

## Release strategy

| Landing | Content | Ceiling |
| --- | --- | --- |
| L1 (D1, D3) | the C1 Dockerfile; the two Linux seeds relinked in it and re-pinned in `bootstrap.env`; their provenance in the store | none for the Dockerfile; two lines in `bootstrap.env` |
| L2 | `scripts/ci` with today's jobs (`make test` per lane, `tsan`, `bootstrap`), `--host` and `status` | 300 lines of shell |
| L3 | `scripts/blorp-seed-qualify`, with the `seed` jobs | 40 lines net, beyond the moved steps |
| L4 | the two e2e groups and the before and after runs | 60 lines in the driver |
| L5 | `scripts/land`, the after-landing run on mac-studio, releases | 270 lines of shell (was 250; see L5 results) |
| L6, hosted CI | GitHub's workflows run `scripts/ci`'s jobs in the C1 image; L6a runs the after-landing jobs there, and L6b publishes seed releases | |

Docs:

- `blorp/AGENTS.md`'s gates section names `scripts/ci` from L2.
- `AGENTS.md`'s landing rule names `scripts/land` from L5.
- `scripts/README.md` describes each script as it lands.

Each landing is backed out by reverting its commit. L1's revert restores
GitHub's digests, which no machine can fetch.

## L1 results

L1 pinned the Linux seeds linked in the C1 image: aarch64 `83bd86f4…`,
x86-64 `f9309e1d…`. The seed store's `PROVENANCE.md` records the image's
packages and the link command.

- **Reproducible:** each seed was linked twice on this Mac's Docker and
  twice on mac-studio's, and all four links per target gave one digest.
- **Fixpoints:** each seed rebuilt the embedded library and its own C byte
  for byte.
- **Gates, at the landing's code:** the Seed job cannot run, so the gates
  were this plan's acceptance list. On mac-studio, with `--network none` and
  the store mounted read-only, the bootstrap resolved both seeds from the
  store. The arm64 clang 21 and GCC 15 lanes passed every component, all of
  e2e and the 40 bootstrap tests. `scripts/blorp-fixpoint --prove` passed
  on arm64 (222 s) and amd64 under Rosetta (854 s). Here,
  `test_bootstrap.sh`, `make -C blorp test` (950 s) and the macOS fixpoint
  proof passed. Logs are in `build/ci-2026-12-09/l1/` in the main checkout.
- **Ceiling:** `bootstrap.env` grew by its two digests and a 3-line comment
  saying where they came from, against "two lines"; a routine correction.

## L2 results

`scripts/ci` runs the jobs of C2's table that exist today, with `--host`,
`--job` and `status`, in 230 lines of shell against a ceiling of 300. Times
are in seconds, with all five jobs at once.

| Job | mac-studio, `67e8bf092` | mac-studio, `2a580bef9` | here, `2a580bef9` |
| --- | ---: | ---: | ---: |
| linux-arm64-clang | 739 | 683 | 1,186 |
| linux-arm64-gcc | 901 | 819 | 1,316 |
| linux-amd64-gcc | 2,078 | 2,001 | 2,389 |
| tsan | 265 | 189 | 371 |
| bootstrap | 106 | 35 | 4 |
| Whole run | 2,080 | 2,011 | 2,392 |

- **Every job passed** on both hosts at `2a580bef9`, and on mac-studio at
  `67e8bf092`, the reviewed script rebased on the calendar. The emulated
  amd64 lane sets the run's length on both hosts; C3 moves it after
  landing. `c119244f5` landed after that run; the rebase onto it changed
  none of L2's files but `NEXT.md`, and the first run after landing tests
  the two together.
- **The checkout is untouched:** no file in its `blorp/build` was newer than
  a marker made before the runs.
- **Failure:** a commit whose `test_bootstrap.sh` only exits 1 failed the
  `bootstrap` job while `tsan` passed; the run's status was `failed` and it
  exited 1. A run sent `TERM` or `HUP` removed its containers, said
  `failed` and exited 1. A run sent `KILL` shows as `died` in
  `scripts/ci status`; its job's container ran on. A commit with no
  Dockerfile exits 2 before a record is made.
- **Found by the checks and the review:** two runs started in the same
  second shared a record directory, which now ends in a random suffix. A
  setup failure or a hangup left a run saying `running`, which `status`
  later showed as `died`; an exit trap now marks it `failed`. A `--job`
  named twice removed its twin's container, and is now refused.
- Logs are in `build/ci-2026-12-09/l2/` in the main checkout.

## L3 results

`scripts/blorp-seed-qualify` holds the Seed job's steps, and the workflow
now calls it. The `seed-arm64` and `seed-amd64` jobs run it and keep its
`dist/` in the run's record, or its provenance folder when it fails; they
run only when named.

| Target | Where | Time | Compiler C |
| --- | --- | ---: | --- |
| aarch64-unknown-linux-gnu | `seed-arm64`, mac-studio | 1,093 s | `c444b496…` |
| x86_64-unknown-linux-gnu | `seed-amd64`, mac-studio, emulated | 3,573 s | `c444b496…` |
| aarch64-apple-darwin | natively here, from an export | 1,353 s | `c444b496…` |

- **Acceptance:** both seed jobs passed at `e88cd7e08` and emitted
  byte-identical C; the darwin run here did too. All three logged the
  workflow's eight steps by name, in its order, agreed on all 857 fixtures
  (708 accepted, 149 rejected), and wrote identical source inventories.
  After review, at `e99a68903` on the http response writer, `seed-arm64`
  (992 s) and a darwin run with `sha256sum` hidden (1,212 s) passed and
  emitted the same C, `43fdc728…`, with identical inventories; a passing
  seed job's record kept its 34 MB `dist/` alone.
- **What moving changed:** nothing in the script runs git, since a job's
  tree is an archive. The caller passes the commit and its committer date,
  where C4 had it take a work folder; the work stays in `build/blorp-seed`,
  whose paths the workflow's publish job reads.
  The source inventories list the tree's files, which for both trees are
  exactly `git ls-files`. The check that the qualified inputs did not change
  compares their checksums before and after, where the workflow ran
  `git status`. `sha256sum` replaces `shasum -a 256` where it exists, since
  the image has no `shasum`; their output matches byte for byte, and the
  darwin run took the fallback. `file` runs on
  macOS only, because the image has no `file`, and Linux records the ELF
  header. The workflow's dead `BLORP_INSTRUCTION_CHECK` input is gone (the
  check was removed in `ee9be4449`).
- **Gates:** a change to what the compiler's C is built from now runs both
  seed jobs and `scripts/blorp-fixpoint --prove` here before landing, in
  place of the GitHub dispatch, until L5 moves the seed jobs after landing.
- **Failure:** a commit whose qualification exits 1 as its second step starts
  failed `seed-arm64`; the run said `failed` and exited 1, and its record
  kept the provenance folder.
- **Ceiling:** 47 lines net against 40, a routine correction to 47: the
  script's 253, the workflow's 229 fewer and 23 more in `scripts/ci`. The
  first cut was 49; its header repeated the step names the steps print,
  and lost them, for 39. Keeping a passing job's `dist/` alone, whose
  archive holds its 132 MB provenance folder in 21 MB, cost one line. The
  review's fixes cost seven: the `shasum` fallback, failing a passing job
  whose `dist/` cannot be kept, and reflowing to 100 columns. None could
  go without losing its fix.
- Logs are in `build/ci-2026-12-09/l3/` in the main checkout.

## L4 results

The driver runs e2e as two explicit lists, each with a target:
`test-e2e-platform`, 33 suites, and `test-e2e-language`, the 14
language-fixture suites. `test-e2e` runs both, so `make test` runs what it
ran before. `scripts/ci` runs the before-landing jobs by default and every
job with `--after`.

| Run | Where | Jobs | Time |
| --- | --- | --- | ---: |
| Before landing | mac-studio | `linux-arm64-clang` 470 s, `linux-arm64-gcc` 626 s, `tsan` 170 s | 627 s |
| After landing | mac-studio | all seven; `seed-amd64` 3,779 s, `linux-amd64-gcc` 2,131 s | 3,781 s |
| macOS, native | here | compiler 61 s, format check 2 s, components 193 s, platform e2e 190 s | 446 s |

The two mac-studio runs shared its 18 CPUs with each other and with a
rerun on main, 13 jobs at once. On macOS the language group, which now
waits until after landing, took 403 s.

- **Acceptance:** on each Linux test lane, landed `main` (`1fcec27a9`) and
  L4's after-landing run ran the same 5,223 cases, all passing. The only
  difference is the driver's renamed selection test.
  - A before-landing lane ran 4,414 cases in 360 suites. The 14 suites it
    left out hold 809, and 4,414 + 809 = 5,223.
  - On macOS the platform group passed 782 cases and the language group
    809.
  - A swap of the two mode names fails the selection test that pins them.
- **Seeds:** `seed-arm64`, `seed-amd64` and `scripts/blorp-fixpoint --prove`
  here emitted the same compiler C, `43fdc728…`, as L3 did, and A and B
  agreed on all 857 fixtures.
- **Deviations:**
  - The plan counted 46 suites; there were 47.
  - Until L5, the gates rule runs the after-landing run on a landing commit
    before it lands. That includes the seed jobs, so a change under
    `blorp/` that does not touch the compiler's C inputs now waits for
    them too.
  - In a before-landing run, a test lane named with `--job` but not marked
    "before" also leaves out the language fixtures.
- **A run over `--host` lives as long as this Mac's ssh session.**
  L3's first run on landed `main` lost its three test lanes at 1,481 s,
  when this laptop's battery ran out and it slept from 20:10 to 20:29. The
  rerun passed. L5's after-landing run, detached on mac-studio, removes
  that for after-landing runs. A before-landing run still needs this Mac
  awake.
- **Review:** one major, three minor and two nits.
  - The major was the gates rule: as first written, it asked for the seed
    jobs twice and left `scripts/blorp-seed-qualify` out of its file list.
    It is now one run.
  - Fixed among the minors: the help says which test lanes leave out the
    fixtures, and `scripts/README.md` names the jobs that wait for
    `--after`.
  - Left: the dispatch's `if`, and passing a constructor where a lambda
    wraps it.
  - The reviewer noted that the Float32 fixtures could vary with a C
    compiler's float code. The after-landing run still runs them on every
    lane.
- **Ceiling:** the driver is 55 lines shorter net (`driver.brp` 63 fewer,
  `selection.brp` 8 more), against 60 more. `scripts/ci` grew by 19, to 272
  lines.
- Logs are in `build/ci-2026-12-09/l4/` in the main checkout. Landed
  `main`'s rerun is `build/ci/20261210-043032-1fcec27a9320-xNDn/`.

## L5 results

`scripts/land` lands a reviewed commit from its worktree (C5) and starts
`scripts/land after` on mac-studio, detached. That runs every job and then
the release, as the run's last job. `AGENTS.md` names it in the landing
rule, and the gates bullets in `blorp/AGENTS.md` describe what it runs.

- **Acceptance**, in a sandbox: a second clone on mac-studio,
  `~/land-sandbox/blorp`, with `updateInstead`; a bare repository standing
  in for GitLab; and the real seed store.
  - With no after-landing run of main, a landing stops.
  - A branch behind main stops without a terminal and prints the rebase
    command. On a terminal it asks, and an answer of n lands nothing.
  - A push refused after a concurrent push stops with the rerun message.
    The concurrent commit reached the sandbox's main while the landing's
    jobs ran.
  - `kill -9` of a run's `scripts/ci` makes `status` say `died`, and the
    next landing stops on it.
  - A failed run (`tsan`, given an empty seed store) stops the next landing
    with the job's log tail and the `--fixes` hint. `--fixes` naming that
    commit goes on.
  - The full landing, from a terminal: the prompt rebased the branch onto
    the sandbox's main, and the before-landing jobs passed (on mac-studio
    `linux-arm64-clang` 466 s, `linux-arm64-gcc` 620 s, `tsan` 163 s).
    Both pushes went through, the sandbox checkout's main fast-forwarded,
    mac-studio's clone updated itself, and `scripts/land after` started
    there, detached, about 10.5 minutes after the prompt. Killing its
    `scripts/ci` made the run `died`, and `after` ended with it.
- **The release**, in a scratch clone whose `scripts/ci` was a stub holding
  L4's real seed outputs (`9740dbc8e`):
  - the run records `release published` and stays `passed`;
  - `SHA256SUMS` verifies, and the commit is tagged;
  - a rerun stops at once, as already released.
  - A corrupted arm64 seed, and a missing amd64 provenance, each record
    `release failed (1)` and turn the run `failed`, with no release or tag.
  - The first real release is L5's own after-landing run, which the next
    landing's step 1 reads. It passed on 2026-12-10, with every job at once
    on mac-studio: `linux-arm64-clang` 661 s, `linux-arm64-gcc` 799 s,
    `linux-amd64-gcc` 2,145 s, `tsan` 158 s, `bootstrap` 4 s, `seed-arm64`
    1,053 s and `seed-amd64` 3,862 s. It published
    `blorp-seed-5670a2d8c453`: its `SHA256SUMS` verifies, both targets'
    compiler C is the same, and the tag is on `5670a2d8c`.
- **Deviations from C5:**
  - Records stay in `scripts/ci`'s `build/ci/` in mac-studio's clone, not
    `~/blorp-ci/<commit12>/`. `scripts/ci status` and its died-run check
    read them as they are.
  - A retry is `scripts/land rerun [COMMIT]`, which records on mac-studio,
    where the next landing looks. `scripts/ci --host mac-studio --after`
    records on this Mac.
  - The clean-tree check comes before the rebase step, which needs a clean
    tree anyway.
  - A release is a folder, `blorp-releases/blorp-seed-<commit12>/`, beside
    mac-studio's clone, and its tag lives in that clone, unpushed.
  - The release is the run's last job, recorded in its summary. A failed
    release fails the run, so it stops the next landing like any failed
    job.
  - `--fixes` is refused when main's run passed or is running.
  - The routine native fixpoint for a change to the compiler's inputs
    leaves the gates. A rotation qualifies this machine's target natively
    (C4).
  - `c7067c774`'s after-landing run was started by hand with `scripts/ci
    --after`, before `scripts/land` existed, so it has no release.
- **Review:** three major, five minor and two nits.
  - The majors are fixed: a failed release left the run `passed`, so the
    next landing went ahead with no release. The release checks also lacked
    the workflow's emptiness and digest-format checks, so two missing
    digests compared equal. And a rerun of a released commit spent its
    hour before stopping.
  - Fixed among the minors: a failed start after the pushes names the
    landing and `rerun`; a missing log cannot hide the `--fixes` hint;
    `after` makes `build/land`; and an existing tag stops the run before
    its jobs.
  - Left: the clone check accepts any clone with `updateInstead`, and a
    TERM to `after` leaves its `scripts/ci` running.
  - A second round, on the fixes, found one should-fix and three nits.
    While the release ran, the record still said `passed`, so a landing
    could go ahead, and a death mid-release left `passed` with no release.
    `after` now takes the record over for the release, with its own process
    id and `running`. The tag test became two checks. Left: a failed
    release keeps its work folder under `build/land/` for debugging, and the
    tag is made after the folder moves into place.
- **Ceiling:** 250 lines of shell; `scripts/land` has 268. The review's
  three majors added 34 lines, and shortening the help and four helpers
  took back 15. The coordinator corrected the ceiling from 250 to 270 lines
  for those fixes.

## Status lists every run

**Problem.** `scripts/land status` ran `scripts/ci status` in mac-studio's
clone, which lists the records there: the after-landing and release runs that
`scripts/land after` and `release-host` start in the clone. A landing's
before-landing run is `scripts/ci --host mac-studio` run in the landing's
worktree on another machine, so its record is in that worktree's `build/ci/`
and mac-studio's clone has none. During spike 6a's timed sweeps on
2026-12-23 (about 05:52 to 07:41 UTC), three CI runs started containers on
mac-studio, `16025a2a29d0` at 05:52, `535d04a5a2e8` at 05:59 and one later;
`scripts/land status` showed none of them, only `ssh mac-studio docker ps`
did, and the sweeps that overlapped them were thrown away and rerun.

**Solution.** The containers are what makes a host busy, and they outlive a
killed runner, so `scripts/ci status` also asks its Docker, and each
container now says which run and job it belongs to: `scripts/ci` labels it
`blorp-ci.run=<the run's record name>` and `blorp-ci.job=<the job>`. The
record name is `<start time>-<commit12>-<before|after|release>-<4 random>`,
so one line, `<name> <state>`, gives a run's commit, kind and state, for a
run recorded here or elsewhere. Under it, indented as a recorded run's
summary is, come the jobs its containers are running:

```text
20261223-173153-c9e10aeaa9db-before-BtkK running
  bootstrap          running      Up Less than a second
```

A run with a record here is listed once, with its running jobs under its
record's state (a died run, whose runner was killed, can still have jobs
running, and still keeps the host busy). A run whose containers are here and
whose record is not in this checkout is listed as `running` after the
recorded runs; a finished one leaves the list, since its result is in the
landing that ran it. `scripts/land`'s step 1 reads these lines too, and takes
the last run of `main`'s commit: so a retry started by hand with
`scripts/ci --host mac-studio --after`, whose record is on the Mac, counts
while it runs as main's latest after-landing run, as `scripts/land rerun`'s
does, and leaves nothing on mac-studio when it ends. Use `rerun` for a retry
the gate should remember.
If Docker cannot be asked, the records are listed and a first line says so.
A container made by a `scripts/ci` from before this change has no labels, so
a before-landing run started from a worktree that has not been rebased onto it
is not listed until it is. Only containers are visible: a run still building
its image, or copying its tree in before its first job starts, is not listed
yet. `ssh mac-studio docker ps` stays the ground truth for those.

**Evidence.** `bash blorp/test/test_scripts/test_ci_status.sh` runs `scripts/ci`
from two checkouts against a fake Docker: the clone lists the other
checkout's running before-landing run, its own run once with its job under
it, a died run's still-running job, and an unreachable daemon; a finished run
leaves the list. With the labels left off it fails (the other checkout's run is
missing). A real before-landing `bootstrap` job on this Mac's Docker,
started from this worktree, was listed as above by `scripts/ci status` from a
second checkout with no records (the output shown), and the list was empty
again once the job ended.

## L6a: after-landing jobs on GitHub

On 2026-12-24 mac-studio became unreachable, and Keith set a cap on CI jobs:
at most 8 minutes each to start, with 5 as the goal, for fewer worker minutes
and fast tests. He would move CI back to GitHub "only if we are certain our
jobs will run much faster than previously".

**The trial.** A branch, `ci-trial-github`, ran `scripts/ci`'s jobs on
GitHub's hosted runners (4 CPUs and 15 GB each), with each phase timed. Every
job passed (run 51665245232):

| Job | Time | Test compiler | Components | Platform e2e |
| --- | ---: | ---: | ---: | ---: |
| `linux-arm64-clang`, before landing | 12.8 min | 160 s | 286 s | 268 s |
| `linux-arm64-gcc`, before landing | 14.9 min | 106 s | 353 s | 375 s |
| `linux-amd64-gcc`, before landing | 11.3 min | 77 s | 239 s | 316 s |
| `tsan`, before landing | 6.5 min | 161 s | | |
| `linux-arm64-clang`, after landing | 4.6 min | 163 s | | |
| `linux-amd64-gcc`, after landing | 15.7 min | 93 s | | |

`tsan`'s own suites took 186 s, the language fixtures 65 s, and amd64's
`make test` 803 s. The image built in 25 to 34 s. The pinned Linux seeds,
published for this as pre-release `blorp-seed-e8fad17d6300`, downloaded in
about a second.

What the trial shows:
- **Much faster than the old GitHub CI.** A landing's gate would be its
  slowest before-landing job, 14.9 minutes, against 45 to 55 before the
  suspension (run 48248256289: test jobs of 15.7 to 20.8 minutes, then Seed
  jobs of 22.6 to 29.4). Worker time per landing falls from 154 minutes (the
  five test jobs' 76.2 and the three Seed jobs' 77.9) to about 59 (the three
  before-landing jobs' 34.2 and the check run's four after-landing jobs'
  25.1, below). Most of the gain is C3 and C4's split, not the hardware.
- **Not within the cap.** Every before-landing lane but `tsan` takes 11 to 15
  minutes. This Mac's Docker runs the same three jobs at once in about 7
  (its records of 2026-12-23).
- **The platform e2e is the largest gap:** 268 to 375 s on the runners,
  against roughly 100 to 150 s here. The driver prints no per-suite times
  yet, so adding them comes first.
- **Clang builds the test compiler's one C file on one core** (160 s); GCC's
  `-flto=auto` spreads it over four (106 s).

**Keith's choice (2026-12-24): before landing here, after landing on
GitHub.** `.github/workflows/after-landing.yml` runs `scripts/ci --after`'s
four jobs after every push to `main`, each on a runner of its own
architecture, so amd64 runs natively instead of being skipped. Until
mac-studio is back, a landing runs `scripts/land`'s steps by hand, from its
worktree on the reviewed commit:
1. With no uncommitted changes, `git fetch origin`, and rebase if the commit
   does not contain `origin/main` (`git merge-base --is-ancestor origin/main
   COMMIT`).
2. Run the native jobs `scripts/land` runs here (`make -C blorp
   test-compiler`, then `format-check test-target-components
   test-e2e-platform`) and `scripts/ci COMMIT` on this machine's Docker.
3. Check `main`'s latest after-landing run (`gh run list --workflow
   after-landing.yml --branch main --limit 1`). It must have passed or still
   be queued or running. A failed run stops every landing but its fix, whose
   commit body names the failed run, as C5's `--fixes` does; a cancelled run
   is rerun first (`gh run rerun`), and when there is no run, as before this
   workflow's own landing, the push below starts the first one. A job
   cancelled at its time bound, annotated "The job has exceeded the maximum
   execution time", makes the run a failure, not a cancellation
   ([`CI_SPEED_PLAN.md`](CI_SPEED_PLAN.md), landing 1).
4. Push the commit to `origin`'s `main`, which Git refuses unless it is a
   fast-forward, and fast-forward `main` in the checkout that has it.

Whether the after-landing jobs stay on GitHub once mac-studio is back is
Keith's to decide. The workflow fetches the pinned seed from GitHub, so a
pinned seed must be released there; since L6b the workflow publishes each
landed commit's release itself.

**Check run.** Before landing, the workflow ran once from a check branch
(run 51734009770), and every job passed: `linux-arm64-clang` in 4.8
minutes, `linux-arm64-gcc` 3.8, `linux-amd64-gcc` 15.9 and `bootstrap` 0.6.
amd64's full `make test` is the largest overrun of the cap, at about twice
it; nothing waits on it, but the cap applies to it too.

## L6b: seed releases on GitHub

From 2026-12-14 a seed release ran only through `scripts/land release` on
mac-studio, which published it there and never on GitHub. The bootstrap
downloads the pinned seed from GitHub, so the pinned
`blorp-seed-e8fad17d6300` was put there by hand. On 2026-12-24 Keith asked
for releases to reach GitHub again, simply: "If tests pass, then publish;
don't spend a bunch of time re-testing things."

**The jobs.** `.github/workflows/after-landing.yml` builds the commit's
seeds beside the after-landing jobs, with `scripts/blorp-seed-build`, the
build steps of `scripts/blorp-seed-qualify` without its suites:
- `compiler-c`, on `ubuntu-24.04` in `scripts/ci`'s image: reference A,
  built from the pinned seed, emits the compiler's C (`blorp-seed-build c`).
- `seed`, one job per target: it links that C as B, as a seed is linked
  (`clang -O0 -DBLORP_MEMORY_DIAGNOSTICS=0`), and B must emit the same C,
  byte for byte (`blorp-seed-build b`). The two Linux targets link in the
  image, where the pinned Linux seeds were linked; `aarch64-apple-darwin`
  links on a `macos-15` runner.
- `publish`, only for a push to `main`, and only once every after-landing
  job and every `seed` job has passed. It releases `blorp-seed-<commit12>`
  as a pre-release: the seeds under the names the bootstrap downloads,
  `blorp-<target>` for each target, plus `blorp-compiler.c.gz` and
  `SHA256SUMS`, as on GitHub before. It alone may write to the repository. It never replaces a
  release. It skips, with a warning, a commit whose workflows `main` has
  changed since, because the workflow's token cannot tag such a commit;
  the later commit's run publishes its own release.

A rerun of a failed job (`gh run rerun --failed`) runs `publish` again too,
since it depends on that job. `publish` waits for the slowest
after-landing job, amd64's `make test` (about 16 minutes), so a release
follows its seeds by about that long. GitHub has cancelled a queued darwin job
before, unstarted, for want of a macOS runner ("not acquired by Runner"),
which fails the run as a test would; rerun it the same way.

**One C for every target.** A is built once, not on each target. Every
target emits the same C, so each target's B is the binary it would have
been, and B reproducing that C on every target is the check that every
target emitted the same C. Building A on each target as well would prove
only that the old seed agrees with itself across targets. It would add
A's build to each `seed` job, about a minute on Linux (51 s on amd64) and
nearly two on darwin, where the compiler runs about half as fast, and the
darwin job would need the pinned darwin seed on GitHub, which
`blorp-seed-e8fad17d6300` lacks.

**What it leaves out.** Against `scripts/blorp-seed-qualify`: B's
diagnostic and sanitized builds, A and B on every fixture, strict
accounting under the sanitized B, the components and e2e under B, and the
provenance archives. The after-landing jobs are the tests, and the run's
log is the provenance; the release notes link to it.

**What it does not change.** A release never changes the pin: rotating
`blorp/bootstrap.env` stays a commit of its own, with its own gates.
`.github/workflows/blorp-seed.yml`, the old GitHub release path, is
removed, with `blorp.yml`'s `seed` job that called it; it ran only on
dispatch, and re-ran every suite under B.

**Check run.** A check branch, `ci-seed-release-check`, ran the workflow
with its trigger widened to the branch, the after-landing jobs cut to
`bootstrap`, and `publish` as a dry run that printed its `gh release
create` (run 51744017734). Every job passed:

| Job | Time | Its build | Image |
| --- | ---: | ---: | ---: |
| `compiler-c` | 92 s | 53 s: A built in 36 s, the C in 15 s | 30 s |
| `seed`, `x86_64-unknown-linux-gnu` | 62 s | 21 s | 32 s |
| `seed`, `aarch64-unknown-linux-gnu` | 113 s | 34 s | 71 s |
| `seed`, `aarch64-apple-darwin` | 63 s | 45 s | |
| `publish`, dry run | 9 s | | |

Every job is within the 5-minute goal, and each target's B emitted the C
this Mac's A emits, `54c96eb8…`. The release would have held 45 MB. The
darwin job waited for a runner: GitHub cancelled its first attempt after
15 minutes queued, citing capacity constraints on macOS arm64 runners, and
the rerun started after 10.

**Decision for Keith: `scripts/land release` once mac-studio is back.** It
still publishes into `~/blorp-releases/` on mac-studio and tags its clone,
under the same release names as GitHub's. The options:
- (a) **Retire it.** Delete `release`, `release-host` and the release
  checks from `scripts/land` (about 130 lines), `--release` and the two
  `seed` jobs from `scripts/ci` (about 25), and
  `scripts/blorp-seed-qualify` (220), with their docs. GitHub's release is
  then the only one, and a rotation pins one of them.
- (b) **Keep it as an on-demand qualification.** Keep the suites under B
  for a seed someone means to pin, without publishing or tagging: delete
  the release checks and the tag from `scripts/land` (about 65 lines).
- (c) **Keep it as it is.** Two release paths make the same names in two
  places, and only GitHub's can be fetched.

Recommendation: (a). After-landing CI tests every landed commit, and
Keith's rule leaves nothing for a second qualification to add. Until he
decides, `scripts/land release` stays as it is and unused.

## Acceptance criteria

- **L1:**
  - linking the stored seed C twice in the image gives the pinned digest
    both times, on both platforms;
  - `test_bootstrap.sh` passes;
  - the bootstrap finds each seed in a read-only mounted store with no
    network;
  - `make -C blorp test` passes here.
- **L2:**
  - `scripts/ci --host mac-studio` and `scripts/ci` pass every job on the
    landing's commit;
  - the host's `blorp/build` is unchanged by a run;
  - a job made to fail turns `status` to `failed` and the exit nonzero.
- **L3:** both `seed` jobs pass and produce byte-identical `compiler.c`. Its
  steps' logs match the workflow's step for step.
- **L4:** `make -C blorp test-e2e` runs the same cases before and after, and
  the two groups' counts add up to it.
- **L5, with a test branch:**
  - a branch behind `mac-studio/main` stops without a terminal;
  - a push refused after a concurrent push stops with the rerun message;
  - an after-landing run records `passed` and publishes the release;
  - killing its process makes `scripts/ci status` say `died`;
  - a red run stops the next landing, and `--fixes` lets the fix through.
- **L6b:**
  - a check branch, with the workflow's trigger widened to it, runs the
    `compiler-c` and `seed` jobs within Keith's 8-minute cap, and
    `publish` assembles the release as a dry run;
  - the first push to `main` after landing publishes `blorp-seed-<commit12>`
    with every asset. That landing's commit changes the workflows, so it
    also tests that the workflow's token may tag a commit whose workflows
    are `main`'s, as the removed `blorp-seed.yml` recorded;
  - `scripts/blorp-compiler-bootstrap`, pointed at that release by a
    temporary copy of `bootstrap.env`, downloads and verifies its seed.

## Decisions

Keith took every recommendation on 2026-12-09.


- **D1. The image's Ubuntu.** Recommendation: 26.04, with clang 21 and GCC
  15.2. All three lanes built and passed e2e, with the packages above. The
  alternative is 24.04, with clang 18 and GCC 13.3. The Linux seeds are
  relinked in whichever image this picks.
- **D2. How landings reach mac-studio.** Decided by Keith on 2026-12-09: a
  fresh clone, `~/blorp`, set to `receive.denyCurrentBranch=updateInstead`.
  A push updates its `main` and its files together, so nobody works in that
  clone; runs archive from it, and the after-landing runs tag it.
- **D3. The Linux seeds.** Recommendation: (a) re-pin `bootstrap.env`'s two
  Linux digests to the rebuilt seeds, relinked in the C1 image. (b) Pin one
  portable C file instead of three binaries, and link a seed locally (about
  10 s). That is simpler in the long run, but it changes the bootstrap's
  format and needs its own plan. (c) Keep the pins, and give the containers
  C generated on macOS. That works for tests, but no Linux machine could
  then build the compiler or run the Seed qualification.
- **D4. Language fixtures after landing.** Recommendation: as in C3,
  following your outline. The alternative keeps them before landing on
  `linux-arm64-clang` (about 200 s more), so such regressions never land.
- **D5. When the after-landing run starts.** Recommendation: after every
  landing, as your outline says. The alternative is nightly or on demand:
  fewer runs, but a failure points at a range of landings.
- **D6. amd64.** Recommendation: after landing only, under Rosetta on
  mac-studio, which nothing waits for. The alternative is to drop amd64
  until an x86-64 machine or GitHub is back.
- **D7. When a release is created.** Recommendation: as on GitHub, by the
  after-landing run when it passes, so a release is always a qualified seed.
  Your outline creates it at landing. That is also possible, as a tag that
  is unqualified until the run passes.
- **D8. A failed after-landing run.** Recommendation: the next landing
  stops on it, with `--fixes` for the fix, as in C5. The alternative is a
  printed warning only: simpler, but agents land many changes a day, and
  each would land on top of the failure. Either way, a notification when the
  run ends would need an ssh key from mac-studio back to this Mac.
