# Blorp

Blorp is a pure-by-default functional language with algebraic data types,
pattern matching, traits and value semantics. Its compiler is written in
Blorp, compiles itself and emits C. Memory is managed by reference counting:
there is no garbage collector and no shared mutable state.

This file defines the supported language and the commands that build, run,
test, format and document programs, and introduces the standard library.
The repository holds:

- [`blorp/`](../blorp/README.md): the compiler, the standard library,
  the tests and the compiler's own scripts. Its README
  describes the compiler's architecture, its measurement tools and its
  bootstrap, and [`grammar.ebnf`](../blorp/grammar.ebnf) is the formal
  grammar.
- [`packages/`](../packages/README.md): the official standalone Blorp packages
  ([`postgres`](../packages/postgres/README.md),
  [`routing`](../packages/routing/README.md),
  [`yaml`](../packages/yaml/README.md)), declared via `blorp.toml` dependencies.
- `docs/`: this file, [`DECISIONS.md`](DECISIONS.md),
  [`ROADMAP.md`](ROADMAP.md), and [`CODE_STYLE.md`](CODE_STYLE.md).
- [`scripts/`](../scripts/README.md): the repository's build, CI, fixpoint,
  and install scripts.
- [`editor/vscode/`](../editor/vscode/README.md): the VS Code extension.
- [`benchmarks/`](../benchmarks/README.md): Blorp against C, Go, OCaml and
  Python.

The rules for working on Blorp are in [`AGENTS.md`](../AGENTS.md) and
[`blorp/AGENTS.md`](../blorp/AGENTS.md).

## The blorp command

The `blorp` command is one file with the standard library built into it;
the repository's [README](../README.md#install) installs it. It compiles,
runs, tests, formats and documents a program, so a program needs no Makefile
or build script. To start, save this as `hello.brp` in any folder:

```blorp
func main() -> Void:
    allow Console:
        print("Hello, Blorp!")
```

`blorp run hello.brp` compiles and runs it, and it prints `Hello, Blorp!`.
`blorp run` and `blorp test` link the C they write with `cc`, so install Clang
or GCC.
`blorp doc` lists the modules of the standard library, and
`blorp doc NAME` shows one ([Documentation](#documentation)).
`blorp format` puts the source under the current folder in the canonical layout
([Formatting](#formatting)), and `blorp test` runs the tests below it
([Tests](#tests)). To work on the compiler itself, see
[Building the compiler](#building-the-compiler).

The commands are
`compile`, `run`, `test`, `dep`, `format`, `doc`, `lsp`, `version` and `help`.
`blorp version` prints the version on one line. An installed release adds the
date and the first 8 characters of the commit it was built from, as in
`0.0.1.dev-20261229-2d426fb0`; a compiler built from the repository with
`make` prints `0.0.1.dev` alone. `compile` takes the input and where to write the
C, for when you link it yourself:

```sh
blorp compile input.brp -o output.c
clang -std=c11 -Wall -Wextra -Werror -pedantic -O0 -fstack-clash-protection output.c -o program -lm -lpthread  # Linux
clang -std=c11 -Wall -Wextra -Werror -pedantic -O0 -fstack-check output.c -o program -lm -lpthread             # macOS
./program
```

The last flag probes the stack: a function whose frame is larger than a page
touches each page as the frame grows, so a frame larger than the guard below a
thread's stack stops there instead of writing past it ("Limits", under
"Concurrent blocks"). GCC takes the same flag as Clang on Linux. Apple's clang
spells it `-fstack-check`, and refuses `-fstack-clash-protection` under
`-Werror`; on macOS only Apple's clang probes, since Homebrew's LLVM clang
accepts `-fstack-check` and ignores it. A compiler that predates these flags
cannot protect a large frame, and Intel macOS is untested.
Without `-o` the C goes to the input's name with `.c` in the current directory.
Pass `--release` to elide `debug.log` calls.
Pass `--timings` to print how long the compile took, one line for each step
in the order it ran: `load` (reading and parsing the program and what it
imports), the phases `check`, `specialize`, `lower`, `own`, `verify`,
`evaluate` and `emit`, and their `total`, which leaves out writing the C
file. A compile that fails prints the steps that finished, then its errors:

```text
load 12.034 ms
check 51.870 ms
specialize 14.422 ms
lower 4.618 ms
own 12.905 ms
verify 8.377 ms
evaluate 9.146 ms
emit 15.731 ms
total 129.210 ms
```

The times are wall-clock milliseconds and move with the machine's load. The C
is the same with or without the option.
`blorp compile --program NAME [-o OUTPUT.c]` builds `[programs.NAME]` declared
in `blorp.toml` in the current directory (defaulting `-o` to `NAME.c`),
enforcing the program's `restrict_to` ceiling, workspace packages, and pinned
dependency ceilings.

`blorp run [--cc PATH] [--release] [--library-root DIRECTORY] INPUT.brp [ARGUMENT ...]`
(or `--program NAME [ARGUMENT ...]`)
compiles the program, links it at `-O0` (or `-O2` with `--release`, which also
elides `debug.log` calls), with its platform's stack-probing flag, using `cc`
(found on `PATH`, or `--cc`) in a temporary directory under `/tmp`, runs it on the
terminal and removes the directory. Options come before the input; every word
after it, `--help` included, goes to the program. The program's exit status is
`blorp`'s; a program or C compiler ended by signal S gives 128 + S, except Ctrl-C,
which ends `blorp` by SIGINT as well. A compile error gives the statuses
`blorp compile` gives, a C compiler that cannot start is 3, and C that fails to
compile or link is 4. The C compiler writes its errors straight to the terminal;
its warnings about the generated C are off.

`blorp test [--target NAME] [--filter TEXT] [--list] [--verbose] [--timings] [--timeout SECONDS] [--exclude PATH]... [--no-cache] [--cc PATH] [--release] [--library-root DIRECTORY] [PATH ...]`
runs the tests of the `.test.brp` files that it is given, finds, or resolves from
`blorp.toml` ([Choosing tests](#choosing-tests)). With `--target NAME`, it runs
`[tests.NAME]` from `./blorp.toml` with its declared `paths`, `packages`,
`dependencies`, and `restrict_to` ceiling; with neither `--target` nor `PATH`, it runs every
`[tests.*]` target in `./blorp.toml` when present, or searches `.` otherwise. The
test files of one directory become one
program, linked as `blorp run` links one but with memory diagnostics, and kept for
the next run ([Kept programs](#kept-programs)). A directory
that does not compile is reported, and the others still run. The status is 0 when
every test passed or was skipped, and 1 when one failed, crashed or ran too long, when a program
leaked memory, for a compile error, or when no test was selected. Bad usage is 2, a
path that cannot be read or written or a C compiler that cannot start is 3, and C
that fails to compile or link, or a program that ends in a way its tests do not
explain, is 4, a fault in `blorp`. With several directories the status is the
highest. Ctrl-C ends `blorp` by SIGINT, and Ctrl-\ gives 131; both leave out the
directories that follow, and the total.

`blorp dep SUBCOMMAND [...]` checks, hashes, packs, installs and vendors
packages and external dependencies ([Packages and dependencies](#packages-and-dependencies)):
- `blorp dep check [PACKAGE]` validates `[packages.<name>]` from `blorp.toml`
  (checking every `.brp` file under `src/`, file-type and 10 MiB bounds,
  `DependencyModule` rules, and optional `[packages.<name>].restrict_to`) and
  prints its `sha256:...` digest and pasteable `restrict_to = [...]` ceiling.
- `blorp dep hash [PACKAGE | PATH]` prints the canonical `sha256:...` digest
  of a declared package, directory, or `.blorpkg` archive.
- `blorp dep pack [PACKAGE] [--out-dir DIR]` checks (requiring `version` and
  `license`), writes deterministic `<name>-<version>.blorpkg` archives
  (ignoring `*.test.brp`), and prints the digest, inferred `restrict_to`, and a
  pasteable `blorp.toml` dependency entry.
- `blorp dep install [ALIAS]` fetches remote `.blorpkg` archives over HTTPS
  (verifying exact `sha256` before decoding or unpacking) and populates the
  content-addressed package cache at `~/.cache/blorp/packages` (overridable
  via `BLORP_PACKAGE_CACHE`). `blorp dep install` is the only `blorp` command
  granted `Network` and `Certificates` permissions; `compile`, `run` and `test` are strictly offline.
- `blorp dep vendor [ALIAS]` copies verified cached dependencies into
  `vendor/<alias>/` and prints a pasteable `path` entry for `blorp.toml`.

`blorp doc [--private] [--check] [--undocumented] [--json] [--library-root DIRECTORY] [NAME ...]`
prints the documentation of the standard library and your own code as Markdown,
or with `--json` as one JSON document ([Documentation](#documentation)).
`--check` and `--undocumented` print no page: they report, as diagnostics,
blocks that describe nothing, links that point nowhere and what has no
documentation, and exit 1 when they report something. A usage error, such as a
name that is not there, is 2; a module of yours that cannot be read is 3, and
one that does not parse is 1, with its diagnostic. Every NAME is shown, and the
status is the highest any of them had.

`blorp help` and `blorp help COMMAND` print each command's options.
`--library-root DIRECTORY` compiles against that directory's library instead of the
embedded copy, as the tests and the compiler's own build do.
The embedded copy is the text of `blorp/standard_library` when the command was
built; diagnostics name its files `<standard library>/list.brp`.
The exit status is 0 on success, 1 when the code needs fixing (a diagnostic, a
file that does not parse, a file `--check` would reformat), 2 for bad usage, 3
when a path could not be read or written, and 4 for a fault in blorp itself.
Every error has a
source location, an explanation and a help line. A rejected program writes no
C and leaves an existing output file as it was. Programs that use Float need
`-lm`, and programs that use `print`, `print_error`, console, process,
terminal, filesystem, audio or concurrency natives need `-lpthread`. When
linking `blorp compile` output manually for a program that uses audio, also
pass `-framework AudioToolbox` on macOS (or `-ldl` on older Linux). Any program
that reaches `certificates.verify_server` (directly or via `network/http_client`
or `postgres/pool`) needs `-framework Security -framework CoreFoundation`
on macOS, even if it only fetches plain `http` or opens unencrypted Postgres. The C's first lines name the
frameworks it needs, and `blorp run` and `blorp test` pass them automatically.

### Formatting

`blorp format` puts source files in the one canonical layout:

```sh
blorp format                           # every .brp file under the current directory
blorp format src tools/report.brp      # directories and files, rewritten in place
blorp format --check src               # report, change nothing
blorp format --exclude test/fixtures test
```

Each `PATH` is a `.brp` file or a directory, which is walked recursively in byte
order of entry name; with no `PATH` the current directory is walked. Walked
entries whose names start with `.` and walked symbolic links are skipped, but a
`PATH` written on the command line is always used. Paths are normalized, so
`blorp format --check .` prints `src/a.brp`, and a file reached from two paths is
processed once. `--exclude PATH`, which may repeat, removes a file, or a
directory and everything below it on component boundaries; an excluded path
that does not exist or lies outside every `PATH` is a usage error, and
"outside" is lexical: `../../x` is not under `..`. An empty path is a usage
error. Formatting rewrites only the files whose layout changes. `--check` prints
`path:line: would reformat` for each file that would change, at its first
changed line, and exits 1 if any would. A file that does not parse gets the
parser's diagnostic and is left as it was, and the command exits 1; the other
files are still processed. In Blorp's own repository, a bare `blorp format` from the root would
also rewrite sources that are unformatted on purpose (the layout fixtures'
inputs and a few must-fail fixtures): format the files you changed, or run
`make -C blorp format-check`, which checks the roots with the exclusions
listed in `blorp/Makefile`. Formatting reads a file on
its own, so it need not type-check. Patterns, types and declaration header lines never break, so
a comment inside one stops the formatter, which says where and leaves that
file unchanged; move the comment above the line. In Blorp's repository,
`make -C blorp test` runs that check first.

The layout rules:

- Four-space indentation, lines wrapped at 100 columns (counting Unicode scalar
  values). LF line endings and one final newline. A trailing comment is never
  moved, even past the width.
- Imports are sorted: library modules, then relative paths, each
  alphabetical. The names inside one selection keep their written order. A
  comment on an import's line, or directly above it, moves with it.
- A list of parameters, arguments, fields, elements or selections is on one
  line or has one item per line, with a comma after each item but the last.
  The formatter removes a written trailing comma. A final list literal,
  record literal or block lambda hugs the line when everything before it fits.
- A chain of two or more method calls always breaks, one call per line, one
  level deeper than its head. In a block header (`if`, `while`, `for`,
  `match`) the formatter wraps such a chain in parentheses. When an operand of
  an operator chain holds a broken method chain, the operator chain breaks at
  the operator first (inside enclosing brackets or parentheses) and indents
  each operand's chain under its operand. A chain of one call breaks only by
  the width rule, and interpolation holes never break. Field reads and a
  leading direct call belong to the head and do not count toward the two calls;
  `and`, `or` and `not` are ordinary calls.
- Parentheses are removed only where they wrap a whole value (a binding
  value, argument, element, condition, body's final value, record field or
  Dict entry value, or `?=` value) and added there only to break an operator
  chain. Every other pair stays as written.
- If any arm of a `match` is a block, every arm of that `match` is. An arm is
  a block when its body has more than one statement, its value does not fit on
  the pattern's line, or it holds an own-line comment.
- A lambda whose header writes a return type has its body on the lines below
  it: `pure func(field: String) -> Json: Text(field)` becomes that header and,
  one level deeper, `Text(field)`. Otherwise the type runs into the value. A
  lambda that writes no return type keeps a body that fits on its line, and
  so does every lambda in an interpolation hole, which never breaks. Apart
  from import order and the parentheses above, this is the only change the
  formatter makes to what a program's text parses to: the inline body becomes
  a block holding that one value, which checks and compiles as the same lambda.
- A `record` declaration always has one field per line.
- An own-line comment goes to the deepest open block whose source level does
  not exceed its own, so it keeps the nesting its author gave it.
- Two blank lines separate top-level declarations, except that a run of
  one-line constants keeps the one or no blank line it was written with.
  Inside a body, a statement or final value that spans more than one line
  (an `if`, `match`, `for` or `while`, a binding or call that breaks, or a
  pipe String) has one blank line above it and one below, except at the start
  or the end of its block. A comment above it does not make it span lines,
  but the blank line goes above that comment; a comment at the end of a block
  stays directly below the last statement. An `else` continues its `if` and
  gets none. Between one-line statements the blank lines you wrote stay, at
  most one in a row.
- An `else:` block holding only an `if` is not rewritten to `else if`: the
  two are different trees and compile to different C.
- The formatter lexes and parses with the compiler's front end and prints the
  tree, so it never recognizes syntax on its own. The parse tree keeps
  parentheses and declaration starts for it, and comments and blank lines
  come from the source between nodes.

### Documentation

`blorp doc` shows what code says about itself, read from `---` blocks
([Source layout](#source-layout)). A name is written as an import writes it,
then optionally `.` and a declaration:

```sh
blorp doc                                   # each standard library module, with its first paragraph
blorp doc url                               # a library module: its text, then each public declaration
blorp doc url.to_url                        # one declaration
blorp doc ./src/orders                      # your folder: its README.md, then its modules and subfolders
blorp doc ./src/orders/pricing              # your module; ./src/orders/pricing.brp also works
blorp doc --private ./src/orders/pricing    # with its private declarations
blorp doc --check ./src                     # blocks and links below src/ that point nowhere
blorp doc --undocumented                    # what in this directory has no documentation
blorp doc --json url ./src/orders/pricing   # the same facts as JSON, for tools
```

Each module is lexed and parsed on its own, so a program that does not
type-check still has documentation. A declaration is shown as written: a
function up to its result type, a constant without its value, a service header
with its derived `Name.start(...)` signature, and a record, union, trait or
template whole, with the `--` comments above its members, which is how members
are documented. Without `--private`, a union leaves out the variants other
modules cannot see. Under a type, `Implements: Stringable, Orderable.` names
the traits its own module writes an `implements` for. It names each without
the type arguments or bounds that implementation needs. Automatic ones, such as
equality, and those written in other modules are not listed, and without
`--private` neither is anything private.
A library name that is not there names the
modules that declare it (`blorp doc parse_int` suggests `blorp doc
string.parse_int`), and a path written without `./` is shown with it.

A folder's page is its `README.md` as written, then each module in it and each
subfolder with a module or a README below it, a subfolder with `/` after its
name, each with the first paragraph of its text. A subfolder's text is its
README, whose first paragraph comes after the `#` headings at its top. `blorp
doc ./` shows the current directory's page. Sibling `.test.brp` test files are
skipped when listing folders, scanning `--library-root`,
and running `--check` or `--undocumented` on a directory. A path names a folder when it ends
in `/`, or when a folder is there and no module of that name, so each entry
names what it lists; a link to a folder is followed, as `blorp format` follows
a root.

`--check` reports each block that describes nothing, with help that names the
declaration when only blank lines separate them, the likeliest slip.

`--check` also reads links, as a CommonMark renderer finds them: not in code
or HTML. A block links with `#` alone to a declaration its module declares or
imports, as in ``[`Bytes`](#Bytes)``; `--check` reports a `#` that names
neither, and a link with a path, such as `./pricing.brp#final_price`, with the
help `write #final_price`. It reads each folder's `README.md` too, the
folder's page, which links into code with a path from the README to a module
in its folder or below, and perhaps `#` and a declaration:
`[pricing](./pricing.brp#final_price)`. `--check` reports such a link that
leaves the folder, names a file it cannot read, or names a declaration that
the module does not have. Other links, to headings, pages and URLs, are left
alone and never fetched, as are reference links (`[text][label]` with a
`[label]: destination` line), even into code. A link names a function,
constant, type or trait, not a variant, field or method. Percent escapes such
as `%2E` and character references such as `&#46;` are not decoded, so write a
module's path as it is spelled.
`--undocumented` lists each module and public declaration with no block, a
work list for a person or an LLM; `--private` adds private declarations. Both
read whole modules, every module below a folder, and with no NAME the current
directory, as `blorp format` does.

`--json` prints one document holding each NAME's module, or with no NAME every
standard library module. A declaration NAME gives its module with only that
declaration, so two declarations of one module give it twice. A folder NAME
gives what its page shows: the folder and each subfolder it lists under
`folders`, each with its README whole or `null`, and its modules whole. `--private` adds
private declarations, and `--json` cannot go with `--check` or `--undocumented`.
A NAME that fails is reported on stderr and the document holds the others, so
a tool checks the status too:

```json
{
  "version": 1,
  "folders": [],
  "modules": [
    {
      "name": "./src/orders/pricing",
      "documentation": "Prices orders. Every amount is in cents.",
      "imports": ["./discounts"],
      "declarations": [
        {
          "name": "final_price",
          "kind": "function",
          "public": true,
          "line": 11,
          "declaration": "pure func final_price(price: Int, discount: Discount) -> Int",
          "implements": [],
          "documentation": "The price after `discount`, never below zero."
        }
      ]
    }
  ]
}
```

It is printed on one line. A module's name is written as `blorp doc` reads it,
and its imports as they are written. `implements` lists the traits shown under
a type, and is empty for any other declaration. `kind` is `type`, `function`, `trait`, `union`, `record`, `constant`, `template`
or `service`; `line` counts from 1, at the
declaration's name; `documentation` is `null` where there is none. `version`
rises when a key changes meaning or goes, not when one is added.

Writing documentation:

- Start a module with a block whose first paragraph says, in a sentence, what
  the module is for; the listing shows that paragraph.
- Put a block directly above each public declaration, saying what it does,
  what it returns and the cases a caller must know, not how it works. Notes
  for maintainers stay in `--` comments.
- When code is written for someone, an LLM's included, write down what was
  asked, in a README or a module's text. A description written from the code
  agrees with the code, so only what was asked shows when both are wrong.

### Building the compiler

These commands build and test Blorp itself, from the root of its repository; a
program of yours needs none of them. `BLORP_CC` selects the C compiler `make`
uses (default `clang`).

```sh
make -C blorp                  # build blorp/build/blorp and blorp/build/blorp-test from the seed
make -C blorp example          # compile, build and run test/test_compile/fixtures/return/zero.brp
make -C blorp test             # build the test compiler, run components, packages and e2e
make -C blorp test-e2e         # e2e only, with the test compiler already built
make -C blorp test-e2e-platform   # e2e's runtime, OS and platform suites only
make -C blorp test-e2e-language   # e2e's language fixtures only
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=standard_library/json.test.brp
make -C blorp test-runtime-tsan   # threaded runtime races under ThreadSanitizer: Clang, test compiler built
```

`make -C blorp test` links the test compiler, `blorp/build/blorp-test` (the C of
`blorp/build/blorp` with memory diagnostics), and runs the component suites,
standalone official package suites (`test-packages`), and
native end-to-end cases with it. Every test target runs that build, and
`make -C blorp compiler` links it too. The components and each e2e group run
as `TEST_SHARDS` drivers at once, 4 by default: the first prints as it goes,
and the others' logs, in `blorp/build/test-shards/`, follow it. `TEST_SHARDS=1`
runs one driver. [`AGENTS.md`](../blorp/AGENTS.md) owns
the test layout and gates; [Tests](#tests) describes the test files.

## The language

### Programs and main

```blorp
func main() -> Int:
    allow Console:
        print("Hello, World!")
    0
```

It prints `Hello, World!` and exits 0.

A program has exactly one `main`, in its root file. It is not generic, takes
no parameters or one `List[String]`, and returns `Int` or `Void`. An `Int`
result is the exit status; a `Void` result exits 0. Every function and method
signature writes an explicit return type, so `func main() -> Void:` is a Void
entrypoint. `main` may be
`pure`. A `main` in another module is an ordinary function.

The argument list holds the executable name at index 0. Each argument is
checked for UTF-8 before `main` runs; an invalid one exits 1 with
`error: command-line argument is not valid UTF-8` and
`help: pass UTF-8 encoded arguments` on stderr.

### Source layout

A declaration starts at column 1. A block is indented deeper than its header,
by any amount. An indentation prefix is tabs only or groups of four spaces,
and a dedent must land on an open level. Blank and comment lines may appear
anywhere and have no layout meaning. Lines end in LF. CR is rejected, and so
are non-ASCII bytes outside String literals, comments and documentation blocks.

`--` starts a comment that runs to the end of the line, except directly after
a value (a name, a literal, `void`, `)`, `]` or `}`), where it is rejected so
that `a--1` never reads as `a` and a comment. A line holding only `---` at
column 1 opens a documentation block, which the next such line closes. A comment
that is exactly `---` and then text, as Lua and Haskell write documentation, is
rejected: write `--` for a comment, or put `---` alone on its line. Comments
and documentation blocks accept valid UTF-8 scalars except C1 controls
(`U+0080..U+009F`, including `U+0085`), Unicode line and paragraph separators
(`U+2028`, `U+2029`), and Unicode 16.0 format characters (General Category `Cf`,
including bidirectional controls, zero-width joiners and spaces, soft hyphens,
BOM, and tag characters — so single-scalar emoji are allowed while ZWJ-joined
emoji sequences are rejected). Diagnostic locations (`path:line:column`) and
the formatter's 100-column width count Unicode scalar values (1-based for
diagnostics), while LSP wire positions count 0-based UTF-8 bytes when negotiated
and UTF-16 code units otherwise.

A documentation block describes the declaration whose first token, such as
`private`, `pure` or an annotation, is on the line directly below its closing
fence. The first block of a file, with only comments above it, describes the
module when the line below it is `import:`, a blank line or a comment, so a
module with no imports leaves a blank line under its block. Any other block,
such as one above `implements` or `test`, describes nothing, and
`blorp doc --check` reports it. Its text is Markdown, shown as written.

An expression stays on one line, except that a line break inside an open
bracket continues it. A newline after an operator ends the expression, so wrap
a long expression in parentheses. A method chain may continue on lines that
start with `.`, at the same indentation or one level deeper, but an `if`,
`while`, `for` or `match` header cannot hold an indented chain ("a method chain
in a block header must end on its line"). Every bracketed, comma-separated
list admits a trailing comma.

Source may nest at most 256 levels deep. A level is any pair of brackets that
holds something (parentheses, `[...]`, `{...}`, a call's arguments), a block
inside a function's body (the function's own body is free), a lambda body, the
result of a callable type (what follows `->` in `pure (Int) -> Int`), the
expression of a header such as `if` or `match`, an inline `match` arm, an
interpolation hole, a prefix `-`, an `else if` or a `^`. A method call, field
read or index in a chain (`.method()`, `.field`, `[0]`) is a level too. Only a
chain of the other operators, such as `+`, `==` or `..`, is cheaper: each of
them costs a sixteenth of a level. The costs add up along one path, so 256
levels leave no room for even one operator.
Things side by side, such as statements, list items, arguments and `match` arms,
do not add up. Past the limit, `blorp` reports
`this is nested too deeply`: bind an inner part to a name, or move it into a
function.

`blorp format` may add a pair of parentheses round a value that it breaks across
lines, and that pair is a level. Source that uses less than half the limit
always formats to source within it; source that uses more can be refused after
formatting.

Identifiers are ASCII letters, digits and `_`, not starting with a digit.
[`grammar.ebnf`](../blorp/grammar.ebnf) lists the reserved words; declaring one reports
"`match` is a reserved keyword and cannot be used as a name". `fixed`,
`methods`, `tail_recursive`, `with_compatible`, `concurrent`, `first`, `timeout`, `private_create`,
`test`, `template`, `service`, `on`, `workers`, `init`, `stop`, `action`, `interval`,
`release`, `held`, `and`, `or` and `not` are ordinary names. `concurrent` and `first` head blocks
only before `:` and a line end; `timeout(...)` directly inside `first:` is
its deadline clause; `template` and `service` start declarations only in declaration
position; `held` acts as a parameter promise only before `(` or `pure`.

### Naming

The case of a declared name says what it is, and the compiler enforces it:

| Names | Form | Examples |
| --- | --- | --- |
| Types, variants, traits | `CapitalizedCamelCase` | `ReadError`, `URLError`, `UInt8` |
| Module constants | `UPPER_SNAKE_CASE` | `MAX_DEPTH`, `LIMIT`, `MAX` |
| Functions, methods, templates, type parameters, parameters, locals, captures, fields, import aliases | `lower_snake_case` | `read_text`, `utf8_valid`, `x1`, `t`, `key` |

Consecutive capitals are allowed, so `URLError` and `UInt8` stay valid. A single
capital word such as `MAX` fits both the first two forms. `_` is the
discard; no other name starts with an underscore, and underscores are never
doubled or trailing. Module paths such as `_base` are paths, not names. A
declared name in the wrong form is a parse error whose help gives the
converted name:

```text
error: a local is written in lower_snake_case
help: write `kind`
```

Conversion splits before a capital that follows a lowercase letter or digit and
before the last capital of a run followed by a lowercase letter, so `URLError`
becomes `url_error` and `UInt8` becomes `u_int8`. A name that is used is not
checked again, except that a field or method after a dot is lower_snake_case: `x.Foo`
is rejected ("fields and methods are lower_snake_case"). A bare name in a
pattern that starts with a capital is a variant, and one that no visible variant
has is an error, never a binding; any other bare name is a binding and is
checked as a local. An import alias shares the value namespace
with locals and parameters, so choose one that no local in the file uses.

A function, method or requirement parameter may be `_`, as a lambda parameter
can: `pure func second(_: Int, value: Int, _: Int) -> Int`. It takes an
argument and binds no name, any number of them may appear in one signature,
and using `_` in the body is an error ("`_` is not a value"). A discarded
parameter cannot have a function type; name it.

### Functions and purity

```blorp
pure func one() -> Int:
    1
pure func answer() -> Int:
    one()
func main() -> Int:
    answer()
```

It exits 1. A body is zero or more statements followed by a final expression,
which is the result; there is no `return`. Declarations may appear in any
order, calls pass exactly the declared number of arguments, and function names
are unique within a module.

A `pure func` may call only pure functions; a plain `func` may call either.
Purity is declared and checked, never inferred, and every body is checked,
including unreachable ones. A violation points at the callee and suggests
marking it pure or removing `pure` from the caller. Pure functions may mutate
their own local variables.

A `Void` function evaluates and discards its final expression, whatever its
type. A statement before the final expression must have type `Void`; bind or
return any other value.

`receiver.f(arguments)` calls `f(receiver, arguments)`. This is UFCS, the main
way to compose calls: chains run left to right, so `1.one().zero()` is
`zero(one(1))`. Every argument, the receiver included, is evaluated once, left
to right, before the call. Self and mutual recursion use the C stack; see
[tail recursion](#tail-recursion) for a guaranteed loop.

### Bindings and var

```blorp
pure func identity(value: Int) -> Int:
    value
pure func preserve() -> Int:
    original = 1
    var current = original
    current = identity(42)
    original
func main() -> Int:
    preserve()
```

It exits 1.
`name = value` declares an immutable binding or reassigns an existing `var`,
and is rejected for an existing immutable binding. `var name = value`
declares a mutable one. `name: Type = value` always declares a new binding
and gives the initializer its expected type. An initializer may stand alone on
the next line, indented one level. Assignment copies, so reassigning a binding
never changes a value another binding holds.

There is no shadowing. A new parameter, local or pattern capture cannot reuse
a visible function, constructor or module alias, or an enclosing binding
("`helper` is already a function in this module"). An initializer sees the
scope before its binding, so `var current = value` copies a parameter into a
mutable local. Every initializer runs once, in source order, even when its
binding is unused.

A module constant has an explicit annotation, as in `LIMIT: Int = 7`. Its
initializer is a pure expression: it may call pure functions, use operators,
read other constants and loop. The compiler computes each constant once,
while compiling, after every constant it depends on, and writes the value as
static data; a read borrows it, so reading a constant allocates nothing. A
constant cannot depend on itself, even through a function it would never call
while computing. Its value may hold named functions, payload-taking union
constructors and lambdas that capture nothing, but not a closure. Computing one constant has the same limits on
every machine: 7,500,000 operations, 1,000,000 List elements and String bytes
in the value, and 10,000 nested calls. A table built element by element in a
loop, then summed in another, fits these limits up to roughly 400,000
elements; build a larger one in `main`. A callable constant can be called;
constants obey privacy, cannot be shadowed and take no part in UFCS.

### Numbers and operators

`Int` is a signed 64-bit integer. A decimal literal runs from
`-9223372036854775808` to `9223372036854775807`; a minus written directly
before a literal folds into it. Decimal leading zeros and a prefix `+` are
rejected. `Float` is IEEE binary64. A Float literal needs a fraction with
digits on both sides of the point, an exponent, or both: `6.5`, `1e2`,
`2.5e-3`, `-0.0`. `.5` and `1.` are rejected, and a literal must round to a
finite value. Nothing converts implicitly: `1 + 2.0` is a type mismatch.

Hexadecimal (`0xFF`) and binary (`0b1010`) literals name bits, and `_` may
separate the digits of any number: `1_000_000`, `0xFFFF_FFFF`. A hex or
binary literal fits any type with enough bits, so `0xFF` is 255 as a `UInt8`
or an `Int`, and `0xFFFF_FFFF` is 4294967295 as a `UInt32`. Leading zeros
don't count: `0x00FF` needs 8 bits. In a signed
type, a pattern that reaches the top bit is negative: `0xFFFF_FFFF` is -1 as
an `Int32` but 4294967295 as an `Int`. A decimal literal, or any literal under
a minus, is a value that must fit: `-0x80` is -128, and `-0xFFFF_FFFF` does
not fit an `Int32`. There are no octal, suffix or hexadecimal Float forms. The
`hex` module is different: it converts hex text to `Bytes` while a program
runs.

Operators, from lowest to highest precedence:

| Level | Operators | Notes |
| --- | --- | --- |
| Comparison | `==` `!=` `<` `>` `<=` `>=` | Do not chain: `a < b < c` is an error. |
| Range | `..` | Only as a `for` iterable. |
| Additive | `+` `-` | Left-associative. |
| Multiplicative | `*` `/` `%` | Left-associative. |
| Prefix | `-` | Below postfix: `-x.abs()` is `-(x.abs())`. |
| Power | `^` | Right-associative: `2 ^ 3 ^ 2` is `2 ^ 9`. Binds tighter than prefix `-`, so `-x ^ 2` is rejected. |
| Postfix | `.f()`, `.field`, `[index]` | |

Every operator calls a trait member (see [operators](#operators)). Spacing
never matters: `a-1` and `a - 1` are one subtraction. `-2.abs()` is rejected
with help to write `(-2).abs()` or `-(2.abs())`, and `-x ^ 2` with help to
write `-(x ^ 2)` or `(-x) ^ 2`, because `-2` folds into a literal and `-x`
does not, so the same shape would otherwise read two ways. `a - b ^ 2` is
fine: that minus is binary, and `2 ^ -1` is fine too. `^` is a power, not
exclusive or, which is `bit_xor`. `+=`, `^=` and the other compound
assignments, `**` and `//` are rejected with a teaching message, as are `=<`,
`<>` and `=>` outside a Dict.

Arithmetic never fails at run time. Int `+`, `-`, `*` and negation wrap at the
64-bit limits; `/` truncates toward zero and `%` takes the dividend's sign;
division or remainder by zero gives 0. `INT_MIN / -1` is `INT_MIN` and
`INT_MIN % -1` is 0. Int `^` wraps at 64 bits like `*`, and `0 ^ 0` is 1. A
negative exponent truncates toward zero like `/`, so `3 ^ -1` is 0 and only
bases 1 and -1 give a nonzero result. There is no `power_checked`. When a
wrapped result would be wrong, call `int`'s `add_checked`, `subtract_checked`,
`multiply_checked`, `divide_checked`, `remainder_checked` or `negate_checked`,
which return `Result[Int, MathError]` (see the
[arithmetic fixtures](../blorp/test/test_compile/fixtures/arithmetic/all.brp)). The
prelude selects `MathError` by type name (so `MathError.Overflow` and
`MathError.DivisionByZero` work without an import, and `"${error}"` formats it);
bare `Overflow` and `DivisionByZero` require `_base: MathError(DivisionByZero, Overflow)`.
`int64: INT_MIN, INT_MAX` imports the limits, and `int64` also provides `abs` (wrapping `INT_MIN` to `INT_MIN`)
and `is_between(value, low, high)` (both ends included; `False` when `low` exceeds `high`).

Float division and remainder by zero give `0.0`; other arithmetic follows IEEE,
including infinities and NaN. Both sides of a Float `^` are Floats, as they are
for `*`: write `x ^ 2.0`, not `x ^ 2`. Every ordering comparison with NaN is
false, and NaN is unequal to itself. `float` also has `abs`, `copysign`,
`is_nan` and `is_finite`. `copysign` counts a NaN sign as positive so portable
arithmetic and constants never observe a NaN's sign bit, which differs between
machines (`to_bits` exposes the raw bits at run time only). `to_string`
spells non-finite values `nan`, `inf` and `-inf`, keeps `-0`, and uses the
first precision from 6 to 17 significant digits that round-trips:
`(6.5 * 2.0).to_string()` is `13` and `0.1 + 0.2` prints as
`0.30000000000000004`.

The `float64` module has the Float functions and the conversions to Int, and
`int64` has `to_float`, all from C's math library. The prelude makes them
methods, so `x.square_root()`, `x.floor()` and `count.to_float()` need no
import. The constants `PI` and `E`, and a function called with call syntax such
as `atan2(dy, dx)`, are imported from `float64`, as in `float64: E, PI, atan2`:

- `square_root` (NaN below zero);
- the conversions to Int, each named by its direction: `floor` toward negative
  infinity, `ceiling` toward positive infinity, `round` to the nearest with
  halves away from zero (so `2.5` is `3` and `-2.5` is `-3`), and `truncate`
  toward zero. Each saturates at `INT_MIN` and `INT_MAX`, an infinity giving
  the nearer limit, and NaN gives 0;
- `sin`, `cos` and `tan` in radians, `atan2(y, x)`, `log` (natural: `-inf` at
  0, NaN below it) and the constants `PI` and `E`. A power is `x ^ y`, C's
  `pow` with its IEEE special cases, and `E ^ x` is e raised to `x`. It is
  `pow` applied to `E`, which is e rounded to a double, so it drifts from e^x
  as |x| grows: up to 5 ulps for |x| of at most 10 and 48 for |x| of at most
  100;
- `to_float(Int) -> Float` is the nearest Float, exact up to 2^53 in magnitude.

`square_root`, `floor`, `ceiling`, `round`, `truncate` and `to_float` are exact or
correctly rounded, so every platform gives the same bits. The other functions
and a Float `^` are the platform's libm, which may differ in the last bit between
macOS and glibc, so a result that must replay bit for bit on every platform
should not depend on them. A constant can call the exact functions, in Float or
Float32, but for the same reason not `sin`, `cos`, `tan`, `atan2`, `log` or `^`.
Nor can it call `to_bits`, `float_from_bits` or `float32_from_bits`, which
expose platform-dependent NaN sign bits.

`Int`, `UInt8` and `UInt32` implement the prelude's `Bitwise` trait: `bit_and`,
`bit_or`, `bit_xor`, `bit_not`, `shift_left` and the logical `shift_right`,
which fills with zeros whatever the sign. They are methods, not operators, as
in `state.bit_xor(state.shift_right(30))`, and code bounded by `t: Bitwise`
takes any of these widths. An Int works on its 64 two's-complement bits, a UInt8
on its 8 and a UInt32 on its 32. Every operand is defined: a shift count outside
0 to 63 for an Int, 0 to 7 for a UInt8 or 0 to 31 for a UInt32, gives 0, as
shifting every bit out would.

The `random` module's generator is pure; only its seeds read the operating
system. A `Random` generator is a value, and each draw returns its number
beside the next generator, so a run follows from its seed and replays exactly:

```blorp
import:
    random: seeded, next_below
func main() -> Int:
    first = seeded(2026).next_below(6)
    second = first.next.next_below(6)
    first.value + second.value
```

This exits 5, on every platform and every run. `seeded(seed)` makes a
generator from any Int. `next_int` draws any Int,
`next_below(bound)` an Int from 0 up to `bound` (0 when `bound` is 0 or less),
unbiased by rejection, and `next_float` a Float in [0, 1) with 53 random bits;
each returns a `RandomDraw[t]` record of `{ value, next }`.
`split` returns a `RandomSplit` record of `{ parent, child }` for separate
streams, as for parallel work: `child` has a gamma of its own, derived as Java's
`SplittableRandom` derives it, so the streams are different sequences and not
one cycle from two points. The generator is SplitMix64, and it draws what
`java.util.SplittableRandom` draws from the same seed: `seeded` is
`new SplittableRandom(seed)`, `next_int` is `nextLong()`, `next_below(bound)` is
`nextLong(bound)` (a bound of 0 or less gives 0 where the JDK throws),
`next_float` is `nextDouble()` and `split` is `split()`, returned as
`RandomSplit { parent, child }`. It is fast and good for simulations and
games, and not cryptographic: do not use it for keys or tokens. Only a seed
comes from outside the program: `random_seed` in `random` reads it, and
`random_generator`, `random_below` and `random_float` build on it (see
[random seeds](#random-seeds)).

`UInt8` is an unsigned byte, 0 to 255, declared by the base and available
everywhere. Its operations wrap and never fail, like Int's:

- An integer literal takes its type from its context, so `x: UInt8 = 200`,
  `byte + 1`, `byte == 0`, `[137, 80]` as a `List[UInt8]` and `Some(200)` where
  an `Option[UInt8]` is expected all compile. A literal that nothing constrains
  is `Int`. A literal outside the type is an error at the literal: `x: UInt8 =
  300` says "300 does not fit in UInt8" and helps with "UInt8 holds 0 to 255; use
  an Int for values outside it", and so does `-1`.
- `+`, `-`, `*`, `/` and `%` wrap modulo 256, so `0 - 1` is `255` and
  `200 + 100` is `44`. Division or remainder by zero gives 0.
- There is no negation: `-byte` is an error that says to write `0 - byte`.
- Nothing converts implicitly. `byte + count`, with `count` an `Int`, is a type
  error whose help names `to_int()`, `to_uint8()` (an `Option`),
  `clamped_to_uint8()` and `wrapped_to_uint8()`; for an `Int` local that came
  from a lone literal it also suggests declaring `var total: UInt8 = 0`.
- `byte.to_int()`, `byte.to_int32()`, `byte.to_float()` and `byte.to_float32()`
  widen and always succeed. `count.to_uint8()` is an `Option[UInt8]`, `None`
  outside 0 to 255, while `count.clamped_to_uint8()` saturates and
  `count.wrapped_to_uint8()` wraps modulo 256; `text.parse_uint8()` is
  `parse_int` followed by `to_uint8`. `byte.to_string()` and `"${byte}"` give
  decimal digits.
- `UInt8` is `Equatable`, `Orderable` (so `max` and `min` work), `Hashable` and
  `Bitwise`, and has every arithmetic trait but `Negatable`. A `fixed record`
  may hold one.

`UInt32` is an unsigned 32-bit integer (`0` to `4294967295`), declared by the
base and available everywhere. It is for hashes, checksums and other 32-bit
words:

- An integer literal takes `UInt32` from context (`x: UInt32 = 0x6A09_E667`,
  `word + 1`, `[1, 2]` as `List[UInt32]`, and literal patterns). A literal
  outside the range is rejected at compile time.
- `+`, `-`, `*` and `^` wrap modulo 2^32, so `0 - 1` is `4294967295`. Division
  and remainder by zero give 0. There is no negation: write `0 - word`.
- Nothing converts implicitly. On `Int`, `to_uint32()` is an `Option[UInt32]`,
  `None` outside the range, `clamped_to_uint32()` saturates and
  `wrapped_to_uint32()` keeps the low 32 bits. `byte.to_uint32()` widens a
  `UInt8`. On `UInt32`, `to_int()` always succeeds, `to_uint8()` is an
  `Option[UInt8]` and `wrapped_to_uint8()` keeps the low 8 bits. An `Int32`
  and a `UInt32` convert through `to_int()`.
- `word.rotate_left(count)` and `word.rotate_right(count)` rotate the 32 bits.
  The count is taken modulo 32, so 0 and 32 return the word and a negative
  count rotates the other way.
- `UInt32` implements `Equatable`, `Orderable` (unsigned), `Hashable`,
  `Stringable`, `Bitwise` and every arithmetic trait but `Negatable`, and fits
  in a `fixed record`.
- A constant may hold a `UInt32` literal, but operations on `UInt32`, including
  `==` and interpolation, are not yet available while compiling a constant.

`Int32` is a signed 32-bit integer (`-2147483648` to `2147483647`), declared by
the base and available everywhere:

- An integer literal takes `Int32` from context (`x: Int32 = 42`, `count + 1`,
  `[1, 2]` as `List[Int32]`, and literal patterns). A literal bound to a name
  without an annotation is an `Int`; annotate it to use another width. Out-of-range
  literals are rejected at compile time.
- `+`, `-`, `*`, `^` and unary `-` wrap modulo 2^32 (`-INT32_MIN` is
  `INT32_MIN`). Division and remainder by zero give 0, `INT32_MIN / -1` wraps
  to `INT32_MIN`, and `INT32_MIN % -1` is 0. `abs` wraps `INT32_MIN` to
  `INT32_MIN`. `int32: INT32_MIN, INT32_MAX`
  imports the limits.
- `to_int32()` returns `Option[Int32]` on `Int` (where a value can be out of
  range without a rounding question), and is total on `UInt8`; `Int` also has
  total `clamped_to_int32()` and `wrapped_to_int32()`. On `Int32`, `to_int()`,
  `to_float()` and `to_float32()` (one rounding) are total, and `to_uint8()`,
  `clamped_to_uint8()` and `wrapped_to_uint8()` narrow to `UInt8`.
  `text.parse_int32()` parses with `parse_int`'s strictness.
- `Int32` implements `Equatable`, `Orderable`, `Hashable`, `Stringable` and all
  seven arithmetic traits (not `Bitwise`), and fits in a `fixed record`.

`Float32` is an IEEE 754 binary32 single-precision float, declared by the base
and available everywhere:

- A Float literal takes `Float32` from context (`x: Float32 = 0.1`,
  `step * 0.5`, `[0.0, 0.5]` as `List[Float32]`), rounds once to the nearest
  binary32, and is rejected if it would round to infinity. A literal bound to a
  name without an annotation is a `Float`; annotate it to use `Float32`.
- `+`, `-`, `*`, `/`, `%`, unary `-` and `^` work through the prelude; division
  and remainder by zero give `0.0`. `Float32` implements `Equatable`,
  `Orderable` (every comparison with NaN is false) and `Stringable` (printing
  the shortest 6-to-9-digit text that reads back to the same 32 bits), and fits
  in a `fixed record` (not `Hashable`).
- `is_nan`, `is_finite`, `abs`, `copysign`, `square_root`, `sin`, `cos`, `tan`,
  `atan2` and `log` run natively in `Float32` (C's single-precision math
  library), without widening to `Float`. `truncate`, `floor`, `ceiling` and
  `round` round natively in `Float32` and return `Int` (saturating, 0 for NaN),
  which composes with integer clamping (`x.round().clamped_to_int32()`,
  `x.round().clamped_to_uint8()`).
- `x.to_float()` widens exactly; `d.to_float32()` rounds to nearest (overflow
  gives infinity); `n.to_float32()` on `Int` rounds once. There is no
  `parse_float32` yet; `text.parse_float()` followed by `to_float32()` rounds
  twice in rare halfway cases.
- `x.to_bits()` reads a `Float`'s or `Float32`'s IEEE bits as a signed `Int`
  (preserving NaN sign and payload on x86-64 and arm64); `float64: float_from_bits`
  and `float32: float32_from_bits` reconstruct from an `Int` (using the low 32
  bits for `Float32`).

A sequence of bytes is `Bytes`, in the [`bytes` module](../blorp/standard_library/README.md).

`Bool` is a `fixed union` of `True` and `False`. There are no Boolean
operators. The `bool` module's ordinary functions `not`, `and` and `or` come
from the prelude as methods, as in `done.not()` and `left.and(right)`. A
direct call such as `and(left, right)` needs them selected with
`bool: not, and, or`. They evaluate every argument; use `match` or `if` to
skip work.

`Void` has one value, `void`. It may be a parameter, result, field or payload
type, and it needs no storage or ownership.

### Strings

A `String` is an immutable sequence of valid UTF-8 bytes. `length` counts
Unicode code points, as Python does, so `"é".length()` is 1 and
`"é".byte_length()` is 2; text is never normalized. A quoted literal
stays on one line and accepts the escapes `\n`, `\r`, `\t`, `\0`, `\\`, `\"`,
`\'`, `\{`, `\}` and `\u{X}`, with one to six hex digits naming a Unicode
scalar. Raw control bytes, DEL, malformed UTF-8 and unknown escapes are
rejected. Embedded NUL bytes count toward length and are preserved.

```blorp
pure func describe(name: String, count: Int) -> String:
    "${name}: ${count}"
func main() -> Int:
    print(describe("apples", 3) + "!")
    text =
        |first line
        |${"pipes"} and | bars
    print(text)
    0
```

This prints `apples: 3!`, `first line` and `pipes and | bars`. A
`${expression}` hole holds one expression on one line, of any type that
implements [`Stringable`](#operators): the hole calls its `to_string`, except
that a String hole is used as it is. Any other type is an error
("interpolation hole has type Point, which does not implement Stringable").
Holes run once, in written order, and cannot contain
another interpolated String. Write `$\{` for a literal `${`. `+` concatenates
two Strings; joining a String to another type with `+` is a type error whose
help suggests interpolation.

A `|` that starts a line begins a pipe String: the text after each marker,
verbatim and without escapes, joined with LF. It continues while the next line
has the same indentation before its `|`. The text starts after the single
marker, so `||x` is the text `|x`. The word `raw` at the end of a line above
deeper marker lines makes a raw block, in which `${` is text: `query = raw`
then the `|` lines, as an argument, or alone on a constant's line. A
template's name in the same place makes a multi-line
[template literal](#template-literals). `raw` followed directly by a quote is
an error ("`raw` starts a raw block only at the end of a line"), and no
template can be named `raw` or `hex`, which writes a
[hex literal](#hex-literals).

A literal is a static String that no evaluation allocates, and every
evaluation shares it. Single-quoted Char literals are lexed but rejected
("Char literals are not supported yet").

#### Template literals

A name written directly before a quote is a template literal: `shout"hello
${name}"`. So is a name that ends its line above marker lines indented deeper
than that line, whose lines are the literal's text, as a pipe String's are. A
library declares the template, and its holes go through the library's own
trait instead of becoming text, so a library can tell its own values from a
caller's Strings. A program imports the template by name:

```blorp
import:
    ./shout: shout, spoken


func main() -> Int:
    allow Console:
        name = "ada"
        print(spoken(shout"hello ${name}, you are ${36}"))
    0
```

The library declares the template next to the type, trait and function it
names:

```blorp
private_create record Shout {
    text: String
}


trait ShoutPart:
    pure func to_shout(part: Self) -> Shout


implements ShoutPart for String:
    pure func to_shout(part: Self) -> Shout:
        { text = "<" + part + ">" }


implements ShoutPart for Int:
    pure func to_shout(part: Self) -> Shout:
        { text = part.to_string() }


implements Addable for Shout:
    pure func add(left: Self, right: Self) -> Self:
        { text = left.text + right.text }


pure func plain(text: String) -> Shout:
    { text = text }


pure func spoken(value: Shout) -> String:
    value.text


template shout:
    text = plain
    holes = ShoutPart
```

The program prints `hello <ada>, you are 36`. Over several lines, the same
literal is:

```blorp
greeting = shout
    |hello ${name},
    |you are ${36}
```

and its text is `hello ` and `,\nyou are `. A multi-line literal may be an
argument, with the closing bracket or comma on the line after its last
marker line, as after a pipe String.

Checking rewrites the literal into calls, so later phases see only calls:

```blorp
plain("hello ") + name.to_shout() + plain(", you are ") + 36.to_shout()
```

Each run of the literal's own text goes through `text`, and each hole
through the hole trait's one method, even a String hole; the parts are
joined left to right with `+`. Holes run once, in written order, and
`shout""` is `plain("")`. The program imports neither `plain` nor
`ShoutPart`: the literal calls them by identity. A one-line literal's text
accepts a quoted String's escapes; a multi-line literal's lines, like a pipe
String's, are verbatim. A hole whose type does not implement the trait is an
error ("Float does not implement ShoutPart, so it cannot fill a hole in
`shout"..."`"), whose help suggests implementing the trait when the
literal's module declares the type, and interpolating its text otherwise; a
type parameter needs the trait as its bound ("t has no ShoutPart bound"). A
quoted String in a hole stays a hole, and a hole cannot hold a template
literal: bind it to a name first.

The declaration holds exactly a `text` line and then a `holes` line, unless
it is a [checked template](#checked-templates), and each of these rules is its
own error:

- `text` names a public pure function of the template's module from one
  String to a type `T`.
- `holes` names a trait with exactly one method, pure from `Self` to `T`.
- `T` is declared in the template's module and created only there: a
  `private_create` record, or a union whose variants are all
  `private_create`. So code outside that module gets a `T` only from a
  literal or from the module's own functions, `text` among them.
- `T` implements `Addable`.

`private template` keeps a template to its own module. Template names have
their own namespace, so a module that imports `shout` may still name a local
or parameter `shout`; a module may not declare a template and a value, such
as a function or a trait method, of one name. A template name is used only
before a quote or above deeper marker lines ("shout is a template, not a
value"), and only by its imported name, never after a dot. Marker lines at
the name's own indentation are a pipe String on lines of their own, after a
line that ends with the name, so `x = shout` there is that error. A function
written before a quote is an error whose help calls it ("print is a
function, not a template"). A name, a space and a quoted String, as in
`shout "x"`, is an error that names each reading, since only checking knows
which the name is ("`shout` is followed by a String", with the help to write
`shout"x"` for a template literal, `shout("x")` for a call, or `shout, "x"`
for two values, as in an assert message missing its comma). A keyword next
to a String keeps its meaning, as in `for c in"ab"`. A test's description
needs its space: `test"x":` is rejected ("test needs a space before its
description"). A constant may hold a template literal, which constant
evaluation computes.

##### Checked templates

A template whose `text` function returns `Result[T, String]` checks each
literal's whole text while compiling. It has no `holes` line:

```blorp
private_create record Route {
    parts: List[String]
}


pure func route_text(text: String) -> Result[Route, String]:
    match text.strip_prefix("/"):
        None: Err("a route starts with a slash")
        Some(rest): Ok({ parts = rest.split("/") })


template route:
    text = route_text
```

`route"/users/new"` is a `Route`, not a `Result`: an `Ok` is the literal's
value and an `Err` is a compile error at the literal (`` route"users" is not
valid: a route starts with a slash ``). The literal is a constant wherever it
is written, so no function that holds one runs `route_text`, a `mock` of
`route_text` does not change it, and a malformed one is an error even in a
function that nothing calls. An editor does not evaluate constants, so only
compiling reports it.

- `text` names a public pure function of the template's module from one
  String to `Result[T, String]`. For text known only at run time, call it.
- `T` is declared in the template's module and created only there, as above,
  but a union's variants may also be `private`, and `T` need not be `Addable`.
- A `holes` line, and a `${...}` in a literal, are errors.

The standard library's [`html` module](../blorp/standard_library/README.md)
declares `html"..."`, whose holes `render` escapes for the place in the markup
where each lands, and the [`sql` module](../blorp/standard_library/README.md)
declares `sql"..."`, whose holes are always bound parameters. The `decimal`
module declares the checked template `decimal"19.99"`.

#### Hex literals

`hex"..."` is a `Bytes` written as hexadecimal, checked while compiling. A byte
is exactly two digits, in either case, and one space separates two bytes, with
none at either end; `hex""` is empty. There are no escapes, comments or holes.
`hex` may also end its line above deeper marker lines, whose lines each hold at
least one byte and join into one sequence:

```blorp
magic = hex"1f 8b 08"

expected = hex
    |1f 8b 08 00 00 00 00 00
    |00 03 4b cb cf 07 00 21
```

A literal's value is fixed by its text: it calls no function, so no
[`mock`](#mocking-functions-and-services-in-tests-mock) changes it. It needs no
import; naming the type `Bytes` or calling its methods still does. A hole cannot
hold a hex literal: bind it to a name first. `hex` stays an ordinary name
everywhere else, such as the
[`hex` module](../blorp/standard_library/README.md).

#### String operations

The `string` module counts code points, and its `byte_` functions count UTF-8
bytes. Every String stores both counts, so `length` and `byte_length` are O(1),
and no function cuts a scalar:

- `slice(value, start, end) -> String` takes half-open code point indices,
  clamped into `0..length`, so it cannot fail: `slice("aé世", 1, 3)` is `"é世"`,
  `slice("ab", 1, 9)` is `"b"`, and `start >= end` gives `""`.
- `codepoint_at(value, index) -> Option[Int]` is the scalar value at a code
  point index (`codepoint_at("aé", 1)` is `Some(233)`), or `None` out of range.
  `codepoints(text) -> List[Int]` lists every scalar in one pass.
- `slice` and `codepoint_at` are O(1) when `is_ascii(text)` holds and otherwise
  scan from the start, so walk non-ASCII text with `codepoints` rather than by
  index.
- `byte_slice(value, start, end) -> Option[String]` takes half-open byte offsets
  and returns `None` unless `0 <= start <= end <= byte_length` and both ends are
  scalar boundaries: `byte_slice("éx", 0, 2)` is `Some("é")`,
  `byte_slice("éx", 1, 2)` is `None`.
- `is_empty(text) -> Bool` is `True` when `text` has no code points, and
  `is_blank(text) -> Bool` is `True` when it holds only the ASCII whitespace
  `trim` removes.
- `starts_with(value, prefix) -> Bool`, `ends_with(value, suffix) -> Bool`, and
  `contains(value, needle) -> Bool` compare exact UTF-8 bytes; an empty prefix,
  suffix or needle is `True`.
- `strip_prefix(text, prefix) -> Option[String]` and
  `strip_suffix(text, suffix) -> Option[String]` remove a matching prefix or
  suffix, returning `None` when absent.
- `split(text, separator) -> List[String]` splits at each leftmost
  non-overlapping occurrence (`""` separator returns `[text]`, and `""` split on
  any separator returns `[""]`, preserving `text.split(sep).join(sep) == text`).
  `split_once(text, separator) -> Option[(String, String)]` splits at the first
  occurrence (`None` when empty or absent). `count(text, part) -> Int` counts
  the same leftmost non-overlapping occurrences; an empty `part` occurs zero
  times.
- `trim(text)`, `trim_start(text)` and `trim_end(text)` remove ASCII whitespace
  (` `, `\t`, `\n`, `\r`), returning `text` unchanged when nothing is trimmed.
- `to_ascii_lowercase(text) -> String` converts ASCII `A`–`Z` to lowercase and
  leaves every other byte unchanged, returning `text` unchanged when none appear.
- `uppercase(text) -> String` and `lowercase(text) -> String` apply Unicode's
  default case conversion, independent of locale: `"Straße".uppercase()` is
  `"STRASSE"`, `"ÉCOLE".lowercase()` is `"école"` and `"ǅ".lowercase()` is
  `"ǆ"`. A letter can become several code points (`"İ".lowercase()` is `"i"`
  and U+0307). Conditional mappings are not applied: Σ always lowercases to σ,
  never to the final sigma ς, and `"i".uppercase()` is `"I"` in every language.
  There is no titlecase or case folding. Both return `text` unchanged when
  nothing changes; use `to_ascii_lowercase` where only ASCII may fold.
- `replace(text, needle, replacement) -> String` replaces every leftmost
  non-overlapping occurrence of `needle` without re-scanning `replacement`,
  returning `text` unchanged when `needle` is empty or absent.
- `lines(text) -> List[String]` splits on LF, dropping a CR before it.
- `byte_at(value, index) -> Option[UInt8]` reads one byte (`byte_at("é", 1)` is
  `Some(169)`); an index out of range is `None`.
- `from_codepoint(value) -> Option[String]` encodes one scalar, NUL included;
  negative values, surrogates and values above U+10FFFF are `None`.
- `append_int(text, value) -> String` appends an Int's decimal digits.
- `parse_int(text) -> Option[Int]` accepts an optional ASCII sign and decimal
  digits, leading zeros included, and nothing else: no whitespace, NUL, suffix
  or out-of-range value.
- `parse_float(text) -> Option[Float]` accepts a sign, digits, an optional
  fraction and an optional signed exponent; whitespace, hex, `nan`, `inf` and
  overflow are `None`, and underflow keeps the sign of zero.

`equals` compares complete byte sequences, `Orderable` orders by unsigned UTF-8
bytes (Unicode scalar order), and `list: join` joins Strings with a separator.

### Lists

```blorp
func main() -> Int:
    values = [1, 2, 3]
    more = values.append(4)
    empty: List[Int] = []
    nested = [[1, 2], [], [3]]
    values.length() + more.length() + empty.length() + nested.length()
```

This exits 10. Every element has one type, decided by the expected List type
or by the first element ("list elements must have one type: element 2 is
Float, element 1 is Int"). `[]` takes its element type from context: an
annotation, a return type, a reassigned `var`, a List parameter (including
`List[t]`, as in `append([], 7)`), a record or variant field, or a later
element of a list whose type is already known. Without one it is rejected
("cannot infer the element type of an empty list literal").

Lists have value semantics: `append`, `set` and `concat` return a new List and
leave every alias unchanged. When the List being updated is not shared, the
update reuses its storage, so an accumulator grows in place. `get` returns an
`Option`, and `set` with an invalid index returns the List unchanged. The
`list` module's other functions, including `map`, `filter`, `fold`, `zip`,
`sum_ints`/`sum_floats`/`sum_int32s`/`sum_float32s`, `all`, `any`,
`all_match`, `any_match`, `find`, `sort_by`
and `contains`, are in the
[standard library README](../blorp/standard_library/README.md). A loop that
needs each item's position names it in its header, as in
`for value in values index position:`
([If, loops and tail recursion](#if-loops-and-tail-recursion)).

### Sorted lists

```blorp
import:
    sorted_list: SortedList, to_sorted_list


func main() -> Int:
    scores = [72, 95, 88, 61, 95].to_sorted_list()

    -- 2 below 80
    print("${scores.count_below(80)} below 80")

    -- 72, 88: 95 is not included
    in_range = scores.range(70, 95)

    -- 61, 72, 80, 88, 95, 95: the new 95 goes after the others
    grown = scores
        .insert(80)
        .insert(95)

    print("${scores.contains(88)} ${in_range.length()} ${grown.length()}")
    0
```

A `SortedList` is a List the type keeps in ascending order, so searching halves
it at each step. It needs an explicit import: the prelude does not carry it.
Only `sorted_list` builds one, so a search never trusts a caller's claim that
the data is sorted.

| Function | Cost | Meaning |
| --- | --- | --- |
| `values.to_sorted_list()` | O(n log n) | Sorts once. `values.sort()` returns a plain List. |
| `values.from_ascending()` | O(n) | Checks instead of sorting: `Some` when already in order, `None` otherwise. For data that arrives in order; import it too, as `sorted_list: SortedList, from_ascending`. |
| `count_below(value)`, `count_at_most(value)` | O(log n) | How many elements are less than, or at most, `value`: the insertion point before or after the equals, as Python's `bisect_left` and `bisect_right`. |
| `contains(value)`, `index_of(value)` | O(log n) | Whether, and at which first index, `value` is present. |
| `range(low, high)` | O(log n) + O(k) | The elements from `low` up to, not including, `high`, as `low..high` counts. |
| `insert(value)`, `discard(value)` | O(n) | Add after the equals; remove the first equal, or change nothing. |
| `length`, `is_empty`, `get`, `get_or`, `first`, `last` | O(1) | As List's. `first` and `last` are the minimum and maximum. |
| `to_list()` | O(1) | The elements in order, shared. Use it for loops, `map` and `filter`. |

Use a `SortedList` for data built once and searched many times. For one
lookup, `sort()` plus `contains` costs more than List's linear `contains`.
Each `insert` copies the elements after it, so building with n inserts is
O(n^2); build with one call instead:

```blorp
var slow: SortedList[Int] = [].to_sorted_list()
for value in values:
    slow = slow.insert(value)    -- O(n) each, O(n^2) in all

fast = values.to_sorted_list()   -- sorts once
```

Equality is the order's, not `==`: `contains`, `index_of` and `discard` treat
elements as equal when neither is less than the other. For a record whose
`Orderable` compares one field, records that agree on it match even if other
fields differ. A `SortedList`'s own `==` compares its Lists.

A value not ordered with itself, such as a Float NaN (or a List holding one),
is in no `SortedList`: `contains`, `index_of` and `discard` with it find nothing
and remove nothing, and `from_ascending` gives `None` for any list holding one
(even a single element). As a bound of `range` it counts as below everything, so
`range(nan, x)` is every element below `x`. Given to `to_sorted_list` or
`insert`, incomparable values are placed at the end so ordered queries keep
working.

For a list guaranteed by its type to hold at least one element (`head` plus
`tail`, with infallible `last`, `reduce`, `maximum` and `minimum`), import
`non_empty_list` (`blorp doc non_empty_list`; see the
[standard library README](../blorp/standard_library/README.md)).

### Display width

`display_width` counts the terminal columns of text, by code point, so a
program can align or cut it. Combining marks, format characters such as ZWJ,
and control characters take 0; East Asian Wide and Fullwidth characters and
emoji with emoji presentation take 2; everything else takes 1. The ranges come
from the Unicode Character Database 18.0.0, whose licence the
generated module carries.

```blorp
import:
    display_width: display_width, pad_to_width, truncate_to_width

display_width("日本")                 -- 4
display_width("e\u{301}")             -- 1: the accent takes no column
truncate_to_width("日本語", 5)        -- "日本": a wide character is never halved
pad_to_width("日", 4)                 -- "日  "
```

Grapheme clusters are not handled: a ZWJ emoji sequence measures as its
parts. Importing the module costs the compiler about 24 million retired
instructions, 28%, on a small program that calls it once.

### Records

```blorp
record Entry { number: Int, text: String }
pure func make_entry(number: Int) -> Entry:
    { text = number.to_string(), number = number }
pure func retitle(entry: Entry) -> Entry:
    { entry | text = "seven" }
func main() -> Int:
    old = make_entry(42)
    fresh = old.retitle()
    old.text.length() + fresh.text.length() + fresh.number
```

This exits 49. A record type is nominal. A literal names every field exactly
once, in any order, and its fields are evaluated in written order. Its type
comes from context: an annotation, a return type, a parameter (including a
UFCS receiver), or a field of an enclosing literal. A new unannotated binding
supplies none, and field names never select a record type. Braces may span
lines. `{}` is an empty Dict, and there are no empty records.

`entry.text` reads a field; `entry.retitle()` is a UFCS call. There is no
field assignment. `{ base | field = value }` builds a new record of the base's
type with some fields replaced, leaving the base unchanged. The base runs
once, then the fields the update reads are projected, then the replacements
run in written order, then the record is built. An update needs at least one
replacement; `{ first : 7 }` reports a missing update bar.

A record marked `private_create` shares its type and fields with every module
but keeps its literals and updates in the module that declares it, so that
module can promise what its values hold:

```blorp
-- audio.brp
private_create record Audio { sample_rate: Int, channels: Int }

pure func audio(sample_rate: Int, channels: Int) -> Option[Audio]:
    if (sample_rate > 0).and(channels > 0):
        Some({ sample_rate = sample_rate, channels = channels })
    else:
        None
```

```blorp
-- main.brp
import:
    ./audio: Audio, audio
func main() -> Int:
    match audio(48000, 2):
        Some(first):
            first.channels
        None:
            0
```

Another module names `Audio`, reads `.channels` and compares two values with
`==`, as the [two-file example](../blorp/test/test_compile/fixtures/records/audio_use.brp)
does. Writing `broken: Audio = { sample_rate = -1, channels = 0 }` there is a
compile error, which names the module and the function that builds one:

```
error: Audio can only be created in module ./audio
help: build Audio values with a function ./audio exports, such as audio
```

An update is a creation too, since any valid value would otherwise be a
template for an invalid one: `{ audio | channels = 0 }` outside the module is
rejected, and its help names the functions the module exports that take an
`Audio` and give one back. The rule is where the code is written, not where it
runs: a constant, an `implements` block or a test in another module builds
values through the module's functions, and a module that wants a shared
constant exports it. A constructor function, a generic function or a trait
default method written in the declaring module creates values for every caller.
The declaring module is the one that certifies the record. `private_create
fixed record` is allowed; `private` and `private_create` together are
rejected, because a `private record` is already built only in its module.

`record Box[t] { value: t }` declares type parameters. A receiving `Box[t]`
annotation is enough context for `{ value = 7 }` to infer `Int`.

A record is stored as a C struct passed by value when a copy of it costs no
more reference counting than a copy of a pointer to it: when it holds at most
one String, List, function or heap-stored value, counting those inside the
records, tuples and inline unions it holds, and an inline union's widest
case. Building, updating or returning such a record allocates nothing, and a
copy acquires its one counted value. Any other record, and every record that
contains itself (below), is a reference-counted heap object. Tuples follow
the same rule. An update of a record this function owns and nothing else
holds reuses its storage: when the update is the base's last use, the new
record fills the base's cell instead of allocating one, so a record updated
in a loop, such as a `Dict` taking inserts, allocates nothing per update.
When another value still holds the base, the update allocates and the other
value keeps the old fields. `retitle` above only reads `entry`, so it
borrows it; `Entry` holds one String, so it is a struct and its update
allocates nothing. A union that contains itself (below) reuses its nodes the
same way: when a function drops a value of it that the function owns and
nothing else holds, such as a chain it built and then matched, and the same
block then builds a value of that union, the new value, of any variant,
fills the dropped node. `fixed record` promises that a record holds only
plain data and is checked: every field is `Int`, `Float`, a
`fixed record` or a `fixed union`, and a fixed type takes no type parameters
and never contains itself. Such a record is a struct by the same rule. An
ordinary record is not accepted as a fixed field even when it happens to
hold only plain data, so that editing it cannot break the promise.

A record may contain itself: through a union, as
`record Node { value: Int, next: Option[Node] }` does through `Option[Node]`,
or through another record or a tuple. Such a record is a reference-counted
heap object. A List element and a function are references, so `record Branch { value: Int, children: List[Branch] }` does not contain
itself, and with one counted value, its List, it is a struct. Values never
form cycles, so reference counting frees them. Releasing a value of any depth
uses bounded C stack: up to 128 nested releases run directly, and deeper ones
wait on a per-thread list that one loop releases, with no allocation.

### Tuples

```blorp
pure func first(value: (Int, String, Bool)) -> Int:
    (number, _, _) = value
    number
func main() -> Int:
    pair: (Int, String) = (1, "one")
    first((pair[0], pair[1], True)) + pair[1].length()
```

This exits 4. A tuple has two to four elements of any types. `(value)` groups
an expression, and a trailing comma does not make a one-element tuple. An
element is read with an integer literal index; a computed or out-of-range
index is a compile error. `(a, _, c) = value` and `for (name, _) in pairs:`
destructure flat tuples into new immutable names; nested destructuring and
member annotations are not supported. Tuple patterns nest inside `match`, and
`match (left, right):` matches a tuple directly, without building it: each
element is tested and bound where it is, so the match builds no tuple, even
one that would be a heap object. A literal that names one value twice, as in
`match (tree, tree):` or `other = tree` followed by `match (tree, other):`, is
built as usual. `(Int, String) -> Int` is a
callable with two parameters, and `((Int, String)) -> Int` takes one tuple.
A tuple supports `==` when every element does (see Automatic equality) and has
no ordering or other trait implementations.

### Unions

```blorp
union Shape:
    Circle(Int)
    Square(Int)
    Empty
pure func width(shape: Shape) -> Int:
    match shape:
        Circle(radius): radius * 2
        Square(side): side
        Empty: 0
func main() -> Int:
    width(Circle(3)) + width(Square(4)) + width(Empty)
```

This exits 10. A variant is bare or has ordered fields, as in
`Pair(String, String)`; `Unit(Void)` has one field, written `Unit(void)`, and
`Variant()` is invalid. A user-defined bare constructor needs an expected union
type from a parameter, return type, annotation or reassignment: an unannotated
`x = Empty` reports "constructor needs an expected union type", and `match Empty:`
is rejected too. The prelude's own constructors (`True`, `False`, `Some`, `None`,
`Ok` and `Err`) need no expected type when their type parameters are determined:
`x = True`, `x = Some(42)`, `None.get_or(0)` and `Some(1) == None` work without
annotations, while `x = None`, `x = Ok(1)` and `x = Err("e")` still ask for an
annotation because a type parameter stays unconstrained. Comparing with `==` or
`!=` checks an untyped list, dict, tuple, record or constructor against the
other side's type in either order, so `pending == [27]` and `[27] == pending`
both type `27` from `pending`.

A variant can also be written through its union, `Shape.Empty` and
`Shape.Circle(3)`, in values and in patterns. The name picks the variant, so
`x = Shape.Empty` needs no annotation, and it works whether or not the variant
itself was imported, so long as the union is visible. A user-defined generic
union still takes its type arguments from the expected type (`x: Held[Int] =
Held.Absent`); `Option.Some(42)` infers `Int` just as bare `Some(42)` does.
Both names are capitalized and the dot follows the union on the same line:
`Shape.Empty.Circle` and `read.Shape.Empty` (a module alias before a union)
are not forms. Write `read.Empty` for a variant through a module alias. A
pattern's union must be the matched value's: matching a `Shape` with
`Other.Empty` reports that `Other.Empty` is a variant of `Other`.

A payload-taking variant written without arguments — bare (`Some`, `Circle`),
union-qualified (`Option.Some`, `Shape.Circle`), or alias-qualified
(`mod.Circle`) — is a pure first-class constructor function
`pure (Field1, ..., FieldN) -> Union[...]` whenever its owning union is not the
expected type:

```blorp
wrapped = [1, 2, 3].map(Some)
make_circle = Shape.Circle
```

Payload-free variants remain values, not zero-argument functions. When the
owning union is expected (as in `x: Option[Int] = Some`), missing arguments
are an error that says what the variant takes. A generic constructor function
without enough expected type information (such as `f = Some`) reports
"constructor function Option.Some needs an expected type". Visibility
(`private`, `private_create`), union trait bounds, and resource restrictions
apply just as they do to constructor applications.

A union is read with `match`, however many variants it has. Unlike a tuple,
it is not destructured: `Meters.Underlying(length) = distance` (also through a module
alias, bare, or with `?=`) is rejected with "a union is read with match, not
destructured", and the help names the arm to write:

```blorp
length = match distance:
    Meters.Underlying(length): length
```

The arm's binder may reuse the name it binds: the outer `length` comes into
scope after the `match`. A function whose body is the read ends with the
`match` itself.

Variant names share one namespace with the module's functions and constants.
In one union each variant name is unique, and none is spelled like its union:
`union Box: Box(Int)` is rejected, because `Box` should always mean the type.
A module's own variants may share a name across its unions. A bare name
resolves where only one variant in scope has it; each bare use of a shared
name is reported as ambiguous, and `Union.Variant` always works. An imported
or prelude variant still conflicts with any other variant of its name, and the
conflict is reported once, at the import or declaration: a user module cannot
declare a prelude constructor ("True is provided by the prelude"). Types have
a separate namespace, so a function may share a type's name; a type name is
unique and cannot replace a base type.

`union Result[t, e]:` declares type parameters, and an application such as
`Result[Box[Int], Int]` supplies all of them in order. A union of bare
variants compiles to a C enum. A union with one variant and one payload is
stored as that payload, with no tag and no wrapper: `union Meters: Underlying(Int)`
is an `int64_t` in C. That holds when the payload never reaches the union
again by any path, through type arguments (phantom ones included), records,
Lists and callables. The test is conservative: a rose tree, `union Tree: Node(List[Tree])`, could be stored as
its List but stays a tagged union. Any other union is a tagged C struct
stored inline that owns only its active variant's payload.

A union may contain itself: directly, as in `Succ(Nat)`, `Node(Tree, Int,
Tree)` or a generic `Link(t, Chain[t])`; through other unions, as `Even` and
`Odd` do through `EvenNext(Odd)` and `OddNext(Even)`, or `Node` does through
`Next(Option[Node])`; or through a tuple or a record that does not contain
itself, as `Tree` does through `Node(Box[Tree])` with
`record Box[t] { value: t }`. A union that contains itself is stored on the
heap: each value is one reference-counted node, and the union is passed as a
pointer to it. Every other union is stored inline, so `Option[Node]` above is
an inline union holding a pointer. A record that contains itself, a List
element and a callable are references, so a union that is recursive only
through them, as `Form` is through `Call(String, List[Expr])` in the
[recursive fixtures](../blorp/test/test_compile/fixtures/recursive/all.brp), is inline.
Releasing a union value of any depth and shape uses bounded C stack, as a
record's release does.

`fixed union` is a union with the `fixed record` rules; its payloads may also
be `Void`. `Bool` is declared this way.

### Private variants

```blorp
union UserId:
    private Underlying(Int)
private pure func user_id(value: Int) -> UserId:
    Underlying(value)
pure func number(id: UserId) -> Int:
    match id:
        Underlying(value): value
func main() -> Int:
    number(user_id(7))
```

This exits 7. A variant marked `private` is built and matched
only in the module that declares it. `UserId` has one variant and one
payload, so it is stored as its `Int`. `Underlying` is the convention for
a type's one private variant; the language does not require the name. A
private variant's payload may mention private types, since no other
module sees it. In a `private union` every variant is private already, so
a variant there takes no mark: `private` on one is rejected.

A module's own variants may share a name, as when several unions each have a
private `Underlying`. A bare name works wherever it is unambiguous; where two
variants in scope share it, each bare use is reported and `UserId.Underlying`
names the one meant.

Other modules build the union with the functions its module exports, and
cannot name a private variant to build it, match it or import it. Their
`match` covers the private variants with `_`, as in the [two-file
example](../blorp/test/test_compile/fixtures/variants/signup.brp); without one it is
not exhaustive, and the diagnostic names no private variant. A [test
file](#testing-private-declarations) is the exception, for these variants and for
the `private_create` ones below.

A variant marked `private_create` restricts construction to its declaring module
while keeping matching open:

```blorp
union Validated[a]:
    private_create Valid(a)
    Invalid(String)
```

Other modules may import `Valid`, write `Valid(...)` or `Validated.Valid(...)`
in patterns, and match exhaustively without `_`, as in the [two-file
example](../blorp/test/test_compile/fixtures/variants/validate_use.brp), while any
attempt to construct `Valid` outside its declaring module is a compile error.
Because callers bind its payloads in `match`, a `private_create` variant's
payloads must be public types. Like `private`, `private_create` is rejected
inside a `private union`, cannot be combined with `private`, and applies to
union variants and to records (see Records), not to whole unions or
`resource union` variants, which must be `private`. A single-variant
`private_create` union with one payload still erases to that payload at
runtime.

### Resources and private declarations

A `resource` is a value that is lent, never copied. Resources may be whole
impure function or callable parameters and arguments; they cannot be local
aliases, results, constants, aggregate children or explicit or inferred
generic arguments.

A `resource union` declares one:

```blorp
resource union Reader:
    private Underlying(Int)

func read_chunk(reader: Reader, limit: Int) -> Int:
    match reader:
        Reader.Underlying(handle): handle + limit
```

It has one or more variants, each private by its mark or, in a `private
resource union`, through its union, with at least one payload each, and no type
parameters; any other shape is one error. Only its module builds or reads one,
by `match`: another module's `match` is rejected ("Reader can be matched only
in module ./reader"), and a resource has no `==`. A resource union with one
variant and one payload is stored as that payload; any other is stored inline by
value. A union that holds a service handle may hold only service handles, in one
variant or across them.

Each payload is plain data or another declared resource whose own payloads are
plain data, such as the `Connection` of `network/tcp`, so one variant can hold
both: `private Underlying(Connection, SessionSettings)`. The wrapper is lent as
its resources are, so a package can give its protocol a typed handle. A resource
payload must be lent where the union is built; the union is passed straight to a
call, never bound or returned. `match` binds each resource as lent, and each
plain payload as an ordinary value, which may be returned or kept. A variant may
hold several resources: a wrapper of single-fiber resources cannot outlive the
call it is passed to, so it is gone before any of their loans ends.
Every refusal that applies to a resource applies to its wrapper, and the rules
for a payload apply to each one. A wrapper of a wrapper, a union that holds
itself, and a payload that only contains a resource (a `List`, an `Option` or a
channel end) are compile errors. A payload may be a function value, but not a
scoped or held callable: `match` binds it as an ordinary value, which could be
kept after the loan ended.

```blorp
resource union Session:
    private Underlying(Connection)

@with_compatible
func session(
    address: IpAddress,
    port: Int,
    timeout: Duration,
    on_error: pure (ConnectError) -> e,
    body: scoped (Session) -> Result[t, e]
) -> Result[t, e]:
    connection(
        address,
        port,
        timeout,
        on_error,
        func(conn: Connection) -> Result[t, e]: body(Session.Underlying(conn))
    )

func ping(peer: Session, timeout: Duration) -> Result[Void, ConnectionError]:
    match peer:
        Underlying(conn): conn.send(PING, timeout)
```

```blorp
resource union Reader:
    private Underlying(Int)

func consume(reader: Reader) -> Void:
    void

func invoke(body: scoped () -> Void) -> Void:
    body()

func during_read(reader: Reader) -> Void:
    read_more = func() -> Void: consume(reader)
    invoke(read_more)
```

`scoped` belongs after a declared function parameter's colon, before its
callable type; on a result, field, lambda parameter or nested type it is a
syntax error. It promises that the callable is used only during the call: it
may be invoked or forwarded to another scoped parameter. A closure capturing
a resource or a scoped callable is itself scoped; immutable local aliases
preserve that fact. Scoped callables cannot be returned, stored in aggregates
or mutable bindings, or passed to ordinary parameters. Pure functions and pure
closures cannot receive or capture resources. These are synchronous loan
restrictions, with no new runtime wrapper or automatic cleanup. The resource's
owner must lend a valid value and close it correctly.

The promise is on the declared parameter, not the general callable type.
Saving `invoke` as an ordinary function value loses that promise, so an indirect
call cannot pass a scoped closure. Trait requirements cannot declare scoped
parameters.

`private` before a declaration keeps it inside its module: it cannot be
imported or reached through an alias, except by a [test
file](#testing-private-declarations). A public function, field or payload
cannot mention a private type, even inside a type argument; bodies may. A
method cannot be private on its own: it is as visible as its implementation
or trait, so `private` goes before `implements` or `trait`. A private helper
is a private free function.

### Scoped resource blocks (`with`)

`with` flattens nested resource-opener callbacks (`postgres_pool`, `Service.start`,
and `held` wrappers such as `pool.transaction`) into sequential bindings with
deterministic LIFO cleanup:

```blorp
with (
    postgres_pool(pool_settings) as pool else AppError.Db,
    listener(addr, port) as server else pure func(e):
        AppError.Listen(port, e)
    ,
    workers(32) as group
):
    _ ?= run_migrations(pool).map_err(AppError.Migration)
    serve_app(pool, server, group)
    Ok(void)
```

- **Syntax and header forms.** `with` is a reserved keyword. A single-line
  header takes comma-separated items (`with opener(...) as name [else mapper]:`);
  multi-line headers or headers with a trailing comma are parenthesized
  (`with (...):`), matching `allow`, `mock`, `pipeline`, and `ensemble`. Each
  item binds an unannotated name or `_` (`as name` or `as _`). Because `with (`
  always opens a parenthesized header, a parenthesized opener expression must
  be wrapped inside the header parentheses (`with ((...).method() as x):`).
- **Openers.** `with` opens only a function marked `@with_compatible`, or
  `Service.start`; the call may be direct, qualified or a UFCS/receiver call
  such as `db.transaction(...)`. The mark is the line above the function:

  ```blorp
  @with_compatible
  func session(
      name: String,
      on_error: pure (SessionError) -> e,
      body: scoped (Session) -> Result[t, e]
  ) -> Result[t, e]:
  ```

  The mark goes on a free function whose last parameter, the body, is a
  `scoped` or `held` callback taking the resource. Either body and function
  both return `t`, or both return `Result[t, e]` and the parameter before the
  body is a `pure (E) -> e` mapping the function's own error. `t` and `e` are
  type parameters that nothing else in the signature uses. `with f(args) as x
  else m:` calls `f(args, m, func(x): <block>)`. Omit `else` when the error
  needs no mapping; a function without a mapper takes none.
- **What the declaration checks.** A marked function is checked where it is
  declared, so a mistake is reported there and not at a caller:
  1. The function is a free function, not a method.
  2. The last parameter is a `scoped` or `held` callable of one parameter, the
     resource. It may be `pure`.
  3. If the body returns `Result[t, e]`, the parameter before it is a
     `pure (E) -> e`, and the function returns `Result[t, e]`. Otherwise the
     function returns `t`.
  4. `t` and `e` are type parameters that nothing else in the signature uses,
     the body's own resource type included, since each `with` block chooses
     them.
  5. Every other type parameter that the body's resource or the mapper's error
     uses appears in a parameter before them, because a call takes no type
     arguments: `lend(value: a, body: scoped (a) -> t)` can be opened and
     `lend(body: scoped (a) -> t)` cannot.

  The first failing condition is reported. A marked function is an ordinary
  function and may be called directly. Its name is taken in every module that
  declares or imports it, so an item binds another name
  (`listener(addr, port) as server`). UFCS `held` openers (such as
  `pool.transaction(...)`) preserve Rule H inside the `with` body; calling
  `.hold()` directly in `with` is rejected in favour of a domain wrapper or
  direct `service.hold(...)`.
- **Error mapping (`else`).** When any item is fallible, every fallible item
  must agree on one error type `err` (either by already sharing `E` or by
  mapping via `else mapper`, where `mapper` is a `pure (E) -> err` function,
  constructor, or lambda). Unannotated `else pure func(e): ...` lambdas infer
  their parameter type from the opener and their return type from their body.
  A fallible `with` block returns a `Result` and cannot be discarded as an
  ordinary statement.
- **Placement, `var`, and control flow.** `with` is valid as a statement,
  binding initializer (`res = with ...:`, `res ?= with ...:`), or block tail,
  and is rejected inside larger expressions (`f(with ...:)`, `if with ...:`)
  and constant initializers. Local `var` declarations are allowed inside the
  `with` body, while reading or assigning an outer `var` inside the body is
  rejected; outer `var` reads in clause 2+ opener expressions are snapshotted by
  value before the first opener runs. `?=` inside a `with` body exits the
  innermost `with` block with full LIFO cleanup. Loops inside `with` work as
  usual, while `break` and `continue` cannot cross a `with` boundary into an
  enclosing loop.
- **Assertions in tests.** Inside a `test` or `test func`, a statement-position
  `with` block (including inside loops or `if`/`match`) permits `assert`, and
  omitting `else` on a fallible opener automatically maps opener failures into
  located test failures.

### Pattern matching

```blorp
union Pair:
    Left(Int, Int)
    Right(Int, Int)
pure func pick(pair: Pair) -> Int:
    match pair:
        Left(item, _) | Right(_, item): item
pure func describe(values: List[String]) -> Int:
    match values:
        []: 0
        ["one"]: 1
        [_, ...rest]: 10 + rest.length()
func main() -> Int:
    pick(Right(1, 2)) + describe(["a", "b", "c"])
```

This exits 14. A scrutinee is a union, a List, a String, an Int or a tuple.
Patterns nest:

- `Number(value)` selects a constructor and binds its fields; `_` discards a
  field or, as a whole pattern, matches anything.
- A bare name in pattern position must be a visible constructor of the matched
  union. It never binds the whole value, so bind the scrutinee first when an
  arm needs it. `Empty` and `Empty()` are the same.
- `A(x) | B(x)` alternatives share one body and bind the same names at the
  same types.
- `[a, b]` matches an exact length; `[first, ...rest]` matches a prefix and
  binds a new List of the rest, and `..._` discards it.
- A String literal matches the complete byte sequence, and an Int literal
  such as `0` or `-1` matches that value, at the top of a match or inside
  `Exited(0)`, `(0, _)` or `[0, ...rest]`. A `-` before the digits is part of
  the literal, as in an expression, so `-9223372036854775808` is a pattern. A
  Float literal is not a pattern, because NaN never equals itself: bind the
  value and compare it in the arm.
- `alias.Variant` names a constructor through a module alias, and
  `Union.Variant` names it through its union; the union must be the matched
  value's.

Arms must be exhaustive and each must be reachable. Literals never cover every
String or Int, so a String or Int that literals test needs a catch-all, and a
repeated literal makes its arm unreachable. The scrutinee runs once and only
the first matching arm runs, and captures are immutable and local to their
arm. An arm is `Pattern: value`, one statement on the same line
(`None: failure = Some(error)`), or an indented block ending in a value; an
arm that must produce a value and ends in a statement reports "match arm has
no final value".

A function's last `match` is its result, and every arm is checked against the
return type. A `match` elsewhere, bound to a name or written as a statement,
is a join: the function continues with the selected arm's value, and an arm's
assignments to an enclosing `var` are visible afterwards. The first arm
decides a bound match's type unless an expected type is known; a statement
match is `Void`. Bind a `match` or `if` before using it inside a larger
expression such as a call argument.

### If, loops and tail recursion

```blorp
func main() -> Int:
    var total = 0
    for item in [1, 2, 3, 4]:
        if item == 2:
            continue
        else if item == 4:
            break
        total = total + item
    var countdown = 3
    while countdown > 0:
        countdown = countdown - 1
    sign = if total > 0:
        1
    else:
        0
    total * 10 + sign + countdown
```

This exits 41. `if` is an expression wherever a whole value goes: a result, an
initializer, a condition or a branch value. Its condition is a `Bool` and runs
once, and only the selected branch runs. With an expected type both branches
are checked against it; otherwise the first branch decides the type. Without
`else`, an `if` is `Void`. An `if` ends at its last block's dedent, so nothing
on the next line continues it.

`while condition:` and `for item in iterable:` are statements. `for` walks a
List, an ascending, end-exclusive Int range `low..high`, or a
[channel's receiver](#the-pipeline-block); the iterable or
both bounds are evaluated once, low first, and an empty or reversed range runs
nothing. Each iteration binds a fresh immutable item (or `_`). `break` and
`continue` act on the nearest loop and stand alone on their line; they cannot
appear in an `if` or `match` used as a value, or in a lambda outside its own
loop. A loop's assignments to an enclosing `var` are visible after it.

Either loop can name its turn number with `index name` before the `:`:

```blorp
pure func position_of(values: List[Int], wanted: Int) -> Int:
    var found = -1

    for value in values index position:
        if value == wanted:
            found = position
            break

    found


pure func halvings(start: Int) -> Int:
    var remaining = start
    var count = 0

    while remaining > 1 index turn:
        remaining = remaining / 2
        count = turn + 1

    count
```

The name is an immutable `Int`, fresh each turn and visible only in the body:
not in the iterable, not in a `while` condition and not after the loop. It
counts the turns begun before this one, from 0, so `continue` still advances
it. For a List that is the item's position; for `for value in 5..8 index turn:`
it is 0, 1, 2. It costs no allocation. `index` is a word only in that place: a
binding named `index` is still an ordinary name, in the header's value too.

#### Tail recursion

`@tail_recursive`, on its own line directly above a function, guarantees that
direct self calls in tail position run as a loop with constant C stack. It
goes above `private` too, and nothing else shares its line. A function takes
one annotation, this or `@with_compatible`:

```blorp
@tail_recursive
pure func count(remaining: Int, total: Int) -> Int:
    match remaining == 0:
        True: total
        False: count(remaining - 1, total + 1)
func main() -> Int:
    count(1000000, 0) % 256
```

This exits 64. Every self call is the whole final expression of the function
or of an arm of its final `match`; a final UFCS self call counts. Arguments,
receivers, initializers and scrutinees are not tail positions, and a self call
in a nested match or an `if` branch is rejected. The function is nongeneric,
contains a self call, takes no callable parameters, and has only unmanaged
values (no String, List or record that holds one) in its signature and in
everything it evaluates, even an unused initializer. All next arguments are evaluated
before any parameter is replaced. Other calls, mutual recursion included, use
the ordinary stack, and the annotation does not prove termination. See the
[accumulator fixture](../blorp/test/test_compile/fixtures/tail_recursion/accumulator.brp).

### Option, Result and propagation

`Option[a]` is `Some(a)` or `None`; `Result[value, error]` is `Ok(value)` or
`Err(error)`. Both are ordinary unions in `_base.brp`. The prelude supplies
their types and constructors, and the methods of the `option` and `result`
modules, such as `map`, `and_then` and `get_or`. These are described in the
[standard library README](../blorp/standard_library/README.md).

```blorp
import:
    string: parse_int
pure func parse(text: String) -> Result[Int, String]:
    match parse_int(text):
        Some(number): Ok(number)
        None: Err("invalid integer: ${text}")
pure func sum(left: String, right: String) -> Result[Int, String]:
    first ?= parse(left)
    second: Int ?= parse(right)
    Ok(first + second)
func main() -> Int:
    match sum("40", "2"):
        Ok(value): value
        Err(_): 0
```

This exits 42. `name ?= expression` evaluates a `Result` or `Option`: in a
`Result`-returning function it binds the `Ok` payload and returns the `Err`
before any later statement runs (the error types must match; the success types
may differ), and in an `Option`-returning function it binds the `Some` payload
and returns `None` (the payload types may differ). An annotation names the
unwrapped payload type, and `_ ?= expression` discards it. `?=` is allowed only
among a function body's own top-level statements: not in an `if` or `match`
block, a loop, a lambda or a [test](#tests), and not with `var` or in
`@tail_recursive` functions; match in place, or move the nested block into its own
function. In a [`test func`](#test-functions-test-func) that returns a
`TestFailure` or `TestStop`, `?=` takes a value out of any `Result` or `Option`
(except a `TestFailure` `test func` refuses `TestStop`).

### Lambdas and callable values

```blorp
pure func apply(value: t, callback: pure (t) -> u) -> u:
    callback(value)
record Operation { run: () -> Int }
pure func stored(value: Int) -> Operation:
    { run = func() -> Int: value }
pure func offset(value: Int, amount: Int) -> Int:
    apply(value, pure func(item: Int) -> Int: item + amount)
func main() -> Int:
    operation = stored(30)
    callback: () -> Int = operation.run
    callback() + offset(10, 2)
```

This exits 42. `pure (Int, String) -> Int` is a pure callable type and
`(Int, String) -> Int` an impure-capable one. Callables are ordinary values:
bindings, fields, List elements, results and type arguments. A callable value
is a function name, a module-qualified function, a payload-taking union
constructor (bare, union-qualified or alias-qualified), a lambda or another
callable binding. A pure callable may be used where an impure-capable one is
expected, not the reverse; a pure function may create an impure callable but
not call one.

`pure func(params) -> Type: body` and `func(params): body` are lambdas, with a
body of one expression on the same line or an indented block. Purity (`pure`) is
never inferred. Parameter types come from annotations or the expected callable
type. Lambdas never infer their return type from their body: `-> Type` may be
omitted only when the expected callable type already fixes the return type (such
as `add: (Int, Int) -> Int = func(a, b): a + b`, `xs.filter(pure func(x): x > 0)`,
or `ys: List[Int] = xs.map(pure func(x): x + 1)`). When a generic callback's
return type is not fixed by context (for example an unannotated `map`, or
`xs.sort_by(pure func(p) -> Int: p.age)` whose key type does not appear in
`List[t]`), write `-> Type` before `:`. A lambda captures immutable
outer values by value and keeps them alive while it lives. It cannot capture a
`var`: copy the value into an immutable binding first. A lambda may mutate its
own locals, and its body starts a new context for purity, loops and `?=`.

Call a callable binding as `callback(value)`. `operation.run()` is a UFCS call,
not a call of the field, so read the field into a local first. A stored local
callable may be a UFCS receiver, as in `saved.use(17)`, but a callable
parameter or a function name may not: `formal.use(17)`, `value.formal()` and
`identity.use(17)` report "callbacks require direct-call syntax". A generic
function named as a value is instantiated at each use; one without enough type
evidence is rejected rather than becoming a runtime generic.

### Concurrent blocks

```blorp
import:
    console/output: print


pure func total(values: List[Int]) -> Int:
    var sum = 0

    for value in values:
        sum = sum + value

    sum


pure func squares(values: List[Int]) -> Int:
    var sum = 0

    for value in values:
        sum = sum + value * value

    sum


pure func summary(values: List[Int]) -> String:
    concurrent:
        sum: Int = values.total()
        squared: Int = values.squares()
    "${sum} ${squared}"


func main() -> Int:
    print([3, 1, 4, 1, 5].summary())
    0
```

This prints `14 52`. Each line of a `concurrent:` block is a task, and the
tasks may run at once on a pool of threads. A task is
a binding (`name = value`, `name: Type = value`, `var name = value`, or a tuple
destructuring), an expression, a loop or another block, which binds
what its own tasks bind. The block has no value, so a last line that is an
expression is a task too, and its value must be Void ("this concurrent task's
value is unused").

`concurrent` heads a block only alone on its line: `concurrent = 5` is a
binding, and `concurrent: x = 1` is read as a binding of `concurrent` with the
type `x`, which reports "unknown type parameter `x`".

The block waits for all its tasks. Their bindings join the enclosing scope
after the block, unlike an `if` block's, so the code after it reads each
result. A task cannot see another task's binding, since the two may run at
once: "orders is bound by this concurrent block, so the other tasks cannot use
it". A block of one task runs it in place.

In an impure function a task may call impure functions, and a task that does
is an impure task. It runs as a fiber, a task with its own stack, which the
block starts and waits for. The block's pure tasks run beside its fibers:

```blorp
import:
    console/output: print


func fetch(name: String) -> Int:
    print("fetch ${name}")
    name.length()


pure func square(value: Int) -> Int:
    value * value


func main() -> Int:
    allow Console:
        concurrent:
            a = fetch("a")
            b = fetch("bb")
            c = square(3)
        print("${a} ${b} ${c}")
    0
```

This prints `fetch a` and `fetch bb`, in either order, then `1 2 9`. Outside
`simulate`, fibers run across a pool of carrier threads sized by `BLORP_THREADS`
(one per online processor when unset, or just the calling thread at
`BLORP_THREADS=1`), stealing ready work from each other so concurrent fibers
run in parallel across cores. TCP waits (`tcp.accept_each`, `tcp.receive`,
`tcp.connect`, `tcp.send`, `tcp.discard_input`) park on a shared readiness
poller (`kqueue` on macOS, `epoll` on Linux) without holding a helper thread.
Other calls that can wait, such as `print`, a file read or `process.capture`,
run as their fiber's job on a blocking helper thread: the fiber waits and the
others run, so one fiber's `capture` can wait on a pipe that another fiber's
opens. `time.sleep` parks its fiber without a helper, and pure pool work called from
a fiber (`parallel` pipelines and pure `concurrent:` blocks) also parks the
fiber and runs on the thread pool when the pool has more than one thread
outside `simulate`, so other fibers and timers continue meanwhile. When
several fibers' waits end together, they resume in an order drawn at random.
A mixed block's pure tasks run on the thread pool beside its fibers (and at
`BLORP_THREADS=1` or under `simulate`, the fibers run to their first wait
before the pure tasks run on the carrier). The console's reads,
`terminal/input.read_input` and `terminal/run.run` take the console one fiber at a time,
in the order they asked, so two fibers never split each other's lines.
`debug.log` writes in place, from pure code too, since pure tasks run off the
fibers. While a block's fibers are live, no impure code runs outside them,
since the code that started them waits for them all.

A task in a pure function is pure, so a block of only pure tasks may stand in
a pure function. Each task is checked as its function's body, and its rules
are worded for the task:

| A task may not | Rejection |
| --- | --- |
| call an impure function in a pure function | `` `fetch` is impure, so this concurrent block cannot be in a pure function `` |
| use another task's binding | `orders is bound by this concurrent block, so the other tasks cannot use it` |
| use a resource | `writer is a resource, so a concurrent task cannot use it` |
| assign an outer binding | `a concurrent task cannot assign total` |
| read an outer `var` | `a concurrent task cannot read var total` |
| use a scoped callable | `on_line is scoped, so a concurrent task cannot use it` |
| leave with `?=` | `` `?=` cannot leave a concurrent task `` |
| leave with `break` or `continue` | `` `break` cannot leave a concurrent task `` |

A loop inside a task keeps its own `break` and `continue`. Check makes each
task a lambda. A block with one task calls it in place; a block with more
pure tasks runs them through the runtime's join, two at a time, a task and a
lambda that runs the rest; and a block with impure tasks starts each as a
fiber, starts its pure tasks on the pool, and waits for them all. No library
function stands behind a block, so a block needs no module, and no declaration
can name the join.

An impure task's lines are lines of its block for permissions. What a task
calls is held to the scope where the block is, so an `allow` around the block
covers its tasks. An `allow` inside an impure task narrows an enclosing `allow`
(and is refused if it escalates or re-allows a `disallow`ed permission), and a
`disallow` inside one narrows the task.

`parallel` runs a pure pipeline over a List on the same pool and returns the
pipeline's List, in the order of the input. The prelude provides `parallel` and
its `ParallelList`, so a program imports nothing. The pipeline receives the
List as a `ParallelList`, whose `map` and `filter` each run on the pool, and
which a List's own `map` and `filter` do not hide: each resolves by its
receiver. Because the prelude provides it, `parallel` cannot be the name of a
program's function, binding or parameter ("`parallel` is provided by the
prelude, so a binding cannot use it").

```blorp
import:
    console/output: print


pure func square(value: Int) -> Int:
    value * value


pure func is_even(value: Int) -> Bool:
    value % 2 == 0


func main() -> Int:
    values = [3, 1, 4, 1, 5, 6, 2]
    evens: List[Int] = values.parallel(pure func(items): items.map(square).filter(is_even))
    print("${evens.length()}")
    0
```

This prints `3`. Because `evens: List[Int]` fixes the pipeline's return type,
both inline and block lambdas may omit `-> ParallelList[Int]`. Without a typed
context, write `-> ParallelList[...]` on the lambda, or it is rejected with
`"cannot infer this lambda's return type"`:

```blorp
evens = values.parallel(pure func(items) -> ParallelList[Int]:
    squares = items.map(square)
    squares.filter(is_even)
)
```

A `ParallelList` offers `map` and `filter` and nothing else, and only
`parallel` makes or opens one, so a program that builds one or matches on one
is told "ParallelList.Underlying is private to module parallel_list". Each other
use gets the general diagnostic for its construct:

| In a pipeline | Rejection |
| --- | --- |
| `items[0]` | `indexed field access requires a tuple` |
| `items.length()` | `no method length for ParallelList[Int] is in scope` |
| `items.append(2)` | `no method append for ParallelList[Int] is in scope` |
| `for item in items` | `for iterable must be a List, an Int range or a ChannelReceiver` |

When no import or keyword suggestion applies, `no method X for T is in scope`
also adds a note listing `T`'s methods currently in scope (for example,
`ParallelList[Int] has methods in scope: map, filter`).

Call a List's methods on the result of `parallel`. Every callback must be
pure whatever calls it: `items.map(read_text)` is rejected with "map needs a
pure function: read_text is impure" and the help "use a for loop for impure
work", and `items.filter(shout)` likewise names `filter`. For impure work over
a List on fibers, use `workers` (`WorkerGroup`, below). A callback may be
anything `map` takes: a named function, a method, a payload-taking union
constructor, a lambda or a stored closure.

`map` and `filter` split their List into pieces as threads fall idle, down to
one element, so a `parallel` inside a callback, or in a block's task, spreads
over the pool too; with one thread the List is one piece. `map` allocates its
result once, sized to the input, and nothing for an empty input. `filter`
tests its elements on the pool, then keeps the ones it returned True for, in
order, in one pass on the calling thread. It allocates nothing for an empty
input, a byte per element while it runs, and its result once, unless it keeps
every element: its result is then the input itself. Their allocation counts
are the same at every thread count. Only a library module may declare the
natives `concurrency.parallel_map` and `concurrency.parallel_filter`
("concurrency.parallel_map is private to the standard library").

The pure pool starts at a program's first pure block of two or more tasks, its
first mixed block with a pure task, or its first non-empty parallel map or
filter (outside `simulate`); the fiber scheduler's worker carrier threads start
lazily at the first outermost fiber block (outside `simulate`). `BLORP_THREADS`
sets how many threads each runs, the calling thread included: one per online
processor when it is unset or empty, none beside the caller for `1`, and at
most 64. Any other value stops any program that uses the pool or fibers before
it runs any of its code, with
`error: BLORP_THREADS must be a positive integer or unset` and status 1. A
pool thread's stack follows `RLIMIT_STACK`, bounded by the platform's minimum
and an 8 MiB ceiling. A parallel map or filter also nests three
runtime frames per halving of its List, about log2 of its length deep, which
`map` and `filter` do not.
A program's output and allocation counts are the same at every thread count: a
task borrows what it captures from the code around the block, which holds it
until every task has finished, so a task that updates a captured value always
copies it.

#### Bounded worker pools (`workers`)

Blorp has three ways to run work concurrently:

- **`concurrent:`** runs a fixed set of named, possibly heterogeneous tasks side by side.
- **`parallel`** runs a pure `map`/`filter` pipeline over a `List` on the thread pool for CPU-bound work.
- **`workers`** (`WorkerGroup`) bounds impure concurrency across inline `run` calls, fire-and-forget `launch` tasks, and `each`/`map` fan-out over a `List` (a plain `for` loop is always sequential).

Import `workers` explicitly (`workers: WorkerGroup, workers, run, launch, each, map`). `WorkerGroup` is a lent handle live only inside a `workers(...)` body: it cannot be stored in a container, returned, captured by a `pure` closure, or matched outside `workers`.

```blorp
import:
    workers: WorkerGroup, each, launch, map, run, workers


func load(item: String) -> String:
    "loaded:${item}"


func main() -> Int:
    allow Console:
        workers(2, func(group: WorkerGroup) -> Void:
            results = group.map(["a", "b", "c"], load)
            group.each(results, print)
            first = group.run(func() -> String: load("inline"))
            group.launch(func() -> Void: print(first))
        )

    0
```

`workers(limit, body)` opens a `WorkerGroup` of at most `limit` concurrent permits (limits below 1 act as 1), lends it to `body`, and waits for `body` and every launched task to finish before returning `body`'s result. A `WorkerGroup` offers four operations:

- `run(group: WorkerGroup, work: () -> t) -> t` acquires one permit, runs `work` inline on the calling fiber (zero fiber hops), and releases the permit on return. Because `work` stays on the calling fiber, it may capture local resources, but cannot capture a `WorkerGroup`, a channel end, or a `scoped` callable (waiting on another permit or channel while holding a permit can deadlock).
- `launch(group: WorkerGroup, work: () -> Void) -> Void` waits for one permit and starts `work` on a fiber of `group` that joins before `workers` returns. If the calling task is cancelled before acquiring a permit, `launch` returns immediately without starting `work`.
- `map(group: WorkerGroup, items: List[a], transform: (a) -> b) -> List[b]` runs `transform` on every item using at most `min(items.length(), limit)` fibers sharing `group`'s permits, allocating its result `List` once and returning results in input order (0 allocations on an empty `List`).
- `each(group: WorkerGroup, items: List[a], work: (a) -> Void) -> Void` runs `work` on every item using at most `min(items.length(), limit)` fibers sharing `group`'s permits, making 0 managed allocations.

Key rules for `WorkerGroup`:

- **Limits below 1 act as 1.** Passing `0` or a negative `limit` allows one concurrent permit at a time.
- **Shared permits without hold-and-wait.** Several `concurrent:` tasks or `first:` branches may capture and share one `WorkerGroup` (its `run`, `launch`, `each`, and `map` share the same `limit` permits). To prevent permit deadlocks, callbacks of `run`, `launch`, `each`, and `map` cannot capture a `WorkerGroup` or a channel end; pull plain values from a channel in an outer loop and pass them to `group.launch(...)`, or use `concurrent:` when multiple fibers must share a channel end directly.
- **Cancellation.** A cancelled `launch` waiting for a permit returns without running `work`. A cancelled `map` or `each` still runs every element of the input (observing `cancelled() == True` once cancelled), so cooperative callbacks can exit early and every result slot is initialized.
- **Permissions and guards.** `workers` itself needs no permission; `run`, `launch`, `each`, and `map` require their callback's permissions (and any permissions of callables stored in an input `List`) at the call site, and returned closures keep their permissions. Launched fibers inherit active `allow` guard frames and `mock` frames, retaining any inner frames pushed inside `workers`.
- **Private internals.** `WorkerGroup.Underlying` is private to `workers`, and the underlying natives `workers.with_workers`, `workers.run`, `workers.launch`, `workers.each`, and `workers.map` (each a scheduler operation in the compiler's table) are private to the standard library.

#### Declared services (`service`)

A `service` declares a fixed pool of stateful worker fibers that own per-worker
lent resources (such as network connections or temporary directories) and answer
typed actions from concurrent callers without sharing mutable state:

```blorp
import:
    service: ActionStep(Reply, ReplyAndRestart), EventStep(Continue, Restart)
    time: Duration, milliseconds

union QuotaRequest:
    Take(Int)

service RateLimiter(capacity: Int, refill_every: Duration):
    workers = 1
    init = func(): capacity

    on action = func(tokens: Int, request: QuotaRequest) -> ActionStep[Int, Bool]:
        match request:
            Take(cost):
                if tokens >= cost:
                    Reply(tokens - cost, True)
                else:
                    Reply(tokens, False)

    on interval(Some(refill_every)) = func(tokens: Int) -> EventStep[Int]:
        Continue((tokens + 1).min(capacity))

func main() -> Int:
    allow Clock(time.sleep):
        RateLimiter.start(10, milliseconds(100), func(limiter: RateLimiter) -> Void:
            allowed = limiter.call(Take(1))
            void
        )

    0
```

A `service Name(params...):` declaration defines a nominal lent
handle type `Name`. Every handler clause (`init`, `on action`, `on interval`,
`on release` and `stop`) is written as a lambda; to use a named function, call it
from the lambda's body. Its clauses appear in lifecycle order:

1. **`workers = expr`** (required): an `Int` count of worker fibers (counts below
   1 clamp to 1).
2. **`resource name = opener(args...) [else Mapper]`** (zero or more): opens a
   per-worker resource by a direct or module-qualified call of a function marked
   [`@with_compatible`](#scoped-resource-blocks-with) whose body is `scoped` (not
   `held`) and impure. The opener has no trait bounds, and its leading
   parameters, resource and error types are concrete.
   Resources open in written order and unwind in LIFO order: clean `stop` unwinds
   with `Ok(void)`, while `Restart` or cancellation unwinds with `Err(...)`.
   If multiple fallible resources or `init` produce different error types,
   `else Mapper` maps each error with a `pure` function or variant constructor
   into one common startup error type.
3. **`init = func() -> State:`** or **`func() -> Result[State, E]:`** (required):
   builds the worker's internal state once resources are open. Worker `State` is
   private to the service and cannot contain lent resources or channels; for an
   infallible `init`, the return type may be omitted and inferred from the body.
   Initial startup runs `resource` opens and `init` once per worker with no retry
   loop; reconnect backoff applies only after a live worker requests `Restart`.
4. **`on action = func(state, action) -> ActionStep[State, Reply]:`** (required):
   handles one caller request and returns `Reply(next_state, reply)` or
   `ReplyAndRestart(reply)`. Both parameter types and the return type must be
   written: `call` takes this `Action` and returns this `Reply`.
5. **`on interval(expr) = func(state) -> EventStep[State]:`** (optional): takes
   `Option[Duration]` (`Some(d)` enables a recurring idle timer following
   `simulate`'s virtual clock; `None` disables it) and returns `Continue(next_state)`
   or `Restart`. It waits like `time.sleep`, so declaring `on interval` requires
   `Clock(time.sleep)` at `Name.start`; `allow Clock:` covers it too.
6. **`on release = func(state) -> EventStep[State]:`** (optional): runs with
   priority over queued callers whenever a `hold` exits (normally or via
   cancellation).
7. **`stop = func(state) -> Void:`** (optional): runs on clean service shutdown
   before resources unwind.

Operations on a service:

- **`Name.start(args..., [on_error,] body)`** is static syntax (not a first-class
  value). An infallible service takes `Name.start(args..., body: scoped (Name) -> t) -> t`;
  a fallible service (any fallible `resource` or `Result`-returning `init`) takes
  `Name.start(args..., on_error: pure (E) -> err, body: scoped (Name) -> Result[t, err]) -> Result[t, err]`.
  `Name.start` waits until at least one worker reaches ready (or all workers fail
  startup), runs `body` with the lent handle, and shuts workers down gracefully on
  return. All permissions required by the service's clauses (plus
  `Clock(time.sleep)` when `on interval` is declared) are checked at
  `Name.start` and against dependency `blorp.toml` ceilings.
- **`handle.call(action) -> Option[Reply]`** sends one `Sendable` action FIFO to
  an idle worker (or the pinned worker inside `hold`). `None` means no answer
  arrived (the worker restarted/stopped, the caller was cancelled, or a held
  handle was invalidated or called from another task) — treat `None` as outcome
  unknown.
- **`handle.hold(body: held (Name) -> t) -> Option[t]`** pins one worker exclusively
  for `body`, triggers `on release` on exit, and supports reentrant calls by the
  holding task. Functions that forward a transaction callback use the `held`
  parameter promise (`work: held (PostgresPool) -> ...`), which enforces Rule H: inside
  a held body, waiting on a channel, calling another service, or acquiring a
  `WorkerGroup` permit is refused at compile time.
- **Visibility and encapsulation.** `.call` and `.hold` are public only when both
  `Action` and `Reply` are public; otherwise they are private to the declaring
  module. Packages can also declare a `private service` wrapped in a public
  `resource union` (e.g. `resource union PostgresPool: private Handle(LivePool)`)
  to hide the protocol and expose ordinary wrapper functions.
- **No wait cycles (Rules W & H).** Service parameters accept plain values and
  outer service handles (never single-fiber resources, channels, `WorkerGroup`s,
  or held handles). Service workers cannot capture channels or `WorkerGroup`s
  (Rule W), and `Action`/`Reply` must be `Sendable`.

**When not to use a service:** Do not use a `service` to wrap ordinary data
structures or single-task state — pass records and return updated values instead.
Reserve `service` for runtime infrastructure shared across concurrent tasks:
connection pools, rate limiters, caches with background upkeep, and hardware or
socket workers.

#### Waiting for the first result

`first:` races impure expressions that return the same type. It returns
`First[t]`, from the `first` module: `Finished(value)` when a branch finishes
first, or `Timeout` when its deadline arrives or its enclosing task is
cancelled. Every module that writes `first:` must itself import `first`.

```blorp
import:
    console/output: print
    first: First(Finished, Timeout)
    time: Duration, milliseconds, sleep


func later(delay: Duration, answer: String) -> String:
    sleep(delay)
    answer


func main() -> Int:
    allow Clock, Console:
        answer = first:
            timeout(milliseconds(50))
            later(milliseconds(10), "ready")
            later(milliseconds(100), "late")

        match answer:
            Finished(value): print(value)
            Timeout: print("the deadline came first")

    0
```

The optional `timeout(duration)` is a clause of this block. Its `Duration`
is evaluated once before the branches capture their values, even when the
clause is written after a branch. It waits like `time.sleep`, so it needs
`Clock(time.sleep)`, which `allow Clock:` covers; a block without a deadline
needs only its branches' permissions. An `Int` is refused with
"the deadline is a Duration, not Int" and help to import `seconds` or
`milliseconds` from `time` and write e.g. `timeout(seconds(30))`. There must be at least one branch and at most one
deadline. A callable named `timeout` in scope is refused beside the clause;
rename it so the line's meaning is clear.

A branch is one impure expression. Move several steps into a function and
call it. Pure work belongs in `concurrent:`, since it cannot cooperate with
cancellation. A branch that is one channel `send` or `receive`, alone or as a
variant's only payload, is a commit rather than work; "The pipeline block"
describes it. Branches cannot capture scoped callables or mutable bindings, and
inherit the enclosing permission scope. A `first:` stands only as a binding's
value or a body's last expression; bind its result and match it to handle
`Timeout`.

A `first:` branch may capture a lent `Terminal` or `Listener` for at most one direct
call to `terminal/input.read_input`, `terminal/keys.read_events`,
`network/tcp.serve`, `network/http_server.serve_http` or `serve_http_streamed`, outside
any loop, with pure surrounding evaluation:

```blorp
func next_key(terminal: Terminal) -> First[TerminalInput]:
    first:
        timeout(seconds(5))
        terminal.read_input(seconds(10))
```

Both functions share console admission and restore pending bytes, `Resized`, and
`Resumed` events if their branch loses, so racing a terminal read against
`timeout(...)` or another branch does not lose input or corrupt a caller's
`KeyDecoder`. All other resource uses in `first:`, and all resource captures in
`concurrent:` and `WorkerGroup` tasks (`launch`, `each`, `map`), remain refused.

`serve`, `serve_http` and `serve_http_streamed` are how a program serves on a listener it was lent,
such as the free port `listener_on_any_port` opens. Read
`server.local_port()` before `first:`, then race `server.serve(...)` or
`server.serve_http(...)` against a deadline or a client, and the serve ends
when another branch wins. Two branches may serve one listener. `serve`,
`serve_http`, `serve_http_streamed` and their `_at` forms run each connection's handler on
another fiber and join every connection before returning, so the handler may
capture declared `service` handles and `WorkerGroup` handles, while captures of
a single-fiber resource, channel end, held service handle, or scoped/held
callable are refused, naming what it captured. A stored closure or a scoped
parameter passed as the handler is refused as scoped, since the checker does
not know what a stored closure captured.

The block cancels losing branches and waits for all of them to finish before
returning. Cancellation is cooperative: `sleep` wakes, and a longer-running
loop can import `first: cancelled` and check `cancelled()` after waiting so
it exits cleanly. Put lasting side effects after the race in the `Finished`
arm rather than inside a branch that may lose:

```blorp
func poll(step: Duration) -> Int:
    var ticks = 0

    while ticks < 3:
        sleep(step)

        if cancelled():
            break

        ticks = ticks + 1

    ticks
```

`cancelled()` is impure, needs no permission, and returns `False` off a fiber.
Cancellation also reaches tasks in nested blocks; a nested `first:` without
a winner returns `Timeout`. A winner already chosen keeps its result.

`first:` with `timeout(...)` is how deadlines are written across Blorp (replacing
per-command timeouts such as the removed `Command.timeout`). When a branch is
cancelled, each blocking native has a defined outcome (and process launches
start no child in a task that is already cancelled):

| Native | When cancelled |
| --- | --- |
| `process.capture` | Kills the child's process group, drains already-buffered output (dropping up to three trailing bytes of a cut-off UTF-8 character), and returns `Ok({ exit = Cancelled, ... })`. In an already-cancelled task, starts no child and returns `Ok({ exit = Cancelled, stdout = "", stderr = "" })`. |
| `process.output` | Same kill and cancellation rules as `capture`, returning `Err(Unsuccessful(captured))` with `captured.exit == Cancelled`. |
| `terminal/run.run` | Kills only the child's own PID (leaving grandchildren and the shared process group untouched) and returns `Ok(RunExit.Cancelled)`. In an already-cancelled task, starts no child and returns `Ok(RunExit.Cancelled)`. |
| `console/read_line.read_line`, `console/read_exact.read_exact` | Return `Ok(None)` (end of input) when cancelled while waiting or while another task holds console admission, keeping any partial input for the next reader. Input already buffered when admission is free is still delivered. |
| `terminal/input.read_input` | Returns `NothingYet` without consuming pending bytes or wake events; if cancelled after bytes or a `Resumed`/`Resized` event arrived, restores them so nothing is lost. In an already-cancelled task, flushes nothing and returns `NothingYet` immediately. |
| Non-regular file reads in `files/read` (`read_text`, `read_bytes`, `fold_lines`, `read_chunk` on pipes, FIFOs, terminals, character devices, sockets) | End at the cut without adding a cancellation error, dropping any cut-off trailing UTF-8 character at the cut: `read_text` returns `Ok` of the whole characters read so far, `read_bytes` returns `Ok` of the bytes read so far, `fold_lines` folds the completed lines plus any unfinished line and stops, and `read_chunk` returns `Ok(None)`. |
| `time.sleep`, `time.sleep_until` | Wake immediately and return `Void`. |
| `network/dns.lookup` | Fails with `LookupError.Cancelled`. The system's lookup goes on in its own thread, which gives its place back when it ends. |
| `network/http_client.send` | Its lookup, connect, certificate check and receive end with `HttpError.Cancelled`: at once when nothing is arriving, and by the timeout at the latest while bytes keep coming, since bytes already buffered are read first. Its request's send is not cancellable and runs to its timeout. |
| `network/tcp.connection`, `network/tcp.receive` | `connection` fails with `ConnectError.Cancelled` (passed to `on_error`) if connecting must wait; `receive` returns `Ok(Received.Cancelled)` when nothing is buffered (`Chunk` and `EndOfInput` already buffered are delivered first). |
| Other blocking natives (`print`, `print_error`, `console/output` writes and `flush`, regular-file reads, file writes and appends, directory operations, `network/tcp.send`, `network/tcp.discard_input`, terminal scope entry/leave, `audio` waits) | Not cancellable: each runs to completion (or its own timeout, for `send` and `discard_input`). |

A branch that computes directly on its fiber without waiting, or waits in a
non-cancellable native, can delay the whole block past its deadline (pure pool
work — `parallel` and pure `concurrent:` blocks — lets the deadline fire and
other branches run, while still running to completion before `first:` returns).
Children launched by a program with
fiber blocks (`process.capture`, `process.output`, `terminal/run.run`) have their
soft `RLIMIT_NOFILE` restored to the program's starting soft limit.

`first: Int = 5` remains an ordinary binding; `if first:`, `while first:`,
`for item in first:` and `match second < first:` read the ordinary name in
their headers. A `select:` block is refused with help to use `first:`, while
`select` remains an ordinary name (`select = 5`, `select: Int = 5`,
`if select:`). `detach` is refused because every task belongs to a block that
waits for it.

#### Running concurrent work reproducibly

`simulate(seed, body)`, from the `first` module, runs `body` as the first
fiber of a scheduler of its own, and returns its value once it and every task
under it have finished. It is for testing concurrent code:

- **The clock is virtual.** `elapsed()` starts at zero, and when no fiber can
  run, the clock jumps to the next sleeper's deadline, so a sleep takes no real
  time.
- **Its choices come from the seed.** When several fibers' waits end together,
  their order is drawn from `seed`, so the same seed gives the same order, and
  other seeds explore others.
- **Pure work runs serially.** A block's pure tasks, and a `parallel` map or
  filter, run on the calling thread in order, so their `debug.log` lines come
  in the order the code gives.
- **It nests.** A `simulate` in a body, or called from a fiber, runs a
  scheduler of its own, whose clock starts at zero. Its caller's scheduler
  runs none of its tasks until it returns. A simulated caller's clock does not
  move meanwhile; the real clock keeps time. A body that uses the console
  while a terminal read outside the `simulate` waits to finish could wait for
  good, so the program stops with a report that says so: use the console
  before or after `simulate`.

```blorp
import:
    console/output: print
    first: simulate
    time: Duration, elapsed, seconds, sleep, to_seconds


func main() -> Int:
    allow Clock, Console:
        waited = simulate(7, func() -> Duration:
            sleep(seconds(5))
            elapsed()
        )
        print("${waited.to_seconds()}")
    0
```

This prints `5` at once. `simulate` needs no permission of its own, but it
runs its body where it is called, so the call needs the body's: with no
`Clock` grant it is refused with "`simulate` requires permission
`Clock(time.sleep, time.elapsed)`, which is not allowed here". It is impure,
so neither a pure function nor a constant can call it. The natives a body
calls, such as the console's reads, still run as jobs on real helper threads,
and console users are admitted one at a time, in the order they asked.

#### Limits

The pool's threads, and the fibers that impure tasks run on, have these
practical limits at the default stack limit, `RLIMIT_STACK` (`ulimit -s`)
of 8 MiB, which sets each stack's size:

- **Carrier threads.** Outside `simulate`, fibers run across `BLORP_THREADS`
  carrier threads (one per online processor when unset, up to 64), stealing
  ready fibers from each other so concurrent fibers run in parallel across
  cores. Each fiber still runs cooperatively between waits, `BLORP_THREADS=1`
  and `simulate` run fibers on one thread, and data-parallel pure work still
  belongs in a `parallel` pipeline or pure `concurrent:` block.
- **Stack reservation.** A pool thread's or fiber's stack follows the process
  stack limit, bounded by the platform's minimum and an 8 MiB ceiling and
  rounded to whole pages. It sits behind a 64 KiB guard; only touched pages are
  committed: a parked fiber holds about 16 KB on macOS arm64, and about 8 KB on
  Linux arm64, half of it page tables. A frame larger
  than the guard stops at it only when the C build probes the stack, as the
  build commands above do.
- **Linux's map count.** Each live fiber holds two memory mappings, so Linux's
  default `vm.max_map_count` of 65,530 allows about 32,700 live fibers; past it,
  starting one stops the program with a message that names the limit.
- **The stack cache.** Each active carrier keeps a local cache of up to 16
  ended fiber stacks and flushes it back into the shared 1,024-stack global cache
  (unmapping overflow) whenever the carrier idles or an outermost block ends,
  so idle address space stays bounded at 1,024 stacks (at most 8 GiB). The
  cost is memory: after a burst, an idle program can stay resident at about
  1,024 times what each task touched until it exits. On macOS that was about
  1 GiB after 2,000 tasks that each touched 1 MiB (66 MiB at the old bound of
  64), and 18 MiB against 3 MiB when tasks touched little.
- **The helper pool and readiness poller.** TCP waits park on a shared
  `kqueue`/`epoll` readiness poller without holding a helper thread. Other
  blocking natives (files, the console, processes, DNS, TLS certificate checks)
  run on helper threads, at most 16 bounded jobs at once. Each helper
  holds two descriptors, and helpers retire after ten idle seconds. Since a burst still starts a helper for
  each waiting job, a program with fiber blocks raises its soft limit on open
  files to its hard limit when it starts (on macOS, to `kern.maxfilesperproc` at
  most), and more fibers can wait on a `capture` at once than macOS's default
  soft limit of 256 would hold. Each child process it launches
  (`process.capture`, `process.output`, `terminal/run.run`) has its soft
  `RLIMIT_NOFILE` restored to the program's starting soft limit. A helper that
  still cannot start stops the program with "error: cannot
  start a blocking helper: pipe failed: Too many open files".

### Generics and declaration bounds

```blorp
pure func second(first: a, second_value: b) -> b:
    second_value
pure func larger[value: Orderable](left: value, right: value) -> value:
    if left < right:
        right
    else:
        left
func main() -> Int:
    second("x", 3) + larger(4, 9)
```

This exits 12. Type parameters are `lower_snake_case`, keeping them
unambiguously distinct from `CapitalizedCamelCase` concrete types and traits.
Free functions declare only bounded type parameters in `[...]` (each must appear
in the signature); unbounded type parameters are introduced implicitly at their
first appearance in the signature. A generic body is checked once with its parameters
rigid: a `t` cannot be returned as an Int literal or passed to an Int-only
function. Calls never write type arguments. They are inferred from the
arguments, then from a known expected result, and every parameter must be
determined ("cannot infer the type parameter from the argument"). Each set of
type arguments compiles to its own C function. A generic recursion that would
need unboundedly many instances, by nesting a parameter inside a type
application on each call, is rejected. The same holds for each record and union,
which compiles to one layout per set of type arguments: it may refer to
itself, directly or through other types, with its parameters unchanged,
permuted or replaced by concrete types, as in `Link(t, Chain[t])`, but
`Nest(Nested[List[t]])` reports "recursive type grows its type arguments
without bound".

`[t: Orderable + Hashable]` bounds a parameter with traits joined by `+`. A
record or union may bound its parameters too, and the bound is
part of the type: every use of the type meets it under the bounds in scope.
Nothing is implied, so each signature restates it:

```blorp
record Keyed[k: Hashable] { key: k }
pure func key_hash[k: Hashable](keyed: Keyed[k]) -> Int:
    keyed.key.hash()
func main() -> Int:
    key_hash({ key = 5 })
```

Without the bound on `key_hash`, checking reports "Keyed[k] requires k:
Hashable" at the `k` in `Keyed[k]`, with the help "add Hashable to k's
bounds". A concrete argument without an implementation is rejected the same
way, with help to implement the trait or use a type that implements it.

### Traits

A trait declares methods whose first parameter is `Self`, each `pure` or
not. A signature without a body is required; one with a body is a default.

```blorp
trait Describe:
    pure func code(value: Self) -> Int
    pure func doubled(value: Self) -> Int:
        value.code() * 2
record Point { x: Int, y: Int }
implements Describe for Point:
    pure func code(value: Self) -> Int:
        value.x + value.y
pure func total[t: Describe](value: t) -> Int:
    value.doubled()
func main() -> Int:
    point: Point = { x = 1, y = 2 }
    total(point)
```

This exits 6. An implementation defines every required method with the same
parameter, result and purity contract and may override defaults; one that
uses only defaults ends after its receiver, with no colon. A module may
implement a trait only if it declares the trait or the receiver's head type
(a foreign trait cannot be implemented for a foreign container such as
`List[LocalType]`). Traits
have no type parameters, generic methods or callable parameters at the top
level.

- A call through a method has the purity its trait declares, for every
  receiver and bound, and so does a method used as a function value: a pure
  function calls only pure methods.
- A resource type may implement a trait only if every method it would be
  `Self` of, the trait's and its supertraits', is impure and holds the
  resource nowhere but whole parameters.
- A default a resource type inherits is checked with `Self` as that
  resource: it may not return or store it, let a closure capturing it escape
  or be pure, or pass it to a generic function.
- Operators and interpolation call methods of the prelude's traits, which
  must be pure.

A method name names a family across receivers: importing `int64: equals` makes
`equals` available for every type with an implementation, not only Int. Two
traits that declare the same method name are different families and need an
alias to be used together. A user module cannot also declare a free function
named after a method of a prelude trait, such as `add`, `negate`, `equals` or
`shift_left`: rename the function, or implement the trait for its type. Nor
can its own trait declare a method named after a prelude function, such as
Float's `log`; the error names the trait and points at what the prelude
declares. A method can be a function value when the expected callable type
determines `Self`: with `int64: hash` imported,
`callback: pure (Int) -> Int = hash` is Int's `hash`, and with `int64: to_string`
imported, `ratios.map(to_string)` converts a List of Float.

A generic implementation declares its bounded type parameters in a bounds
list after `for`, directly before the receiver; unbounded type parameters
appear implicitly in the receiver. The list declares the parameters, and the
receiver only uses them. A receiver names a concrete head type and may use
type parameters, concrete types, nested applications, tuples, or repeated type
parameters:

```blorp
implements Describe for [t: Describe]Box[t]:
    pure func code(value: Self) -> Int:
        value.item.code()

implements Describe for [v: Describe]Dict[String, v]:
    pure func code(value: Self) -> Int:
        value.length()

implements SameCheck for [t: Equatable]Pair[t, t]:
    pure func same(value: Self) -> Bool:
        value.left == value.right
```

Disjoint implementations for the same trait and head type, such as
`Dict[String, v]` and `Dict[Int, v]`, may coexist. Two implementations that
could match the same concrete type are rejected as overlapping; bounds never
disambiguate overlapping receivers. Receiver type arguments must satisfy the
receiver type's own bounds, and any authored `Equatable` implementation for a
head type suppresses automatic `Equatable` for that head. Checking proves that
trait calls instantiate finitely many functions; when it cannot, it reports
`cannot prove finite generic trait instantiation`.

#### Supertraits

```blorp
trait Ordered: Equatable:
    pure func before(left: Self, right: Self) -> Bool
trait Ring: Addable + Multipliable
record Version { major: Int, minor: Int }
implements Ordered for Version:
    pure func before(left: Self, right: Self) -> Bool:
        left.major < right.major
implements Ring for Int
pure func same[t: Ordered](left: t, right: t) -> Bool:
    left == right
```

Supertraits follow the trait's colon, joined by `+`, and its methods follow a
second colon. A trait with supertraits and no methods is a bundle, whose
implementations have no body. A bound provides every trait above it, so
`[t: Ordered]` allows `==`; the reverse does not hold. Implementing a trait
requires an implementation, written or automatic, of each direct supertrait
matching the receiver whose required bounds the implementation's bounds entail. A supertrait cycle and a public trait with a private
supertrait are rejected.

#### Operators

Each operator calls one member of a trait that the prelude selects; a user
trait or function with the same spelling cannot redirect it.

| Syntax | Trait member |
| --- | --- |
| `a == b`, `a != b` | `Equatable.equals`, `Equatable.not_equals` |
| `a < b`, `a > b` | `Orderable.less_than`, `Orderable.greater_than` |
| `a <= b`, `a >= b` | `Orderable.less_than_or_equal`, `Orderable.greater_than_or_equal` |
| `a + b`, `a - b` | `Addable.add`, `Subtractable.subtract` |
| `a * b`, `a / b`, `a % b` | `Multipliable.multiply`, `Divisible.divide`, `Modulable.remainder` |
| `a ^ b` | `Exponentiable.power` |
| `-a` | `Negatable.negate` |
| `"${a}"` | `Stringable.to_string`, except for a String |

Both operands have the same type `Self` and are evaluated once, left then
right; an arithmetic result is `Self`. No operator is rewritten into another:
`!=` calls `not_equals`, `>=` is never a negated `<`, and `a - b` is never
`a + -b`. Int, Int32, Float and Float32 implement all of these traits, and UInt8 and UInt32 all but
`Negatable`. `power` is reserved like `add`, so a free function cannot be named
`power`. String implements `Equatable`, `Orderable` and `Addable`, and List implements
`Equatable` and `Orderable`. A type without an
implementation reports, for example, "receiver does not implement Orderable".
`Stringable` means only that a value can be converted to a String, with no
rule about human or program text. Int, UInt8, Int32, UInt32, Float, Float32, String and Bool implement it,
and nothing derives it, so a record is interpolated once its author writes
the implementation.
`Orderable` requires `less_than` and defaults the other three; it is never
derived and does not provide `==`. A Bool result does not decide an operand's
type, so `[] == []` needs a typed binding.

#### Automatic equality

A record, union or tuple supports `==` when every field, payload or element
does, with no declaration. A record or union with a tuple member qualifies the
same way. Fields compare in declaration order and stop at the first
difference; union tags must agree before payloads compare. A written
`Equatable` implementation replaces the automatic one for that type. A generic
type's condition comes from its actual fields, so a phantom parameter needs no
bound. An unused type with a field that is not Equatable is legal; using `==`
on it is rejected at that field. Callables get no automatic equality.

A type whose distinct representations mean the same value (an unsorted List
standing for a set, an unnormalized spelling) must write its own `Equatable`
implementation, which replaces the automatic one. A resource is never copied
and gets none.

`Hashable: Equatable` requires `hash(value: Self) -> Int`, and equal values must
hash equally, so implementing it needs an `Equatable` implementation, written or
automatic. It is never derived; Int, UInt8, Int32, UInt32, String, Bool and List of Hashable implement it.

#### Sendable

`Sendable`, imported from the `channel` module, is the trait of a type that
holds no function, at any depth. Check derives it as it derives automatic
equality: Int, UInt8, Int32, UInt32, Float, Float32, String and Void are Sendable; a
List or tuple is when its elements are; and a record or union is when every
field and payload is, private variants included, so `Option`, `Result` and
`Dict` are when their elements are. A function is never Sendable, and neither
is a resource. A phantom parameter needs no bound, and a declaration's own
bounds are no part of the condition.

```blorp
import:
    channel: Sendable

record Job {
    run: () -> Int
}

func hold[t: Sendable](value: t) -> t:
    value

func main() -> Void:
    job: Job = { run = pure func() -> Int: 1 }
    hold(job)
```

A type that holds a function is refused where Sendable is required, with the
path to the function; each step is `Owner.member`, a variant's payload is
`Owner.Variant's payload` (`payload 2` when it has several), and a List or
tuple element adds no step:

```text
error: Job is not Sendable: Job.run is a function
help: a Sendable type holds no function; send the data the function needs, and call it where the value is received
```

An unbounded parameter is refused with `hold requires t: Sendable` and the help
`add Sendable to t's bounds, importing it: channel: Sendable`. Sendable is never
implemented: `implements Sendable for Job` is refused. The channel module
declares it as `trait Sendable = builtin`, a form no other module may use. A
module that does not import `channel` may declare its own `Sendable`.

#### Channel ends

The `channel` module's `ChannelSender[t]` writes to a channel and its
`ChannelReceiver[t]` reads from one, for a Sendable `t`. `out.send(value)` waits
for room and gives `True`, or `False` once every reader has finished, the
channel has ended or the task is cancelled. `values.receive()` waits for a value
and gives `Some(value)`, or `None` once the channel has ended and every value has
been read, or the task is cancelled. Both are impure.

```blorp
import:
    channel: ChannelReceiver, ChannelSender

func offer_all(values: List[Int], out: ChannelSender[Int]) -> Void:
    for value in values:
        if out.send(value).not():
            break
    void

func sum_all(values: ChannelReceiver[Int]) -> Int:
    var total = 0
    while True:
        match values.receive():
            Some(value):
                total = total + value
            None:
                break
    total
```

An end is lent as a resource is: it may be a whole parameter or argument of an
impure function, and never a result, a field, a `var`, a constant or a type
argument (`the channel end ChannelSender[Int] cannot be stored`). A closure that
captures one is scoped. A `concurrent:` task and a `first:` branch may capture
one, since each joins before the call that lent it returns; `simulate` and
`serve`, which may keep their body, may not. A `pipeline` block opens channels
and hands out their ends.

#### The pipeline block

A `pipeline` block declares channels in its header, as `name: Channel[t](capacity)`,
and runs each of its lines at once, as a `concurrent:` block runs its tasks. In a
line, `name` is the channel's `ChannelReceiver[t]` and `name.sender` its
`ChannelSender[t]`. The block waits for every line, and its channels end with it.
This is [`channels/pipelines`](../blorp/test/test_compile/fixtures/channels/pipelines.brp)'s
shape; it prints `10`:

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender, send, receive

func main() -> Void:
    pipeline numbers: Channel[Int](2):
        offer_all([1, 2, 3, 4], numbers.sender)   -- the writer line
        total = sum_all(numbers)                  -- a reader line
    allow Console:
        print(total.to_string())
```

`offer_all` and `sum_all` are the functions of "Channel ends" above. A header
with several channels may be wrapped in parentheses, one channel to a line, as
`pipeline (lines: Channel[String](64), counts: Channel[Int](16)):`. Each capacity is
an `Int` evaluated before any line starts; 0 hands each value over directly, and a
negative capacity is 0. `pipeline` is a keyword only at the start of such a block:
elsewhere it is an ordinary name.

The lines are wired by what they use, and the rules make a pipeline block unable to
deadlock:

- Each channel has one writer line, the line that uses `name.sender`, and at least
  one reader line, a line that reads `name`. A line, with every task, lambda and
  nested block in it, reaches the sender of at most one channel.
- A line reads only channels written above it, so the writer of every channel a
  line waits on has started and can finish.
- A writer line binds nothing: when its readers stop early, it is cancelled. Bind
  results in the lines that write nothing; their bindings join the scope after the
  block, as a `concurrent:` task's do. A line's value must be bound, and the block
  itself has no value.
- The ends cannot leave their block: a channel's name is unknown after the block,
  and `.sender` names only an end of an enclosing block's channel.
- A pure function cannot hold a pipeline block, since its lines send.
- A line may start tasks with `concurrent:` sharing its ends, or open a `WorkerGroup`
  with `workers` and forward plain values pulled from a channel to `launch`:
  see "Bounded worker pools (`workers`)".

When a writer line finishes, its channel ends: each reader receives the values
still buffered, then `None`. When the last reader line of a channel finishes, the
values still buffered are dropped and the writer line, with every task under it,
is cancelled, so its `send`s give `False` and a sleep or a read of standard input
ends at once. A reader that has seen enough simply returns. To read more than one
value in a function that needs only some of them, read in a function that returns
what the work needs, and let the block cancel the rest.

| Message | Cause |
| --- | --- |
| `a pipeline block's header declares each channel with ':', not '='` | `paths = Channel[...]` in a header |
| `a channel in a pipeline block's header names the type it carries` | a channel without `: Channel[t](capacity)` |
| `each channel in a pipeline block's header gives its own type and capacity` | `paths, lines: Channel[...]` |
| `expected ':' after the channels`, `expected ')' after the channels` | a header that does not end where it should |
| `an unparenthesized header does not allow a trailing comma` | `pipeline a: ..., :` |
| `expected ')' after the channel's capacity` | more than one expression in a capacity |
| `a channel is written in lower_snake_case` | `pipeline Paths: ...` |
| `a pipeline block has no value` | a block used as a value |
| `a channel's type is Channel[t], and T is not a Channel` | a header type other than `Channel[t]` |
| `Channel requires one type argument` | `Channel` or `Channel[a, b]` |
| `Channel[t] declares a channel in a block's header, so nothing else can have its type` | `Channel[t]` anywhere but a header |
| `x is a channel of this block, and a capacity is evaluated before the block starts` | a capacity that reads the block's channel |
| `x.sender is used by two lines of this block` | two writer lines |
| `x has no writer: no line of this block uses x.sender` | a channel nothing sends on |
| `x is never read: no line of this block reads it` | a channel nothing reads |
| `this task can reach two senders, a.sender and b.sender` | a line that sends on two channels; send one channel of a union |
| `.sender names the writing end of a block's channel, and x is ...` | `.sender` on a parameter or another value |
| `x is a channel of the pipeline block above, so it ends with the block` | a channel's name after its block |
| `a pipeline block's lines send, so a pure function cannot hold one` | a block in a pure function |
| `this line reads x, whose writer line is below it` | a reader above its writer, or lines that read each other's channels |
| `this line writes x, so it cannot read it` | a writer that reads its own channel |
| `this line writes x, so it binds no value: a cancel would lose it` | a binding in a writer line |
| `this pipeline block's line gives a value that is unused` | a reader line whose value is not bound |
| `x is bound by this pipeline block, so the other lines cannot use it` | a line that uses another line's binding |

`for value in receiver:` receives until `receive` would give `None`, that is,
until the channel has ended and its buffer is drained or the reading task is
cancelled, and binds each value as `value`. `break` stops it early. It is the
`while` over `receive()` and a `match` that `sum_all` could be written with, and
makes the same allocations:

```blorp
func sum_all(values: ChannelReceiver[Int]) -> Int:
    var total = 0
    for value in values:
        total = total + value
    total
```

The loop receives, so a pure function cannot hold one:
`for over a ChannelReceiver receives, so a pure function cannot use it`
(`remove pure from the function`).

A `first:` branch that is one `send` or `receive`, in either call syntax or
through a module alias, alone or as a variant's only payload, is a commit: it
sends or receives only if it wins, so a race that loses takes nothing and
delivers nothing. A receive commit gives `Option[t]` and a send commit `Bool`,
and the other branches must agree.
The race tries its commits before it starts any work branch or arms its
deadline, so a ready value always beats a zero deadline. A loop that must not
wait polls that way:

```blorp
next = first:
    timeout(milliseconds(0))
    values.receive()            -- Finished(Some(v)); Finished(None) once ended; Timeout if nothing is ready

event: First[Event] = first:
    timeout(milliseconds(16))
    Tick(ticks.receive())       -- a commit, wrapped
    Sent(out.send(frame))       -- a commit
    Tick(slow_tick())           -- work
```

A commit's end and a send's value are evaluated before the race, in branch
order after the deadline, even when another branch is ready at once. An ended
channel's `receive` is always ready, with `None`, so stop racing a channel
once it has ended. A work branch that sends or receives through a function it calls stays legal,
but if it loses, what it took is lost and what it sent stays sent. Written
directly in a work branch, a `send` or `receive` inside a larger expression,
or a `for` over a receiver, is refused:

| Message | Fix |
| --- | --- |
| `this receive is part of a larger first: branch, so its value is lost if the branch loses` | make the receive the whole branch, as in `Loaded(values.receive())`, or receive before the race |
| `this send is part of a larger first: branch, so the branch can lose after the value is delivered` | make the send the whole branch, as in `Sent(out.send(value))`, or send after the race |
| `this loop receives inside a first: branch, so a value it took is lost if the branch loses` | race one receive at a time: put the `first:` inside the loop, with `values.receive()` as a branch |

#### The ensemble block

An `ensemble` block's lines talk to each other through the header's channels.
It has a pipeline block's header and lines, but its lines may
wait on each other: any line may read any channel of the block, its own
included. A cycle of lines can deadlock, so the block is an expression of type
`Result[t, Deadlock]` (`channel: Deadlock`): `Ok` once every line has
finished, or `Err` if the runtime found a deadlock in it. Every line is a task
and may bind a name. A line's binding is read by `yield` and by nothing else:
not by the other lines, which run at once, and not after the block.

The block's value comes from a last line, `yield EXPRESSION`. It is not a
task: it runs in the code that holds the block, after every line has finished
and the block has closed, sees every line's binding, and gives `Ok` of its
value, so `t` is the type of that expression. With no `yield` the block gives
`Ok(void)` and `t` is `Void`. There is at most one `yield`, it is the block's
last line, and it cannot name the block's channels or their ends, which are
closed by then. On a deadlock the block gives `Err` and its `yield` does not
run.

```blorp
outcome = ensemble work: Channel[Int](16), retries: Channel[Int](16):
    handed = feed(work.sender, retries)
    done = attempt(work, retries.sender)
    yield "${done} done from ${handed} handed out"
```

A line's binding may not be a lent value: a channel end, a tuple holding one,
or a resource. An `Ok` reached while an outer cancel was under way carries
the values the lines computed while cancelled, as a last line's value did.
A pipeline block's lines run at once too: the order of its lines is the order of
its stages, which `concurrent:` does not have.

This program's `two_sends` is the ring of
[`channels/channels`](../blorp/test/test_compile/fixtures/channels/channels.brp):
two relays over capacity-1 channels, each of which sends twice before it reads.

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender, Deadlock, send

func relay_twice(source: ChannelReceiver[Int], target: ChannelSender[Int]) -> Void:
    first_sent = target.send(1)
    second_sent = target.send(2)
    for value in source:
        sent = target.send(value)
    void

func two_sends() -> Result[Void, Deadlock]:
    ensemble left: Channel[Int](1), right: Channel[Int](1):
        relay_twice(right, left.sender)
        relay_twice(left, right.sender)

func main() -> Void:
    allow Console:
        match two_sends():
            Ok(_): print("ok")
            Err(deadlock): print(deadlock.to_string())
```

A block's lines end in one of two ways:

- **Every stuck task waits to receive.** No value can arrive, so the channels
  they wait on end, their receives give `None`, and the lines carry on. This is
  the natural end of work that feeds itself, such as a crawler whose workers
  report links to a dispatcher that hands out more: no counter, no close.
- **A stuck group has a task waiting to send.** That is a deadlock. The runtime
  cancels the innermost ensemble block that encloses every channel the group
  waits on, and that block gives `Err`. Here each relay's second send waits on
  a full channel that only the other relay reads.

A `Deadlock` is `Stringable`. Its text names the block, then each stuck wait
by the place it waits and the function it is in, sorted, with the tasks that
wait at one place counted together. Saved as `two_sends.brp` and compiled as
`blorp compile two_sends.brp`, the program prints:

```text
deadlock in the ensemble block at two_sends.brp:12:5
  two_sends.brp:6:26 in relay_twice: a task waits to send on left, which is full
  two_sends.brp:6:26 in relay_twice: a task waits to send on right, which is full
```

Paths are the ones the compiler was given, as its diagnostics show them. A
line waiting for the tasks it started is named by the block's line, and a race
by its `first:`. When the last reader line of a channel finishes, its sends
give `False`; nothing is cancelled except by a deadlock. A block with no cycle
cannot deadlock, so it is refused and is a pipeline block instead, unless its
`yield` reads what a writer line binds, which a pipeline block cannot give.

| Message | Cause |
| --- | --- |
| `this ensemble block cannot deadlock: no line waits, through its channels, on itself` | a block whose lines form no cycle, and whose `yield` reads no writer line's binding; write `pipeline` |
| `an ensemble block stands only as a binding's value or a body's last expression` | a block passed as an argument or inside an expression |
| `this ensemble block's value is unused` | a block written as a statement |
| `this ensemble block's line gives a value that is unused` | a line whose value is not bound |
| `x is bound by a line of this ensemble block, and does not leave it` | a line's binding used after the block |
| `x is bound by another line of this ensemble block, and lines run at once, so this line cannot read it` | a line that uses another line's binding |
| `yield must be the last line of the block, since it runs after every line has finished` | a `yield` with a line below it |
| `this ensemble block already has a yield` | a second `yield` |
| `this yield is not a line of an ensemble block` | a `yield` in a pipeline block, a `concurrent:` block, a function or a line |
| `x is a channel of this ensemble block, and yield runs after its lines have finished` | a `yield` that names a channel of its block |

An ensemble block shares the pipeline block's other rules and messages, with
"ensemble block" in place of "pipeline block".

### Modules, imports and the prelude

```blorp
-- main.brp
import:
    ./helper: answer
func main() -> Int:
    answer()
```

```blorp
-- helper.brp
pure func answer() -> Int:
    42
```

This is [`import/basic`](../blorp/test/test_compile/fixtures/import/basic/main.brp); it exits 42.
Each file is a module. An import block comes before the declarations, and each
row names one module:

- `./name` and `../name` are relative to the importing file, without `.brp`;
  a bare path such as `int` is a module under the library root. A path may
  pass through folders, as in `files/read` or `./shared/names`, which name
  `files/read.brp` under the library root or `shared/names.brp` beside the
  importing file. A module file beside a folder of the same name (`files.brp`
  and `files/`) is rejected at an import that passes through that name, such as
  `files`, `files/read` or `./files/read`, because the path would read as both
  a module and a folder. Other imports are unaffected.
- `module: answer, Shape(Circle, Square)` selects functions and types. A union
  selection lists the constructors it imports, and `Shape()` imports the type
  alone. A selected type also makes the module's functions on it available
  through UFCS, so the module that declares a type needs nothing more than
  `module: Shape`.
- `module: Shape methods` is for a module that extends a type declared
  elsewhere: it makes that module's functions on `Shape` available through
  UFCS when `Shape` is already visible, without importing it.
- `module as alias` gives qualified access, as in `alias.answer()`,
  `alias.Circle(2)` and `alias.Shape`; it may precede `:` and selections.
- Selections may continue on an indented block of lines under `module:`.

A module offers only its own public declarations and never reexports what it
imports, so `int64: Int` is rejected while `int64: Int methods` works. Each module
is imported once per file, a selection appears once, and there are no
wildcards. Imported functions resolve names in their own module. Every
declaration has one identity, so same-named declarations in two modules are
distinct. Import cycles, including a module importing itself, are rejected at
the import that closes the cycle, and a module reached along several paths is
loaded once. Every declaration of every loaded module is checked, used or
not, and so is every body of a user module and every default a resource type
inherits. Any other library function's body is checked when the program can
reach it, so a compile pays only for the library code it uses;
Blorp's own tests check every library body.

Same-named functions that UFCS reaches on different receivers, such as List's
and Path's `join` once `path: Path` is selected, are told apart by the
receiver's type. Receivers may differ only in their type arguments, as
`List[String]` and `List[Int]` do, but two functions that one receiver type
could fit are rejected at the import that brings the second. A call needs
only the part of the receiver's type that tells them apart: in
`names.map(pure func(name: String): "${name}!").join(", ")` the receiver is
known to be a List before the lambda's result is, which chooses List's `join`.
When the known part still fits several, as a List whose element type is not
yet known fits both `List[String]` and `List[Int]`, the call reports
`method receiver needs an explicit type`; bind the receiver to a local with a
declared type. When no function the name reaches can take the receiver, the
call is rejected at the name, before its arguments are checked. In a module
that imports only `path: to_path`, the prelude's `join` reaches List's, so a
Path receiver gets `no method join for Path is in scope`. If a loaded module
declares a `join` that fits and the calling module can name it, by its own
import of it or by a library path, the help names the selection, here
`path: Path`, since `path` declares Path; for a module that only extends the
type it names `import module: Type methods`. A module is loaded only when some module imports
it; where none does, the help is the general one, to use a value of a declared
receiver type or import a function accepting it, and when no import or keyword
suggestion applies and the receiver has methods in scope, a note lists up to
eight of them (`T has methods in scope: ...`).

The [prelude](../blorp/standard_library/prelude.brp) is the implicit import of user
modules; library modules have their own, below. User modules receive its
selections: the base types (`MathError` by type name alone), `Bool`, `Option`
and `Result` with their constructors, the operator traits, `Bitwise`,
`Equatable`, `Hashable`, `Stringable`, `Dict`, `parallel` and `ParallelList`,
the module alias `debug`
(`debug.log` and `debug.to_string`), the console functions `print`,
`print_error`, `print_inline` and `print_error_inline`, the generic `max` and
`min` of any `Orderable`, and the methods of Bool, Int (including `to_uint8`,
`to_int32`, `to_uint32`, `to_float`, `to_float32` and their clamped/wrapped
forms), UInt8, Int32, UInt32, Float, Float32, String (including `parse_uint8` and `parse_int32`), List,
Option and Result. So
`(42 + 1).to_string().length()`,
`args.get(1).get_or("none")` and `done.not()` need no import. Other direct
calls need named imports: console text output is in the prelude, while byte
console I/O, files, processes, the environment, random seeds and the clock are
explicit imports. A user
module cannot declare `debug`, `print`, `print_error`, `print_inline`,
`print_error_inline`, `max`, `min` or `parallel` ("max is provided
by the prelude", with the help "give this function another name"). Selecting
what the prelude supplies, such as `print` from `console/output` or
`list: List methods`, is redundant but accepted: an import of a name already
in scope enters once. A function is rejected as well when its name is a method
the prelude provides and its first parameter could be that method's receiver.
Examples are `lines` or `parse_uint8` on a String, `not` on a Bool, `get_or`
on an `Option[t]`, and a generic `is_ok(value: t)`, whose `t` could be a
Result.
The error is "two functions named lines can accept the same receiver"; give
the function another name.

Library modules receive no prelude, and cannot import user modules or
dependencies. Instead, every library module receives the `methods`
selections of [`_library_prelude`](../blorp/standard_library/_library_prelude.brp): the
methods of Option, Result and Bool, without their names. The modules
`_library_prelude` imports (`option`, `result` and `bool`) do not receive it,
since it is built from them. If one of them imported another library module, it
would close a cycle through `_library_prelude`, which is rejected like any
other. No module may import `_library_prelude` ("_library_prelude cannot be
imported explicitly"), and it cannot be an application root. User and
standard library modules may import the foundation module as `_base`.

#### Packages and dependencies

A Blorp package is a flat, pure-source directory containing only UTF-8 `.brp`
and `.md` files (`.brp` and `.md` under `src/`, optional root `*.md` files such
as `README.md` and `LICENSE.md`), with no manifest inside the package and a hard
10 MiB (`10,485,760` bytes) cap on its canonical `BLORPKG 1` archive stream (at
most 256 files and path depth 8). Sibling `*.test.brp` files are excluded when
hashing, packing, and caching, and forbidden inside `.blorpkg` archives and the
package cache. Because consumers can bind any dependency under a local alias,
modules inside a package must import sibling modules via relative `./...` paths
(for example `./sub` or `./_internal`) rather than by the package's own bare
name.

In a package repository, `blorp test` and `blorp dep check` serve distinct
roles: `blorp test` runs `*.test.brp` test suites, whereas `blorp dep check`
validates the publishable `.brp`/`.md` tree (excluding `*.test.brp`), checks
every `.brp` file under `src/` under the `DependencyModule` trust tier, and
prints the exact `sha256:...` hash and pasteable `restrict_to = [...]` ceiling.

Workspace packages — whether internal shared libraries or publishable packages
— are declared in `blorp.toml` under `[packages.<name>]` with a required
relative `path` (supporting both single-package repositories with `path = "."`
and monorepos with `path = "packages/postgres"`). `version`, `license`, and
`restrict_to` are optional on `[packages.<name>]`:

- `version` (strict `MAJOR.MINOR.PATCH`) and `license` are required only by
  `blorp dep pack` when publishing a `.blorpkg` archive. While Blorp is
  pre-`0.1.0`, official packages in [`packages/README.md`](../packages/README.md)
  follow a `0.0.x` policy (starting at `0.0.1`, incrementing `x` independently
  on every release with no stability promise); `blorp dep` itself accepts any
  strict `MAJOR.MINOR.PATCH` version for third-party packages.
- `restrict_to` on `[packages.<name>]` is an optional permission assertion
  enforced during `blorp dep check` and `blorp dep pack` (when omitted, Blorp
  computes and reports the package's exact required permissions).

Programs and tests enable workspace packages via `packages = [...]` under
`[programs.<name>]` or `[tests.<name>]`. Local workspace packages load directly
from disk without touching the package cache, are bounded by the consuming
target's `restrict_to`, and still obey `DependencyModule` rules (no `allow`,
`disallow`, `mock`, `builtin(...)`, `test func`, bare self-imports, or imports
of other packages or user modules).

External dependencies are pinned once under `[dependencies]` and enabled per
target via `dependencies = [...]` under `[programs.<name>]` or `[tests.<name>]`.
Each dependency specifies either `from` or `path`, plus `restrict_to`
(defaulting to `[]` — sandboxed pure code by default):

- `from = "<url-or-path>/<pkg>-<ver>.blorpkg"` with required `hash = "sha256:..."`:
  remote HTTPS `.blorpkg` archive (plaintext `http://` is permitted only for
  loopback `127.0.0.1` or `[::1]` during local testing, and every redirect hop
  re-checks this policy) or local `.blorpkg` file. Fetched and verified by
  `blorp dep install` into `~/.cache/blorp/packages/sha256/<hash>/`
  (`BLORP_PACKAGE_CACHE` overrides the cache root).
- `path = "<dir>"` with optional `entry = "<name>"` (defaults to the alias) and
  optional `hash = "sha256:..."`: local or vendored external directory, copied
  and cached offline rather than compiled directly from the working tree.

`blorp compile`, `blorp run`, and `blorp test` are strictly offline: `from`
dependencies must already be present and verified in the package cache (run
`blorp dep install` first), `path` dependencies refresh the cache locally
without network access, and local `[packages.<name>]` entries load straight from
disk. Each package or dependency resolves under `<pkg>/src/` (`import: <name>`
resolves `src/<entry_name>.brp`; `import: <name>/<sub>` resolves `src/<sub>.brp`),
receives the prelude automatically, and cannot shadow standard-library names,
import `_base`, internal modules of other roots, user modules, or other
packages/dependencies, declare any `builtin(...)`, declare a `test func`, or
use `allow`, `disallow`, or `mock`:

```toml
[packages.postgres]
path = "packages/postgres"
version = "0.0.1"
license = "MIT"

[dependencies]
pg_remote = { from = "https://example.com/postgres-0.0.1.blorpkg", hash = "sha256:...", restrict_to = ["Network(network/tcp.connection)", "Random"] }
pg_vendor = { path = "vendor/pg_vendor", entry = "postgres", hash = "sha256:...", restrict_to = ["Network(network/tcp.connection)", "Random"] }

[programs.app]
main = "src/main.brp"
restrict_to = ["Console", "Network(network/tcp.connection)", "Random"]
packages = ["postgres"]

[tests.unit]
paths = ["tests/unit"]
restrict_to = ["Network(network/tcp.connection)", "Random"]
packages = ["postgres"]
```

### Dict

```blorp
import:
    dict as dict_ops
func main() -> Int:
    var scores: dict_ops.Dict[String, Int] = dict_ops.empty()
    scores = scores.set("alice", 95).set("bob", 80)
    scores = scores.remove("bob").set("bob", 81)
    none: Dict[String, Int] = {}
    literal = {"alice" => 95, "bob" => 80, "alice" => 99}
    scores.get_or("alice", 0) + literal.get_or("alice", 0) + none.length()
```

This exits 194. `Dict[k: Hashable, v]` is an insertion-ordered map from the
`dict` module; the prelude supplies the type and its methods, and `empty` and
`dict` come through an import. Int, UInt8, Int32, UInt32, String, Bool and Lists of keys are keys and
Float and Float32 are not. A key type writes `Hashable` (and `Equatable` unless it is
automatic); `Hashable` requires `Equatable`, so nothing else is needed.

`{}` is an empty Dict whose types come from the expected type; without one it
is rejected with "an empty Dict needs its type". `{k => v, ...}` builds a Dict
in written order, each key before its value, so a repeated key keeps its first
position and its last value. `set` keeps an existing key's position, and
`keys`, `values` and `entries` list in insertion order. `update` changes a
key's value from its old one in one lookup:
`counts.update(word, 0, pure func(count: Int) -> Int: count + 1)` stores 1 for
a new word, because `default` is what the function receives for an absent key
and not the value stored.

There is no `for` over a Dict. Run `blorp doc dict` for the full contract
(see the [standard library README](../blorp/standard_library/README.md)).

For unique `Hashable` values without associated entries, import `set` for
`Set[t: Hashable]`: an insertion-ordered hash set with `empty`, `with_capacity`,
`from_list`, `insert`, `remove`, `contains`, `length`, `is_empty`, `to_list`,
`merge`, `intersect`, `difference`, `symmetric_difference`, `is_subset`,
`is_superset`, `is_disjoint`, and order-independent `Equatable` (run
`blorp doc set`; see the [standard library README](../blorp/standard_library/README.md)).

### Permissions

Impure operations are denied by default. Calling an impure function that requires
system permissions — directly, through a helper, through a trait method, or through
a first-class callable — must happen inside an `allow` block that grants every
required permission:

```blorp
func main() -> Int:
    allow Console:
        print("Hello, World!")
    0
```

Blorp has thirteen permission names: `Console`, `Terminal`, `FileRead`,
`FileWrite`, `Network`, `Certificates`, `Process`, `Environment`, `Clock`,
`Random`, `AudioOutput`, `AudioInput`, and `Foreign` (`AudioInput` and
`Foreign` are reserved for future operations).

- **`allow P1, P2:`** (or multi-line **`allow (...):`** with a space before `(`
  and optional trailing comma) grants the listed coarse domains or checkable
  operation gateways (`allow Network(network/tcp.connection):`) to its
  indented block. A gateway is a library function that checks one domain each
  time it is called (below). It is named by its module path and function,
  `network/tcp.connection`, as `restrict_to` in `blorp.toml` and
  diagnostics spell it; an import name (`connection`,
  `tcp.connection`) is not a gateway name, and the error for one that names
  a gateway of its domain prints the module path to write. The module need not
  be imported where the `allow` is written, so a program that reaches a gateway
  through a library wrapper lists the gateway without importing its module. It
  must be loaded, that is imported by the program or by a library it uses; an
  item that names no loaded gateway module is refused. A diagnostic's help for a
  missing permission prints the same spelling, so the `allow` it suggests
  compiles when pasted.
- **A permission block is a statement**: `allow` and `disallow` blocks are not
  expressions, so `result = allow Console: ...` is refused with "an `allow`
  block is not a value". The names bound directly in the block stay visible
  after it, as if its lines had been written around it; only its permissions
  end:

  ```blorp
  func double(n: Int) -> Int:
      print("doubling ${n}")
      n * 2
  func main() -> Int:
      allow Console:
          result = double(21)
      result
  ```

  This prints `doubling 21` and exits 42. The enclosing body's rules for names
  hold across the block's end: a `var` may be reassigned after it, and a name
  that stays visible cannot be bound again. Names bound in an `if`, a `match` arm, a loop, a
  lambda or a `mock` block inside it end there, as they do anywhere. A `?=` in
  the block leaves the function, as one outside it does.

  A block gives a value in one place, as the last line of a function's,
  lambda's or test's body, where its value is the body's. That place may be in an
  `if` or `match` arm, or in another `allow`, `disallow`, `mock` or `with` block,
  when that is itself the body's last line.
- **An impure function stays in its block**: calling one after the block would
  escape what the block withheld, so none leaves an `allow` or `disallow` block,
  and neither does a value one can be got from: a record, union, List, Dict,
  Option, Result or tuple that holds one, or a function, pure or impure, whose
  result does. Pure functions and other data leave as usual. An impure function
  bound in the block works there, and its name is not visible after it:

  ```blorp
  func main() -> Void:
      allow Console:
          speak = func(text: String) -> Void: print(text)
          speak("fine here")
      speak("after")
  ```

  This is refused with "`speak` holds a function that needs a permission, so it is
  not visible after its `allow` block". A last-line block whose value holds an
  impure function is refused at the block, and so is a `?=` in a block whose error
  would carry one out. The rule reads types alone, so a function made outside the
  block and handed back by it is refused too.
- **Narrowing nested `allow` (no escalation)**: inside an enclosing `allow` or
  `disallow`, an inner `allow B:` replaces the active allowed set with `B`,
  requiring `B` to be a subset of the enclosing effective permissions and
  disjoint from any enclosing `disallow`. Across calls, calling a helper whose
  body uses `allow B:` enforces the exact same rule.
- **`disallow P1:`** (or **`disallow (...):`**) is coarse-only (it accepts only
  the thirteen domain names, never gateway sub-items; use a nested `allow` to
  whitelist specific gateways), standalone (valid outside any `allow`, in `main`
  or helpers while letting unrelated permissions keep flowing from callers), and
  idempotent. Inside its block it forbids direct calls, callbacks, trait calls,
  nested `allow`, and transitive `allow` for the disallowed domains.
- **Flat operation gateways**: public, impure free functions in standard
  library modules may declare a flat gateway for a
  single domain with a `guarded by` clause, the first line of the body; a
  method, trait method or lambda cannot have one, and neither can a function of
  an internal `_` module, whose functions seal into the gateway that calls
  them. A bare clause names the domain alone:

  ```blorp
  func wait_until_told() -> Void:
      guarded by Process

      ignored = native_wait()
      void
  ```

  Such a function may return anything. It is granted by name and takes no
  predicate. A clause with a denial is for a function that returns `Result`:

  ```blorp
  func read_text(path: Path) -> Result[String, ReadError]:
      guarded by FileRead(path) else ReadError.PermissionDenied

      path.to_string().native_read_text().map_err(decode_read_error)
  ```

  This clause names the domain, then the parameters a predicate receives
  (below), in order: one, or several distinct ones, none of a type
  parameter's type or a resource. After `else` comes the denial, what a
  refused call returns; it is built from the parameters with pure functions
  and has the type of the `Result`'s error. The clause is checked before the
  body runs, a builtin body included.

  Either kind of clause follows the same rules. `guarded` and `by` are
  keywords only there and stay ordinary names elsewhere. Transitive private
  helpers in the clause's domain seal into the gateway while cross-domain
  effects and callback requirements stay visible; a gateway may not call
  another distinct public gateway in the same domain, and thin wrappers
  inherit the underlying gateway automatically. A gateway cannot be
  `@tail_recursive`, since each of its calls is checked once: check in a
  gateway that calls a private `@tail_recursive` helper instead.

  Every domain but `AudioInput` and `Foreign` has gateways, so a program can
  grant a library operation by name, as in `allow Console(console/output.print):`,
  `allow Clock(time.now):`, or `allow Certificates(certificates.system_trust):`.
  `certificates.system_trust()` returns a `Sendable` opaque `SystemTrust` value
  (with private constructors) whose verification call `certificates.verify_server`
  delegates authority to the handle (`resource` authority) and requires only
  `Clock(time.elapsed, time.now)`; higher-level callers (`network/http_client`,
  `postgres/pool`) call `certificates.system_trust()` internally so their
  callers cannot bypass `Certificates`.

  A standard library module that is not internal must use them: its
  public functions and its methods may reach a domain only through a clause of
  that domain, and `check` refuses one that does not when a program reaches it.
  Private functions, lambdas and internal modules pass what they reach to
  whatever names them. Public library constants and services are not checked,
  and a program's own modules and its dependencies never meet this rule.
- **Runtime predicates**: `allow FileRead(files/read.read_text if in_etc):` lets
  `read_text` run only when `in_etc` returns `True`. What follows `if` is not a
  condition on the block but the predicate: a `pure` function returning `Bool`
  that takes the parameters the gateway's clause names, in order: one argument
  for one parameter, one per parameter for several. It is a name, as above, or a
  lambda, as in `if pure func(path: Path) -> Bool: path.to_string() == prefix`,
  and it ends at the list's `,` or `)`; after an indented lambda body, the `,`
  goes on its own line. A refused call returns the gateway's denial without
  running its body, so a refused read never opens its file:

  ```blorp
  import:
      console/output: print
      files/read: ReadError, read_text
      path: Path, to_path
  pure func in_etc(path: Path) -> Bool:
      path.to_string().starts_with("/etc/")
  func main() -> Int:
      allow FileRead(files/read.read_text if in_etc), Console:
          match "/var/secret".to_path():
              Ok(path):
                  match read_text(path):
                      Ok(_): print("read")
                      Err(ReadError.PermissionDenied): print("denied")
                      Err(_): print("other error")
              Err(_):
                  print("bad path")
      0
  ```

  This prints `denied`. A predicate holds for the dynamic extent of its
  block: every call of the gateway while the block runs is tested, from
  helpers, closures, `concurrent:` tasks, `first:` branches, `WorkerGroup`
  workers and `serve` handlers started inside it. A closure cannot outlive the
  predicate, since an impure function stays in its block (above). Nested
  guarded blocks, and a helper's own, test every predicate in scope, outermost first, and any refusal denies; an
  unguarded `allow` inside a guarded one keeps the outer predicates. The
  predicate may be a named function or a lambda capturing locals, and an
  untyped lambda's parameters take those parameters' types. It is evaluated
  once, before the block starts, in the scope around the `allow`, so it
  cannot use the permissions the block grants. Only a gateway whose clause
  has a denial takes a predicate. For a wrapper, give the predicate to such a
  gateway that the wrapper calls; a bare gateway has none to give it to. A
  `mock` of a guarded gateway replaces the gateway, its test included.
- **Placement rules**: `allow` and `disallow` are rejected in standard library
  and dependency modules, in `pure` functions and `pure` lambdas, in
  constant initializers, and inside pure `concurrent:` tasks (an `allow` block may
  wrap a `concurrent:` block, or a pure task needs none). An impure task's
  `allow` and `disallow` follow these rules as any line of its block does.
  A rejected task scope reports "`allow` cannot be used in a pure
  `concurrent:` task", or the same message for `disallow`, with help to move
  the scope outside the block. `first:` branches inherit the enclosing
  permission scope and reject `allow`/`disallow` inside a `timeout(...)`
  expression; a `timeout(...)` clause itself requires `Clock(time.sleep)`
  (without one, a `first:` block needs only its branches' permissions).
- **Higher-order and trait propagation**: the checker tracks required permissions
  through function values, closures, constants, records/unions carrying callables,
  generic functions, and trait implementations, and reports the full call chain
  on rejection.
- **Lent resources**: scoped resource operations such as `reader`,
  `atomic_writer`, and `raw_mode` require `FileRead`, `FileWrite`, or `Terminal`
  when acquiring the resource; operations on the lent handle (`read_chunk`,
  `write_all`, `read_input`, `read_events`) require no ambient permission of their
  own.
- **Manifest ceilings (`blorp.toml`)**: targets declared under `[programs.<name>]`
  and `[tests.<name>]` declare `restrict_to` (default `[]`), accepting coarse
  domains (`"Network"`) and canonical gateways
  (`"Network(network/tcp.connection)"`). Every user `allow`
  must stay within `restrict_to`, every listed dependency must satisfy
  `dep.restrict_to ⊆ target.restrict_to`, every elaborated dependency function,
  lambda, and constant is checked against its `dep.restrict_to` (while still
  allowing app callback delegation), and the ceiling check
  ([`policy`](../blorp/src/common/codegen/verify/policy.brp)), run on the verified
  program, independently asserts that every reached OS runtime primitive lies
  within `restrict_to` (exempting only the compiler-synthesized test harness
  event reporter so unit tests run cleanly with `restrict_to = []`).
- **Runtime cost only where predicates are**: permission scopes and gateway
  annotations are verified during type checking and erased before
  specialization and C emission. A predicate costs at run time only when a
  reached guarded `allow` names a gateway the program calls: the block pushes
  a frame for its extent, and the gateway tests the frames on entry. A
  program without such a predicate emits the same C as one without any.

### Effects and I/O

The prelude's `print` writes a String and LF to stdout, and `print_error` writes
to stderr. Both are impure and write every byte, including NUL. `print_error`
writes the LF only after the text was written in full, and never retries.
Neither ends the program when the write fails. To a full pipe, each waits for
the reader, unless the pipe was made non-blocking: then what does not fit is
dropped. To a reader that has gone, the output is dropped.
A program that uses the console or launches a process, started with standard
input, output or error closed, opens `/dev/null` there: a read of it finds the
end of input, writes to it are dropped, and no file the program opens takes its
place.

`print_inline(text)` and `print_error_inline(text)` are the same two without
the LF: they write the text alone, which is how a terminal frame or a prompt
goes out. `print_inline` shares standard output's buffer with `print` and
`print_bytes`, so output from the three keeps the order of the calls.
`print_error_inline`, like `print_error`, is unbuffered, so its bytes go out at
once. Standard error is a separate stream: its order against standard output is
the buffer's flush order, as for `print_error`. Each call copies the text to
bytes first, one allocation. An empty text writes nothing.

The prelude also provides the `debug` module alias without an import:

- `debug.to_string(value: t) -> String` is pure and formats any value into a
  readable debug String (`Void`, numbers, quoted/escaped `String`, `List`,
  tuples, records, unions, and `<function>` for callables). A `Dict` shows as
  its literal, `{"a" => 1, "b" => 2}`, in insertion order, and an empty one as
  `{}`. It works in both dev and `--release` builds and in compile-time
  constants.
- `debug.log(value: t) -> t` is pure, writes `value` to stderr (Strings as
  is; other types via `debug.to_string`) and returns `value` unchanged so it can
  be placed inline or on its own statement line. Arguments to `debug.log` must
  be pure even when called from an impure function, because `--release` elides
  `debug.log` calls (erasing discarded calls and their arguments completely, and
  reducing value-position `debug.log(expr)` to `expr`). It writes in place, on
  the calling thread, even beside fibers, where `print_error` waits as a job.

#### Command-line input

`main(args: List[String])` receives the arguments, with the executable name at
index 0. `args.get(1)` is `Some(text)` or `None`, and `parse_int` and
`parse_float` convert text strictly. The
[addition](../blorp/test/test_compile/fixtures/calculator/addition.brp),
[integer](../blorp/test/test_compile/fixtures/calculator/integer.brp) and
[Float](../blorp/test/test_compile/fixtures/calculator/float.brp) calculators print a result, or
print `missing input`, `unknown operation`, `invalid integer` or
`invalid float` and exit 1. They check the operation first, then each operand
in order, and ignore extra arguments.

For structured flags, options, positionals, and automatic `-h`/`--help` text,
import `argument_parser`, build a parser from typed argument handles, and pass
`args.drop(1)` to `parser.parse(arguments)`. An option followed by the
spelling of a declared flag or option, or by `-h` or `--help`, as in
`--line --dry-run`, is a missing value; `--line=--dry-run` passes the text (run
`blorp doc argument_parser`; see the
[standard library README](../blorp/standard_library/README.md)).

#### Current directory and environment variables

`environment/current_directory: get_current_directory` is the impure
`get_current_directory() -> Result[Path, CurrentDirectoryError]`. Success is a
`Path`: a nonempty absolute UTF-8 spelling. Failure is `NotFound`,
`PermissionDenied`, `InvalidUtf8`, `Unreachable` (Linux's working directory
outside the process's root) or `OtherOs(errno)`; match on the variant, and
`"${error}"` reads as text. It prints nothing. See the
[complete program](../blorp/test/test_compile/fixtures/current_directory/basic.brp).

`environment/variables: get_variable` is the impure
`get_variable(name: String) -> Result[Option[String], EnvironmentVariableError]`
under `Environment` permission. An unset variable returns `Ok(None)`; a set
variable (including an empty one) returns `Ok(Some(value))`. Failure is
`InvalidName` (empty name, `=`, or NUL), `InvalidUtf8`, `TooLarge`, or
`PermissionDenied` (a predicate in the program's `allow` refused the name), and
`"${error}"` reads as text. See the
[example](../blorp/test/test_compile/fixtures/current_directory/environment_variable.brp).

`environment/variables: get_variable_with_fallback(name, fallback)` returns the
environment's variable where the process has one and the value of `name` in
`fallback`, a `Dict[String, String]`, where it has none. `dotenv: load` reads
such a `Dict` from a `.env` file of `NAME=value` lines, under `FileRead`, and
`dotenv: parse` reads one from text. Nothing changes the process environment:
a program holds the file's variables as a value. Run `blorp doc dotenv` (see the
[standard library README](../blorp/standard_library/README.md))
for the file format, and a
[complete program](../blorp/test/test_compile/fixtures/current_directory/dotenv.brp)
uses both.

#### Random seeds and bytes

The `random` module provides both OS cryptographic entropy and
[pure SplitMix64 generators](#numbers-and-operators). For cryptographic keys,
tokens, and nonces, use `random_bytes(count: Int) -> Bytes` (returns empty
`Bytes` for `count <= 0`, allocates `count` bytes synchronously from the OS
`getentropy` source in 256-byte chunks) or `random_seed() -> Int` (64 bits from
`getentropy`). For reproducible or non-cryptographic pseudo-random draws,
`random_generator()` is `seeded(random_seed())`, and `random_below(bound)` and
`random_float()` seed a SplitMix64 generator and draw once (not suitable for
cryptography); for many draws, make one generator and draw from it. `random_bytes`
and `random_seed` are independent `Random` gateways; all five impure functions
are infallible: the entropy source does not fail on a supported system, and if
it ever did the program would stop with a message, as it does when memory runs out.

#### Time and the clock

The `time` module's `Duration` is a length of time, a whole number of
nanoseconds that is never negative. `nanoseconds(count)`,
`microseconds(count)`, `milliseconds(count)` and `seconds(count)` make one,
saturating at `INT_MAX` nanoseconds (about 292 years) and giving zero for a
negative count; `to_nanoseconds` and `to_seconds` (a Float) read one. `+` saturates, `-` stops
at zero, and Durations compare with `==` and `<`. Duration is pure; the clock
functions below are not.

The same module reads the clock and sleeps, for pacing a loop such as a game's
frames:

```blorp
import:
    time: elapsed, milliseconds, sleep_until
func main() -> Int:
    allow Clock:
        var deadline = elapsed()
        for _ in 0..3:
            deadline = deadline + milliseconds(10)
            sleep_until(deadline)
        if elapsed() >= milliseconds(30):
            0
        else:
            1
```

This exits 0. `elapsed()` is the time since the program started, from the
system's monotonic clock: setting the wall clock never moves it, and it counts
only time the computer is awake. `sleep(duration)` waits for at least
`duration`; a signal does not cut it short. `sleep_until(deadline)`
returns once `elapsed()` has reached the `deadline`, a Duration on that clock,
and at once when it already has, so a frame loop that adds its frame to the
deadline and sleeps until it keeps its rate when one frame runs long. Both are
impure and infallible.

On a fiber, a task of a `concurrent:` block or a `first:` branch, `sleep`
parks the fiber and holds no thread, so other fibers run meanwhile; it wakes
early if the fiber is cancelled, and a zero `Duration` lets them run once
before it returns. Elsewhere it blocks its thread, and a zero `Duration`
returns at once.

`time` also holds the calendar: `Instant`, a moment on the UTC timeline; the
civil `Date`, `TimeOfDay` and `TimeOffset`; and RFC 3339, read by `to_instant`
and written by `"${moment}"`. `now()` reads the wall clock as an `Instant`, to
date things with; it is a `Clock` gateway, granted as `allow Clock(time.now):`.
Measure with `elapsed()`, which setting the wall clock cannot move. Run `blorp doc time` (see the
[standard library README](../blorp/standard_library/README.md)) for the types
and rules.

#### Termination

`termination`'s `wait_for_termination()` returns once the process is asked to
stop: SIGTERM, as a supervisor such as systemd or Docker sends, or SIGINT, as
Ctrl-C sends. Race it in a `first:` block against the work it stops, and that
work is cancelled and allowed to finish:

```blorp
import:
    first: First
    termination: wait_for_termination
    time: seconds, sleep
func main() -> Int:
    allow Process, Clock:
        outcome = first:
            wait_for_termination()
            sleep(seconds(3600))
        0
```

This returns 0 at the first SIGTERM or Ctrl-C. A signal that came before the
call counts, so the call returns at once. The call also returns when its task
is cancelled, as when another branch of its `first:` finishes first. A second
signal ends the process at once, by that signal, giving back a terminal a scope
holds first. The handler is installed as the program starts, only in a program
that calls `wait_for_termination`, and only over a signal's default: one the
parent left ignored, as a shell leaves SIGINT for a background job, stays
ignored. The handler covers the whole program, so a program that waits on only
some paths, such as a command-line tool with a `serve` command, only records the
first SIGTERM or Ctrl-C on the others: its other commands need two Ctrl-Cs to
stop. While `terminal/run.run` runs a child, Ctrl-C reaches the child and does not
count. It needs `Process`, as running a program does.

#### Terminal input

`terminal/input` takes the terminal for a program that reacts to each key as it
is typed, such as a game. `raw_mode(on_error, body)` lends a `Terminal` to
`body`, as `reader` lends a `Reader`: keys arrive as they are typed,
unseen, and Ctrl-C, Ctrl-\ and Ctrl-Z still work.
`alternate_screen(on_error, body)` is raw mode on the alternate screen with
the cursor hidden and auto-wrap off (DECAWM), as full-screen programs such as
`vim` and `less` draw: the shell's screen, auto-wrap and the cursor come back
with the terminal. `screen_modes(modes, on_error, body)` opens the same
full-screen scope with optional SGR (1006) mouse reporting (`MouseMode`: `Off`,
`Clicks`, `Drags` or `Motion`), bracketed paste (`bracketed_paste`) and focus
reports (`focus`), starting from `PLAIN_SCREEN_MODES` by record update; every
enabled mode turns back off on every restore path and turns back on after Ctrl-Z
and `fg`. `read_input(terminal, timeout)` waits up to a `Duration` for input. A
frame loop:

```blorp
import:
    bytes: to_text
    terminal/input:
        Terminal,
        TerminalError,
        TerminalInput(Typed, NothingYet, Resumed, Resized, EndOfInput),
        alternate_screen,
        read_input
    time: milliseconds

-- Counts frames until q is typed, and redraws after Ctrl-Z and fg or a resize.
func play(terminal: Terminal) -> Int:
    var frames = 0
    var playing: Bool = True
    print("press q to stop")

    while playing:
        match terminal.read_input(milliseconds(16)):
            Typed(bytes): playing = bytes.to_text() != Some("q")
            NothingYet: frames = frames + 1
            -- Redraw everything: the screen may be blank or its size changed.
            Resumed | Resized: print("press q to stop")
            EndOfInput: playing = False

    frames

func main() -> Int:
    played = alternate_screen(
        pure func(error: TerminalError) -> String: "${error}",
        func(terminal: Terminal) -> Result[Int, String]: Ok(play(terminal))
    )

    match played:
        Ok(frames):
            print("${frames} frames")
            0
        Err(message):
            print_error("error: ${message}")
            1
```

- All three scopes return the body's result, Ok or Err, once the terminal is
  back, or `Err(on_error(error))` when they cannot take it: `InputNotATerminal`
  when standard input is a pipe or a file, `OutputNotATerminal` when a
  full-screen scope's standard output is not a terminal, `InUse` inside another
  terminal scope, `ChildRunning` while another task's `terminal/run.run` child is
  using the terminal, and `OtherOs(errno)` otherwise. Each `TerminalError` reads as
  text. Raw mode is the settings the scope found with line buffering, echo,
  IEXTEN, IXON and ICRNL off; signals and output processing stay, so `print`'s
  LF still starts a line. What the program printed before the scope stays on the
  shell's screen.
- `read_input` returns `Typed(bytes)`, `NothingYet` when the timeout passed,
  `Resumed`, `Resized` when the window changed size (SIGWINCH), or `EndOfInput`
  when the terminal has gone, as when its window closed. A zero timeout only
  looks. Multiple resizes before a read collapse to one `Resized`, and `Resumed`
  absorbs a `Resized` pending alongside it. It flushes standard output first, so
  a frame shows before the wait, and shares the buffer of `read_line` and
  `read_exact`, so bytes they left come first. It may run directly as the single
  lent-resource call in a `first:` branch; if that branch loses, any bytes or
  `Resumed`/`Resized` event it received are restored for the next read.
- `terminal_size()` is standard output's window, `Some` of a `TerminalSize`
  with `columns` and `rows`, read each call; `None` when standard output is not
  a terminal or the terminal does not know its size.

Terminal gotchas:

- `Typed` holds bytes, not keys: a letter is its UTF-8, and an arrow key is an
  escape sequence that may be split across two results, so keep an unfinished
  sequence and put it before the next result's bytes. Pasted text arrives as
  one large result.
- Enter arrives as 13, not 10.
- `Resumed` comes first after Ctrl-Z and `fg`. The screen may be blank, so
  redraw everything; it carries no bytes. On the alternate screen it is blank
  after Ctrl-Z, since entering it again clears it; after SIGSTOP the screen
  was never left, and the redraw lands on whatever the terminal shows.
- Started with `./game &`, the program waits, stopped, until `fg`; continued
  with `bg`, it stops again until `fg`. Neither changes the terminal while the
  shell has it.
- The terminal comes back when the body returns, at `exit`, on SIGINT, SIGQUIT,
  SIGTERM and SIGHUP, at a [test](#tests)'s time limit, on a fault or a failed
  allocation, and around Ctrl-Z,
  `fg` and `bg`, the shell's screen and the cursor included. After SIGKILL,
  SIGSTOP or SIGSEGV, such as a stack overflow, it stays raw, on the alternate
  screen if it was: type `reset`. A second Ctrl-C or Ctrl-Z typed in the
  instant the screen is left can discard the escapes that leave it, with the
  same remedy.
- A program that calls `wait_for_termination` drains on its first SIGTERM or
  SIGINT instead of ending, and the terminal comes back as its scope leaves; a
  second signal gives the terminal back as it ends the process.
- What the program writes to standard error on the alternate screen leaves
  with it, a fault's message included. Redirect standard error to keep it:
  `./game 2> errors.log`.
- Leave the scope before `terminal/run.run`, which refuses inside it with
  `TerminalHeld`, since the child would get the raw terminal. Conversely,
  entering any terminal scope while another task's `terminal/run.run` child is
  running refuses with `ChildRunning`. `exit_interrupted` gives the terminal
  back itself.
- Leaving discards keys typed and not yet read, so they never reach the shell.
  On a normal exit from `screen_modes` with mouse or focus reporting on,
  leave writes the disable sequences while still in raw mode and drains input
  until 50 ms pass with nothing new so reports already in flight do not reach
  the shell; a signal handler cannot wait, so a stray mouse or focus report can
  still arrive after Ctrl-C or Ctrl-Z.
- The timeout has no cap: a long one sleeps a day at a time.
- One terminal scope at a time: a scope cannot start inside another (`InUse`),
  so a game wants `alternate_screen` or `screen_modes` alone, not
  inside `raw_mode`.

#### Terminal keys

`terminal/keys` is an explicit import, not part of the prelude. `read_events(terminal,
decoder, timeout)` makes one `read_input` call and decodes what it returns into
`TerminalEvent`s, so a program handles keys, not bytes. It returns a record: the
`events` and the `decoder` to pass to the next call. `EMPTY_DECODER` makes the
first. Like `read_input`, `read_events` may run directly as the single
lent-resource call in a `first:` branch; if that branch loses, pending bytes and
events are restored and the caller's `KeyDecoder` stays unchanged.

- A `Key` is `Character(text)` (one code point, so `Character("q")` is a
  pattern), `Enter`, `Tab`, `Backspace`, `Escape`, `ArrowUp`, `ArrowDown`,
  `ArrowLeft`, `ArrowRight`, `Home`, `End`, `PageUp`, `PageDown`, `Insert`,
  `Delete`, `Function(n)` for F1 to F12, or `Unrecognized(bytes)`, an escape
  sequence the decoder does not know, whole.
- A `TerminalEvent` is `KeyPressed(key, modifiers)`, `Pasted(text)`,
  `Mouse(report)`, `FocusGained`, `FocusLost`, or one of `read_input`'s outcomes:
  `Idle` (the timeout passed), `Resumed`, `Resized` and `Closed`.
- `Modifiers` is a record of `shift`, `alt` and `control`. Ctrl and a letter is
  `Character("a")` with `control`; Tab, Enter (13) and Backspace (127) keep their
  names, and Ctrl-C, Ctrl-Z and Ctrl-\ never arrive, since the terminal still
  handles them. Alt is ESC before the key. `shift` is set only for keys without a
  character of their own, such as `ArrowUp` with xterm's `;2`; a typed capital is
  `Character("A")`.
- Recognized: CSI and SS3 cursor and editing keys (Home and End in both their
  `~` and letter forms), xterm's `;m` modifiers, F1 to F12, Shift+Tab, focus
  reports, bracketed paste, and SGR (1006) and legacy X10 mouse reports. A
  `MouseReport` has `button` (`Left`, `Middle`, `Right`, `WheelUp`, `WheelDown`,
  `WheelLeft`, `WheelRight`, `NoButton`, `OtherButton(n)`), `action` (`Pressed`,
  `Released`, `Moved`), a zero-based `column` and `row`, and `modifiers`. A wheel
  turn is its button `Pressed`, a drag is `Moved` with the held button, and a
  hover is `Moved` with `NoButton`. Enable mouse reporting, bracketed paste and
  focus reports through `terminal/input`'s `screen_modes`.

```blorp
import:
    terminal/input: Terminal
    terminal/keys: Key(Character, Escape), TerminalEvent(Closed, KeyPressed), EMPTY_DECODER, read_events
    time: seconds

-- Counts keys until q or Escape is typed, or the window closes.
func count_keys(terminal: Terminal) -> Int:
    var decoder = EMPTY_DECODER
    var counted = 0
    var open: Bool = True

    while open:
        read = terminal.read_events(decoder, seconds(60))
        decoder = read.decoder

        for event in read.events:
            match event:
                KeyPressed(Character("q"), _) | KeyPressed(Escape, _) | Closed: open = False
                KeyPressed(_, _): counted = counted + 1
                _: void

    counted
```

An arrow key is an escape sequence that can arrive split across two reads, so the
decoder keeps what is unfinished. **A lone ESC waits 25 ms.** ESC alone is the
Escape key, but it also starts every sequence and every Alt key, so the decoder
cannot tell until more bytes come or the terminal has been silent for `ESCAPE_WAIT`
(25 ms). The read's deadline is the shorter of your timeout and what is left of
that wait, so a loop with a 16 ms timeout gets `Escape` on its second frame, and
the call is still one read. A very slow link can split an arrow key by more than
25 ms, which reads as Escape and some keys.

Decoding is total and bounded, and never fails:

- invalid UTF-8 is U+FFFD, with `alt` after ESC;
- an escape sequence ends at its final byte, aborts at ESC or a control byte (the
  bytes so far are `Unrecognized`, and the byte is decoded afresh), and is
  `Unrecognized` when it reaches `SEQUENCE_LIMIT` (32) bytes;
- a parameter saturates at 65,535, so a mouse position is never negative;
- a paste longer than `PASTE_PIECE_LIMIT` (16,384) bytes comes in several `Pasted`
  events, and an empty one in none. A paste that contains the end marker ends
  early, since terminals are expected to strip it from pasted text;
- after the silence, a lone ESC is `Escape`, ESC and a byte that starts no sequence
  (it is decoded at once) is that key with `alt`, an unfinished CSI or SS3 sequence
  is `Unrecognized`, and an unfinished UTF-8 character is U+FFFD. A pause does not
  end a paste;
- `Resumed` and `Closed` end whatever is pending: the bytes of an unfinished
  sequence come first as `Unrecognized`, an open paste ends with what it has, and
  the decoder starts afresh, since the terminal's flush dropped the rest.

`decode(decoder, input, waited)` is the pure function under `read_events`, and
`read_deadline(decoder, timeout)` is the wait it passes `read_input`; a program that
reads another way can call them directly.

A loop that also reacts to background work merges its sources into one channel
of a union, so each frame races one receive against its deadline. The key reader
opens the terminal in its own task, since a task uses only the resources it
opened. When `q` is typed, `run` returns and the channel is abandoned, which
cancels the writer line: the key read and the loader's sleep end at once and the
screen comes back. `flush` shows each frame, since the key reader's wait is not
`run`'s.

```blorp
import:
    channel: Channel, ChannelReceiver, ChannelSender
    console/output: flush
    first: First(Finished, Timeout)
    terminal/input: Terminal, TerminalError, alternate_screen
    terminal/keys: EMPTY_DECODER, Key(Character, Escape), TerminalEvent(Closed, KeyPressed), read_events
    time: milliseconds, seconds, sleep


-- Everything the screen reacts to, merged into one channel.
union Event:
    -- The alternate screen is up, so drawing may start.
    Opened
    Input(List[TerminalEvent])
    Loaded(Int)


record View {
    shown: Bool,
    steps: Int,
    open: Bool
}


-- Background work: ten slow steps, each sent as it finishes.
func load_steps(out: ChannelSender[Event]) -> Void:
    var step = 1

    while step <= 10:
        sleep(milliseconds(300))

        delivered = out.send(Loaded(step))

        if delivered.not():
            break

        step = step + 1

    void


-- Sends Opened, then each batch of key events, until nobody reads.
func read_keys(terminal: Terminal, out: ChannelSender[Event]) -> Result[Void, String]:
    var decoder = EMPTY_DECODER
    var listening = out.send(Opened)

    while listening:
        read = terminal.read_events(decoder, seconds(60)) -- quitting cancels this wait (S2)
        decoder = read.decoder
        listening = out.send(Input(read.events))

    Ok(void)


-- The writer line: a task per source, each sending on the one sender.
func all_events(out: ChannelSender[Event]) -> Void:
    concurrent:
        screen = alternate_screen(
            pure func(error: TerminalError) -> String: "cannot use the terminal",
            func(terminal: Terminal) -> Result[Void, String]: read_keys(terminal, out)
        )

        load_steps(out)

    match screen:
        Ok(_): void
        Err(message): print_error(message)


pure func handled(view: View, event: Event) -> View:
    match event:
        Opened: { view | shown = True }
        Loaded(step): { view | steps = step }
        Input(events): closed(view, events)


pure func closed(view: View, events: List[TerminalEvent]) -> View:
    var updated = view

    for event in events:
        match event:
            KeyPressed(Character("q"), _) | KeyPressed(Escape, _) | Closed:
                updated = { updated | open = False }
            _:
                void

    updated


pure func drawn(view: View) -> String:
    "\u{1b}[H\u{1b}[2J${view.steps} of 10 steps. Press q to quit."


func run(events: ChannelReceiver[Event]) -> Void:
    var view: View = { shown = False, steps = 0, open = True }

    while view.open:
        if view.shown:
            print_inline(drawn(view))
            flush() -- the key reader flushes only as its read starts

        next = first:
            timeout(milliseconds(250)) -- the frame deadline
            events.receive() -- keys and steps alike

        view = match next:
            Finished(Some(event)): handled(view, event)
            Finished(None): { view | open = False }
            Timeout: view

    void


func main() -> Int:
    allow Clock, Console, Terminal:
        pipeline events: Channel[Event](4):
            all_events(events.sender)
            run(events)

    0
```

#### Terminal styles

`terminal/style` is an explicit import, not part of the prelude. A `Style` is a value:
two colours and the attributes `bold`, `dim`, `italic`, `underline`,
`strikethrough` and `reverse`. A `Color` is `Default`, `Indexed(n)` of the
256-colour palette (0 to 15 are the terminal's own, named `BLACK` to `WHITE`
and `BRIGHT_BLACK` to `BRIGHT_WHITE`) or `Rgb(red, green, blue)`. Change a
style by updating `PLAIN_STYLE`.

```blorp
import:
    terminal/style: PLAIN_STYLE, RED, colored, styled

print(colored("error", RED))
print(styled("done", { PLAIN_STYLE | bold = True, underline = True }))
```

`styled` writes the style's escape sequence, the text and a reset, so what
follows is plain; with `PLAIN_STYLE` it returns the text unchanged.
`colored(text, color)` sets only the foreground. Neither checks that the
terminal shows colour: a program that may write to a file or pipe should
decide that itself.

#### Paths and files

A `Path` is a nonempty UTF-8 spelling with no NUL byte. `"a/b".to_path()` is the
only way to make one and returns `Result[Path, PathError]`, so an empty or NUL
string is refused at the one place a path is made. Operations take a `Path`, so
swapped arguments no longer type-check. Notes:

- `join(base, child)` puts the child under the base, even when it is absolute
  (`/a` and `/b` give `/a/b`), and cleans nothing. It is not the join of Rust or
  Python, where an absolute child replaces the base; ask `is_absolute` first for
  that. `join_segment(base, segment) -> Result[Path, SegmentError]` appends a
  single entry name while rejecting empty strings, NUL bytes, `/`, `.` and `..`.
- `Path` is not `Addable`; combine paths with `join`.
- Equality is byte-wise on the spelling, so `a//b` differs from `a/b`, and the
  NFC and NFD spellings of one name are different paths.
- For pure path pattern matching (`*`, `**`, `?`, `[...]`, `\`), import `glob`
  (`compile`, `matches`, `matches_glob`, `Glob`, `GlobError`; run `blorp doc glob`,
  indexed in the [standard library README](../blorp/standard_library/README.md)).

Each file operation lives in its own module under `files/` (`read`, `write`,
`entry`, `list`, `create_directory`, `remove_file`, `remove_directory`,
`remove_tree`, `rename`, `temporary_directory`), which also declares the error
union of its operations. A union holds only the failures its operations can
cause, carries no path, and is the error itself. `Union.Variant` names a
variant, so a caller matches exactly:

```blorp
import:
    files/read: ReadError, read_text
    path: Path

func settings(path: Path) -> Result[String, ReadError]:
    result = path.read_text()
    match result:
        Err(ReadError.NotFound): Ok("")
        _: result
```

An error implements `Stringable` with fixed text: write `"${path}: ${error}"`
to read `settings.conf: no such file`. `json.ParseError`, `toml.ParseError`,
`csv.ParseError` and the `process` errors do the same; match on the variant,
never on the text.

The library reads and atomically writes UTF-8 text files (`read_text`,
`write_text`) and binary files (`read_bytes`, `write_bytes`), appends to a file
in place (`append_text`, `append_bytes`), inspects and
lists directories (`entry_kind`, `list_directory`), creates, removes and renames entries (`create_directory`, `create_directories`,
`remove_file`, `remove_directory`, `remove_directory_tree`, `rename`), folds
over a file's lines a block at a time (`fold_lines`), and scopes a temporary
directory to a callback (`temporary_directory`). See [standard_library/README.md](../blorp/standard_library/README.md#the-file-modules)
and `blorp doc files/<module>` for each operation's contract, edge cases and limits.

For bounded binary I/O, `files/read` lends a `Reader` to
`reader(path, on_error, body)`, and `read_chunk(input)` returns
`Result[Option[Bytes], ReadError]`. `None` means EOF; a nonempty `Some` holds
at most 64 KiB and may be shorter, without character or line boundaries. A
FIFO's EOF is final: there the reader lets go of the FIFO, so a later writer
finds no reader, and every later `read_chunk` returns `None` at once.
`files/write` lends a `Writer` to
`atomic_writer(path, on_error, body)`; `write_all(writer, data)` writes
every byte of a `Bytes` value before returning. The scopes are generic in the
body's success/error types, with a pure converter for their own open or finish
errors, just as `temporary_directory` uses a pure error converter.

Both bodies are synchronous `scoped` callbacks. Resources can be passed to
helpers and captured by another scoped callback, but cannot be retained in
locals, aggregates, results, generic arguments or an escaping callback.
Ordinary owned data such as `Bytes` can be returned and used after the scope.
There is no application close or commit operation. The reader closes before
its scope returns, including when the body stops early. A writer body `Err`
discards its output and wins over cleanup errors; body `Ok` finishes the
replacement. A caught write error remains sticky and prevents publication.
An error from the final directory flush can follow a successful rename, so
that error does not mean the old target is still present. `fold_lines`'s step
is also scoped, so it can capture a Writer while normalizing text lines.

`process` runs a program and captures its output (`command`, `capture`,
`output`, `find_program`); `terminal/run` runs one on this terminal (`terminal_command`,
`run`, `exit_interrupted`). Run `blorp doc process` and `blorp doc terminal/run`
for their contracts (see the
[standard library README](../blorp/standard_library/README.md)).

### Tests

A file whose name ends in `.test.brp` holds tests. It imports what it tests, as
any module does:

```blorp
import:
    ./prices: bill, discounted, send_invoice, tax


pure test "a discount never goes below zero":
    assert discounted(5, 10) == 0
    assert discounted(20, 10) == 10, "ten off twenty"


pure test "tax is rounded to the nearest cent":
    for (cents, rate, want) in [(1000, 8, 80), (250, 9, 23)]:
        assert tax(cents, rate) == want


test "every customer gets an invoice":
    mock send_invoice = pure func(_): 1:
        assert bill(["ada", "grace"]) == 3
```

```sh
blorp test prices.test.brp
```

```
[FAIL] prices.test.brp:10:1 "tax is rounded to the nearest cent"
  prices.test.brp:12:9: assert tax(cents, rate) == want
  left:  22
  right: 23
  where: cents = 250, rate = 9
[FAIL] prices.test.brp:15:1 "every customer gets an invoice"
  prices.test.brp:17:9: assert bill(["ada", "grace"]) == 3
  left:  2
  right: 3
total: 1 passed, 2 failed
```

A run shows each test that fails, beside anything the tests print, then the total.
When it tests several directories, a line for each comes before the total.
`--verbose` shows the tests that pass or are skipped too, as `[PASS]` and `[SKIP]`
lines.

`--timings` lists each directory's tests that ran to their end with the time each
took, the slowest of that directory first, and then where the directory's own time
went, after its tests and before its line or the total:

```
src/parse.test.brp:52:1 "reads a long file" 41.870 ms
src/parse.test.brp:40:1 "deep nesting" 0.212 ms
load 9.114 ms
compile 148.302 ms
link 911.730 ms
run 47.925 ms
total: 2 passed
```

A test's time is its own, without the compile or the program's start. A test that
crashed or ran out of time is not listed. `load` reads the directory's files and
selects its tests, `compile` makes the program's C, `link` is everything between the C
and the program's start, mostly the C compiler, and `run` is the program's, from its
start to its end. A [kept program](#kept-programs) is not linked again, so its `link`
is much shorter. A directory that did not compile shows no steps.

A test that crashes, or that runs for more than 60 seconds, ends its program. `blorp`
names it, counts the tests of that directory that did not run, and goes on to the next
directory:

```
[FAIL] src/parse.test.brp:40:1 "deep nesting"
  crashed: signal 11 (often a stack overflow)
src: 12 passed, 1 failed, 6 not run
```

`--timeout SECONDS` changes the limit for each test, and `--timeout 0` takes it away.
The limit ends the test program, and not the processes that a test started.

#### Compiling test files (`--test-suite`, `--test-target`)

`blorp compile --test-suite FILE.test.brp [FILE.test.brp ...] -o OUTPUT.c` writes the C
of one program that holds the tests of all the files, and stops; link it as any
program. Each file may be listed once, and each must be a test file, or `blorp` says
that it has no tests. Started by a person, the program runs every file's tests in
command-line order with no time limit, shows each as a `[PASS]`, `[SKIP]` or `[FAIL]` line as
`--verbose` does, then how many passed, skipped (when any were skipped) and failed, and exits 0 when none failed,
otherwise 1. People use `blorp test`, which does this for each directory.

`blorp compile --test-target NAME FILE.test.brp [FILE.test.brp ...] -o OUTPUT.c` writes
the same C under `[tests.NAME]` of `blorp.toml` in the current directory: the files may
import the target's `packages` and `dependencies`, and an `allow` beyond its `restrict_to` is an error.
The files need not lie under the target's `paths`. Blorp's own test driver builds its
programs this way.

#### Kept programs

`blorp test` keeps each directory's program in `~/.cache/blorp/test`. Every
project of one user shares that place, and what names a program there includes the
current directory, so each directory that tests are run from keeps its own. It
still compiles every directory, but links one only when its C, the C compiler or
the flags have changed. One program is kept for each directory, so switching
between `--release` and the default, or between C compilers, links each time.
Every selected test runs every time: no result is kept. The programs are kept under
your home directory and not in the project, since a project that someone else
supplies may hold any file, and `blorp test` must not start one. An old
`.blorp-cache` directory in a project is no longer read and can be deleted.

A kept program that is damaged, or that cannot run where it is, is removed, and
that run links in a temporary directory, as `--no-cache` does on every run. So
does a run without a `HOME` that is an absolute path, which keeps nothing. A run
killed with SIGKILL while it links may leave a file behind, which no later run
removes. A project that is deleted or moved leaves its programs behind, since
nothing removes a program but a newer one for the same directory. Deleting
`~/.cache/blorp/test` is always safe.

#### Choosing tests

```sh
blorp test                           # all [tests.*] in ./blorp.toml if present, else search .
blorp test --target unit             # [tests.unit] from ./blorp.toml with its policy & deps
blorp test src --exclude src/slow    # below src, but not below src/slow
blorp test --filter "nearest cent"   # only the tests that match
blorp test --list                    # show the tests, and run none
```

A search skips names that begin with a dot, and symbolic links. `--list` shows each
test as `FILE:LINE:COLUMN "DESCRIPTION"`, and works with `--filter`.

`--filter` takes part of a file name or description, in the same case. It matches the
text `FILE "DESCRIPTION"`, so `--filter '"tax is rounded"'`, with the quotes, takes
one whole description. A whole line copied from `--list` selects that test. A
directory where no test matches is not checked or linked.

#### Writing tests

`pure test` calls pure functions only, as a `pure func` does. Write `test` for a
test that needs `allow` or `mock`. Each has a description, a plain string that no
other test of the file has. Tests run in the order they are written, and one that
fails does not stop the next. A test passes when its body reaches the end, fails at
its first failed `assert`, or ends as skipped on `assert testing.skip(...)`.

`assert condition` or `assert condition, message` stands on a line of its own, at
any depth in a test: in a loop, an `if`, a `match`, or an `allow`, `disallow` or
`mock` block. It is refused where it could not end the test: in a function value,
in a `concurrent:` task, and in a block whose value something takes, as in
`x = if ready:`. Assert the result after it instead. Only a `mock` block directly
in the test may both have its value taken and hold an `assert`.

A condition is one of two things:

- A `Bool`. A failed comparison shows both sides, each evaluated once. Another
  condition has no sides to show, so write one `assert` for each thing you check
  and not `assert (a == 1).and(b == 2)`.
- A check from `testing`, which every test file has without an import, as every
  file has `debug`: `assert testing.expect_close(total, 0.3, 0.001)`, or
  `assert testing.skip("Linux only")` to skip a test with a reason (counted
  separately from passed and failed tests, shown as `[SKIP]` under `--verbose`).
  Run `blorp doc testing` for the available checks (see the
  [standard library README](../blorp/standard_library/README.md)).

A failure also shows, after `where:`, the locals that the condition names, such as
`cents` and `rate` above. A long one is cut, and one that is a whole side is not
repeated. After `got = tax(cents, rate)`, the condition `got == want` names neither
`cents` nor `rate`, so write the call in the `assert`, or name the case in the
message.

The message is a `String`, evaluated only when the condition fails, and shown before
the condition: `prices.test.brp:7:5: ten off twenty: assert discounted(20, 10) == 10`.
A direct `assert testing.skip(...)` takes no trailing message — put the full reason
inside `skip(...)` — and a message on a `TestStop` helper is not evaluated when it
skips.

A test cannot use `?=`, at any depth, since it has no result for `?=` to return.
Compare the whole value, as in `assert parse_int(text) == Some(3)`, assert its
`.is_ok()` or `.is_some()`, or use `match`. Steps that need `?=` go in a
[`test func`](#test-functions-test-func), whose result the test asserts.

A value that a test computes and drops is an error, on its last line and in a
function value too, since `total == 3` without `assert` would pass either way. In
a test file nothing else can be called `testing`. No module can import a test
file, and `blorp run`, `blorp compile` and `blorp doc` refuse one.

#### Testing private declarations

A test file may use the `private` declarations of the modules of your program, as
those modules do: it imports a private function, constant, type or trait by name or
reaches it through an alias, names, builds and matches private variants, so a
`match` needs no `_` for them, and builds `private_create` variants and records. Its
public declarations may mention the private types it imports, since nothing imports
a test file. The standard library, packages and dependencies stay closed, as do a `resource
union`'s variants and the rules for who may implement a trait. Only the test file
opens them: a `test func` in a module of your program sees what that module sees.

Importing a type brings only its public methods. A private one is imported by name,
`./prices: Order, round_half`, and then `order.round_half()` works. With an alias, the
names follow it, as in `./prices as prices: round_half`. Without that import, the error
shows the line to write:

```
prices.test.brp:7:11: error: round_half is private to ./prices
help: import it by name, as in `./prices as prices: round_half`
```

A private trait's method is imported by name too, as in `./prices: Priced, price`:
neither the trait nor a bound `[t: Priced]` brings it.

#### Test functions (`test func`)

Steps that tests share, or that need `?=`, go in a `test func`: a function that only
tests may use.

```blorp
import:
    ./orders: Order, parse_order, total


pure test func expect_order(text: String) -> Result[Order, testing.TestFailure]:
    order ?= parse_order(text)
    assert order.quantity > 0, "an order is never empty"
    Ok(order)


pure test func adds_up(want: Int) -> Result[Void, testing.TestFailure]:
    pears ?= expect_order("pear 2")
    figs ?= expect_order("fig x")
    assert total([pears, figs]) == want
    Ok(void)


pure test "a total counts every order":
    assert adds_up(7)
```

```
[FAIL] orders.test.brp:18:1 "a total counts every order"
  orders.test.brp:6:5: order ?= parse_order(text), in expect_order("fig x"), in adds_up(7)
  value: Err("not a quantity: x")
  where: text = "fig x"
```

It is called as any function is, `expect_order(text)` or `text.expect_order()`. It
stands in a test file, or in a module of your program, beside what it tests, where
several test files can import it. A module has no `testing` of its own: import
`testing: TestFailure` (or `TestStop`, `skip`) there, and write `TestFailure` or
`TestStop`.

- To use `assert`, it returns a `Result[_, TestFailure]` or `Result[_, TestStop]`.
  Then `assert` may stand wherever it may in a test, and `?=` takes a value out of
  any `Result`, whatever the error type, and any `Option`. An `Err` or a `None`
  ends it with a failure that shows the value found; a `TestStop` return type also
  allows `assert testing.skip("...")` and propagating skips from other `TestStop`
  helpers. End it with `Ok(value)`, or with `Ok(void)` when it has no value to
  give. One with any other return type is an ordinary function that only tests use.
- Return `Result[Void, TestFailure]` (or `Result[Void, TestStop]` when it may skip)
  from the one that a test asserts. A value is for another `test func` to take with
  `?=`, as `adds_up` takes an order above. A test can only compare it, as in
  `assert expect_order("fig 5") == Ok(fig)`.
- A last `if` or `match` gives the function its value, so an `assert` cannot stand in
  it. Write the `assert` before it, or take the value out with `?=` in place of a
  `match`.
- `?=` stands where it does in any function: not in a loop, an `if`, a `match` or a
  function value. There, `assert` the whole value.
- An annotation, as in `count: Int ?= parse_int(text)`, is checked but gives the right
  side no type. If the compiler cannot infer that type, name it first:
  `decoded: Result[List[Int], String] = decode(text)`, then `items ?= decoded`.
- One that is not `pure` may use [`mock`](#mocking-functions-in-tests-mock).

Only a test or another `test func` may call one or hold it as a value. `blorp compile`
and `blorp run` refuse any other use, check its header and leave its body out of the
program. `blorp test` and the editor check its body. `main` cannot be one, and a
library cannot declare one.

### Mocking functions and services in tests (`mock`)

A `test` or a `test func` that is not `pure` can temporarily replace functions,
trait methods, and declared `service`s inside a scoped `mock` block, as can a
function value inside one. No other function can, in any module: `blorp test`,
`blorp compile` (with `--test-suite` or `--test-target`) and the editor refuse it
alike. Put the `mock` in a `test`, or make the function a `test func`:

```blorp
mock files.read_text = fake_read, http.send = fake_send:
    result = fetch_charge("https://api.example.com/charges/1")
    result.is_ok()

mock (
    store.load_typed[Config] = fake_load_config,
    fetch[FileStore] = pure func(store, key):
        Ok("cached:" + key)
    ,
    to_string[Point] = pure func(p):
        "P(${p.x},${p.y})"
    ,
    RateLimiter = pure func(req):
        Allowed
    ,
    cache.Cache = testing.mock_stateful([], pure func(items: List[String], act):
        match act:
            Put(v): (items.append(v), Stored)
            Count: (items, Total(items.length()))
    ),
):
    run_report(file_store, config_key)
```

A `mock` target is named as the module's imports name it (`files.read_text`,
`http.send`, `RateLimiter`, `cache.Cache`); an `allow` item names a gateway by
its module path instead (see Permissions).

Each function binding replaces a concrete function (`target = replacement`), a
concrete instantiation of a generic function (`target[T1, T2] = replacement`),
or a trait method for a concrete receiver type
(`method[ReceiverType] = replacement`) with a `pure` callable of the exact same
parameter and return types for the dynamic extent of the `mock` block. The
replacement intercepts direct calls, transitive callees, generic callers,
trait-bounded callers, operators (`==`, `!=`, `+`, etc.), string interpolation
(`"${value}"`), function-value calls, `concurrent:`/`first:` fibers,
`simulate(...)`, and pure `concurrent:`/`parallel` worker tasks, and restores
prior behavior on every exit (`?=`, `if`/`match`, `break`/`continue`). Nested
`mock` blocks shadow outer bindings (innermost wins). Inline `pure func`
replacements infer their parameter and return types from the mocked target
(including the receiver `Self` as the first parameter for trait methods).

Each service binding replaces a declared service (`MyService = replacement` or
`alias.MyService = replacement`) whenever `MyService.start(...)` runs during
the `mock` block. Callers still use `.call(...)` and `.hold(...)` through the
service's real runtime queue on a single mock worker (so concurrent `.hold(...)`
calls serialize on that worker), while the real `workers`, `resource` clauses,
`init`, `on action`, `on interval`, `on release`, and `stop` do not run:

- **Stateless:** pass any `pure (Action) -> Reply` callable (an inline
  `pure func(action): ...` infers both parameter and return types).
- **Stateful:** pass `testing.mock_stateful(initial, pure func(state, action): (next_state, reply))`.
  Each `MyService.start(...)` receives a fresh copy of `initial`, and `state`'s
  type is inferred from `initial` into `step` (annotate `state` explicitly when
  `initial` is an unconstrained empty literal such as `[]` or `None`).
- **Startup failure:** pass `testing.mock_start_error(err)` for a fallible
  service so `MyService.start(...)` invokes its `on_error` / `else` handler
  with `err` without opening resources or running `init`. Using
  `testing.mock_start_error` on an infallible service is rejected at compile
  time.

Mocking a service's actions or state requires its action and reply types to be
visible at the `mock` site (sibling `.test.brp` files beside a user module can
mock that module's private-protocol services; external packages can still use
`testing.mock_start_error` when the start error type is visible, or expose a
package test opener such as `postgres/pool.fake_postgres_pool`). Type arguments
on a service target (`mock MyService[T]`) and member targets
(`mock MyService.call`) are rejected at compile time.

For generic functions, type arguments must be concrete ground types (no caller
type parameters) and are ordered with explicit bracketed type parameters
(`[k: Hashable, v]`) first, followed by implicit unbounded type parameters in
first-appearance order from left to right. For trait methods, supply the
concrete receiver type (`Self`) in brackets (`mock fetch[FileStore] = ...`, not
`Store.fetch` or `FileStore.fetch`). Mocking works uniformly for authored
concrete and generic trait implementations, inherited trait defaults, builtin
trait implementations (such as `add[Int]`, `to_string[Int]`, `equals[String]`),
and automatically derived `Equatable` implementations (including records,
unions, and tuples). Mocking one instantiation (`mock load_typed[Int]` or
`mock fetch[FileStore]`) leaves other instantiations (`load_typed[String]`,
`fetch[OtherStore]`) untouched.

If mocking a target removes every dynamic call that needed a permission
(directly, transitively, through generic or trait-bounded callers, inside a
callee's `allow`, or from a mocked service's `resource`s, `init`, handlers, and
`on interval` `Clock(time.sleep)`), that permission is no longer required inside the `mock`
block; any remaining unmocked I/O (including unmocked instantiations of the
same generic function or trait method, start argument expressions, `with`
bodies, `else` handlers, or closures that escape the `mock` block) still
requires its permissions. `mock` is a compile-time error outside test code, in
standard library and dependency modules, `pure` functions/lambdas/tasks, and constant
initializers, and emits zero code in application builds. Polymorphic
uninstantiated mocks (omitting `[...]` on a generic function or trait method,
or passing an in-scope type parameter), runtime update builtins (such as
`string.append_int`, `list.append`, or `Addable.add[String]`), functions with
`scoped` or `held` parameters, and functions whose return type contains an
impure callable are rejected. Functions and trait methods that take lent
`resource` or service handles (such as `postgres/pool.PostgresPool`) may be mocked
using an inline `pure func` lambda; inside the lambda the lent parameter
remains subject to all loan and purity rules (it cannot be stored, returned,
captured by an inner closure, or passed to impure operations). Do not call a
mocked function or trait method indirectly from inside its own replacement:
`mock` intercepts every dynamic call to the target, so calling it again inside
its replacement recurses without bound. Direct self-replacement
(`mock f = f:`, `mock id[Int] = id:`, `mock to_string[Point] = to_string:`) is
rejected at compile time.

A test joins a gate through its target in `blorp/blorp.toml`, whose `restrict_to`
says what the test may touch. The component gate compiles the test files of each
component target in each directory into one program, `all_suites`, under
`blorp/build/self-hosted-tests/targets/`, and runs it with strict leak checking.
The full run first fails on any `*.test.brp` under `blorp/standard_library/`,
`blorp/src/`, `blorp/scripts/` or `blorp/test/`, outside
`fixtures` folders and hidden directories, that is in no target or in two. Each
native e2e case is a `Program`
built with the constructors in [`harness.brp`](../blorp/test/driver/harness.brp): one
compile, against its `library_root` (the standard library unless the program
names another), within its allocation ceiling, then each run with its exact
status, stdout, stderr and strict allocation count. The program's binaries are
linked into `blorp/build/e2e-binaries/`, each beside the C it was linked from,
and linked again only when a compile emits different C or the C compiler, its
version or the link flags change (macOS checks every newly linked file on its
first run, so an unchanged binary runs in place). `make clean` empties that
cache; an SDK update that leaves the compiler's `--version` unchanged is not
noticed. The e2e cases hold no retired-instruction ceilings: that count varies
with machine load, so `blorp/scripts/self-compile-cost` measures a change's
compile cost instead.

## The standard library

Run `blorp doc <module>` for any module's full API contract (for example
`blorp doc network/http_server`), or browse the index in
[`blorp/standard_library/README.md`](../blorp/standard_library/README.md).

The explicit `json` module parses and
renders pure JSON values, preserving exact numeric spelling and distinguishing
absent object names from null. Parse errors report code point offsets.
Its readers, such as `required_field` with `int_value`, read a value into a
record with errors that give the path to what was wrong.
The explicit `toml` module parses and
renders pure TOML v1.0.0 documents; its date and time values are the civil
types of `time`.
The explicit `csv` module reads and writes pure
RFC 4180 CSV and TSV with a closed set of delimiters; reading is strict and
error offsets count code points.
The explicit `base64` and `hex` modules
write `Bytes` as RFC 4648 text and read it back strictly, with an exact error
union for each refusal.
The explicit `gzip` module reads gzip
data (RFC 1952) into `Bytes`, checking each checksum, and stops before the content
passes the length the caller allows. It does not compress.
The explicit `uuid` module makes RFC 9562
version 4 and version 7 identifiers, reads and writes the canonical text and the sixteen
bytes, and orders them as bytes, so version 7 sorts by time, and `after` keeps a run of
them in order.
The `sha1`, `sha256` and `sha512` modules
hash `Bytes` and sign them with HMAC-SHA256 or HMAC-SHA-512, in Blorp.
The explicit `password` module stores
passwords: a slow, salted PBKDF2 hash as text (`hash_password`, `verify_password`,
`needs_rehash`).
The explicit `jwt` module issues and
checks JSON Web Tokens signed with HS256, each with an expiry (`to_jwt`,
`to_verified_claims`).
The explicit `log` module writes one JSON
line to standard error for each event, with its time, level, message and the caller's fields.
The explicit `decimal` module is an exact fixed-point number with six decimal places, for
money: `decimal"19.99"` is checked while compiling, nothing wraps, and multiplying and
dividing take a rounding mode.
The explicit `metrics` module writes
counters, gauges and histograms as a page in the Prometheus text format (`to_exposition`),
refusing what a scraper would.
The `url` module parses RFC 3986 URLs,
resolves relative references, and reads and writes percent-encoding and
query strings.
The `network/ip_address` module reads
IPv4 and IPv6 addresses strictly from text, and writes them in RFC 5952's canonical
form.
The `media_type` module parses and
writes RFC 9110 media types, and names the type in common use for a file extension.
The explicit `multipart` module
splits a whole `multipart/form-data` body, such as a browser's file upload, into its named
parts (RFC 7578).
The `network/http` module reads
RFC 9112 HTTP/1.1 requests from the bytes a connection has delivered, a part at
a time, with a rejection and a status for each fault, and writes the response as
bytes, with the framing, `connection` and `date` fields the RFCs make easy to get
wrong. Content can also be read as it arrives (`read_body_run`) and a response written in
chunks (`write_streamed_head`, `write_chunk`). A client's half writes a request (`write_request`, with a checked `Method`)
and reads the head of the reply (`read_response_head`, with its own `ResponseFault`),
skipping interim responses and reading a folded line as one field.
The `network/cookie` module reads a request's
cookies and makes `set-cookie` fields, with safe attributes by default, and signs a
value a cookie carries, with a key checked once, so that a change to it is noticed. It
refuses, with a `CookieError` that says what to change, a malformed name, value or path
and a cookie that browsers would silently ignore, and writes a positive max age under a
second as one second.
The `network/cookie_jar` module is a client's side: a `CookieJar` value stores a response's
cookies and gives the `cookie` field for a request, each cookie only to the host that set it.
The `network/forwarded` module
reads the client's address from `x-forwarded-for`, believing only what the number of proxies
the caller names appended. The `network/rate_limit` module is a basic limit on each client
address's requests, counted in one process and no defence against many addresses.

The `network/cors` module lets pages of other
origins read a server's answers: a `CorsPolicy` says who may call, `preflight_response`
answers a browser's preflight, and `cors_fields` gives the fields for every other response.
Any origin with credentials cannot be written.
The `network/websocket` module is the
protocol half of a WebSocket server (RFC 6455): it answers an upgrade request from an
allowed origin, and reads and writes frames.
The `network/http_client` module fetches
over HTTP/1.1: `get`, `send` and `send_following` return the whole response, follow
redirects without carrying secrets to another origin, and keep one deadline from
lookup to last byte. `https` is TLS 1.3 written in Blorp, and has had no outside audit.
The `network/http_server` module serves
HTTP/1.1: `serve_http_at` binds an address and port, and calls a function from `Request` to
`Response` once per request on each connection's own fiber; it needs `Network` and `Clock`.
`serve_http_streamed` calls a handler once a request's head has arrived, before its
content, and lends it the exchange: the handler returns an `Answer`, which is
`exchange.answer_whole(answer)` to read the request and answer as `serve_http` does, or
`Whole(response)`. Answering without reading an upload closes the connection. The handler can
read the content itself: `exchange.fold_body` folds a function over it as it arrives, in the
same memory for any size, and `exchange.read_body` collects it up to a limit. It can also send
the response in parts with `exchange.respond_streamed`, whose writer calls `send_part`; a
response that is not finished is cut. `blorp doc network/http_server` has the rules.
To run code around a handler, see [Wrapping an HTTP handler](#wrapping-an-http-handler).
The `network/dns` module turns a name into
addresses through the system's resolver, within a timeout and a cancel; it needs `Network`.
The `network/tcp` module connects to TCP ports
and listens on them in scopes that close the socket, and sends and receives `Bytes`
with a timeout on every wait; its scopes need `Network`.
The `network/tls` module provides
nonce-safe TLS 1.3 client sessions over `network/tcp` via direct `tls_connection`
(`TlsConnection`) or STARTTLS/pooled `session_guard` (`TlsGuard`, `TlsSession`);
it needs `Clock`, `Random`, and (for `tls_connection`) `Network`.
The `audio` module streams interleaved
`Float32` PCM frames to the system audio output in a scoped `AudioOutput` device
(`output` and `play_frames`); it needs `AudioOutput`.

Official standalone packages live under [`packages/`](../packages/README.md)
and are declared in `blorp.toml` under `[dependencies]` rather than bundled in
the compiler: [`routing`](../packages/routing/README.md) for
`network/http_server`, [`postgres`](../packages/postgres/README.md), and
[`yaml`](../packages/yaml/README.md).

The library is ordinary Blorp under [`standard_library/`](../blorp/standard_library/).
`_base.brp` declares the builtin types `Int`, `UInt8`, `Int32`, `UInt32`, `Float`,
`Float32`, `String`, `Void` and `List`, the unions `Bool`, `Option`, `Result`
and `MathError`, and the `Equatable`, `Orderable`, `Hashable`, `Stringable`,
`Bitwise` and arithmetic traits. Only it may declare builtin types, apart from
`ChannelSender` and `ChannelReceiver`, which the `channel` module declares
beside `trait Sendable = builtin`.
`prelude.brp` is the implicit import of user modules, `_library_prelude.brp`
that of library modules, and the operation modules implement the traits and
provide functions, some with `builtin("label")` bodies that name a
compiler-known operation. Public API contracts live in each module's `---` doc
blocks (`blorp doc <module>`), indexed by the
[standard library README](../blorp/standard_library/README.md).

Only the standard library declares `builtin(...)` bodies. A user module,
dependency module, or test file that declares one, pure or impure, gets
"builtin `label` can only be declared in the standard library", with the help
to call the standard library function that provides it. A declaration is its label alone, `builtin("label")`: the compiler's
table gives each label's effect: none, for a pure label; a permission
(`Console`, `FileRead`, `FileWrite`, `Network`, `Certificates`, `Process`,
`Environment`, `Clock`, `Random`, `Terminal`, `AudioOutput`); an operation on a
lent resource handle or an unforgeable capability handle such as
`certificates.SystemTrust`; the fault of `process.fault`; or a scheduler
operation (`concurrency.simulate`, which runs its body on a scheduler of its
own, `concurrency.cancelled`, which reads the current task's cancellation, and
`tcp.accept_each`, which runs its handler on each connection's fiber). A second argument is refused. User
modules cannot import internal
`_`-prefixed library modules (except `_base`). Selecting a custom
`--library-root` explicitly trusts that library implementation.

Raw filesystem handle builtins (`fs.open_read`, `fs.next_lines`, `fs.close`,
`fs.read_chunk`, `fs.writer_begin`, `fs.writer_write_all`, `fs.writer_finish`
and `fs.writer_discard`) remain private library mechanisms; use the `files/`
modules instead.

The native chunk contract is `Int -> Result[List[UInt8], Int]`: it returns at
most 64 KiB, a short nonempty read immediately, and an empty list only at EOF.
Writer begin takes a String path and returns `Result[Int, Int]`; write-all takes
that private Int handle and a `List[UInt8]`, while finish/discard take only the
handle. All three return `Result[Void, Int]`. These operations are impure,
nongeneric, borrow their parameters, and produce fresh Result payloads. A
writer remembers its first write error and cannot publish after that failure.

The console builtins `console.write`, `console.write_error`, `console.flush`,
`console.read_line` and `console.read_exact` carry standard streams as bytes
under `Console` authority in the standard library. Each returns
`Result[_, Int]`, and its error is the `_native_errors` code (EISDIR is the
`IsADirectory` kind, any other errno is sent negated), not a raw errno. Write
takes a `List[UInt8]` and returns `Result[Void, Int]`, through the stdio buffer
that `print` shares, so their order holds; `flush` sends it. `read_line`
returns the bytes it consumed, a line with its LF or the last bytes before end
of input, so it is empty only at end of input and an empty line is `"\n"`;
`read_exact(count)` takes the count and returns up to that many bytes, fewer
only at end of input, never reserving the count, and reads nothing for a count
of zero or less. Once a read has returned the end of a FIFO or pipe, every later
read returns the end at once, so a second writer's bytes go unread; the end of a
file, or a terminal's ^D, is not final. Both reads share standard input's one
buffer, flush standard output before waiting for input so a prompt shows,
and drop bytes already read if the read then fails. The writes, the flush,
`string.print` and `string.print_error` all run under the SIGPIPE guard
`process.capture` uses, so a reader that has gone does not end the program
(console writes and flush report an error; `print` and `print_error` drop the
output). The guard is a SIGPIPE handler that does nothing, installed before the
first such write (unless the program inherited an ignored SIGPIPE). After it, no
SIGPIPE ends the program, whether from a write or from
`kill -PIPE`; programs it launches start with the default. `string.print` and
every console operation also close standard output at exit under that guard,
so the final flush cannot end the program. `terminal/run.run` and
`terminal/run.exit_interrupted` also flush standard output under the guard, and
close it at exit the same way.

The library exposes them as bytes under `console/`, one module per error
type:

- `console/output`: `print` and `print_error` for text lines,
  `print_inline` and `print_error_inline` for text without a newline, and
  `print_bytes(data: Bytes)`, `print_error_bytes(data: Bytes)` and `flush()`
  for bytes exactly as given, with no newline. Every name that writes to the
  console starts with `print`; the `files/` modules' start with `write`. They
  return `Void`: a write a closed pipe refuses is dropped, by design.
- `console/read_line`: `read_line() -> Result[Option[Bytes], ReadLineError]`
  gives the line without its LF or a CR just before it (a lone CR stays), a
  last line without an LF as it is, and `None` at end of input.
- `console/read_exact`:
  `read_exact(byte_count: Int) -> Result[Option[Bytes], ReadExactError]` gives
  exactly that many bytes; `Some` of the empty bytes for a count of zero or
  less; `None` when input ended before the first byte; and `Err(EndedEarly(n))`
  when it ended after `n`.

Both error unions have `IsADirectory` and `OtherOs(Int)`, with a `Stringable`
text. A language server reads its headers with `read_line` and its body with
`read_exact`, which share one input buffer.

### Wrapping an HTTP handler

There is no middleware mechanism: a handler is a function, so what runs around it is a
function that calls the rest of the work as `inner`. Write `inner` as `scoped`, since a
handler that holds the exchange or a `service` handle is a scoped callable. This one
times a handler of `serve_http` or of `serve_http_streamed`:

```blorp
func timed(inner: scoped () -> a) -> a:
    before = elapsed()
    result = inner()
    log_info("timed", { "nanoseconds" => integer((elapsed() - before).to_nanoseconds()) })
    result
```

### The language server

`blorp lsp` serves the Language Server Protocol on standard input and output,
for an editor to start; it takes no arguments, not even `--stdio`. The VS Code
extension in [`editor/vscode`](../editor/vscode/README.md) starts it. It
publishes each analysis's errors as diagnostics, as `blorp compile` would
report them, without needing `main`. Positions count UTF-8 bytes when the editor offers them and UTF-16 units
otherwise, and LF, CRLF and a lone CR each end a line. Embedded `path:line:column`
prefixes for read-only library diagnostics count 1-based Unicode
scalar values, matching `blorp compile`. The editor sends each open file's whole
text with every change.
Header field names are case-insensitive; repeating `Content-Length` ends the
session with a framing error even when its spellings differ in case.

Each open file is the root of its own program: the file, the modules it
imports, and the standard library built into
blorp, which every analysis reads, as `blorp compile` does. A library
declaration is a `blorp-library:` location, such as
`blorp-library:///console/output.brp`:
it holds the file's path below its root, percent-encoded, with no host. A
client may leave out the empty authority (`blorp-library:/console/output.brp`),
which names the same file. The server
serves these files with LSP 3.18's `workspace/textDocumentContent`, so it needs
a client that sends the `workspace.textDocumentContent` capability in
`initialize`; it then answers `capabilities.workspace.textDocumentContent` with
the scheme `blorp-library`.
The text never changes, so the server sends no refresh. A request for a URI
that is not a library file, or names none, gets error -32602
saying why. With a client that lacks the capability, definitions into the library
are `null` and references leave out its uses; nothing else
changes. The server writes no files. If the working directory cannot be read,
it says so on standard error and ends with status 3.
A file is analysed when it is opened, with the other open files' unsaved text
in place of their saved text. Edits are not analysed as they are typed.
Editing a file makes every program that read it stale. Opening or closing a
file makes stale only the programs that read other text for it than the text
it now has: the text it opens with, which replaces the saved text, or on a
close the saved text, which the server reads from the disk. A file that
cannot be read then stales every program that read it. So opening a file a
program read and closing it unedited, as an editor does around a jump to a
definition, costs only the opened file's own analysis. A stale program is
analysed again at its file's next request, so a burst of edits costs one
analysis.
When the editor can report files changed on disk, the server asks it to for
`**/*.brp`; such a change stales the programs that read the file, unless the
file is open, since its open text wins. A program that failed to load is
stale after any change, since a missing module may now exist, but not after
an open or close that leaves a file it read with the text it read. Every
analysis publishes its diagnostics again, so an edit's errors refresh at the
next request, which editors make as they colour the file. An open, edit, close or
change on disk that stales an open program other than the document's own makes
the server send the editor one `workspace/semanticTokens/refresh` request,
when the editor supports it, so that the importer's colours and errors update
without an edit of its own; the server ignores the editor's answer. A file
that several open programs report in shows the diagnostics of the one analysed
last; when that program stops reporting there, or its file is closed, the file
shows what the others last reported. An error inside the standard library is shown at the start of the open file, led by the file's
path below its root.
Modules that import the open file are not part of its program, so their errors
show only when they are opened themselves. The body of each `test func` of an open
file is checked, `mock` and `assert` included, whatever the file's name. Only a `test`,
a `test func` and the function values inside them may hold a `mock` block, as in
`blorp test`, so the editor and the compiler agree about every module.
The server ends with status 0 after `shutdown` then `exit`, and 1 for an
`exit` without `shutdown` or input that ends without `exit`.

`textDocument/definition` answers with where the name at the position is
declared, a position at a name's end counting as inside it: a local, a
parameter, a field, a variant, a type, a function, a trait's method, a
template (from its literals, and from its `text` and `holes` lines to the
function and the trait), or the start of the module an alias names. On a
declaration's own name it answers that declaration, and on a type built into
the language, such as `Int`, the
library location of the name in its `type Int = builtin` in `_base.brp`. A
call of a trait's method, its default or an implementation's, goes to the
trait's method. The answer is one `Location`.
`textDocument/references` lists every use of the name at the position, and its
declaration too when the editor asks; it groups the uses of an
implementation's type parameter across the implementation's methods. Both
cover only the open file's program, so uses
in a module that imports the file are not found, nor are uses in library code
the program does not call, which is not checked. While a file's program fails
to load or check, it is served from the last analysis of that program that
checked, as described below; a program that never checked has no
definitions (`null`) and no references (`[]`). A standard library file the editor opens, after a definition led there, is not
the root of a program: it gets the lexer's tokens and no diagnostics, no
definitions, no references, no hover and an empty outline. Built-in permission
names in `allow` and `disallow` headers have no declaration, so definition is
`null` and references are `[]`.

`textDocument/hover` shows markdown. On a function, constant, record, union,
trait, template, service or built-in type declared at module level, it shows the
declaration as written, from its first token after any annotation: a function
up to its result type, a constant without its value, a service header with its
derived `Name.start(...)` signature, and a record, union, trait or template
whole, with the comments among its members. A union hovered from another module
leaves out the variants that module cannot see. Then come the
declaration's documentation block, if it has one, and, for a function, its
purity, inferred required ambient permissions and internal `allow` permissions.
A method in an `implements` block has no declaration of its own, so its hover
names it instead (`pure func show`). Unreached impure library imports report
that their permissions are inferred when called rather than claiming none are
required. Built-in permission names (`Console`, `FileRead`, and so on) show
what they are. On other names or whitespace, hover answers `null`.

`textDocument/documentSymbol` answers the open file's outline: a flat list, in
source order, of its functions, records, unions, traits, constants, templates
and services, private ones included, and of its tests, each named by its
description. A `test func` has the detail `test func`, and a test `test` or
`pure test`. A template is listed as a function with the detail `template`, and
a service is listed as a module with the detail `service`.
Choosing an entry selects its name, or a test's description. No declaration's
extent is recorded, so nothing inside a declaration is listed: no method of a
trait or an implementation, variant or field. While the file's program fails to
check, the outline comes from its last analysis that checked, as definitions
do, and leaves out the declarations on changed lines; a file whose program
never checked has an empty outline.

`initialize` announces `textDocument/completion` with `.` as its trigger
character. The answer is one complete list that the editor filters as the word
grows, and each item replaces the word before the cursor. It holds:

- at a name, first the locals and parameters that the code at the cursor can
  read, then the names the open file's module can write (its declarations,
  its imports and aliases, and the names the prelude supplies; a template is
  offered as a function, since the protocol has no macro kind, and the
  quote is typed after it), then the
  keywords;
- after a value's `.`, its record's fields and the functions and trait
  methods that a call on it can reach. A call is inserted with its
  parentheses, with the cursor between them for an editor that reads
  snippets, or as `name` alone when an argument list already follows the
  word;
- after `alias.`, the names that module offers, its types and traits among
  them, but no template, which a dot cannot precede;
- after `Union.`, the variants the module may name: all of its own, and
  another module's public ones; after `Service.`, `start`;
- inside an `allow` or `disallow` header (before `:`, including parenthesized
  multi-line headers), all built-in permission names not already written in that
  header. Inside `Domain(...)` nothing is completed, because a gateway is
  written as a module path and function; inside a gateway's predicate, after
  `if` in `Domain(module/path.function if ...)`, value and member completion
  work as in any expression.

The keyword list includes `allow` and `disallow` (offered in any impure user
function body — including narrowing nested `allow` and standalone `disallow` —
when a probe succeeds) and omits the foundation-only `type` declaration and the
native-body marker `builtin`.

`assert` is offered only where a probe finds that one written at the cursor
would be accepted. That is at the start of a statement in a test, at any depth
and in its `allow`, `disallow` and `mock` blocks, and the same in a `test func`
that returns `Result[_, TestFailure]` or `Result[_, TestStop]`. It is not offered in a function value,
in a block whose value something takes, as in `x = if ready:`, or where no
statement starts, as after `x =`. The other keywords are offered there as
before.

`test`, which starts a test or a `test func`, is offered with the other words
that start a declaration, such as `record` and `trait`. Like them, it is
offered wherever names are, not only where a declaration can start.

A completion does not wait for the program to be analysed. The locals, a
value's members and the module's names come from a probe: the open file's
text, with the word at the cursor as a hole, checked as far as the cursor. The
probe checks the function that holds the cursor first, and it stops at:

- an unknown name or another error earlier in the same function;
- a declaration error, or a module that does not load;
- a cursor inside a constant's initializer;
- a member of a callable parameter, such as `callback.`, or of a declared
  function's name, such as `helper.`.

Then a name offers the module's names from the program's last analysis that
checked, even a stale one, and the keywords, and a value's `.` offers nothing.
An alias's names and a union's variants always come from that analysis, so in
a file that has never checked, `alias.` and `Union.` offer nothing. Inside
a lambda, an enclosing function's `var` is not offered, since the lambda
cannot read it. Inside a pure lambda or a concurrent task, an enclosing
function's resource, or in a task a scoped callable, may be offered, with
its members, although capturing it is an error that compiling reports. In a
pure function or a pure lambda, no impure function or trait method is
offered. In an impure body, direct impure builtins whose ambient permissions are
unavailable in the enclosing permission scope (such as `print` in `main` outside
`allow`, or inside an unrelated `allow` or `disallow`) are omitted from value
member completions, while impure helper functions and trait methods stay
offered. A member is offered by the rule a call uses: a
function whose receiver or bounds cannot fit the value is left out. A typed
lambda in the value (such as `map` with `-> Type`) fixes the value's type before
members are read, while a value whose type is still not known offers no call.
Inside an inline lambda body whose parameter types are already known, completion
still offers the parameter's members even before a return type is written. Nothing is
offered in a comment, a string, a number or an import block, in a line's
indentation before its last space, inside an operator such as `>=`, at the `|`
that starts a pipe String, after a word that declares a new name (`func`,
`var`, `for`, `record`, `union`, `trait`, `type` or `as`), or past a place
where the text stops lexing. Other places that declare a name, such as a
parameter or a record's field, get the list anyway.

The server colours a file through `textDocument/semanticTokens/full`, with
only the protocol's standard token types and modifiers. Keywords, comments,
strings, numbers and operators are coloured by the lexer. A name is coloured
by what it resolved to: a `function`; a `method`, of a trait or an
implementation; a `type`; a trait, as an `interface`; a field, as a
`property`; a variant or built-in permission name, as an `enumMember`; a
`typeParameter`; a `parameter`;
a local or a constant, as a `variable`; a module alias, as a `namespace`; or a
template, as a `macro`, in its declaration, its literals and an import list.
A template literal's quote is a string.
A declaration has the modifier `declaration`, an immutable binding or a
constant `readonly`, anything the standard library
declares or the language builds in `defaultLibrary`, and a `---` block `documentation`. A string with
values in it is coloured in pieces around each `${…}`, and a token that spans
lines is sent once per line. A file whose program never checked gets only the lexer's tokens, and a file
that does not lex gets those before its first error. The names in an import path (its `..` and `/` are
operators), a module alias where it is declared, the words `fixed`,
`methods` and `concurrent`, and a trait requirement's parameters are not
coloured. The contextual `first` block head and its `timeout` clause, a loop
header's `index`, and the
`test` that starts a test or a `test func`, are coloured as keywords from their
parsed spans; ordinary bindings with those names keep their resolved name's
colour.

While a file's program fails to load or check, the server keeps answering from
the last analysis of that program that checked, so editing a file does not
turn its colours off or stop definition requests. The diagnostics are always
the latest analysis's. The file's lines are compared with their text in that
analysis by a line diff (Myers' algorithm, after the common first and last
lines are trimmed): a name on an unchanged line keeps its colour, and its
definition and references move to where the line is now; a name on a line that
was inserted, deleted or edited is plain, and a definition or reference there
is `null` or left out. This holds for every file the analysis read, each by
its own text: an open document's, else the text the latest analysis read, else
the text of the checked analysis, unless the server has been told that the
file changed on disk since, when nothing is answered into it. Library files
never change. When more than 512 lines are inserted and deleted at once (an
edited line counts as two), the diff gives up and every line between the
unchanged first and last lines counts as changed until the program checks
again, which replaces what was kept.
