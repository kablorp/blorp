# Blorp

Blorp is a compiled language for writing safe, understandable code that is easy
to generate, review, debug, and trust. Its compiler is written in Blorp and
emits C.

Blorp is in early preview. For the language tour, examples, and current project
status, start here:

**https://blorp-lang.org**

## Where Blorp lives

The compiler, its standard library, tests and tooling live in
[`blorp/`](blorp/), and the project's documentation in [`docs/`](docs/):

- [`docs/README.md`](docs/README.md) defines the supported language and
  its commands.
- [`docs/DECISIONS.md`](docs/DECISIONS.md) summarizes lasting design decisions,
  and [`docs/ROADMAP.md`](docs/ROADMAP.md) tracks upcoming work.
- [`blorp/README.md`](blorp/README.md) describes the compiler's design.
- [`blorp/grammar.ebnf`](blorp/grammar.ebnf) is the formal grammar.
- [`blorp/AGENTS.md`](blorp/AGENTS.md) holds the build, test and review
  rules for contributors.

## Install

On macOS 15 or later with Apple Silicon, or Linux on x86-64 or ARM64, this
installs the most recently released `blorp` command as `~/.local/bin/blorp`:

```bash
curl -fsSL https://raw.githubusercontent.com/kablorp/blorp/main/scripts/install.sh | sh
```

[`scripts/install.sh`](scripts/install.sh) downloads one file, checks its
SHA-256 against the release's `SHA256SUMS`, and runs it once before it replaces
an earlier install. It never uses `sudo` and never edits your shell's
configuration; when `~/.local/bin` is not on `PATH` it prints the line that
adds it. `BLORP_INSTALL_DIR` names another folder; set it for `sh`, after the
pipe:

```bash
curl -fsSL https://raw.githubusercontent.com/kablorp/blorp/main/scripts/install.sh | BLORP_INSTALL_DIR="$HOME/bin" sh
```

Run it again to update. Where a `blorp` is already installed, it asks on the
terminal before it replaces it, and leaves one that is already the latest
release alone. With no terminal to answer on, as in CI or a container, say yes
ahead of time with `BLORP_INSTALL_REPLACE=yes`, set for `sh` in the same way.

That one file is all a program needs: the standard library is built into it,
and it compiles, runs, tests and formats your code, so there is no Makefile or
build script to write.

```bash
blorp run hello.brp        # compile, link and run a program
blorp test                 # run the tests below the current folder
blorp format               # put the source in the canonical layout
blorp compile hello.brp    # write the C instead, as hello.c
blorp help                 # the commands; blorp help COMMAND lists one's options
blorp version              # the version, with the date and commit of the release
```

`blorp run` and `blorp test` link the C they write with `cc`, so install Clang
or GCC; `--cc PATH` names another compiler. Releases are published as commits
land on `main` and pass their tests. There are no numbered releases yet:
`blorp version` prints `0.0.1.dev` with the release's date and commit, as in
`0.0.1.dev-20261229-2d426fb0`.

The Linux binaries need glibc 2.43 or later, which Ubuntu 26.04 has. On an
older system they do not start, and neither does the seed that the source
build below downloads.

## Build and test the compiler

This is for working on Blorp itself; a program of yours needs only the
installed command. Building from source needs Git, `make`, `curl` and a C
compiler such as Clang or GCC. `BLORP_CC=gcc` selects GCC instead of the
default Clang.

```bash
git clone https://github.com/kablorp/blorp.git
cd blorp
make -C blorp compiler    # downloads the pinned, SHA-256-verified seed, then builds
make -C blorp example     # compiles and runs a small program through the compiler
make -C blorp test        # self-hosted component suites and native end-to-end tests
```

The command it builds is `blorp/build/blorp`, the same one a release holds,
and it works from any folder.

`make -C blorp compiler` also links `blorp/build/blorp-test`, which only this
repository's own tests run; a program of yours needs `blorp/build/blorp` alone.

`scripts/blorp-fixpoint --prove` proves that the compiler reproduces its own C
from its own source. `benchmarks/bench.sh` compares Blorp with C, Go, OCaml and
Python on the programs that have a Blorp port; see [benchmarks/README.md](benchmarks/README.md).

## In Brief

Blorp focuses on:

- Static safety without null, exceptions, or shared mutable state.
- Explicit purity tracking with `pure func`.
- Value semantics with deterministic ARC/COW memory management.
- Pattern matching, algebraic data types, traits, and method-style function calls.
- Native compilation through C.
- Syntax and tooling that are predictable for both humans and code-generation tools.

## License

See [LICENSE](LICENSE).
