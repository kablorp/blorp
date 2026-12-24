# Blorp

Blorp is a pure-by-default functional language with algebraic data types,
pattern matching, traits and value semantics. Its compiler is written in
Blorp, compiles itself and emits C. Memory is managed by reference counting:
there is no garbage collector and no shared mutable state.

The compiler is in [`src/`](src/): `main.brp` dispatches each command to its
folder (such as `compile/`, or `format/` with the formatter), and `common/` holds
what the commands share (the front end, the analysis and code-generation
phases, and command-line reporting). Programs compile
against [`standard_library/`](standard_library/), whose
[README](standard_library/README.md) owns its API contracts and whose unit tests
live beside their modules as `*.test.brp` files. Remaining compiler, e2e and
tooling tests are in [`test/`](test/), and [`grammar.ebnf`](grammar.ebnf) is
the formal grammar.
This file defines the supported language, the commands that build and test
it, the compiler's architecture and its measurement tools. The rules for
working on the compiler are in [AGENTS.md](AGENTS.md).

## Building and running

Every command runs from the repository root.

```sh
make -C blorp                  # build blorp/build/blorp and blorp/build/blorp-test from the seed
make -C blorp example          # compile, build and run test/test_compile/fixtures/return/zero.brp
```

The `blorp` command (`blorp/build/blorp`) has the commands
`compile`, `run`, `test`, `format`, `lsp` and `help`. `compile` takes the input and where to write the
C; the standard library is built into the binary:

```sh
blorp/build/blorp compile input.brp -o output.c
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
`blorp compile --program NAME [-o OUTPUT.c]` builds `[programs.NAME]` declared
in `blorp.toml` in the current directory (defaulting `-o` to `NAME.c`),
enforcing the program's `restrict_to` ceiling and its pinned dependency ceilings.

`blorp run [--cc PATH] [--release] [--library-root DIRECTORY] [--packages-root DIRECTORY] INPUT.brp [ARGUMENT ...]`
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

`blorp test [--target NAME] [--filter TEXT] [--list] [--verbose] [--timeout SECONDS] [--exclude PATH]... [--no-cache] [--cc PATH] [--release] [--library-root DIRECTORY] [--packages-root DIRECTORY] [PATH ...]`
runs the tests of the `.test.brp` files that it is given, finds, or resolves from
`blorp.toml` ([Choosing tests](#choosing-tests)). With `--target NAME`, it runs
`[tests.NAME]` from `./blorp.toml` with its declared `paths`, `dependencies`, and
`restrict_to` ceiling; with neither `--target` nor `PATH`, it runs every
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

`blorp doc [--private] [--check] [--undocumented] [--json] [--library-root DIRECTORY] [--packages-root DIRECTORY] [NAME ...]`
prints the documentation of the library, packages and your own code as Markdown,
or with `--json` as one JSON document ([Documentation](#documentation)).
`--check` and `--undocumented` print no page: they report, as diagnostics,
blocks that describe nothing, links that point nowhere and what has no
documentation, and exit 1 when they report something. A usage error, such as a
name that is not there, is 2; a module of yours that cannot be read is 3, and
one that does not parse is 1, with its diagnostic. Every NAME is shown, and the
status is the highest any of them had.

`blorp help` and `blorp help COMMAND` print each command's options.
`--library-root DIRECTORY` compiles against that directory's library instead of the
embedded copy, as the tests and the compiler's own build do; passing `--library-root`
alone disables packages unless `--packages-root DIRECTORY` is also given.
`--packages-root DIRECTORY` compiles against first-party packages in that directory
instead of the embedded copy; the library and packages roots must not overlap.
The embedded copies are the text of `blorp/standard_library` (and any embedded
first-party packages) at the last `make -C blorp compiler`; diagnostics name their
files `<standard library>/list.brp` and `<packages>/<pkg>/src/<pkg>.brp`.
The exit status is 0 on success, 1 when the code needs fixing (a diagnostic, a
file that does not parse, a file `--check` would reformat), 2 for bad usage, 3
when a path could not be read or written, and 4 for a fault in blorp itself.
Every error has a
source location, an explanation and a help line. A rejected program writes no
C and leaves an existing output file as it was. Programs that use Float need
`-lm`, and programs that use `print`, `print_error`, console, process,
terminal, filesystem, audio or concurrency natives need `-lpthread`. When
linking `blorp compile` output manually for a program that uses audio, also
pass `-framework AudioToolbox` on macOS (or `-ldl` on older Linux). One that
imports `network/http_client` needs `-framework Security -framework CoreFoundation`
on macOS, even if it only fetches plain `http`. The C's first lines name the
frameworks it needs, and `blorp run` and `blorp test` pass them automatically.
`BLORP_CC` selects the C compiler `make` uses (default `clang`).

```sh
make -C blorp test             # build the test compiler, run components and e2e
make -C blorp test-e2e         # e2e only, with the test compiler already built
make -C blorp test-e2e-platform   # e2e's runtime, OS and platform suites only
make -C blorp test-e2e-language   # e2e's language fixtures only
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=blorp/standard_library/json.test.brp
make -C blorp test-runtime-tsan   # threaded runtime races under ThreadSanitizer: Clang, test compiler built
```

`make -C blorp test` links the test compiler, `blorp/build/blorp-test` (the C of
`blorp/build/blorp` with memory diagnostics), and runs the component suites and
native end-to-end cases with it. Every test target runs that build, and
`make -C blorp compiler` links it too. The components and each e2e group run
as `TEST_SHARDS` drivers at once, 4 by default: the first prints as it goes,
and the others' logs, in `blorp/build/test-shards/`, follow it. `TEST_SHARDS=1`
runs one driver. [`AGENTS.md`](AGENTS.md) owns
the test layout and gates; [Tests](#tests) describes the test files.

### Formatting

`blorp format` puts source files in the one canonical layout:

```sh
blorp/build/blorp format                               # every .brp file under the current directory
blorp/build/blorp format blorp/src blorp/src/main.brp  # directories and files, rewritten in place
blorp/build/blorp format --check blorp/src             # report, change nothing
blorp/build/blorp format --exclude blorp/test/test_format/fixtures blorp/test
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
files are still processed. A bare `blorp format` from the repository root would
also rewrite sources that are unformatted on purpose (the layout fixtures'
inputs and a few must-fail fixtures): format the files you changed, or run
`make -C blorp format-check`, which checks the roots with the exclusions
listed in `blorp/Makefile`. Formatting reads a file on
its own, so it need not type-check. Patterns, types and declaration header lines never break, so
a comment inside one stops the formatter, which says where and leaves that
file unchanged; move the comment above the line. `make -C blorp test` runs that
check first, and `git config
blame.ignoreRevsFile .git-blame-ignore-revs` hides the commit that applied the
formatter from `git blame`.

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
blorp/build/blorp doc                                   # each library and package module, with its first paragraph
blorp/build/blorp doc url                               # a library module: its text, then each public declaration
blorp/build/blorp doc url.to_url                        # one declaration
blorp/build/blorp doc ./src/orders                      # your folder: its README.md, then its modules and subfolders
blorp/build/blorp doc ./src/orders/pricing              # your module; ./src/orders/pricing.brp also works
blorp/build/blorp doc --private ./src/orders/pricing    # with its private declarations
blorp/build/blorp doc --check ./src                     # blocks and links below src/ that point nowhere
blorp/build/blorp doc --undocumented                    # what in this directory has no documentation
blorp/build/blorp doc --json url ./src/orders/pricing   # the same facts as JSON, for tools
```

Each module is lexed and parsed on its own, so a program that does not
type-check still has documentation. A declaration is shown as written: a
function up to its result type, a constant without its value, and a record,
union or trait whole, with the `--` comments above its members, which is how
members are documented. Without `--private`, a union leaves out the variants
other modules cannot see. A library name that is not there names the modules
that declare it (`blorp doc parse_int` suggests `blorp doc string.parse_int`),
and a path written without `./` is shown with it.

A folder's page is its `README.md` as written, then each module in it and each
subfolder with a module or a README below it, a subfolder with `/` after its
name, each with the first paragraph of its text. A subfolder's text is its
README, whose first paragraph comes after the `#` headings at its top. `blorp
doc ./` shows the current directory's page. Sibling `.test.brp` test files are
skipped when listing folders, scanning `--library-root` or `--packages-root`,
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
library and package module. A declaration NAME gives its module with only that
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
          "documentation": "The price after `discount`, never below zero."
        }
      ]
    }
  ]
}
```

It is printed on one line. A module's name is written as `blorp doc` reads
it, and its imports as they are written. `kind` is `type`, `function`,
`trait`, `union`, `record` or `constant`; `line` counts from 1, at the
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

Identifiers are ASCII letters, digits and `_`, not starting with a digit.
[`grammar.ebnf`](grammar.ebnf) lists the reserved words; declaring one reports
"`match` is a reserved keyword and cannot be used as a name". `fixed`,
`methods`, `tail_recursive`, `concurrent`, `first`, `timeout`, `private_create`,
`test`, `template`, `and`, `or` and `not` are ordinary names. `concurrent` and `first` head blocks
only before `:` and a line end; `timeout(...)` directly inside `first:` is
its deadline clause; `template` starts a declaration only before a name.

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
or an `Int`. Leading zeros don't count: `0x00FF` needs 8 bits. In a signed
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
[arithmetic fixtures](test/test_compile/fixtures/arithmetic/all.brp)). The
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

`Int` and `UInt8` implement the prelude's `Bitwise` trait: `bit_and`,
`bit_or`, `bit_xor`, `bit_not`, `shift_left` and the logical `shift_right`,
which fills with zeros whatever the sign. They are methods, not operators, as
in `state.bit_xor(state.shift_right(30))`, and code bounded by `t: Bitwise`
takes either width. An Int works on its 64 two's-complement bits and a UInt8
on its 8. Every operand is defined: a shift count outside 0 to 63 for an Int,
or 0 to 7 for a UInt8, gives 0, as shifting every bit out would.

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

A sequence of bytes is `Bytes`, in the [`bytes` module](standard_library/README.md#bytes).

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
template can be named `raw`.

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

The declaration holds exactly a `text` line and then a `holes` line, and
each of these rules is its own error:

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
`enumerate`, `sum_ints`/`sum_floats`/`sum_int32s`/`sum_float32s`, `any`, `find`,
`sort_by` and `contains`, are in the
[standard library README](standard_library/README.md).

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
`non_empty_list`; see
[standard_library/README.md#non_empty_list](standard_library/README.md#non_empty_list).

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
`==`, as the [two-file example](test/test_compile/fixtures/records/audio_use.brp)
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
`match (left, right):` matches a tuple directly. `(Int, String) -> Int` is a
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
still report a constructor field count mismatch. A generic constructor function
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
[recursive fixtures](test/test_compile/fixtures/recursive/all.brp), is inline.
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
example](test/test_compile/fixtures/variants/signup.brp); without one it is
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
example](test/test_compile/fixtures/variants/validate_use.brp), while any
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

It has exactly one variant, private by its mark or, in a `private resource
union`, through its union, with exactly one payload, and no type parameters;
any other shape is one error. Only its module builds or reads one, by
`match`: another module's `match` is rejected ("Reader can
be matched only in module ./reader"), and a resource has no `==`. Its one
payload is the handle, so it is stored as that payload.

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
List or an ascending, end-exclusive Int range `low..high`; the iterable or
both bounds are evaluated once, low first, and an empty or reversed range runs
nothing. Each iteration binds a fresh immutable item (or `_`). `break` and
`continue` act on the nearest loop and stand alone on their line; they cannot
appear in an `if` or `match` used as a value, or in a lambda outside its own
loop. A loop's assignments to an enclosing `var` are visible after it.

#### Tail recursion

`@tail_recursive`, on its own line directly above a function, guarantees that
direct self calls in tail position run as a loop with constant C stack. It
goes above `private` too, and nothing else shares its line:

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
[accumulator fixture](test/test_compile/fixtures/tail_recursion/accumulator.brp).

### Option, Result and propagation

`Option[a]` is `Some(a)` or `None`; `Result[value, error]` is `Ok(value)` or
`Err(error)`. Both are ordinary unions in `_base.brp`. The prelude supplies
their types and constructors, and the methods of the `option` and `result`
modules, such as `map`, `and_then` and `get_or`. These are described in the
[standard library README](standard_library/README.md).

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
`terminal.read_input` and `terminal.run` take the console one fiber at a time,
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
| `for item in items` | `for iterable must be a List or an Int range` |

When no import or keyword suggestion applies, `no method X for T is in scope`
also adds a note listing `T`'s methods currently in scope (for example,
`ParallelList[Int] has methods in scope: map, filter`).

Call a List's methods on the result of `parallel`. Every callback must be
pure whatever calls it: `items.map(read_text)` is rejected with "map needs a
pure function: read_text is impure" and the help "use a for loop for impure
work", and `items.filter(shout)` likewise names `filter`. For impure work over
a List on fibers, use `concurrently` (below). A callback may be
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

#### Bounded fan-out over a List (`concurrently`)

Blorp has three ways to run work concurrently:

- **`concurrent:`** runs a fixed set of named, possibly heterogeneous tasks side by side.
- **`parallel`** runs a pure `map`/`filter` pipeline over a `List` on the thread pool for CPU-bound work.
- **`concurrently`** runs impure work over a `List` on cooperative fibers with an explicit concurrency bound (a plain `for` loop is always sequential).

The prelude provides `concurrently` and `ConcurrentList` (with its `map` and `each` methods), so a program imports nothing, and a `List`'s own `map` is not hidden because each resolves by its receiver. Because the prelude provides it, `concurrently` cannot be the name of a program's function, binding or parameter ("`concurrently` is provided by the prelude, so a binding cannot use it"):

```blorp
func load(item: String) -> String:
    "loaded:${item}"


func main() -> Int:
    allow Console:
        results = ["a", "b", "c"].concurrently(2).map(load)
        results.concurrently(2).each(print)

    0
```

`values.concurrently(limit)` is pure and returns a `ConcurrentList[t]` carrying `values` and its concurrency bound `limit`. A `ConcurrentList` offers two methods:

- `map(transform: (a) -> b) -> List[b]` runs `transform` on every item using at most `limit` worker fibers at once, allocating its result `List` once and returning results in the order of the input.
- `each(action: (a) -> Void) -> Void` runs `action` on every item for its side effects using at most `limit` worker fibers at once, without allocating a result `List`.

Other `List` methods do not exist on `ConcurrentList` (calling `.filter(...)` or `.length()` reports `no method ... for ConcurrentList[...] is in scope` with the note `ConcurrentList[...] has methods in scope: map, each`); call `List` methods on `map`'s result instead. `ConcurrentList.Underlying` is private to `concurrent_list`, and the underlying natives `concurrency.fiber_map` and `concurrency.fiber_each` (authority `scheduler`) are private to the standard library.

Key rules for `concurrently`:

- **Limits below 1 act as 1.** Passing `0` or a negative `limit` runs items one at a time in order without spawning worker fibers.
- **Nested calls multiply fibers.** Each `concurrently` call keeps its own limit, so nesting `concurrently(8)` inside `concurrently(8)` can run up to 64 worker fibers at once.
- **Cancellation runs every element.** Inside a cancelled `first:` branch (or a branch cancelled mid-flight), `concurrently` still runs every element of the input (observing `cancelled() == True` once cancelled), so cooperative callbacks can exit early and returned results may be cut short.
- **Permissions and resources.** `concurrently` itself needs no permission; `map` and `each` require their callback's permissions (and any permissions of callables stored in the input list) at the call site, and returned closures from `map` keep their permissions. Callbacks cannot capture lent resources.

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
clause is written after a branch. It needs `Clock`; a block without a
deadline needs only its branches' permissions. An `Int` is refused with
"the deadline is a Duration, not Int" and help to import `seconds` or
`milliseconds` from `time` and write e.g. `timeout(seconds(30))`. There must be at least one branch and at most one
deadline. A callable named `timeout` in scope is refused beside the clause;
rename it so the line's meaning is clear.

A branch is one impure expression. Move several steps into a function and
call it. Pure work belongs in `concurrent:`, since it cannot cooperate with
cancellation. Branches cannot capture scoped callables or mutable bindings, and
inherit the enclosing permission scope. A `first:` stands only as a binding's
value or a body's last expression; bind its result and match it to handle
`Timeout`.

A `first:` branch may capture a lent `Terminal` or `Listener` for at most one direct
call to `terminal.read_input`, `keys.read_events` or `tcp.serve`, outside any loop,
with pure surrounding evaluation:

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
`concurrent:` and `concurrently`, remain refused.

`serve` is how a program serves on a listener it was lent, such as the free port
`with_listener_on_any_port` opens. Read `listener.local_port()` before `first:`,
then race `listener.serve(...)` against a deadline or a client, and the serve ends
when another branch wins. A `serve` branch may use `http_handler(...)` as its
handler, since it is pure, and two branches may serve one listener. `serve` runs
the handler on other fibers, so a handler that captures a resource or a scoped
callable is refused, naming what it captured: open what the handler needs inside
it, or pass it plain values. A stored closure or a scoped parameter passed as the
handler is refused as scoped, since the checker does not know what a stored
closure captured.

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
| `terminal.run` | Kills only the child's own PID (leaving grandchildren and the shared process group untouched) and returns `Ok(RunExit.Cancelled)`. In an already-cancelled task, starts no child and returns `Ok(RunExit.Cancelled)`. |
| `console/read_line.read_line`, `console/read_exact.read_exact` | Return `Ok(None)` (end of input) when cancelled while waiting or while another task holds console admission, keeping any partial input for the next reader. Input already buffered when admission is free is still delivered. |
| `terminal.read_input` | Returns `NothingYet` without consuming pending bytes or wake events; if cancelled after bytes or a `Resumed`/`Resized` event arrived, restores them so nothing is lost. In an already-cancelled task, flushes nothing and returns `NothingYet` immediately. |
| Non-regular file reads in `files/read` (`read_text`, `read_bytes`, `fold_lines`, `read_chunk` on pipes, FIFOs, terminals, character devices, sockets) | End at the cut without adding a cancellation error, dropping any cut-off trailing UTF-8 character at the cut: `read_text` returns `Ok` of the whole characters read so far, `read_bytes` returns `Ok` of the bytes read so far, `fold_lines` folds the completed lines plus any unfinished line and stops, and `read_chunk` returns `Ok(None)`. |
| `time.sleep`, `time.sleep_until` | Wake immediately and return `Void`. |
| `network/dns.lookup` | Fails with `LookupError.Cancelled`. The system's lookup goes on in its own thread, which gives its place back when it ends. |
| `network/http_client.send` | Its lookup, connect, certificate check and receive end with `HttpError.Cancelled`: at once when nothing is arriving, and by the timeout at the latest while bytes keep coming, since bytes already buffered are read first. Its request's send is not cancellable and runs to its timeout. |
| `network/tcp.with_connection`, `network/tcp.receive` | `with_connection` fails with `ConnectError.Cancelled` (passed to `on_error`) if connecting must wait; `receive` returns `Ok(Received.Cancelled)` when nothing is buffered (`Chunk` and `EndOfInput` already buffered are delivered first). |
| Other blocking natives (`print`, `print_error`, `console/output` writes and `flush`, regular-file reads, file writes and directory operations, `network/tcp.send`, `network/tcp.discard_input`, terminal scope entry/leave, `audio` waits) | Not cancellable: each runs to completion (or its own timeout, for `send` and `discard_input`). |

A branch that computes directly on its fiber without waiting, or waits in a
non-cancellable native, can delay the whole block past its deadline (pure pool
work — `parallel` and pure `concurrent:` blocks — lets the deadline fire and
other branches run, while still running to completion before `first:` returns).
Children launched by a program with
fiber blocks (`process.capture`, `process.output`, `terminal.run`) have their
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
runs its body where it is called, so the call needs the body's: without
`allow Clock:` it is refused with "`simulate` requires permission `Clock`,
which is not allowed here". It is impure, so neither a pure function nor a
constant can call it. The natives a body calls, such as the console's reads,
still run as jobs on real helper threads, and console users are admitted one
at a time, in the order they asked.

#### Limits

The pool's threads, and the fibers that impure tasks run on, have these
practical limits, measured in
`CONCURRENCY_PLAN.md` at the default stack limit, `RLIMIT_STACK` (`ulimit -s`)
of 8 MiB, which sets each stack's size:

- **Carrier threads.** Outside `simulate`, fibers run across `BLORP_THREADS`
  carrier threads (one per online processor when unset, up to 64), stealing
  ready fibers from each other so concurrent fibers run in parallel across
  cores. Each fiber still runs cooperatively between waits, `BLORP_THREADS=1`
  and `simulate` run fibers on one thread, and data-parallel pure work still
  belongs in a `parallel` pipeline or pure `concurrent:` block
  (`POLLER_AND_CARRIERS_PLAN.md`).
- **Stack reservation.** A pool thread's or fiber's stack follows the process
  stack limit, bounded by the platform's minimum and an 8 MiB ceiling and
  rounded to whole pages. It sits behind a 64 KiB guard; only touched pages are
  committed: a parked fiber holds about 16 KB on macOS arm64, and about 8 KB on
  Linux arm64, half of it page tables ("Landing 4b results"). A frame larger
  than the guard stops at it only when the C build probes the stack, as the
  build commands above do.
- **Linux's map count.** Each live fiber holds two memory mappings, so Linux's
  default `vm.max_map_count` of 65,530 allows about 32,700 live fibers; past it,
  starting one stops the program with a message that names the limit
  ("Landing 4b results").
- **The stack cache.** Each active carrier keeps a local cache of up to 16
  ended fiber stacks and flushes it back into the shared 64-stack global cache
  (unmapping overflow) whenever the carrier idles or an outermost block ends,
  so idle address space stays bounded at 64 stacks (at most 512 MiB).
- **The helper pool and readiness poller.** TCP waits park on a shared
  `kqueue`/`epoll` readiness poller without holding a helper thread. Other
  blocking natives (files, the console, processes, DNS, TLS certificate checks)
  run on helper threads, at most 16 bounded jobs at once. Each helper
  holds two descriptors, and helpers retire after ten idle seconds
  (`FIBERS_PLAN.md`'s "5c2 results"). Since a burst still starts a helper for
  each waiting job, a program with fiber blocks raises its soft limit on open
  files to its hard limit when it starts (on macOS, to `kern.maxfilesperproc` at
  most), and more fibers can wait on a `capture` at once than macOS's default
  soft limit of 256 would hold. Each child process it launches
  (`process.capture`, `process.output`, `terminal.run`) has its soft
  `RLIMIT_NOFILE` restored to the program's starting soft limit. A helper that
  still cannot start stops the program with "error: cannot
  start a blocking helper: pipe failed: Too many open files" ("Landing 4c
  results", `FIBERS_PLAN.md`'s "5c1 results").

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
`a + -b`. Int, Int32, Float and Float32 implement all of these traits, and UInt8 all but
`Negatable`. `power` is reserved like `add`, so a free function cannot be named
`power`. String implements `Equatable`, `Orderable` and `Addable`, and List implements
`Equatable` and `Orderable`. A type without an
implementation reports, for example, "receiver does not implement Orderable".
`Stringable` means only that a value can be converted to a String, with no
rule about human or program text. Int, UInt8, Int32, Float, Float32, String and Bool implement it,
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
automatic. It is never derived; Int, UInt8, Int32, String, Bool and List of Hashable implement it.

#### Sendable

`Sendable`, imported from the `channel` module, is the trait of a type that
holds no function, at any depth. Check derives it as it derives automatic
equality: Int, UInt8, Int32, Float, Float32, String and Void are Sendable; a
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
`serve`, which may keep their body, may not. The blocks that open channels and
hand out their ends are not supported yet.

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

This is [`import/basic`](test/test_compile/fixtures/import/basic/main.brp); it exits 42.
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
  through UFCS.
- `module: Shape methods` makes the module's functions on `Shape` available
  through UFCS when `Shape` is already visible, without importing it.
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
`make -C blorp test` checks every library body.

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
import of it or by a library path, the help names its methods import, here
`import path: Path methods`. A module is loaded only when some module imports
it; where none does, the help is the general one, to use a value of a declared
receiver type or import a function accepting it, and when no import or keyword
suggestion applies and the receiver has methods in scope, a note lists up to
eight of them (`T has methods in scope: ...`).

The [prelude](standard_library/prelude.brp) is the implicit import of user
modules; library modules have their own, below. User modules receive its
selections: the base types (`MathError` by type name alone), `Bool`, `Option`
and `Result` with their constructors, the operator traits, `Bitwise`,
`Equatable`, `Hashable`, `Stringable`, `Dict`, `parallel` and `ParallelList`,
`concurrently` and `ConcurrentList`, the module alias `debug`
(`debug.log` and `debug.to_string`), the console functions `print`,
`print_error`, `print_inline` and `print_error_inline`, the generic `max` and
`min` of any `Orderable`, and the methods of Bool, Int (including `to_uint8`,
`to_int32`, `to_float`, `to_float32` and their clamped/wrapped forms), UInt8,
Int32, Float, Float32, String (including `parse_uint8` and `parse_int32`), List,
Option and Result. So
`(42 + 1).to_string().length()`,
`args.get(1).get_or("none")` and `done.not()` need no import. Other direct
calls need named imports: console text output is in the prelude, while byte
console I/O, files, processes, the environment, random seeds and the clock are
explicit imports. A user
module cannot declare `debug`, `print`, `print_error`, `print_inline`,
`print_error_inline`, `max`, `min`, `parallel` or `concurrently` ("max is provided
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
first-party packages. Instead, every library module receives the `methods`
selections of [`_library_prelude`](standard_library/_library_prelude.brp): the
methods of Option, Result and Bool, without their names. The modules
`_library_prelude` imports (`option`, `result` and `bool`) do not receive it,
since it is built from them. If one of them imported another library module, it
would close a cycle through `_library_prelude`, which is rejected like any
other. No module may import `_library_prelude` ("_library_prelude cannot be
imported explicitly"), and it cannot be an application root. User and
standard library modules may import the foundation module as `_base`.

First-party packages live under `blorp/packages/<pkg>/src/` and share the bare
import namespace (`import: <pkg>` resolves `<pkg>/src/<pkg>.brp` and
`import: <pkg>/<sub>` resolves `<pkg>/src/<sub>.brp`, omitting `src/` and
forbidding redundant `<pkg>/<pkg>` or top-level name collisions with
`standard_library/`). Package modules receive the prelude automatically and
cannot import `_base`, `_`-prefixed internal standard-library modules, user
modules, or another package's `_`-prefixed internal modules; they also cannot
use `allow` or `disallow`, nor declare standard-library OS builtins. Any file
outside `<pkg>/src/` (such as `<pkg>/examples/*.brp`) is an ordinary user
module and is excluded from compiler embedding.

Third-party dependencies are pinned once in `blorp.toml` under `[dependencies]`
(`from` + required `hash = "sha256:..."`, or local `path` + optional `hash`, plus
`restrict_to` defaulting to `[]`) and enabled per target via `dependencies = [...]`
under `[programs.<name>]` or `[tests.<name>]`. Each dependency resolves under
`<dep>/src/` with the same bare-import convention as packages (multi-version
aliases import `<alias>/<module>`), receives the prelude automatically, and cannot
shadow standard-library or first-party package names, import `_base`, internal
modules of other roots, user modules, or other third-party dependencies, declare
any `builtin(...)`, declare a `test func`, or use `allow`, `disallow`, or `mock`:

```toml
[dependencies]
json_utils = { path = "vendor/json_utils" }
sdk_v1 = { from = "vendor/sdk-1", hash = "sha256:...", restrict_to = ["Network"] }

[programs.app]
entry = "src/main.brp"
restrict_to = ["Console", "Network"]
dependencies = ["json_utils", "sdk_v1"]

[tests.unit]
paths = ["tests/unit"]
dependencies = ["json_utils"]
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
`dict` come through an import. Int, UInt8, Int32, String, Bool and Lists of keys are keys and
Float and Float32 are not. A key type writes `Hashable` (and `Equatable` unless it is
automatic); `Hashable` requires `Equatable`, so nothing else is needed.

`{}` is an empty Dict whose types come from the expected type; without one it
is rejected with "an empty Dict needs its type". `{k => v, ...}` builds a Dict
in written order, each key before its value, so a repeated key keeps its first
position and its last value. `set` keeps an existing key's position, and
`keys`, `values` and `entries` list in insertion order. There is no `for` over
a Dict. The full contract is in the
[standard library README](standard_library/README.md#dict).

For unique `Hashable` values without associated entries, import `set` for
`Set[t: Hashable]`: an insertion-ordered hash set with `empty`, `with_capacity`,
`from_list`, `insert`, `remove`, `contains`, `length`, `is_empty`, `to_list`,
`merge`, `intersect`, `difference`, `symmetric_difference`, `is_subset`,
`is_superset`, `is_disjoint`, and order-independent `Equatable` (see the
[standard library README](standard_library/README.md#set)).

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

Blorp has twelve permission names: `Console`, `Terminal`, `FileRead`,
`FileWrite`, `Network`, `Process`, `Environment`, `Clock`, `Random`,
`AudioOutput`, `AudioInput`, and `Foreign` (`AudioInput` and `Foreign` are
reserved for future operations).

- **`allow P1, P2:`** (or multi-line **`allow (...):`** with a space before `(`
  and optional trailing comma) grants the listed coarse domains or checkable
  operation gateways (`allow Network(tcp.with_connection):`) to its indented
  block. An operation is named as the module's own imports name it:
  `with_connection` once imported, or `tcp.with_connection` through a module
  alias. Diagnostics and `restrict_to` in `blorp.toml` spell it with its module
  path, `network/tcp.with_connection`, which `allow` does not accept, so a
  diagnostic's help for a missing permission names the domain
  (`allow Network:`). An `allow` may appear as a statement, a binding or `?=`
  right-hand side, an `if` or `match` branch, or a function body's final
  value. With `?=` propagation, the permission applies only to the right-hand
  expression, not to the statements that follow it.
- **Narrowing nested `allow` (no escalation)**: inside an enclosing `allow` or
  `disallow`, an inner `allow B:` replaces the active allowed set with `B`,
  requiring `B` to be a subset of the enclosing effective permissions and
  disjoint from any enclosing `disallow`. Across calls, calling a helper whose
  body uses `allow B:` enforces the exact same rule.
- **`disallow P1:`** (or **`disallow (...):`**) is coarse-only (it accepts only
  the twelve domain names, never gateway sub-items; use a nested `allow` to
  whitelist specific gateways), standalone (valid outside any `allow`, in `main`
  or helpers while letting unrelated permissions keep flowing from callers), and
  idempotent. Inside its block it forbids direct calls, callbacks, trait calls,
  nested `allow`, and transitive `allow` for the disallowed domains.
- **Flat operation gateways**: public functions returning `Result` in standard
  library and first-party package modules may declare a flat gateway for a
  single domain via `_ ?= check_permission(Domain, target, denial)` or
  `builtin("label", Domain, deny = expr)`. Transitive private helpers in that
  domain seal into the gateway while cross-domain effects and callback
  requirements stay visible; a gateway may not call another distinct public
  gateway in the same domain, and thin wrappers inherit the underlying gateway
  automatically. The check is the gateway's first statement, so it runs
  before anything else. Its target names the parameters a predicate receives
  (below): one parameter, or a tuple of distinct parameters, none of a type
  parameter's type or a resource; a `deny =` gateway's predicate receives all
  of its parameters. Its denial is built with pure functions, because it is
  what a refused call returns. A gateway cannot be `@tail_recursive`, since
  each of its calls is checked once: check in a gateway that calls a private
  `@tail_recursive` helper instead.
- **Runtime predicates**: `allow FileRead(read_text(in_etc)):` lets
  `read_text` run only when `in_etc`, a `pure` function of the gateway's
  target that returns `Bool`, returns `True`. A refused call returns the
  gateway's denial without running its body, so a refused read never opens
  its file:

  ```blorp
  import:
      console/output: print
      files/read: ReadError, read_text
      path: Path, to_path
  pure func in_etc(path: Path) -> Bool:
      path.to_string().starts_with("/etc/")
  func main() -> Int:
      allow FileRead(read_text(in_etc)), Console:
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
  helpers, closures, `concurrent:` tasks, `first:` branches, `concurrently`
  workers and `serve` handlers started inside it, and a closure called after
  the block ends is not. Nested guarded blocks, and a helper's own, test
  every predicate in scope, outermost first, and any refusal denies; an
  unguarded `allow` inside a guarded one keeps the outer predicates. The
  predicate may be a named function or a lambda capturing locals, and an
  untyped lambda's parameters take the target's types. It is evaluated
  once, before the block starts, in the scope around the `allow`, so it
  cannot use the permissions the block grants. Only a gateway takes a
  predicate: give it to the gateway a wrapper calls. A `mock` of a guarded
  gateway replaces the gateway, its test included.
- **Placement rules**: `allow` and `disallow` are rejected in standard library,
  first-party package, and third-party dependency modules, in `pure` functions and `pure` lambdas, in
  constant initializers, and inside pure `concurrent:` tasks (an `allow` block may
  wrap a `concurrent:` block, or a pure task needs none). An impure task's
  `allow` and `disallow` follow these rules as any line of its block does.
  A rejected task scope reports "`allow` cannot be used in a pure
  `concurrent:` task", or the same message for `disallow`, with help to move
  the scope outside the block. `first:` branches inherit the enclosing
  permission scope and reject `allow`/`disallow` inside a `timeout(...)`
  expression; a `timeout(...)` clause itself requires `Clock` (without one,
  a `first:` block needs only its branches' permissions).
- **Higher-order and trait propagation**: the checker tracks required permissions
  through function values, closures, constants, records/unions carrying callables,
  generic functions, and trait implementations, and reports the full call chain
  on rejection.
- **Lent resources**: scoped resource operations such as `with_reader`,
  `with_writer`, and `with_raw_mode` require `FileRead`, `FileWrite`, or `Terminal`
  when acquiring the resource; operations on the lent handle (`read_chunk`,
  `write_all`, `read_input`, `read_events`) require no ambient permission of their
  own.
- **Manifest ceilings (`blorp.toml`)**: targets declared under `[programs.<name>]`
  and `[tests.<name>]` declare `restrict_to` (default `[]`), accepting coarse
  domains (`"Network"`) and canonical gateways
  (`"Network(network/tcp.with_connection)"`). Every user `allow`
  must stay within `restrict_to`, every listed dependency must satisfy
  `dep.restrict_to ⊆ target.restrict_to`, every elaborated dependency function,
  lambda, and constant is checked against its `dep.restrict_to` (while still
  allowing app callback delegation), and the ceiling check
  ([`policy`](src/common/codegen/verify/policy.brp)), run on the verified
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
[addition](test/test_compile/fixtures/calculator/addition.brp),
[integer](test/test_compile/fixtures/calculator/integer.brp) and
[Float](test/test_compile/fixtures/calculator/float.brp) calculators print a result, or
print `missing input`, `unknown operation`, `invalid integer` or
`invalid float` and exit 1. They check the operation first, then each operand
in order, and ignore extra arguments.

For structured flags, options, positionals, and automatic `-h`/`--help` text,
import `argument_parser`, build a parser from typed argument handles, and pass
`args.drop(1)` to `parser.parse(arguments)` (see the
[standard library README](standard_library/README.md#argument-parser)).

#### Current directory and environment variables

`environment/current_directory: get_current_directory` is the impure
`get_current_directory() -> Result[Path, CurrentDirectoryError]`. Success is a
`Path`: a nonempty absolute UTF-8 spelling. Failure is `NotFound`,
`PermissionDenied`, `InvalidUtf8`, `Unreachable` (Linux's working directory
outside the process's root) or `OtherOs(errno)`; match on the variant, and
`"${error}"` reads as text. It prints nothing. See the
[complete program](test/test_compile/fixtures/current_directory/basic.brp).

`environment/variables: get_variable` is the impure
`get_variable(name: String) -> Result[Option[String], EnvironmentVariableError]`
under `Environment` permission. An unset variable returns `Ok(None)`; a set
variable (including an empty one) returns `Ok(Some(value))`. Failure is
`InvalidName` (empty name, `=`, or NUL), `InvalidUtf8`, or `TooLarge`, and
`"${error}"` reads as text. See the
[example](test/test_compile/fixtures/current_directory/environment_variable.brp).

#### Random seeds

The `random` module also makes seeds for its own
[pure generators](#numbers-and-operators): `random_seed() -> Int` is 64 bits
from the operating system's entropy source (getentropy), and
`random_generator()` is `seeded(random_seed())`. `random_below(bound)` and `random_float()` seed a
generator and draw once, for a program that needs one number; for many, make
one generator and draw from it. All four are impure and infallible: the
entropy source does not fail on a supported system, and if it ever did the
program would stop with a message, as it does when memory runs out.

#### Time and the clock

The `time` module's `Duration` is a length of time, a whole number of
nanoseconds that is never negative. `nanoseconds(count)`,
`milliseconds(count)` and `seconds(count)` make one, saturating at `INT_MAX`
nanoseconds (about 292 years) and giving zero for a negative count;
`to_nanoseconds` and `to_seconds` (a Float) read one. `+` saturates, `-` stops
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
and written by `"${moment}"`. There is no wall clock yet. The
[standard library reference](standard_library/README.md#time) lists the types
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
stop. While `terminal.run` runs a child, Ctrl-C reaches the child and does not
count. It needs `Process`, as running a program does.

#### Terminal input

`terminal` takes the terminal for a program that reacts to each key as it
is typed, such as a game. `with_raw_mode(body, on_error)` lends a `Terminal` to
`body`, as `with_reader` lends a `Reader`: keys arrive as they are typed,
unseen, and Ctrl-C, Ctrl-\ and Ctrl-Z still work.
`with_alternate_screen(body, on_error)` is raw mode on the alternate screen with
the cursor hidden and auto-wrap off (DECAWM), as full-screen programs such as
`vim` and `less` draw: the shell's screen, auto-wrap and the cursor come back
with the terminal. `with_screen_modes(modes, body, on_error)` opens the same
full-screen scope with optional SGR (1006) mouse reporting (`MouseMode`: `Off`,
`Clicks`, `Drags` or `Motion`), bracketed paste (`bracketed_paste`) and focus
reports (`focus`), starting from `PLAIN_SCREEN_MODES` by record update; every
enabled mode turns back off on every restore path and turns back on after Ctrl-Z
and `fg`. `read_input(terminal, timeout)` waits up to a `Duration` for input. A
frame loop:

```blorp
import:
    bytes: to_text
    terminal:
        Terminal,
        TerminalError,
        TerminalInput(Typed, NothingYet, Resumed, Resized, EndOfInput),
        with_alternate_screen,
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
    played = with_alternate_screen(
        func(terminal: Terminal) -> Result[Int, String]: Ok(play(terminal)),
        pure func(error: TerminalError) -> String: "${error}"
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
  terminal scope, `ChildRunning` while another task's `terminal.run` child is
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
- Leave the scope before `terminal.run`, which refuses inside it with
  `TerminalHeld`, since the child would get the raw terminal. Conversely,
  entering any terminal scope while another task's `terminal.run` child is
  running refuses with `ChildRunning`. `exit_interrupted` gives the terminal
  back itself.
- Leaving discards keys typed and not yet read, so they never reach the shell.
  On a normal exit from `with_screen_modes` with mouse or focus reporting on,
  leave writes the disable sequences while still in raw mode and drains input
  until 50 ms pass with nothing new so reports already in flight do not reach
  the shell; a signal handler cannot wait, so a stray mouse or focus report can
  still arrive after Ctrl-C or Ctrl-Z.
- The timeout has no cap: a long one sleeps a day at a time.
- One terminal scope at a time: a scope cannot start inside another (`InUse`),
  so a game wants `with_alternate_screen` or `with_screen_modes` alone, not
  inside `with_raw_mode`.

#### Terminal keys

`keys` is an explicit import, not part of the prelude. `read_events(terminal,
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
  focus reports through `terminal`'s `with_screen_modes`.

```blorp
import:
    keys: Key(Character, Escape), TerminalEvent(Closed, KeyPressed), EMPTY_DECODER, read_events
    terminal: Terminal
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

#### Terminal styles

`style` is an explicit import, not part of the prelude. A `Style` is a value:
two colours and the attributes `bold`, `dim`, `italic`, `underline`,
`strikethrough` and `reverse`. A `Color` is `Default`, `Indexed(n)` of the
256-colour palette (0 to 15 are the terminal's own, named `BLACK` to `WHITE`
and `BRIGHT_BLACK` to `BRIGHT_WHITE`) or `Rgb(red, green, blue)`. Change a
style by updating `PLAIN_STYLE`.

```blorp
import:
    style: PLAIN_STYLE, RED, colored, styled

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
  (`compile`, `matches`, `matches_glob`, `Glob`, `GlobError`; see the
  [standard library README](standard_library/README.md#glob)).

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
`write_text`) and binary files (`read_bytes`, `write_bytes`), inspects and
lists directories (`entry_kind`, `list_directory`), creates, removes and renames entries (`create_directory`, `create_directories`,
`remove_file`, `remove_directory`, `remove_directory_tree`, `rename`), folds
over a file's lines a block at a time (`fold_lines`), and scopes a temporary
directory to a callback (`with_temporary_directory`). The
[library README](standard_library/README.md#the-file-modules) owns every
operation's contract, edge cases and limits.

For bounded binary I/O, `files/read` lends a `Reader` to
`with_reader(path, body, on_error)`, and `read_chunk(reader)` returns
`Result[Option[Bytes], ReadError]`. `None` means EOF; a nonempty `Some` holds
at most 64 KiB and may be shorter, without character or line boundaries. A
FIFO's EOF is final: there the reader lets go of the FIFO, so a later writer
finds no reader, and every later `read_chunk` returns `None` at once.
`files/write` lends a `Writer` to
`with_atomic_writer(path, body, on_error)`; `write_all(writer, data)` writes
every byte of a `Bytes` value before returning. The scopes are generic in the
body's success/error types, with a pure converter for their own open or finish
errors, just as `with_temporary_directory` uses a pure error converter.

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
`output`, `find_program`); `terminal` runs one on this terminal (`terminal_command`,
`run`, `exit_interrupted`). Their contract is in the
[standard library README](standard_library/README.md#process-execution).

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

#### Compiling test files (`--test-suite`)

`blorp compile --test-suite FILE.test.brp [FILE.test.brp ...] -o OUTPUT.c` writes the C
of one program that holds the tests of all the files, and stops; link it as any
program. Each file may be listed once, and each must be a test file, or `blorp` says
that it has no tests. Started by a person, the program runs every file's tests in
command-line order with no time limit, shows each as a `[PASS]`, `[SKIP]` or `[FAIL]` line as
`--verbose` does, then how many passed, skipped (when any were skipped) and failed, and exits 0 when none failed,
otherwise 1. People use `blorp test`, which does this for each directory; the test
driver uses `--test-suite` to build its programs itself.

#### Kept programs

`blorp test` keeps each directory's program in `.blorp-cache`, in the current
directory, which keeps itself out of git; a run from another directory keeps its
own. It still compiles every directory, but links one only when its C, the C
compiler or the flags have changed. One program is kept for each directory, so
switching between `--release` and the default, or between C compilers, links each
time. Every selected test runs every time: no result is kept. A kept program that
is damaged, or that cannot run where it is, is removed, and that run links in a
temporary directory, as `--no-cache` does on every run. A run killed with SIGKILL
while it links may leave a file behind, which no later run removes. Deleting
`.blorp-cache` is always safe.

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
`x = if ready:`. Assert the result after it instead. Only an `allow`, `disallow`
or `mock` block directly in the test may both give a value and hold an `assert`.

A condition is one of two things:

- A `Bool`. A failed comparison shows both sides, each evaluated once. Another
  condition has no sides to show, so write one `assert` for each thing you check
  and not `assert (a == 1).and(b == 2)`.
- A check from `testing`, which every test file has without an import, as every
  file has `debug`: `assert testing.expect_close(total, 0.3, 0.001)`, or
  `assert testing.skip("Linux only")` to skip a test with a reason (counted
  separately from passed and failed tests, shown as `[SKIP]` under `--verbose`).
  The checks are in the [standard library README](standard_library/README.md#testing).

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

### Mocking functions in tests (`mock`)

A `test` or a `test func` that is not `pure` can temporarily replace functions and
trait methods inside a scoped `mock` block, as can a function value inside one.
No other function can, in any module: `blorp test`, `blorp compile --test-suite` and
the editor refuse it alike. Put the `mock` in a `test`, or make the function a
`test func`:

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
):
    run_report(file_store, config_key)
```

Each binding replaces a concrete function (`target = replacement`), a concrete
instantiation of a generic function (`target[T1, T2] = replacement`), or a
trait method for a concrete receiver type (`method[ReceiverType] = replacement`)
with a `pure` callable of the exact same parameter and return types for the
dynamic extent of the `mock` block. The replacement intercepts direct calls,
transitive callees, generic callers, trait-bounded callers, operators (`==`,
`!=`, `+`, etc.), string interpolation (`"${value}"`), function-value calls,
`concurrent:`/`first:` fibers, `simulate(...)`, and pure `concurrent:`/`parallel`
worker tasks, and restores prior behavior on every exit (`?=`, `if`/`match`,
`break`/`continue`). Nested `mock` blocks shadow outer bindings (innermost
wins). Inline `pure func` replacements infer their parameter and return types
from the mocked target (including the receiver `Self` as the first parameter
for trait methods).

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
(directly, transitively, through generic or trait-bounded callers, or inside a
callee's `allow`), that permission is no longer required inside the `mock`
block; any remaining unmocked I/O (including unmocked instantiations of the
same generic function or trait method) still requires its permissions. `mock`
is a compile-time error outside test code, in library and package modules, `pure`
functions/lambdas/tasks, and constant initializers, and emits zero code in
application builds. Polymorphic uninstantiated mocks (omitting `[...]` on a
generic function or trait method, or passing an in-scope type parameter),
runtime update builtins (such as `string.append_int`, `list.append`, or
`Addable.add[String]`), functions with `resource`/`scoped` parameters, and
functions whose return type contains an impure callable are rejected. Do not
call a mocked function or trait method indirectly from inside its own
replacement: `mock` intercepts every dynamic call to the target, so calling it
again inside its replacement recurses without bound. Direct self-replacement
(`mock f = f:`, `mock id[Int] = id:`, `mock to_string[Point] = to_string:`) is
rejected at compile time.

The component gate compiles each directory's test files into one program,
`all_suites`, under `blorp/build/self-hosted-tests/`, and runs it with strict
leak checking. The full run first fails on any `*.test.brp` under
`blorp/standard_library/`, `blorp/src/`, `blorp/packages/`, `blorp/scripts/` or
`blorp/test/`, outside `fixtures` folders and hidden directories, that none of
the driver's source lists owns. Each native e2e case is a `Program`
built with the constructors in [`harness.brp`](test/driver/harness.brp): one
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

The explicit [`json` module](standard_library/README.md#json) parses and
renders pure JSON values, preserving exact numeric spelling and distinguishing
absent object names from null. Parse errors report code point offsets.
The explicit [`toml` module](standard_library/README.md#toml) parses and
renders pure TOML v1.0.0 documents; its date and time values are the civil
types of `time`.
The explicit [`csv` module](standard_library/README.md#csv) reads and writes pure
RFC 4180 CSV and TSV with a closed set of delimiters; reading is strict and
error offsets count code points.
The explicit [`base64` and `hex` modules](standard_library/README.md#base64-and-hex)
write `Bytes` as RFC 4648 text and read it back strictly, with an exact error
union for each refusal.
The [`sha1` and `sha256` modules](standard_library/README.md#sha-1-sha-256-and-hmac-sha256)
hash `Bytes` and sign them with HMAC-SHA256, in Blorp.
The [`url` module](standard_library/README.md#urls) parses RFC 3986 URLs,
resolves relative references, and reads and writes percent-encoding and
query strings.
The [`network/ip_address` module](standard_library/README.md#ip-addresses) reads
IPv4 and IPv6 addresses strictly from text, and writes them in RFC 5952's canonical
form.
The [`media_type` module](standard_library/README.md#media-types) parses and
writes RFC 9110 media types, and names the type in common use for a file extension.
The [`network/http` module](standard_library/README.md#http-requests) reads
RFC 9112 HTTP/1.1 requests from the bytes a connection has delivered, a part at
a time, with a rejection and a status for each fault, and writes the response as
bytes, with the framing, `connection` and `date` fields the RFCs make easy to get
wrong. A client's half writes a request (`write_request`, with a checked `Method`)
and reads the head of the reply (`read_response_head`, with its own `ResponseFault`),
skipping interim responses and reading a folded line as one field.
The [`network/http_client` module](standard_library/README.md#http-clients) fetches
over HTTP/1.1: `get`, `send` and `send_following` return the whole response, follow
redirects without carrying secrets to another origin, and keep one deadline from
lookup to last byte. `https` is TLS 1.3 written in Blorp, and has had no outside audit.
The [`network/dns` module](standard_library/README.md#names) turns a name into
addresses through the system's resolver, within a timeout and a cancel; it needs `Network`.
The [`network/tcp` module](standard_library/README.md#tcp) connects to TCP ports
and listens on them in scopes that close the socket, and sends and receives `Bytes`
with a timeout on every wait; its scopes need `Network`.

The library is ordinary Blorp under [`standard_library/`](standard_library/).
`_base.brp` declares the builtin types `Int`, `UInt8`, `Int32`, `Float`,
`Float32`, `String`, `Void` and `List`, the unions `Bool`, `Option`, `Result`
and `MathError`, and the `Equatable`, `Orderable`, `Hashable`, `Stringable`,
`Bitwise` and arithmetic traits. Only it may declare builtin types, apart from
`ChannelSender` and `ChannelReceiver`, which the `channel` module declares
beside `trait Sendable = builtin`.
`prelude.brp` is the implicit import of user modules, `_library_prelude.brp`
that of library modules, and the operation modules implement the traits and
provide functions, some with `builtin("label")` bodies that name a
compiler-known operation. The
[standard library README](standard_library/README.md) owns every contract.

Impure `builtin("label", Authority)` declarations are restricted to library
modules (or their owning first-party package: `audio.*` builtins are private to
first-party package `audio`), where `Authority` is the exact permission name
(`Console`, `FileRead`, `FileWrite`, `Process`, `Environment`, `Clock`,
`Random`, `Terminal`, `AudioOutput`, `Network`), `resource` (for operations on a lent
resource handle), `fault` (for `process.fault`), or `scheduler` (for
`concurrency.simulate`, which runs its body on a scheduler of its own,
`concurrency.cancelled`, which reads the current task's cancellation, and
`tcp.accept_each`, which runs its handler on each connection's fiber). User
modules cannot declare impure builtins, and cannot import internal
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
output). macOS delivers a pipe write's SIGPIPE to any thread that leaves it
unblocked, so on every platform the first guarded write also catches SIGPIPE
with a handler that does nothing (unless the program inherited an ignored
one). After it, no SIGPIPE ends the program, whether from a write or from
`kill -PIPE`; programs it launches start with the default. `string.print` and
every console operation also close standard output at exit under that guard,
so the final flush cannot raise SIGPIPE. `terminal.run` and
`terminal.exit_interrupted` also flush standard output under the guard, and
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

### The language server

`blorp lsp` serves the Language Server Protocol on standard input and output,
for an editor to start; it takes no arguments, not even `--stdio`. The VS Code
extension in [`editor/vscode`](../editor/vscode/README.md) starts it. It
publishes each analysis's errors as diagnostics, as `blorp compile` would
report them, without needing `main`. Positions count UTF-8 bytes when the editor offers them and UTF-16 units
otherwise, and LF, CRLF and a lone CR each end a line. Embedded `path:line:column`
prefixes for read-only library and package diagnostics count 1-based Unicode
scalar values, matching `blorp compile`. The editor sends each open file's whole
text with every change.
Header field names are case-insensitive; repeating `Content-Length` ends the
session with a framing error even when its spellings differ in case.

Each open file is the root of its own program: the file, the modules it
imports, the standard library and any embedded first-party packages built into
blorp, which every analysis reads, as `blorp compile` does. A library
declaration is a `blorp-library:` location, such as
`blorp-library:///console/output.brp`, and a first-party package declaration is
a `blorp-package:` location, such as `blorp-package:///audio/src/audio.brp`:
each holds the file's path below its root, percent-encoded, with no host. A
client may leave out the empty authority (`blorp-library:/console/output.brp`,
`blorp-package:/audio/src/audio.brp`), which names the same file. The server
serves these files with LSP 3.18's `workspace/textDocumentContent`, so it needs
a client that sends the `workspace.textDocumentContent` capability in
`initialize`; it then answers `capabilities.workspace.textDocumentContent` with
the schemes `blorp-library` and `blorp-package`.
The text never changes, so the server sends no refresh. A request for a URI
that is neither a library nor a package file, or names none, gets error -32602
saying why. With a client that lacks the capability, definitions into libraries
or packages are `null` and references leave out their uses; nothing else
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
shows what the others last reported. An error inside the standard library or a
first-party package is shown at the start of the open file, led by the file's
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
parameter, a field, a variant, a type, a function, a trait's method, or the
start of the module an alias names. On a declaration's own name it answers
that declaration, and on a type built into the language, such as `Int`, the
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
definitions (`null`) and no references (`[]`). A standard library or
first-party package file the editor opens, after a definition led there, is not
the root of a program: it gets the lexer's tokens and no diagnostics, no
definitions, no references, no hover and an empty outline. Built-in permission
names in `allow` and `disallow` headers have no declaration, so definition is
`null` and references are `[]`.

`textDocument/hover` shows markdown. On a function, constant, record, union,
trait or built-in type declared at module level, it shows the declaration as
written, from its first token after any annotation: a function up to its result
type, a constant without its value, a record, union or trait whole, with the
comments among its members. A union hovered from another module leaves out
the variants that module cannot see. Then come the
declaration's documentation block, if it has one, and, for a function, its
purity, inferred required ambient permissions and internal `allow` permissions.
A method in an `implements` block has no declaration of its own, so its hover
names it instead (`pure func show`). Unreached impure library imports report
that their permissions are inferred when called rather than claiming none are
required. Built-in permission names (`Console`, `FileRead`, and so on) show
what they are. On other names or whitespace, hover answers `null`.

`textDocument/documentSymbol` answers the open file's outline: a flat list, in
source order, of its functions, records, unions, traits and constants, private
ones included, and of its tests, each named by its description. A `test func`
has the detail `test func`, and a test `test` or `pure test`. Choosing an entry
selects its name, or a test's description. No declaration's extent is recorded,
so nothing inside a declaration is listed: no method of a trait or an
implementation, variant or field. While the file's program fails to
check, the outline comes from its last analysis that checked, as definitions
do, and leaves out the declarations on changed lines; a file whose program
never checked has an empty outline.

`initialize` announces `textDocument/completion` with `.` as its trigger
character. The answer is one complete list that the editor filters as the word
grows, and each item replaces the word before the cursor. It holds:

- at a name, first the locals and parameters that the code at the cursor can
  read, then the names the open file's module can write (its declarations,
  its imports and aliases, and the names the prelude supplies), then the
  keywords;
- after a value's `.`, its record's fields and the functions and trait
  methods that a call on it can reach. A call is inserted with its
  parentheses, with the cursor between them for an editor that reads
  snippets, or as `name` alone when an argument list already follows the
  word;
- after `alias.`, the names that module offers, its types and traits among
  them;
- after `Union.`, the variants the module may name: all of its own, and
  another module's public ones;
- inside an `allow` or `disallow` header (before `:`, including parenthesized
  multi-line headers), all built-in permission names not already written in that
  header (while `alias.` inside `allow Domain(alias.¦)` offers normal module
  member completions).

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
a local or a constant, as a `variable`; or a module alias, as a `namespace`.
A declaration has the modifier `declaration`, an immutable binding or a
constant `readonly`, anything the standard library or a first-party package
declares or the language builds in `defaultLibrary`, and a `---` block `documentation`. A string with
values in it is coloured in pieces around each `${…}`, and a token that spans
lines is sent once per line. A file whose program never checked gets only the lexer's tokens, and a file
that does not lex gets those before its first error. The names in an import path (its `..` and `/` are
operators), a module alias where it is declared, the words `fixed`,
`methods` and `concurrent`, and a trait requirement's parameters are not
coloured. The contextual `first` block head and its `timeout` clause, and the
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

## Compiler architecture

[`src/main.brp`](src/main.brp) reads the command word and dispatches to
[`compile/compile_command.brp`](src/compile/compile_command.brp),
[`format/format_command.brp`](src/format/format_command.brp) or
[`lsp/lsp_command.brp`](src/lsp/lsp_command.brp). The compile
command loads the program, runs the pure pipeline
([`generate_c`](src/common/codegen/generate_c.brp)) and writes the C:

```text
lex -> parse -> load -> namespace -> check -> specialize -> lower -> own -> verify -> evaluate -> emit
```

Load drives lexing and parsing of each module, and checking begins by
building the namespace.

`src/` has `compile/`, `run/`, `test/`, `format/` and `lsp/`, one folder per
command (each holds its `*_command.brp`: options, help text and shell),
`common/`, and the entry point `main.brp`. `common/` holds what the commands share, one folder per
layer. `utils/` holds helpers with no Blorp knowledge. `syntax/` is the front
end both tools share:
the lexer, the parser, and the token, source and name tables they build.
`analysis/` holds load, namespace and check (plus `assemble.brp` and
`ids.brp`). `codegen/` holds the phases after checking, specialize through
emit, plus `runtime` for the C fragments `emit` embeds, and `generate_c`, the
pipeline from a parsed program to C. `cli/` holds what the commands' command
lines share: exit statuses, usage errors and diagnostic reports. `launch/` links
a loaded program and runs it on this terminal, for `run/` and `test/`. `format/`
is the formatter and the format command. Layers import only downward: `utils/`
imports itself; `syntax/` imports `utils/`; `analysis/` imports `syntax/` and
`utils/`; `codegen/` imports `analysis/`, `syntax/` and `utils/`; `cli/`
imports `syntax/` and `utils/`; `launch/` imports them all. A command folder imports itself and
`common/`, never another command or `main.brp`; `format/` imports only
`common/syntax/`, `common/cli/` and `common/utils/`, never `analysis/` or
`codegen/`. `main.brp` imports the commands and `common/cli/`. Inside
`analysis/` and `codegen/`, a folder imports only earlier folders; compiler
imports are relative paths, and bare paths name library modules. Only the
shell is impure: it reads modules with `fs.read_text`,
prints diagnostics and writes the output with `fs.write_text`. Everything in
between, diagnostic rendering included, is pure and reads no filesystem,
environment or clock. Each phase consumes its predecessor's sealed product and
returns a new one or its first error.

[`src/format`](src/format/format.brp) is not a phase: the
[formatter](#formatting) lexes and parses one file with the front end and
prints its tree, taking comments, blank lines and literal spellings from the
source between tokens. It imports only `common/syntax/`, `common/cli/` and `common/utils/`.

[`src/lsp`](src/lsp/server.brp) is not a phase either. `protocol.brp` frames
messages and converts JSON-RPC to and from `Json`, `positions.brp` converts
byte offsets to and from protocol positions, and `tokens.brp` classifies and
encodes semantic tokens: it lexes the open text again and takes each name's
type from the analysis's name uses and declarations. `server.brp` is pure: it
keeps the open documents and answers one message at a time, joining a name's
use to its declaration for definitions and references, and when a document
needs analysing it asks the transport, `lsp_command.brp`. For each request the
transport loads that root with the open documents as snapshots and the
embedded library and packages, runs `analyze` and hands the files read and the
analysis or its diagnostics back as data. The server names library and package
locations by the loader's `library_relative_path` and `package_relative_path`,
and answers content requests from the embedded library and package tables.

The output is replaced atomically, as by
[`write_text`](standard_library/README.md#the-file-modules): a symlinked output
keeps the link, the mode is preserved, a hard link keeps the old contents, and
a device or FIFO is refused. The output's directory must be writable. If the
final directory flush fails the compiler reports "could not write", although
the output may already be new.

### Phases

1. **Lex** ([`lex`](src/common/syntax/lex.brp)) turns one module's bytes into tokens with
   byte spans. It extends the shared name table, minting one `NameId` per
   identifier spelling; identifier tokens carry only that id, and reserved
   words and punctuation become keyword and symbol tokens, so later phases
   never compare spellings. Layout becomes NEWLINE, INDENT and DEDENT tokens.
2. **Parse** ([`parse`](src/common/syntax/parse.brp)) builds each module's syntax, each
   node with its span; direct and UFCS calls stay distinct. It recognises
   contextual words such as `fixed` by the ids the name seed gives them.
   [`assemble.brp`](src/common/analysis/assemble.brp) seals the modules and name table
   into a sealed `ParsedProgram`, issues declaration ids once (functions,
   records, unions and owner-qualified variants) and fixes the module
   dependency order, rejecting import cycles.
3. **Load** ([`load`](src/common/analysis/load/load.brp)) reads the root, `_base.brp`, the
   prelude, `_library_prelude.brp` and every imported module once per logically normalized path
   (symlinks are not resolved), lexes and parses each, and publishes the
   `ParsedProgram` with the source inventory diagnostics render from.
   `load_program_with_sources(root_path, library, packages, sources, probe)` accepts frozen
   `SourceFile` contents for file-backed modules, including unsaved files.
   Paths use the same working directory and lexical normalization as loading;
   duplicate normalized paths and NUL-containing caller paths reject through
   `SourceLoadFailure`; `DuplicateSourcePath` reports the normalized path.
   Supplied contents are authoritative, including invalid or empty text. They
   apply to every file-backed module, including a `--library-root` directory
   library's modules and its foundation and prelude files; embedded library
   modules retain their embedded contents. Normalization is lexical and
   case-sensitive, so `A.brp` and `a.brp` are distinct keys even on a
   case-insensitive filesystem. A row for a path outside the root's directory,
   or for a module nothing imports, is accepted and unused.
4. **Namespace** ([`namespace`](src/common/analysis/namespace/namespace.brp)), the first step
   of checking, gives each module one frozen scope in dependency order: its
   declarations, its imports and its implicit source: the prelude for a user
   module, and `_library_prelude.brp`'s methods for a library module. A spelling
   denotes at most one entity per space: functions and constructors share the
   value space, types have their own, and an alias claims both.
   [`builtins.brp`](src/common/analysis/namespace/builtins.brp) validates the foundation and
   designates `Bool`, `Option` and `Result` by name and exact constructors.
5. **Check** ([`check`](src/common/analysis/check/check.brp)) validates every declaration,
   reachable or not, and publishes a `CheckedProgram` or a `CheckFailure`. It
   accepts declarations, constant annotations, signatures, traits and
   implementations, then constants and bodies, with expression-local
   inference; a constant's initializer is checked as a pure body. It checks
   every user body and every default a resource type
   inherits, and any other library body only when a constant, a
   structural-equality template or a checked body can reach it; a trait call
   on a type parameter reaches every implementation of that member. Every
   checked call carries its resolved target and complete
   substitution, every local read a function-owned `BindingId`, and every
   constructor its union and variant ids; matches are proved exhaustive.
   Every record and union declaration is published with whether it contains
   itself, records first.
   Operators become trait calls, Dict literals calls, and interpolation String
   concatenation. [`permission/solve.brp`](src/common/analysis/check/permission/solve.brp)
   (with sibling modules under `src/common/analysis/check/permission/`)
   enforces default-deny permissions, non-escalation, and placement rules over
   checked bodies before permission scopes are erased for specialization.
   [`render.brp`](src/common/analysis/check/render.brp) and
   [`permission/render.brp`](src/common/analysis/check/permission/render.brp)
   turn a failure into diagnostics.
6. **Specialize** ([`specialize`](src/common/codegen/specialize/specialize.brp)) expands the
   call graph reachable from `main` and from every user module's constant into
   concrete instances, one per
   declaration and complete list of type arguments, phantom ones included. Its
   `SpecializedProgram` holds those functions and the record, union and List
   layouts they need, children before parents. No type parameter or trait
   reaches later phases. It also decides representation from each type's own
   fields: an inline record, a record by value that owns one counted value, a
   counted record (one that contains itself or whose copy would acquire more
   than one counted value), a boxed union, or an inline union with or without
   owned children. Each reached constant gets one instance and its
   initializer one function instance. It computes the order in which
   evaluation computes them, dependencies first, and rejects a constant that
   depends on itself, through any read, call or held function ("constant `A`
   depends on itself").
7. **Lower** ([`lower`](src/common/codegen/lower/lower.brp)) publishes ordered value
   definitions with function-owned `ValueId`s, separate from the bindings that
   name them. Matches become selection graphs over typed places that enter one
   shared body per arm; bound matches and `if` become joins with typed carried
   values, and loops carry values through their headers. A loop or join hands
   out only the carried values that later code reads, which checking recorded
   ([`body_bindings`](src/common/analysis/check/body_bindings.brp)). A match with no test
   whose pattern binds nothing or only the scrutinee itself, as `_`, `(_, _)`,
   `Unit.Only` and any pattern on an erased union do, instead continues its
   block with that arm, so it costs what a plain binding does.
8. **Own** ([`own`](src/common/codegen/own/own.brp)) inserts reference counting: acquisitions,
   drops, borrows and transfers, each obligation named by an `OwnerId`. Every
   stored managed occurrence gets its own obligation, and an argument stays
   alive until the call's result owner exists. A managed parameter is owned
   when its value can reach an in-place update (`append`, `set`, `concat`,
   String `+`, `append_int`) or another owned parameter, or when its function
   rebuilds it: the parameter is a heap record or a union that contains
   itself, an arm of a match on it builds a value of its type, or a block
   reads one of its fields and then builds one, and owning it lets that value
   fill its cell (below). A call moves the caller's owner there at its last
   use. These labels change where a program copies, never what it computes.
   An obligation ends at its last use, where a move takes it or a drop ends
   it, except one that a loop iteration inherits but never reads, such as a
   field a `while` condition read: that one ends at the back edge. So an
   update (`append`, `set`, `concat`, `+`) reuses its operand when no later
   code can read the old value and no such owner still holds it; otherwise it
   copies. A record or tuple that is a heap object (one that holds more than
   one String, List, function or heap-stored value, or contains itself), and
   a lambda bound to a name, allocate each time they are built, with one
   exception. When an owner of such a record ends and the same block later
   builds a record of the same type, with no `break` or `continue` between,
   `own` pairs the two, as it pairs an owner of a union that contains itself
   with a later value of that union, of any variant: at run time the drop
   keeps the record's cell or the union's node if nothing else holds it, and
   the construction fills it. A constant read borrows the constant's static
   storage, which is never freed.
9. **Verify** ([`verify`](src/common/codegen/verify/verify.brp)) checks the ownership IR
   independently and alone produces a `VerifiedProgram`. It rejects dead or
   wrong owners, invalid borrows, undischarged obligations, calls that disagree
   with their callee's labels, malformed selection graphs and reused cells not
   filled exactly once later in the block that released them, and checks the
   entrypoint conventions. It never repairs the IR. Its proof that no layouts
   form a by-value cycle also yields the aggregate order, every record and
   union after the layouts it stores by value, which the `VerifiedProgram`
   carries. When the manifest declares a `restrict_to` ceiling, the ceiling check
   ([`policy`](src/common/codegen/verify/policy.brp)) then walks the verified
   program and rejects any reachable runtime operation outside it.
10. **Evaluate** ([`evaluate`](src/common/codegen/evaluate/evaluate.brp)) computes
   each constant once, in the dependency order specialization proved, by
   running its initializer's verified ownership IR. Each primitive calls the
   compiler's own operation of the same label, so a constant holds what the
   same code computes at run time. It applies the language's limits on
   operations, elements and depth, rejects a value that holds a capturing
   closure, and alone produces the `ConstantTable` that emission writes as
   static data.
11. **Emit** ([`emit`](src/common/codegen/emit/emit.brp)) projects the verified program to C
   without repeating any check; retains and releases are exactly the explicit
   operations, and record and union definitions follow the verified aggregate
   order. Each constant's value becomes static data.

### C conventions

- Functions are `blorp_f_N`, one per instance. Each definition is preceded by
  a comment naming its source, `/* module.function */`,
  `/* module.function lambda */` or `/* equality for Type */`, so profiles read
  directly. Instances of a generic function share the label.
- `Int` is `int64_t`, with `INT64_C` literals and `INT64_MIN` for the minimum.
  `Void` is a zero `uint8_t`. A union of bare variants is a C enum; any other
  union is a struct of an enum tag and a C union of one field struct per
  variant with fields. Inline and by-value records are structs passed by
  value; counted records, Lists and Strings are counted heap objects.
- A String literal is a function-local writable static String
  (`BLORP_STATIC_STRING`), read as its address. Its bytes are a C string
  literal, in which a quote, a backslash and a question mark are escaped, the
  last so that no trigraph forms, and any byte outside printable ASCII is a
  three-digit octal escape. A text over C's 4,095-character limit for a literal
  is a list of decimal bytes instead. Its count starts at a base with the top
  bit set; without memory diagnostics nothing writes it again, since retain
  and release skip a String whose count is at or above it. With them, a read
  retains, and a counter of static objects off their bases lets a strict leak
  check require each to be back at its base at exit.
- A constant is a `static const` C value named `blorp_k_N`, which a read
  copies. A String, a nonempty List (`BLORP_STATIC_LIST`), a counted record or
  a boxed union in it is a writable static object at a base count, linked by
  its address, and an empty List is its layout's `[]` root. A read borrows the
  value, so nothing counts it until an owning use acquires it.
- Floating-point contraction is off (`#pragma STDC FP_CONTRACT OFF` for Clang,
  GCC's `fp-contract=off` pragma), so each operation rounds separately.
- The function bodies, and only they, sit between `#pragma GCC diagnostic`
  lines that turn off the C compiler's unused-variable, unused-parameter and
  unused-label warnings, since a body leaves some locals and parameters unread
  and a loop leaves a label unused when nothing recurs or breaks, so a label no
  jump reaches is not an error there either. The runtime, the constants and the wrapper stay checked.
- A wrapper calls the entrypoint as `int main(void)` or
  `int main(int argc,char **argv)` and exits through `blorp_program_finish`.
- Runtime helpers are emitted only when used, and the C has no indentation. A
  Blorp function's definition is a line for its signature, a line for each
  operation, each selection node and arm, and each loop's `break` label, and a
  line for its closing brace; its prototype is a line of its own. A guard
  walker, a job, an adapter and a runtime helper are one line each.

## Measuring

Generated C has two modes. By default (`-DBLORP_MEMORY_DIAGNOSTICS=0`)
allocation is plain `malloc` and `free`; with `-DBLORP_MEMORY_DIAGNOSTICS=1`,
as `make -C blorp test` builds the compiler, the runtime counts every
allocation and release.

### Leak check

```sh
blorp/build/blorp compile program.brp --library-root blorp/standard_library -o program.c
clang -std=c11 -O0 -fstack-clash-protection -DBLORP_MEMORY_DIAGNOSTICS=1 -fsanitize=address,undefined program.c -o program -lm -lpthread
BLORP_LEAK_CHECK=strict ./program
```

On macOS, write `-fstack-check` for `-fstack-clash-protection`: Apple's clang
probes the stack by default, but not under `-fsanitize=address` unless asked.

With `BLORP_LEAK_CHECK=strict`, a diagnostic build prints two lines to stderr
as it exits, `blorp: leak check: N allocs, N releases, N leaked, N bytes` and
then `blorp: peak heap: N bytes`, and exits with status 99 unless allocations
and releases balance and nothing is live. `BLORP_LEAK_CHECK=quiet`, which
`blorp test` sets, makes the same check with the same status, but prints nothing
when everything balances. Any other value of `BLORP_LEAK_CHECK` is an error. Immortal objects are checked too: every
static object, a String literal or a constant's String, List, record or union,
must be back at its base reference count (else
`blorp: leak check: unbalanced static objects: N`), and the shared empty List
must have no owners left (else
`blorp: leak check: unbalanced empty list owners: N`).

The peak heap is the most bytes the program had requested and not yet
released at any one time, counted at each allocation and resize. It leaves out
the runtime's header and the allocator's rounding, which differ between
platforms and C libraries, so it depends only on what the program allocates
and repeats exactly from run to run for a program that runs no tasks at
once. Each thread counts on its own, so that threads allocating at once do
not wait for one another, and adds its bytes to a shared total once they
move by more than 1 MiB. So with one thread allocating the peak is exact,
and with n threads it is within (n − 1) MiB of the true peak, above or below,
and varies from run to run. n counts every thread that has allocated: tasks
on the pool, and the helper threads that run a fiber program's blocking
calls, such as file reads, including helpers that have since ended. Plans
set peak heap ceilings on it, not on the process's peak memory footprint,
which varies by a few percent between runs.

### Allocation sites

```sh
clang -O0 -g -fno-omit-frame-pointer -DBLORP_MEMORY_DIAGNOSTICS=1 program.c -o program -lm -lpthread
BLORP_ALLOCATION_SITES=sites.txt BLORP_LEAK_CHECK=strict ./program ...
blorp/scripts/allocation-sites sites.txt program [program.c] [--top N]
```

With `BLORP_ALLOCATION_SITES=REPORT`, a diagnostic build records a 16-frame
`backtrace()` for every allocation and resize, keyed by stack, and writes the
table to `REPORT` at exit, with or without the leak check. Each line is
`count bytes resizes resized_bytes frame...`, most frequent first, with frames
innermost first as offsets from the executable's load base. An unwritable path
exits 1 at start. The variable needs `<execinfo.h>` and an image-base API
(macOS, and Linux with glibc) and is rejected elsewhere.

[`allocation-sites`](scripts/allocation-sites) (Python 3, with `atos` on
macOS or `addr2line` on Linux) symbolizes the report afterwards, since static
functions are not in the dynamic symbol table. It charges each stack to its
first `blorp_f_N` frame and prints the top sites by count, and by site and
immediate helper (the runtime function called, or `(direct)` for the
allocator). Given the C file it shows each site's `/* module.function */`
label. Recording stacks is slow, so use it for attribution, not timing. Keep
frame pointers, which macOS `backtrace()` follows; inlining merges helpers
into callers.

### Self-compile cost

```sh
blorp/scripts/self-compile-cost BASE CANDIDATE [--rounds N] [--optimize LEVEL] [--output DIR]
                                [--fixed-input base|candidate] [--stage2]
```

Compares two git revisions' cost compiling Blorp. It builds each from the
pinned seed in a detached worktree (normal and `-DBLORP_MEMORY_DIAGNOSTICS=1`
binaries at `--optimize`, default `-O2`). For two workloads, the base's
source compiled by both compilers (so only the compiler differs) and each
revision's own source, it prints strict-leak-check allocations (a leak fails
the run) and peak heap, and the median retired instructions of `--rounds`
(default 11) alternating runs from `/usr/bin/time -l` or `perf stat`. It also
says whether both compilers emit identical C for the fixed input. With
`--fixed-input candidate` the fixed input is the candidate's source instead,
for a candidate that rejects the base's, such as one that removes a builtin
label the base's library still uses; the columns and the sign of each change
still read from base to candidate, and the identity line names that input. A
compiler's own runtime comes from the pinned seed, so the peak heap reads
`missing`, with a note, for a revision whose seed predates the peak heap line.

Every compiler above is linked from C the pinned seed emitted, so a change to
what the compiler emits (runtime fragments, ownership, code generation) does
not reach the compiler being measured. `--stage2` adds a stage-2 workload for
such a change. Each side's compiler compiles the fixed input, that C is linked
at `--optimize`, normally and with `-DBLORP_MEMORY_DIAGNOSTICS=1`, and the
resulting compilers are measured on the fixed input like the others, with a
`stage-2 fixed-input C` identity line and `stage 2` table rows. It costs two
more links per side and a whole extra workload, one strict run and `--rounds`
timed compiles per side; its C comes free from the fixed-input runs. Compare a
figure only within its row: the stage-2 peak heap differs from stage 1's by a
few bytes, because `argv[0]` is longer. Without the flag the output is
unchanged.

Each run has its own directory,
`blorp/build/self-compile-cost/<base>-<candidate>/run-<random>/`, so
concurrent runs, of one pair or of several, do not touch each other's
worktrees or binaries. Raw samples stay under `--output`, by default that
directory; the run prints which before it builds. Concurrent runs need
different `--output` directories. Nothing deletes old samples (a run keeps
about 240 MB, or about 380 MB with `--stage2`, mostly emitted C), so delete
the `run-*` directories you no longer need. A run removes its worktrees when it ends; after a killed one,
`git worktree remove --force` those left in its directory.

### Instructions by function

```sh
blorp/scripts/instruction-profile BASE CANDIDATE [--top N] [--optimize FLAGS] [--output DIR]
                                  [--fixed-input base|candidate]
```

[`instruction-profile`](scripts/instruction-profile) says where a change's
fixed-input instructions go, when `self-compile-cost` shows how many. It
builds both revisions from the pinned Linux seed in one Docker container, with
no network, and runs each compiler on the fixed input under
`valgrind --tool=cachegrind --cache-sim=no`. That counts every retired
instruction exactly, so one run per side is enough and the differences have no
sampling noise. It prints the total and whether the emitted C is identical,
then the `--top` functions (default 30) whose instructions rose and fell most,
and the change by module. Each Blorp function is named by the label emit
writes on it (`module.function`, `module.function lambda` or
`equality for Type`). Record and union helpers are numbered by type, which the
C does not name, so they are counted by kind (`blorp_record_dup_N`), and a rise
in one does not say which functions call it more; callgrind with
`--separate-callers=1`, on compilers built from the kept C, does. Inlined functions
count in their callers; `--optimize "-O2 -fno-inline"` keeps them apart.

The container's image, `blorp-profile`, is the CI image of the base's
`scripts/ci-image/Dockerfile` plus valgrind. Building it once downloads
valgrind and Ubuntu's package lists. Seeds come from the seed store
`scripts/ci` uses. The counts are of a Linux build, so they attribute a macOS
`self-compile-cost` change rather than reproduce it. A run takes several
minutes. Its directory, `blorp/build/instruction-profile/<base>-<candidate>/run-<random>/`
unless `--output` names one, keeps `report.txt`, every function's counts in
`functions.tsv`, the cachegrind output, the build logs and both generated
compilers' C.

### Self-compile attribution

```sh
blorp/scripts/attribution/run [--output DIRECTORY] [--stage STAGE]... [--top N]
```

[`attribution/run`](scripts/attribution/run) measures the compiler compiling
itself (macOS and Apple Clang; several minutes). It reports List and String
update copies by Blorp function and C statement, atomic reference-count
operations by kind and source, allocations by kind and site, a `sample`
profile of an `-O2` self-compile, and the cycles that plain counts save over
atomic ones. Its stages are `build`, `markers`, `copies`, `rc`, `allocations`,
`profile`, `timing` and `report`, which `--help` describes. Raw data and the
markdown tables go to the ignored `build/attribution/`.

The `markers` stage builds a compiler from a scratch copy of `src` whose
`emit.brp` is patched to mark each reference-count operation with its source;
the `copies` and `rc` stages rewrite the generated C. The emit patcher replaces
the two functions that emit ownership operations, keeping the signatures it
finds, and reads each owner's kind from the blocks that `own` publishes, so
changes to how emit writes C leave it working. Renaming those functions, or a
change to the ownership IR or to the runtime helpers' C shapes, can still
break a patcher, and no gate runs them. A patcher that no longer fits stops its
stage and says what it expected; update it in
[`patch_emit_markers.py`](scripts/attribution/patch_emit_markers.py) or the
instrumenter.

## Bootstrap

`make -C blorp` builds the compiler with a pinned seed: an earlier compiler,
published as a release. [`bootstrap.env`](bootstrap.env) names the release
tag, its source commit and a SHA-256 digest for each native target (macOS
ARM64, Linux x64 and Linux ARM64). GitHub's releases can no longer be
fetched, so the seeds come from a local seed store that
[scripts/README.md](../scripts/README.md#blorp-seed-build) describes.
[`scripts/blorp-compiler-bootstrap`](../scripts/blorp-compiler-bootstrap)
takes the seed for this machine from its cache, or downloads it when the
cache lacks it, verifies the digest and runs
it on `blorp/src/main.brp` to produce `blorp/build/blorp.c`, which `make`
links. The compiler's own source can use only what the seed supports.

The embedded standard library is a generated module,
`blorp/build/generated/embedded_library.brp`, which `src/common/analysis/load/load.brp`
imports. The seed builds [`scripts/embed_library.brp`](scripts/embed_library.brp),
and `make -C blorp compiler` runs it whenever a library file, a library folder
or the generator changes. It embeds every non-test `.brp` file under the
library at any depth (skipping sibling `*.test.brp` files), named by its path
below the root, such as `files/read.brp`. Anything that
compiles `src/main.brp` directly (a benchmark recipe, a seed workflow) must run
`make -C blorp build/generated/embedded_library.brp`
first. The generated file is not formatted, and the repository formatting
gate does not walk `blorp/build`; format the files you changed rather than
running `blorp format blorp`. The gate's roots are `blorp/scripts`, `blorp/src`,
`blorp/standard_library` and `blorp/test`.

`scripts/blorp-fixpoint --prove` checks that the compiler reproduces itself:
the seed builds A, A builds B and B builds C. B and C must emit identical C,
and A and B must agree on every fixture. The seed workflow proves the same
on every target, and also runs the components and the e2e selection under B,
after each push to main and on a manual branch run of the Blorp workflow,
which publishes nothing. [AGENTS.md](AGENTS.md) says when a change runs which.
Artifacts stay under `blorp/build/fixpoint/`.

A seed rotation moves the pin forward. Once the seed workflow has published
and qualified a release for every target, one change updates the tag, source
commit and all three digests in `bootstrap.env` together, after the gates
[AGENTS.md](AGENTS.md) names for a pin change pass against the new pin.
[scripts/README.md](../scripts/README.md#rotating-the-seed-pin)
describes the resolver, its cache and the rotation in full.
