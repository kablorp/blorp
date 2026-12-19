# Documentation: show, look up and check what Blorp programs say about themselves

Status: proposed on 2026-12-17, against main `a88134b29`. "Settled" holds
Keith's choices. Landing 1 landed as `ff965b13f` on 2026-12-17 (see "Landing 1
results"), and landing 2 as `4e760dc76` the same day (see "Landing 2
results"). Landings 3 and 4 landed on 2026-12-18 (see "Landing 3 results"
and "Landing 4 results"). Landing 5 is split: 5a, the link finder and
checked links, landed on 2026-12-18 (see "Landing 5a results"), and so did
5b, folder pages (see "Landing 5b results"). Every landing in the table has
landed; the later ones wait for a need.

## Problem

Blorp code is documented, and nothing reads the documentation.

- The standard library has 664 `---` blocks, and no tool shows them. Hovering
  `to_url` in an editor shows its name and purity, not its parameters, its
  result or its documentation:

  ```text
  `pure func to_url`

  Pure — requires no permissions.
  ```

  Hovering a type such as `Url` or `UrlError` shows nothing.
- The library is built into the `blorp` binary, so neither a person who
  installed `blorp` nor an LLM writing Blorp can read it outside an editor.
  An LLM reads source or guesses; the documentation and declaration lines of
  `url` are 3.9 KB against 35.7 KB of source.
- Nothing checks documentation, though LLMs will write most of it.
- No tool can ask Blorp to describe a program's modules and declarations.

Reproduction: `drive.py` (see "Evidence") sends six hovers on `app.brp` to
`blorp lsp` and prints each answer.

## Background

- **Syntax.** A line holding only `---` at column 1 opens a documentation
  block, which the next such line closes (README, "Source layout"). `--- x` is
  a comment. The lexer keeps comments in `LexedProgram.comments`
  (`src/common/syntax/syntax.brp:276`), which the parser never reads. Every
  parsed declaration carries `start`, its first token's span (`syntax.brp:1611`).
- **How blocks are written.** Each of the 905 blocks in `standard_library`,
  `src` and `test` is directly above a declaration or at the top of a file.
  The library documents public declarations with blocks
  (`standard_library/README.md:127`); the compiler uses `--` comments. 62 of
  the 64 library modules users import begin with a `--` header, not a block.
- **Members.** Fields, variants and trait methods cannot have a block; 276
  library members have a `--` comment above them instead.
- **Hover.** `hover_markdown` (`src/lsp/server.brp:1107`) builds its text
  from `function_hover` (`src/common/analysis/check/check.brp:1083`). Each
  analysis the server keeps holds every module's text, the library's included
  (`SealedAnalysis.sources`).
- **An earlier plan** (`codex/documentation-plan`, uncommitted) proposed
  `folder.blorp.md`, `@format` labels, an HTML renderer and review bundles.
  This plan replaces it.

## Settled

Keith decided 1, 3, 4 and 5 in the earlier plan, and the rest on 2026-12-17:

1. `---` stays the syntax. Block text is literal Markdown, with no
   interpolation or evaluation.
2. A folder's `README.md` is its documentation page. Other pages are ordinary
   `.md` files that a README links to. ("We can always migrate away from it.")
3. Links are standard Markdown. Links into code are checked, and a folder's
   page links only into that folder and below.
4. Checking documentation and requiring it are separate.
5. Blorp never chooses a model, calls one or handles credentials.
6. Descriptions an LLM writes are ordinary documentation, in the same places
   as any other. Git records who wrote what; on the platform described below,
   a person's change is a commit that names them. Nothing in the source marks
   who wrote a block.
7. A graphical platform for building systems through LLMs informs this design
   but is not its goal.
8. The library's module headers become `---` blocks: landing 2 turns the 62
   header comments into module text, keeps notes for maintainers in `--`
   comments, and changes the rule in `standard_library/README.md`.
9. A link inside a block is `#Name`, checked against the names its module
   declares or imports.
10. No HTML renderer and no review bundles (see "Rejected").
11. `--- text` is an error in the lexer. LLMs used to Lua or Haskell write
    `--- Returns...` and get a comment, silently; no file in the repository
    has such a line:

    ```text
    error: `--- ` starts a comment here, not a documentation block
    help: put --- alone on its line to open a block, or write -- for a comment
    ```
12. `blorp doc` names are written as imports: `url` is the library's,
    `./src/url` is yours (see "Naming").

## Proposed solution

### What a block describes

1. A block whose closing fence is on the line directly above a declaration's
   first token, such as `private`, `pure` or `@tail_recursive`, describes that
   declaration.
2. The first block of a file, with only comments above it, describes the module
   when the line below it is `import:`, a blank line or a comment.
3. Any other block describes nothing, and `--check` reports it. That includes a
   block directly above an `implements` block or a `test`, which have no name,
   even at the top of a file.

Run with the compiler's own lexer and parser over every file in
`standard_library`, `src` and `test`, the spike found no block that describes
nothing. (Its rule 2 did not yet look at the line below; the four module
blocks with a comment or a blank line below them fit the rule as stated.)

```blorp
---
Prices orders. Every amount is in cents.
---
import:
    ./discounts: Discount


---
The price after `discount`, never below zero.
---
pure func final_price(price: Int, discount: Discount) -> Int:
    (price - discount.cents).max(0)
```

A module with no imports separates its block from its first declaration with
a blank line, which the formatter keeps.

### What is shown for a declaration

Its header as written, from its first token after any `@tail_recursive`
line, `private` included:

- a function up to its result type;
- a constant's name and type, without its value, which may span many lines;
- a record, union, trait or built-in type header, in landing 1: a built-in
  type by its name, as `type List[t]`;
- from landing 2, a record, union or trait whole, each member with the `--`
  comment above it. Those comments are how members are documented, so no new
  syntax is needed. A union shown to another module leaves out its private
  variants, by the parsed variant's mark (`effective_visibility`,
  `src/common/syntax/syntax.brp`), so a `resource union`'s one variant is
  left out and a `private_create` one is shown.

Declarations inside an `implements` block, fields, variants and parameters
have no documentation of their own; hover shows them as today.

### Hover

Hover shows the declaration, its documentation, then the facts it shows today.
The spike's answer for `to_url`:

````text
```blorp
pure func to_url(text: String) -> Result[Url, UrlError]
```

Parses `text` as an RFC 3986 URI (section 3), validating the scheme, user info, host,
port, path, query and fragment. [...]

Pure — requires no permissions.
````

Types get an answer too. The server parses only the module that declares the
name, from the text the analysis read; compilation does no new work. At `-O2`, hovering `to_method` in `network/http.brp`, the largest
module, takes about 3 ms after the first request.

### `blorp doc`

```text
usage: blorp doc [OPTION ...] [NAME ...]

Shows the documentation of the standard library, packages and your own code.
Each NAME is written as an import would write it, then optionally `.` and a
declaration:

  url                                 a library module
  url.to_url                          one of its declarations
  ./src/orders                        your folder: its README.md, then its modules
  ./src/orders/pricing                your module; ./src/orders/pricing.brp also works
  ./src/orders/pricing.final_price    one of your declarations

With no NAME it lists the library's modules; `blorp doc ./` shows your own
folder. It reads each module on its own, so a program that does not
type-check still has documentation.

options:
  --private                 include private declarations
  --check                   show nothing; report documentation that is wrong
  --undocumented            show nothing; list what has no documentation
  --json                    print the documentation as JSON
  --library-root DIRECTORY  use this standard library directory instead of the one
                            built into blorp
  --packages-root DIRECTORY use this first-party packages directory instead of the
                            ones built into blorp
  -h, --help                show this help
```

The output is Markdown:

````text
$ blorp doc url.to_url
## url.to_url

```blorp
pure func to_url(text: String) -> Result[Url, UrlError]
```

Parses `text` as an RFC 3986 URI (section 3), [...]
````

A module shows its text, then each public declaration in written order. A
folder shows its `README.md`, then each module and subfolder with its text's
first paragraph. A subfolder is listed, with `/` after its name, when a module
or a README lies below it; its text is its README, whose first paragraph comes
after the `#` headings at its top. A path names a folder when it ends in `/`,
or when a folder is there and no module of that name, so each entry of a
listing names what it lists. A link to a folder is followed, as `blorp format`
follows a root. Several
modules: `blorp doc ./src/orders/*.brp`.

A library name that is not there exits 2, as an unknown command does
(`blorp help nope`), with help naming the likely meaning:

```text
blorp: error: no library module is named `parse_int`
help: `string` declares it: blorp doc string.parse_int
```

- A bare name that library modules declare lists each of them, as above. It
  never shows one in its place, which would be a hidden fallback.
- A name that is a path in the current directory, such as `src/orders/pricing`,
  suggests `./src/orders/pricing`.
- A declaration a module lacks, as in `url.nope`, suggests `blorp doc url` to
  list what it declares.

Your own path that cannot be read exits 3, as in `blorp format`. A file that
does not parse exits 1 with its diagnostic.

### Naming

Keith chose import spelling on 2026-12-17 (settled 12), after these examples:

```sh
blorp doc url                               # the library's url module
blorp doc url.to_url                        # one of its declarations
blorp doc test                              # the library's test module
blorp doc ./test                            # your test/ folder
blorp doc ./src/orders/pricing              # your module
blorp doc ./src/orders/pricing.brp          # the same, as tab completion writes it
blorp doc ./src/orders/pricing.final_price  # one of your declarations
```

This is the spelling a module's own import block uses:

```blorp
import:
    url: Url, to_url
    ./validation: validate_order
```

The alternative, plain paths for your own code:

```sh
blorp doc src/orders/pricing.brp
blorp doc src/orders/pricing.brp.final_price
blorp doc test      # in blorp/: the library's test module, or the test/ folder?
```

Plain paths need a rule for a name that is both, as `test` is in `blorp/`.
Preferring the folder makes the answer depend on the current directory, so a
project with a `time/` folder loses the library's `time`. Preferring the
library ignores a folder that is right there. With import spelling `./` is
always yours; it costs two characters, and a likely first try gets help:

```text
$ blorp doc src/orders/pricing
blorp: error: no library module is named `src/orders/pricing`
help: for the file in this directory, write blorp doc ./src/orders/pricing
```

### `--check` and `--undocumented`

`--check` reports, as `path:line:column: message` with a help line:

- a block that describes nothing. When blank lines separate it from a
  declaration, the help says so: `remove the blank line between this block and
  final_price on line 12`, the likeliest slip;
- in a block, a link with a path, such as `./pricing.brp#final_price`, with the
  help `write #final_price` (landing 5: only its link finder knows what in a
  block is a link, outside code spans, code blocks and escapes);
- a link into code whose target does not exist (landing 5).

`--undocumented` lists each public declaration and module with no
documentation, a work list for a person or an LLM (`--private` adds private
ones). `--check` covers every block. Both exit 1 when they report something,
as `blorp format --check` does. Both read whole modules: a library module, your
file, every module below your folder, and with no NAME the current directory,
as `blorp format` does; a declaration is a usage error.
`--undocumented` today lists 104 public library
declarations: 73 constants, such as HTTP's `GET` and the colours, 28 `decode_*`
functions that are public only for their tests, and 3 others. Nothing runs it
as a gate until those are settled.

### Folder pages and links

A folder page links into code with a relative path, below its folder, and
`#` with a declaration name:

```markdown
[Validation](./validation.brp#validate_order) comes before
[pricing](./pricing.brp#final_price).
```

A block links to any name its module declares or imports, with no path:

```markdown
Returns the [`Bytes`](#Bytes) that were read.
```

A moved file keeps its links, since its imports say where each name comes
from. In a README `#usage` stays a heading link; in a block `#` always names a
declaration, one the module declares or imports. Other links are left alone
and never fetched. Links are found as CommonMark 0.29 finds them, by a link
finder rather than a full Markdown parser (see "Landing 5 growth audit").

### `--json`

The same facts as the text, and each module's imports, from parsing alone, in
one document on one line. With no NAME it holds every library and package
module whole; a declaration NAME keeps its module with that declaration only.
`--check` or `--undocumented` beside it is a usage error. A folder NAME adds
the facts of its page: the folder and each subfolder its page lists to
`folders`, each with its README whole or `null`, and its modules whole to
`modules`. A module has no `path`: your module's name is its path without
`.brp`, and a library module has no file of yours.

```json
{
  "version": 1,
  "folders": [{ "name": "./src/orders", "documentation": "# Orders\n..." }],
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

Analysis facts, such as the names a body uses and a function's permissions,
need a whole program; they come when a tool needs them (`check.brp` already
publishes `name_uses` and `function_permissions`).

### What the platform idea needs from this

The platform is not the goal, but nothing here should block it:

- **Keys:** module name plus declaration name; compiler identities never
  leave one run.
- **Staleness:** the JSON keeps a declaration apart from its documentation, so
  a tool can tell which changed and fingerprint what it needs. Blorp stores
  no fingerprints.
- **Authorship:** git (settled 6).
- **Intent:** an LLM describing code an LLM wrote will agree with it even when
  it is wrong, so what a person asked for must be written down, in a README or
  module text, to judge both against. That is writing guidance in landing 2,
  not a mechanism.

### Rejected

- **A `--- @generated` marker.** Git already records who wrote what.
- **Attaching documentation in the parser or in analysis.** Every compile
  would pay for something only readers use. Hover parses one module when asked.
- **`--` comments as documentation, as in Go.** The library relies on telling
  maintainers' notes from users' documentation. Members are the exception: they
  have no other way.
- **An HTML renderer and review bundles.** Markdown and JSON cover people,
  LLMs and tools, and code hosts render a README. Bundled test evidence needs
  a record of test runs that nothing keeps.
- **`@format` labels** on blocks or strings: no block needs one, and labels on
  ordinary strings are a separate language change.
- **`folder.blorp.md`**, and links that leave a folder page's folder (settled 2
  and 3).

## Code

### Landing 1: hover

New `src/common/syntax/documentation.brp`, from the spike (159 lines). It pairs
blocks with declarations by position, using only the lexer's and the parser's
output:

```blorp
-- A declaration's documentation is the block whose closing fence is the line
-- above its first token. The first block of a file that describes no
-- declaration, when nothing but comments is above it, describes the module.
pure func module_documentation(
    lexed: LexedProgram,
    contents: ParsedModuleContents
) -> ModuleDocumentation:
    source = lexed.source_text
    var blocks: Dict[Int, Span] = empty()

    -- A span ends before its LF, so the line below starts one byte later.
    for comment in lexed.comments:
        if comment.documentation:
            blocks = blocks.set(comment.span.end + 1, comment.span)
    [...]
```

`hover_markdown` today (`src/lsp/server.brp:1107`) starts from the referent:

```blorp
private pure func hover_markdown(analysis: Analysis, referent: Referent) -> Option[String]:
    match referent:
        FunctionReferent(id):
            analysis
                .function_hover(id)
```

After the change it first finds what was written, from the text the analysis
read:

```blorp
-- The declaration `referent` names, as its module wrote it: None for a name
-- declared inside another, such as a parameter, a field or a method.
private pure func written_declaration(
    analysis: Analysis,
    sources: SourceInputs,
    referent: Referent
) -> Option[WrittenDeclaration]:
    span ?= analysis.declaration_span(referent)
    module ?= span.source.source_module()
    file ?= sources.modules.get(module.module_number())

    match lex(span.source, file.contents, PROGRAM_NAMES.names):
        Ok(lexed):
            match lexed.parse_module(module):
                Ok(parsed):
                    lexed
                        .module_documentation(parsed.module_contents())
                        .declarations
                        .find(pure func(row: WrittenDeclaration) -> Bool: row.name.span == span)
                Err(_):
                    None
        Err(_):
            None
```

The facts part stops repeating the name when a written declaration is shown.
A method inside an `implements` block has none, so its hover keeps the name
it shows today (`pure func show`). The spike's `line_end` repeats
the formatter's private one in `src/format/trivia.brp`; the landing shares
one in `common/syntax`.

### Landing 2: the command

`src/doc/doc_command.brp` follows `src/format/format_command.brp`: options
read into a request, then one pure function per page. Library text comes from
`embedded_library_text` (`src/common/analysis/load/load.brp:180`) or the
`--library-root` directory. `src/main.brp` gains `doc`, and
`test/test_layout/test_dependencies.brp` a layer:

```blorp
private DOC_LAYER: Layer = {
    directory = "blorp/src/doc",
    allowed = [
        "blorp/src/doc",
        "blorp/src/common/analysis",
        "blorp/src/common/cli",
        "blorp/src/common/syntax",
        "blorp/src/common/utils"
    ]
}
```

## Scope and non-goals

In scope: the files named above; `README.md` (language server, commands, and
a new "Documentation" section with writing guidance); `grammar.ebnf` for
settled 11; `standard_library/README.md` and the library's headers for
settled 8; `NEXT.md`.

Not in scope: anything the platform does (storage, staleness, revisions,
deployment), HTML, checking examples inside documentation, and documentation
in completion items, a small follow-up to landing 1.

Nearby: `claude/test-runner-plan` holds `blorp test` landing 8, uncommitted,
in `src/test/`, `src/common/launch/` and the loader, none of these files.

## Risks and unknowns

- **A block that moves silently.** Deleting the blank line under the block of
  a module with no imports makes it describe the first declaration.
  `--check` cannot see that; `--undocumented` reports the module only when
  nothing else describes it. The formatter keeps the blank line (checked by
  hand on 2026-12-17; landing 1 adds a formatter test).
- **Finding links.** A link is only real outside code spans, fenced and
  indented code blocks and backslash escapes. Spike: in landing 5, before
  anything else, write the link finder and run it over the repository's 63
  `.md` files and 905 blocks; spend at most half a day. Continue if it finds
  every link a CommonMark renderer finds and nothing else, within 400 lines;
  otherwise report back with the failing cases.
- **Hover's cost.** One lex and parse per hover; the first hover after an edit
  also waits for analysis, as now. Measured at 3 ms for the largest module.
- **Name spelling.** A trailing `.brp` always means a file, never a
  declaration named `brp`.

## Dependencies

None: every decision is settled.

## Landings

Each is one squashed commit that updates the README with its behaviour. Line
ceilings are net production lines in `src/`. Landing 1's comes from the
compiled spike, which showed headers only; the others are estimates, and
exceeding one triggers a growth audit. A normal compile does no new work. So
in every landing the base and the candidate compiler, each compiling the
base's source, write identical C, and self-compile allocations and
instructions stay within +0.05% and +0.40% on that fixed input
(`blorp/scripts/self-compile-cost`). Landing 2's edits to library headers
change the embedded library's text, so the C of the compiler's own source
changes there; the cost limits still hold.

| Landing | Delivers | Ceiling |
| --- | --- | --- |
| 1 | Hover shows declarations and their documentation, types by their header | 335 (was 260); landed 333 |
| 2 | `blorp doc`, types shown whole, library module text, README guidance | 765 (was 450); landed 764 |
| 3 | `--check`, `--undocumented`, and settled 11 | 190 (was 150); landed 189 |
| 4 | `--json` | 205 (was 150); landed 201 |
| 5a | The link finder, and `--check` of links in blocks and READMEs | 1,400 (finder 1,155, Keith, 2026-12-18); landed 1,388 |
| 5b | Folder pages, and `folders` in the JSON | 233 (was 220, Keith, 2026-12-18); landed 233 |

Later, when needed: analysis facts in the JSON, checked examples, HTML.

## Testing

Start each landing with a test that fails before it.

- `test/test_common/test_syntax/test_documentation.brp`: a block above a
  declaration, above an annotation, above `private`; a module block above
  imports, and above a declaration with a blank line; a block with no blank
  line in a module with no imports; blocks above `implements` and `test`, at
  the top of a file and further down; a module block with a comment below it;
  two blocks above one declaration; a block at the end of the file; a
  multi-line constant; an annotated private function, shown without its
  annotation.
- `test/test_lsp/test_server.brp`: the existing hover expectations change;
  add a documented function, an undocumented one, a type, a library function,
  a constant, and a method inside an `implements` block, which keeps its
  name. Landing 2 adds a union with a private variant.
- `test/test_format/`: a module block with no imports keeps the blank line
  below it.
- `test/test_main/cli.brp` and a new `test/test_doc/`: each NAME form, a
  folder with and without a README, `--private`, a name that is not there
  with its suggestion, a file that does not parse, and exit statuses.
- `test_documentation.brp` also checks that no block in `standard_library` or
  `src` describes nothing, through the same function, so it pins no count.
  `test/` is left out: the formatter's fixtures put a block above a `test` on
  purpose.
- Wiring: each new suite joins `COMPONENT_SOURCES` in `test/driver/driver.brp`,
  or a full run fails; landing 2 adds `DOC_LAYER` to
  `test/test_layout/test_dependencies.brp` and `blorp/src/doc` to
  `MAIN_LAYER.allowed`.

Break one rule (attach two lines up) and confirm only its tests fail:

```bash
make -C blorp compiler
make -C blorp test-target-components TARGET_COMPONENT_SOURCES="blorp/test/test_common/test_syntax/test_documentation.brp blorp/test/test_lsp/test_server.brp"
make -C blorp test
blorp/scripts/self-compile-cost a88134b29 HEAD --rounds 3
```

## Acceptance criteria

- [x] Landing 1: hovering `to_url` from a user program answers the text under
      "Hover"; hovering `Url` answers its header and documentation; hovering a
      parameter answers as today; hovering a method in an `implements` block
      still names it.
- [x] Landing 1: the base and the candidate compiler write identical C for the
      base's `src/main.brp` (the spike's build wrote identical C for the
      current `src/main.brp`).
- [x] Landing 2: `blorp doc url.to_url` prints the page under "`blorp doc`" and
      exits 0; `blorp doc parse_int` prints the error and help shown and exits 2;
      `blorp doc src/main` suggests `./src/main`.
- [x] Landing 2: `blorp doc` lists all 64 user-facing library modules, each
      with a description (and the `audio` package, 65 in all).
- [x] Landing 3: `blorp doc --check ./standard_library` exits 0; a fixture with
      a block above `implements` exits 1 with its location.
- [x] Landing 4: `blorp doc --json url` is valid JSON with the shape above.
- [x] Landing 5a: a fixture README with a link to a renamed function exits 1
      under `--check`, naming the link's line and column.
- [x] Landing 5b: `blorp doc ./` in a folder with a README, a module and a
      subfolder with its own README prints the README, then the module and
      the subfolder, each with its first paragraph.
- [x] Every landing: line ceiling met, cost within the limits above.

## Handback

Return the branch and commit, evidence for each criterion, the line count and
the cost. Stop and ask, with the failing case and options, if an attachment
rule misattaches real code, a landing passes its ceiling, or import-spelled
names or `#Name` links prove unworkable.

## Landing 1 results

Built on 2026-12-17 as one commit on `claude/documentation-plan`; landed with
the plan as `ff965b13f` the same day.

- **Tests.** `test_documentation.brp` 13 of 13, `test_server.brp` 126 of 126
  and `test_layout.brp` 91 of 91 (`blorp/build/scratch/suites-final.log` in
  the worktree). Oracles: attaching one byte off fails 10 of the 13; letting
  any token below make module text fails only the `test`/`implements` case.
- **Hover** from `blorp lsp`: as under "Hover" for `to_url`, `max` and
  `final_price`; `private_create record Url` and `fixed union UrlError` with
  their documentation. About 6 ms per hover on `network/http.brp` after a
  55 ms first request (`timing.py`, default build).
- **Cost** (`blorp/scripts/self-compile-cost a88134b29 687856250 --rounds 3`,
  macOS arm64, samples in the worktree's
  `blorp/build/self-compile-cost/a88134b29-687856250/`; the landing commit
  differs from 687856250 only in Markdown): fixed-input allocations 18,954,475
  and peak heap +0.0000%, instructions -0.14%, C identical
  (`f2a69ded236c9913`); own source allocations +0.34%, from the larger
  source.
- **Lines: 333 net against 260.** The ceiling came from the spike, before
  review added the module rule's look below, exact header ends for generic
  types and annotated functions, facts that do not repeat a shown name, and
  hover's referent filter. The code review's growth audit found no cut that
  keeps planned behaviour. The module rule and the list of blocks that
  describe nothing (about 30 lines) have no reader before landings 2 and 3.
  Keith raised the ceiling from 260 to 335 on 2026-12-17, keeping them in
  landing 1.
- **Review** (code-reviewer): no blockers; fixed a stale comment on `start`,
  documented the unreachable defaults, derived `print`'s header in the test
  instead of pinning library signatures, added a trait hover case.

## Landing 2 results

Built and landed on 2026-12-17, on top of `ff965b13f`.

- **What it does.** `blorp doc` as under "`blorp doc`", except that its help
  leaves out folder names, `--check`, `--undocumented` and `--json` until the
  landings that add them; folder pages stay in landing 5. Records, unions and
  traits are shown whole, a union and a trait to the end of their last
  member's line, so a trailing comment stays. Importers do not see a hidden
  variant or the comments on its lines. With no NAME the listing holds the
  library's and the packages' modules. A library name that is not there names
  the modules that declare it, and a path here is shown with `./`.
- **Module text.** 62 library headers became `---` blocks whose first
  paragraph says what the module is for, with maintainers' notes kept as `--`
  lines below them; `environment.brp`, which had no header, and the `audio`
  package got one too. A test checks that every module users import has
  module text.
- **Tests.** `test_doc_command.brp` 11 of 11, `test_documentation.brp` 15 of
  15, `test_server.brp` 126 of 126, `test_dependencies.brp` 15 of 15,
  `test_command_line.brp` 52 of 52 and `test_layout.brp` 91 of 91
  (`blorp/build/scratch/suites-l2.log` in the worktree); seven `blorp doc`
  cases in `cli.brp`, run by `make -C blorp test-e2e-platform`. Three audio
  permission cases pinned line numbers in `audio.brp`, which its new block
  moved down by three. Oracles: showing hidden variants to importers fails
  exactly the three tests that check them, one per suite; cutting a hidden
  variant at its end instead of its line's end fails the unit test; ending a
  union or a trait at its last member instead of that line's end fails the
  two tests with trailing comments.
- **Cost** (`blorp/scripts/self-compile-cost ff965b13f 3120b6481 --rounds 3`,
  on the final source, macOS arm64, samples in the worktree's
  `blorp/build/self-compile-cost/ff965b13f-3120b6481/`): fixed-input
  allocations 19,074,814 and peak heap 259,036,530 bytes, both +0.0000%,
  instructions +0.07% (median of 3), C identical (`97f1fc525d994a87`); own
  source allocations +0.70%, peak heap +2.36%, instructions +0.74%, from the
  larger source and library text. The commit before the review measured
  instructions -0.06%, so the difference is noise.
- **Lines: 764 net against 765 (was 450)**: `doc_command.brp` 595,
  `documentation.brp` +137, `syntax.brp` +16, `main.brp` +15, `load.brp` +7,
  `server.brp` +5, `format.brp` -11. The 450 was estimated before the code. The code review's
  growth audit found cuts that keep every behaviour worth about 90 lines;
  those applied (modules read straight from the embedded copy and from a
  directory, one path for printing a module, a quiet search for a missing
  name) saved few once formatted, and the review's two fixes added about 15.
  Cuts that drop behaviour: `--library-root` and `--packages-root` (about
  110; the compile command has both, and a CLI test uses the root to check
  that the embedded text matches the directory), the suggestions for a
  missing name (about 70), packages (about 25). The reviewer recommends
  keeping the behaviour and raising the ceiling. On 2026-12-17 Keith kept
  the behaviour and raised the ceiling from 450 to 765.
- **Review** (code-reviewer): no blockers. Fixed: a union whose last variant
  is hidden built an inverted last piece that only an empty default hid, and
  a trailing comment on the last member of a union or trait was lost; the
  listing's heading names packages; a missing name's search no longer prints
  the diagnostics of library modules that do not parse; the CLI tests use a
  fixture library for the suggestion, and cover several names, `--private`
  and the status.

## Landing 3 results

Landed on 2026-12-18, built on top of `faba1ad5c`.

- **What it does.** `blorp doc --check` reports each block that describes
  nothing as a diagnostic at its opening fence, and names the declaration and
  its line when only blank lines separate them. `--undocumented` lists the
  module when it has no text and each public declaration with no block;
  `--private` adds private ones. Both print no page, read whole modules (a
  library module, your file, every module below your folder, and with no NAME
  the current directory, as `blorp format` does), reject a declaration as a
  usage error (2), and exit 1 when they report something. The lexer rejects a
  comment that is exactly `---` and then text, wherever it starts, with
  settled 11's message and help; `----` and an indented `---` alone stay
  comments, and a fence that ends in CR still gets the line-ending error.
- **Deferred to landing 5:** the report of a link with a path in a block. Only
  landing 5's link finder knows what in a block is a link, outside code spans,
  code blocks and escapes; a pattern here would be the heuristic the "Finding
  links" risk rules out.
- **The library.** `blorp doc --check ./standard_library` and `./src` exit 0.
  `--undocumented ./standard_library` lists 104 declarations in user-facing
  modules (73 constants, 28 `decode_*` functions and 3 others, as predicted)
  and 242 items in internal `_` modules, whose headers stay `--` comments.
- **Tests.** `test_doc_blocks.brp` 11 of 11, `test_documentation.brp` 16 of 16,
  `test_doc_command.brp` 13 of 13, every lexer suite 208, `test_server.brp`
  126, `test_tokens.brp` 16, `test_dependencies.brp` 15,
  `test_command_line.brp` 52, the formatter's suites 100 and
  `test_conformance.brp` 89 (`blorp/build/scratch/suites-l3*.log` in the
  worktree); three new CLI cases: a folder, a file and the current directory
  under `--check`, `--undocumented` with and without `--private`, and a
  declaration as a usage error. `make -C blorp test-e2e-platform`: 1021 passed,
  none failed (`e2e-platform-l3.log`, before the CR fix, which only the lexer
  suites cover). Oracles: dropping the lexer rule, the declaration below a
  block and `--private` in `--undocumented` at once failed exactly the four
  tests that protect them (`oracle-l3.log`); the CR test fails on the commit
  before its fix, as the review showed by hand.
- **Cost** (`blorp/scripts/self-compile-cost faba1ad5c 8e520cc55 --rounds 3`,
  on the final source, macOS arm64, samples in the worktree's
  `blorp/build/self-compile-cost/faba1ad5c-8e520cc55/`): fixed-input
  allocations 19,370,514 and peak heap 267,229,659 bytes, both +0.0000%,
  instructions -0.01% (median of 3), C identical (`1e54d25e5d3a298c`); own
  source allocations +0.15%, peak heap +0.13%, instructions +0.11%.
- **Lines: 189 net against 190 (was 150)**: `doc_command.brp` +141, `documentation.brp`
  +27, `lex.brp` +21, `source_walk.brp` 0; tests +269. The 150 was estimated
  before the code. The first build was 254; folding the checks into the
  existing show path, name-first boolean calls the formatter keeps on one
  line, and fewer imports brought it to 186, and the review's CR fix added 3.
  The review's growth audit found about 10 to 15 more lines that keep every
  behaviour (the current-directory default moved into option parsing, a
  declaration rejected before its file is read, no `Result[Int, Int]` in
  `check_below`), so about 175. Cuts that drop behaviour: the help naming the
  declaration below a block (about 30, with `UnattachedBlock`), folders and
  the current directory (about 30). On 2026-12-18 Keith kept the behaviour
  and raised the ceiling from 150 to 190.
- **Review** (code-reviewer): no blockers, two should-fixes, both fixed: a
  CRLF file that opened with a fence got the new error instead of the
  line-ending one, and this record. Nits: a comment on `for_importers` in
  `check_module` added; check and undocumented findings print grouped, not in
  source order; the module's finding shares 1:1 with a declaration on line 1.

## Landing 4 results

Landed on 2026-12-18, built on top of `94e4b254e`.

- **What it does.** `blorp doc --json` prints one document on one line: a
  `version`, then each NAME's module with its name, text, imports as written
  and declarations, each with its name, kind, visibility, line, written form
  and documentation, `null` where there is none. With no NAME it holds every
  library and package module whole. A declaration NAME gives its module with
  that declaration only, so two declarations of one module give it twice; a
  NAME that fails is reported on stderr and the document holds the others.
  `--json` beside `--check` or `--undocumented` is a usage error.
- **Left for later:** `folders` comes with folder names in landing 5. A module
  has no `path`: your module's name is its path without `.brp`, and a library
  module has no file of yours.
- **Structure.** `documentation.brp` records each declaration's kind as a
  `DeclarationKind`, named by `kind_name`. In `doc_command.brp` a NAME is
  resolved once, by `named_module`, for the page, the checks and the JSON,
  replacing `show_library_name` and `show_own_module`; `shown_declarations`
  picks what the page, the JSON and the missing-name search show.
- **The library.** `blorp doc --json --library-root blorp/standard_library`
  holds 64 modules and 734 declarations, 252 KB of valid JSON.
- **Tests.** `test_doc_command.brp` 15 of 15 (two exact-JSON tests: the page's
  facts, and each kind and import form), `test_documentation.brp` 16,
  `test_server.brp` 126, `test_command_line.brp` 52, `test_dependencies.brp`
  15 (`blorp/build/scratch/suites-l4*.log` in the worktree); a CLI case runs
  a declaration, the whole library, a failing NAME beside two declarations of
  `url`, and `--json --check`. `make -C blorp test-e2e-platform` on the final
  code: 1022 passed, none failed (`e2e-platform-l4.log`).
  Oracle: dropping `./` from imports, naming a trait `union` and accepting
  `--json --check` at once failed exactly the two JSON tests and the options
  test (`oracle-l4.log`).
- **Cost** (`blorp/scripts/self-compile-cost 94e4b254e d6db42106 --rounds 3`,
  on the final source, macOS arm64, samples in the worktree's
  `blorp/build/self-compile-cost/94e4b254e-d6db42106/`): fixed-input
  allocations 19,399,672 and peak heap 267,566,516 bytes, both +0.0000%,
  instructions -0.17% (median of 3), C identical (`6d9cf2047cdc76cc`); own
  source allocations +0.16%, peak heap +0.14%, instructions +0.22%.
- **Lines: 201 net against 205 (was 150)**: `doc_command.brp` +165, `documentation.brp`
  +36; tests +209. The 150 was estimated before the code. The first build was
  229; the kind's name moved beside the kind, the page and a declaration
  share their sections, and long errors are bound first, bringing it to 200,
  and the review's comment added 1. The review's audit found about 15 lines
  more that keep every behaviour, mostly comments and helpers the style asks
  for, so about 185. Cuts that drop behaviour: `imports` (about 25, with the
  import spelling), the usage error for `--json --check` (about 11, after
  which `--json` would win silently). On 2026-12-18 Keith kept the behaviour
  and raised the ceiling from 150 to 205.
- **Review** (code-reviewer): no blockers, three should-fixes. Fixed: two
  declarations of one module give it twice, now documented and tested with a
  failing NAME beside them; a declaration NAME's sections join as a page's
  do. Answered: the import spelling's empty default is never taken, since
  every id comes from lexing the module, which a comment now says, as the
  parser's own spelling does. Nits fixed: the README says to check the status,
  the help reads "and --json shows them whole", a long line rewrapped.

## Landing 5 spike

Run on 2026-12-18, as "Finding links" under "Risks" asks: the link finder
first, at most half a day, against a CommonMark renderer.

- **The finder.** `src/doc/links.brp` (uncommitted to main; on
  `claude/documentation-plan` only): `markdown_links(text)` returns each
  link's `[` offset and destination as written. It follows block quotes with
  lazy lines, list items by their content column, fenced and indented code,
  ATX headings, setext underlines and thematic breaks, then inline code
  spans, backslash escapes of punctuation, autolinks, titles, `<...>` and
  parenthesised destinations, images, and links inside links.
- **The oracle.** `commonmark` 0.9.1 for Python (a port of the reference
  parser, already installed in a local virtualenv), comparing each file's
  destinations in order after its own unescaping and URI normalising. Scripts
  and cases are in the worktree's `blorp/build/scratch/spike5/`.
- **The repository:** all 64 `.md` files and 1,006 `---` blocks agree: 323
  links found, none missed and none extra. The blocks hold no link today, so
  they test only that nothing else is found.
- **Hand-written cases** (`tricky/`): titles, nested brackets, images around
  links, code spans of several lengths, escapes, quotes with lazy lines,
  nested lists, code in items and quotes, fences of both kinds, headings,
  autolinks, destinations and titles across lines, tabs, CRLF and tables all
  agree. A backslash before a space was taken as an escape; fixed. One case
  differs: a link inside an HTML block, such as `<!-- [a](b) -->` or a `<div>`
  block, is found, and CommonMark does not render it. Modelling HTML comments
  and block-level tags would cost about 40 lines; no file here has one.
- **Size: 736 lines against 400** (548 code, 37 comment, 151 blank). The main
  loop is 169 lines and the named bytes about 45. Under 400 would mean
  dropping list or quote tracking, titles or autolinks, and finding links
  CommonMark does not, or missing some. By the plan's rule the spike stops
  here for Keith's decision.

## Landing 5 growth audit

Keith accepted the finder at about 780 lines with HTML handled on 2026-12-18,
from an estimate of 40 lines for HTML comments and block tags. Built and
formatted, handling HTML as CommonMark does takes 1,155 lines:

- **HTML blocks** of all seven kinds: script, pre and style; comments,
  processing instructions, declarations and CDATA; 62 block tags; and any
  whole tag alone on its line, which may not end a paragraph (150 lines).
- **Raw HTML in a paragraph**: a comment, or a tag whose attributes hold
  brackets, hides what looks like a link (157 lines, the tag grammar shared
  with a tag alone on its line).
- **Two faults the spike's cases missed**, now fixed and needed whatever is
  chosen: a link across lines of a block quote, whose `>` markers are now
  blanked out before inline text is read, and an escaped destination, such
  as `./my\_file.brp`, which is now unescaped so that it can be checked.

All 64 `.md` files and 1,007 blocks still agree with CommonMark (323 links),
and so do the hand-written cases, which now cover every kind of HTML block,
raw HTML in a paragraph, and links across quoted lines. With HTML blocks
switched off, three of those files differ, so the comparison sees them.

| Finder | Lines | Against CommonMark |
| --- | --- | --- |
| All of HTML (built) | 1,155 | agrees on every case |
| HTML blocks, not raw HTML in a paragraph | about 990 | also finds links in inline comments and attributes, and in the lines after a tag alone on its line |
| No HTML | about 805 | also finds links anywhere inside HTML |

Without HTML the finder finds more links than CommonMark, never fewer, so
`--check` would also check a link into code inside HTML, such as one in an
HTML comment. Every choice leaves out link reference definitions (`[a]: url`)
and the links that use them, which `--check` then does not check, and email
autolinks, which never point into code. The link checks come to about 200
lines more. The finder's own tests are written once the choice is made.

Keith chose all of HTML on 2026-12-18. Landing 5 is split so that each half
reviews on its own: 5a is the finder and the checks, with a ceiling of 1,400
(the finder's 1,155 and about 245 for the checks), and 5b is folder pages.

## Landing 5a results

Landed on 2026-12-18, built on top of `46b07e411`.

- **What it does.** `src/doc/links.brp` finds each inline link as CommonMark
  0.29 does, HTML included. Under `--check`, a block's `#name` must name
  something its module declares, at any visibility, or one of its imports
  names; a link with a path in a block is reported with help `write #name`.
  The walk also reads each folder's `README.md` and reports a link into code
  (no scheme, a path ending `.brp`) that leaves the folder, names a file that
  cannot be read, or names a declaration the module does not have. Headings,
  pages and URLs are left alone, and so are reference links.
- **What it found here.** `blorp doc --check ./blorp` reported five links in
  `blorp/README.md` to fixtures merged into `all.brp` files on 2026-12-14,
  and one in `standard_library/README.md` that left its folder; all six are
  fixed. The rest of the repository's READMEs and blocks pass.
- **Tests.** `test_links.brp` 5 (HTML, quoted lines, destinations, schemes),
  `test_doc_command.brp` 16, `test_documentation.brp` 16,
  `test_dependencies.brp` 15; a CLI case runs a README with a renamed
  function, a link outside its folder, a missing file, an empty `#`, and
  links left alone (logs `blorp/build/scratch/suites-*l5.log` in the
  worktree). Oracle: with HTML blocks, blanking, unescaping and imported
  names switched off at once, exactly the four matching tests failed
  (`oracle-l5.log`); with the folder check switched off, only the CLI case
  failed (`oracle-e2e-l5.log`). `make -C blorp test-e2e-platform` before
  the review's fixes: 1023 passed, none failed (`e2e-platform-l5.log`);
  after them, 1022 passed and the TLS race below failed
  (`e2e-platform-review-l5.log`).
- **Review** (code reviewer, 2026-12-18): no blocker or major; of 6 minors
  and 3 nits, these were applied: the README says what is not decoded and
  that variants are not targets, an empty `#` after a path links to the
  module, and a scheme is 2 to 32 characters wherever the finder reads one.
  Left: a README re-parses a module for each link into it (cheap at today's
  sizes; group the links by module if READMEs grow), `code_link_problems`
  nests one stage per level, an empty slice stands for one that cannot fail,
  as in landings 3 and 4, and a symlink inside the folder is followed, since
  `is_within` is lexical.
- **Cost** (`blorp/scripts/self-compile-cost 46b07e411 f4015d131 --rounds
  3`, on the final source, macOS arm64, samples in the worktree's
  `blorp/build/self-compile-cost/46b07e411-f4015d131/`): fixed-input
  allocations 19,431,553 and peak heap 267,937,950 bytes, both +0.0000%,
  instructions +0.10% (median of 3; -0.18% before the review's fixes), C
  identical (`0608e04c67b36cf5`); own source allocations +1.51%, peak heap
  -0.73%, instructions +1.93%, for the 1,388 lines it adds.
- **Lines: 1,388 net against 1,400**: `links.brp` 1,170, `doc_command.brp`
  +218; tests +180.
- **A flaky runtime test.** The TLS runtime's "waiters that give up as their
  judgings answer free each record once" failed in two of four platform e2e
  runs here (`tls_test.c:762`: the code was neither a timeout nor the
  answer). This landing changes no runtime code, and that code has not
  changed since `00d6b24be`.

## Landing 5b results

Landed on 2026-12-18, built on top of `4c0a5b8d1`. Keith raised its ceiling
from 220 to 233 on reading the growth audit below.

- **What it does.** A NAME that is your folder shows its page: `#` and the
  name as written, the README trimmed, then each module and each subfolder
  with a module or a README below it, the subfolder with `/` after its name,
  each with the first paragraph of its text. A subfolder's text is its
  README, after the `#` headings at its top. A path names a folder when it
  ends in `/`, or when a folder is there and no module of that name, so a
  listing's entries name what they list; a link to a folder is followed.
  `--json` always has `folders`; a folder NAME adds the folder and the
  subfolders its page lists, each with its README whole or `null`, and its
  modules whole.
- **Tests.** `test_doc_command.brp` 19 (a folder page, a folder's JSON, a
  walked path below its root, `/` included), `test_links.brp` 5,
  `test_documentation.brp` 16, `test_dependencies.brp` 15
  (`blorp/build/scratch/suites-review-l5b.log` in the worktree). A CLI case
  shows a folder by its absolute path and as `./` from inside it, a module
  beside a folder of its name, that folder with `/`, a link to a folder,
  and `--json` of a folder without a README. Oracle: with every line that
  starts with `#` taken as a heading, a folder's JSON without its README,
  and subfolder READMEs never read, exactly the two component tests and the
  CLI case failed (`oracle-l5b.log`, `oracle-e2e-l5b.log`; the `--json` CLI
  case failed there too, since it did not yet expect `"folders":[]`). The
  review saw the code before its fixes show the folder for `./pricing`
  beside `pricing.brp`, and fail on a link to a folder, which the CLI case
  now covers. `make -C blorp test-e2e-platform` on the review's fixes: 1025
  passed, none failed (`e2e-platform-review-l5b.log`).
- **Growth audit.** The first build was 291 lines against the 220
  estimate. These cuts kept the behaviour: modules are documented as the
  folder is read, names come from the folder as written rather than from
  two naming helpers, the page is a filtered list of sections, and
  `text_at`, `is_heading` and `documentation_json` are shorter. That gave
  224. The review's fixes add 9: one rule for a path below a walk's root
  (a root of `/` named every file a subfolder), following a link, and a
  module keeping its name beside a folder.
- **Review** (code reviewer, 2026-12-18): no blocker; 3 should-fix, 4 minor
  and 2 nits. Applied: a root of `/`; the module-or-folder rule, which first
  let a folder hide a module of its name; and links to folders. Left: setext
  headings and HTML at a README's top are not skipped (the README says `#`
  headings); a module that does not parse, or a README that cannot be read,
  is left out with status 1 and no test; the subfolder bookkeeping relies on
  the walk keeping a folder's files together, as a comment says;
  `own_folder` is about 70 lines; `get_or(0, "")` after `split`; and a
  failed `lstat` reads as nothing there, as `exists` did.
- **Cost** (`blorp/scripts/self-compile-cost 4c0a5b8d1 922d76c6b --rounds
  3`, on the final source, macOS arm64 (Apple M4), samples in the
  worktree's `blorp/build/self-compile-cost/4c0a5b8d1-922d76c6b/`):
  fixed-input allocations 19,822,329 and peak heap 272,115,874 bytes, both
  +0.0000%, instructions -0.12% (median of 3; -0.10% before the review's
  fixes), C identical (`7c314a3ab2f6d555`); own source allocations +0.20%,
  peak heap +0.16%, instructions -0.11%.
- **Lines: 233 net against 233** (was 220): `doc_command.brp` +225,
  `links.brp` +8;
  tests +122.

## Reviews

On 2026-12-17 a soundness review (no blockers) and an ergonomics review were
applied: attachment rule 2 now looks at the line below; landing 1 shows type
headers, and whole types move to landing 2; a method in an `implements` block
keeps its name in hover; cost limits name the fixed input; constants show no
value; errors give help for likely wrong names; `--missing` became
`--undocumented`; wrong-form links are reported.

## Evidence

The spike, in the main checkout's ignored
`build/reviews/2026-12-17-documentation-plan/`: `documentation.brp`,
`spike-hover.patch` (the server change), `spike.brp` (attachment counts over
every file), `drive.py` and `app.brp` (hover answers before and after), and
`timing.py`. Results: 663 library declarations documented and 0 blocks that
describe nothing in 738 files (all of `standard_library`, `src` and `test`
but test fixtures; one test file fails to parse on purpose); identical C for `src/main.brp` and the test
program; hover in `network/http.brp` at 2.6 to 4.0 ms after a 30 ms first
request, at `-O2`.
