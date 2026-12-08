# An implementation's bounds come before the trait, away from the receiver they qualify

Status: done on 2026-12-08. Approved by Keith that day, "Approve as
recommended": IB1 Keith's form as worded, IB2 no space after `]`, IB3 the
old position's error kept permanently. Landing 1 (`43e2a3e1f`), the seed
rotation (`740f692af`) and landing 2 are on main; "Results" has the
evidence. Proposed on 2026-12-07, reviewed once for soundness (sound with
fixes, no blockers) and once for ergonomics (no real problem with Keith's
form); the findings are folded in.

## Decisions (Keith, 2026-12-08)

- **IB1, the form.** Decided as recommended: Keith's form as worded,
  `implements Stringable for [e: Stringable]Problem[e]:`. The alternatives
  are under "Alternatives considered".
- **IB2, the space after `]`.** Decided as recommended: none, as worded; the
  ergonomics review leans toward a space, as a matter of taste. The parser
  accepts both, and the formatter writes the chosen one. On the longest
  library header:

  ```blorp
  implements Equatable for [k: Hashable, v: Equatable]Dict[k, v]:
  implements Equatable for [k: Hashable, v: Equatable] Dict[k, v]:
  ```
- **IB3, the old position's error.** Decided as recommended: keep it
  permanently, not only for migration, because `func name[t: Bound]` and
  Rust's `impl<T: Bound>` both put the list first, so `implements[` is what
  a reader of either writes.

## Problem

A generic implementation declares its bounded type parameters right after
`implements`, before the trait name, far from the receiver whose arguments
use them:

```blorp
implements[e: Stringable] Stringable for Problem[e]:
```

Keith, on 2026-12-07: "Are trait brackets really placed at the beginning? It
should be more like: `implements Stringable for [e: Stringable]Problem[e]:`".

Today that form does not parse. With this file saved as `probe.brp`:

```blorp
trait Describe:
    pure func code(value: Self) -> Int

record Box[t] {
    item: t
}

implements Describe for [t: Describe]Box[t]:
    pure func code(value: Self) -> Int:
        value.item.code()

pure func main() -> Int:
    0
```

`blorp/build/blorp compile probe.brp -o probe.c --library-root blorp/standard_library`
at `68a578572` prints:

```text
probe.brp:8:25: error: expected a named implementation receiver
help: use an ASCII identifier starting with a letter; keywords and lone '_' are reserved
```

Expected: it compiles, and means exactly what
`implements[t: Describe] Describe for Box[t]:` means today.

## Background

- **Owning source.** `consume_implementation`
  (`blorp/src/common/syntax/parse.brp:6680`) parses the header into a
  `ParsedImplementationHeader` (`syntax.brp:1459`) with separate
  `type_parameters` and `receiver_arguments`. Checking reads those fields
  (`signatures.brp:954-990`), never the source order. `emit_implementation`
  (`blorp/src/format/format.brp:487`) formats it. The reference is
  `blorp/README.md:1555`.
- **Decision already taken (LG1, Keith, 2026-12-04).**
  `LOWERCASE_GENERICS_PLAN.md` put every bounded parameter of an
  implementation in one bracket list, written bare in the receiver, as in
  `func name[t: Bound](...)`; unbounded ones stay implicit. Keith rejected
  the earlier inline form (`Dict[String, v: ToData]`) for its cliff between
  single and repeated parameters and its separate receiver-pattern tree.
  This plan keeps LG1's rule and moves only the list.
- **Where `[...]` sits elsewhere.** A bracket list follows the name it
  declares: `pure func larger[value: Orderable](...)`, `record Keyed[k: Hashable]`,
  `union Result[value, error]`. An implementation declares no name. Its list
  quantifies the receiver: "for any `e` that is Stringable, `Problem[e]`".
- **Other languages.** Today's position is Rust's
  (`impl<T: Display> Display for Problem<T>`). Kotlin's extension functions
  put the list directly before the receiver, as Keith's form does
  (`fun <T : Comparable<T>> List<T>.largest(): T`); Swift puts bounds last,
  in a `where` clause; Python 3.12 writes them inline.
- **Bootstrap.** The pinned seed compiles `blorp/standard_library` when it
  builds the compiler (`blorp/Makefile:79-80`), and five library files use
  the current form. The library cannot switch until a seed accepts the new
  form, so this lands in two steps with a seed rotation between them, as
  LG1's landings 3a and 3b did.

## Proposed solution

Adopt Keith's form as worded (IB1, IB2): the bracket list moves from after
`implements` to after `for`, directly before the receiver head, with no space
before the head.

```blorp
implements Stringable for [e: Stringable]Problem[e]:
```

Why this form is right:

1. **It keeps LG1's rule.** One list holds every bounded parameter, each is
   written bare in the receiver, and unbounded ones stay implicit, exactly as
   in a function.
2. **The trait comes first.** A reader scanning a module sees what is
   implemented first, then the conditions beside the receiver they
   constrain.
3. **Declarations and uses stay in separate lists.** In
   `record Keyed[k: Hashable]` every bracket item declares a parameter; in a
   receiver such as `Dict[String, v]` the items are type arguments, which may
   be concrete, nested, tuples or repeated. `[v: Describe]` declares and
   `Dict[String, v]` uses; the inline form mixes the two.
4. **It is the smallest change.** The parser calls `consume_type_parameters`
   after `for` instead of after `implements`; nothing after parsing changes
   but diagnostic text and one formatter line. The spike measured +14 net
   production lines for both landings.

The owning phase is parsing (`AGENTS.md`, rule 8): where the list sits is
syntax, and checking already validates the list wherever it was written.

### The old position's error (IB3)

Without a targeted error, `implements[t: Tag] Tag for Box[t]:` fails on the
`[` with "expected the implemented trait name", which does not say what to
do. Rule 14 allows such an error when it meaningfully helps a first-time
user, and this one stays useful after migration: Blorp's own
`func name[t: Bound]` and Rust's `impl<T: Bound>` both put the list first,
so this is what a reader of either writes (rule 7). `parse` reports it at
the `[`:

```text
probe.brp:8:11: error: an implementation's type parameters go after 'for'
help: move the bounds list before the receiver, such as implements Trait for [t: Bound]Head[t]
```

The inline form, `implements Describe for Box[t: Describe]:`, keeps its
current error, with help that names the new position:

```text
probe.brp:8:30: error: type parameter bounds do not belong inside type arguments
help: declare the bound in the bounds list before the receiver, such as implements Trait for [t: Bound]Head[t]
```

### Candidates against the hard receivers

Each row is one receiver written three ways. The spike compiled and ran a
program for each A (Keith's form) shape; the status-quo rows are today's
tests. The B rows are the inline form, which the parser rejects today.

| Receiver | Status quo | A (Keith's) | B (inline) |
|---|---|---|---|
| one bound | `implements[e: Stringable] Stringable for Problem[e]` | `implements Stringable for [e: Stringable]Problem[e]` | `implements Stringable for Problem[e: Stringable]` |
| two bounds | `implements[k: Hashable, v: Equatable] Equatable for Dict[k, v]` | `implements Equatable for [k: Hashable, v: Equatable]Dict[k, v]` | `implements Equatable for Dict[k: Hashable, v: Equatable]` |
| repeated | `implements[t: Equatable] SameCheck for Pair[t, t]` | `implements SameCheck for [t: Equatable]Pair[t, t]` | `Pair[t: Equatable, t]`, or the bound on both |
| concrete argument | `implements[v: Describe] Describe for Dict[String, v]` | `implements Describe for [v: Describe]Dict[String, v]` | `implements Describe for Dict[String, v: Describe]` |
| nested | `implements[t: Describe] Describe for Box[List[t]]` | `implements Describe for [t: Describe]Box[List[t]]` | `implements Describe for Box[List[t: Describe]]` |
| tuple | `implements[v: Describe] Describe for List[(String, v)]` | `implements Describe for [v: Describe]List[(String, v)]` | `implements Describe for List[(String, v: Describe)]` |
| qualified head | `implements[t: Describe] Describe for shapes.Box[t]` | `implements Describe for [t: Describe]shapes.Box[t]` | `implements Describe for shapes.Box[t: Describe]` |
| two traits on one | `implements[t: Ordered + Hashable] Ordered for Box[t]` | `implements Ordered for [t: Ordered + Hashable]Box[t]` | `implements Ordered for Box[t: Ordered + Hashable]` |

What the rows show:

- **A handles every shape the same way**: the receiver stays an ordinary
  type, and every bound is in one place, before the head.
- **B reads best in the simple rows**, like the declaration
  `union Dict[k: Hashable, v]` and Python 3.12, which is why it was the
  original form.
- **B breaks on the hard rows.** A repeated parameter needs a new rule: bound
  only the first occurrence (asymmetric) or every occurrence (a check that
  they agree). A nested or tuple bound is buried inside an argument, and
  `List[t: Describe]` is exactly what the parser rejects everywhere else
  (`reject_inline_type_bound`, `parse.brp:3634`). The receiver would need its
  own type grammar, the receiver-pattern tree LG1 avoided. Inside a tuple,
  `(String, v: Describe)` reads as a named field.

### Formatter layout

A header stays on one line, as now: types never break, and the formatter
refuses a comment inside it (`format.brp:505`). A and the status quo have
the same length; B saves the bare uses of its bounded parameters. The
longest library header after migration, `dict.brp:424`, is 63 columns (see
IB2). The spike's formatter normalizes the other spellings the grammar
accepts, a space after `]` and a list broken across lines:

```blorp
implements Describe for [t: Describe] Box[t]:
implements Describe for [
    k: Describe,
    v: Describe + Equatable,
]Dict[k, v]:
```

becomes

```blorp
implements Describe for [t: Describe]Box[t]:
implements Describe for [k: Describe, v: Describe + Equatable]Dict[k, v]:
```

### Alternatives considered

- **B, inline bounds (`for Problem[e: Stringable]`).** Rejected above, and
  by Keith as LG1 on 2026-12-04.
- **C, a `where` clause
  (`implements Stringable for Problem[e] where e: Stringable:`).** `where` is
  reserved and unused (`lex.brp:999`). Rejected: functions declare bounds in
  brackets, so this is a second syntax for the same fact, and it pushes the
  conditions to the end of the line.
- **D, the status quo.** The list reads as if it parameterized the keyword
  or the trait, two words from the receiver it constrains.
- **A with a space (`for [e: Stringable] Problem[e]`).** This is IB2. A space
  makes the list read as a separate quantifier, and `]` meets an identifier
  nowhere else in the language (`]Dict`, `]shapes.Box`). No space ties the
  list to the receiver it qualifies, and is Keith's spelling. Either is one
  formatter string.

## Code

### Landing 1: the parser also accepts the new position

`consume_implementation`, `blorp/src/common/syntax/parse.brp:6680`, at
`68a578572`:

```blorp
private pure func consume_implementation(
    start: ParserState,
    declaration_start: Span,
    module: ModuleId,
    visibility: Visibility
) -> Result[ImplementationResult, Diagnostic]:
    header_parameters ?= start
        .shifted(1)
        .consume_type_parameters()

    requirement ?= header_parameters.next.consume_type("expected the implemented trait name")

    after_for ?= requirement.next.expect(
        requirement.next.at_for(),
        "expected 'for' after the trait name",
        "write implements Equatable for Int:"
    )

    receiver ?= after_for.consume_receiver_head()
```

Landing 1 reads a list after `for` when there was none after `implements`.
At most one list is written, so `concat` keeps exactly one of them. Landing
2 deletes the first list:

```blorp
    -- Transition (landing 1): the bounded parameters may also precede the
    -- receiver; landing 2 removes the list after `implements`.
    receiver_parameters ?= if header_parameters.parameters.is_empty():
        after_for.consume_type_parameters()
    else:
        Ok({ parameters = [], next = after_for })

    receiver ?= receiver_parameters.next.consume_receiver_head()
```

and, where the header is built (`parse.brp:6718`):

```blorp
            type_parameters = header_parameters.parameters.concat(receiver_parameters.parameters),
```

Landing 1 leaves the formatter alone, so it rewrites a new-form header in
the old form; no file uses the new form until landing 2. Keeping the written
position would need a transition field in the syntax tree.

### Landing 2: only the new position, and the old one's error

```blorp
private pure func consume_implementation(
    start: ParserState,
    declaration_start: Span,
    module: ModuleId,
    visibility: Visibility
) -> Result[ImplementationResult, Diagnostic]:
    after_keyword = start.shifted(1)

    -- `func name[t: Bound]` and Rust's `impl<T: Bound>` put the list first,
    -- so a reader of either writes it here.
    _: Void ?= if after_keyword.at_left_bracket():
        Err(
            diagnostic(
                after_keyword.parser_span(),
                "an implementation's type parameters go after 'for'",
                "move the bounds list before the receiver, such as implements Trait for [t: Bound]Head[t]"
            )
        )
    else:
        Ok(void)

    requirement ?= after_keyword.consume_type("expected the implemented trait name")

    after_for ?= requirement.next.expect(
        requirement.next.at_for(),
        "expected 'for' after the trait name",
        "write implements Equatable for Int:"
    )

    receiver_parameters ?= after_for.consume_type_parameters()
    receiver ?= receiver_parameters.next.consume_receiver_head()
```

with `type_parameters = receiver_parameters.parameters`. The error spans the
`[` alone, like the parser's other one-token errors; spanning the whole list
would need the list's end, which `TypeParameterList` does not record.

The inline-bound help in `consume_receiver_argument_list`
(`parse.brp:6602`) names the new position:

```blorp
                "declare the bound in the bounds list before the receiver, such as implements Trait for [t: Bound]Head[t]"
```

Checking's header diagnostics (`render.brp:3623-3649`) name `implements[...]`,
which no longer exists. Every message calls the list "the bounds list", and
the unbounded help says why:

```text
DuplicateReceiverParameter, help:
  declare each bounded type parameter once in the bounds list before the receiver
UnboundedImplementationTypeParameter:
  unbounded type parameter `t` does not belong in the bounds list before the receiver
  help: remove `t` from the bounds list; a parameter with no bound needs no declaration, because the receiver implies it
UnusedImplementationTypeParameter, help:
  remove `t` from the bounds list or use it in the receiver type
```

The formatter (`format.brp:495-508`) writes the list as part of the receiver:

```blorp
    receiver = "${header_params}${source.receiver_text(header.receiver)}${receiver_args}"

    headed = printer
        .refusing_comments(HeaderConstruct, header.start.start, header.span.end)
        .text("${header.visibility.visibility_text()}implements ${trait_name} for ${receiver}")
```

### Grammar

`blorp/grammar.ebnf:817`, at `68a578572`:

```ebnf
implementation   = "implements" ( spaces qualified_parameters | required_spaces ) type_annotation required_spaces "for" required_spaces
                   receiver_head spaces [ type_arguments spaces ]
                   ( NEWLINE | ":" NEWLINE INDENT method { method } DEDENT ) ;
```

Landing 1 (one list, in either position):

```ebnf
implementation   = "implements" ( spaces qualified_parameters type_annotation required_spaces "for" required_spaces
                   | required_spaces type_annotation required_spaces "for" required_spaces [ qualified_parameters ] )
                   receiver_head spaces [ type_arguments spaces ]
                   ( NEWLINE | ":" NEWLINE INDENT method { method } DEDENT ) ;
```

Landing 2:

```ebnf
implementation   = "implements" required_spaces type_annotation required_spaces "for" required_spaces
                   [ qualified_parameters ] receiver_head spaces [ type_arguments spaces ]
                   ( NEWLINE | ":" NEWLINE INDENT method { method } DEDENT ) ;
```

`qualified_parameters` already ends in `spaces`, so `[e: Stringable] Problem[e]`
parses, and so does a list broken across lines (`bracket_break`). The
comment above the rule (`grammar.ebnf:790-799`) changes "All type-parameter
bounds go in `implements[...]` before the trait name" to "All type-parameter
bounds go in one bounds list after `for`, directly before the receiver
head".

### README

`blorp/README.md:1555` becomes:

```markdown
A generic implementation declares its bounded type parameters in a bounds
list after `for`, directly before the receiver; unbounded type parameters
appear implicitly in the receiver. The list declares the parameters, and the
receiver only uses them.
```

with its three examples rewritten (`implements Describe for [t: Describe]Box[t]:`,
`implements Describe for [v: Describe]Dict[String, v]:`,
`implements SameCheck for [t: Equatable]Pair[t, t]:`).

## Scope and non-goals

- **May touch:** the files in the migration list, and this plan and its
  `NEXT.md` entry.
- **Must not touch:** the syntax tree (`ParsedImplementationHeader` keeps its
  fields), checking logic, the LSP's code, and where functions, records,
  unions and traits put their brackets.
- **Left as written:** `LOWERCASE_GENERICS_PLAN.md`, a completed plan, keeps
  the old form as the record of what landed on 2026-12-04.
- **Out of tree:** the validation study's candidate module
  (`build/validation-study-2026-12-07`) and branches in flight that add
  `implements[` headers need the same rewrite after landing 2.
- **Reported, not fixed:** an inline bound nested in a receiver
  (`Box[List[t: Describe]]`) or in a tuple gets the function's help,
  "declare the bound on the function header, such as
  func name[t: Bound](values: List[t])", from `consume_types`
  (`parse.brp:3662`). The user is told to use a function that does not
  exist. Fixing it means passing the receiver context into `consume_type`:
  a separate change, independent of this plan, which should land soon (it is
  in `NEXT.md`).

## Migration list

`git grep -n "implements *\[" -- blorp/src blorp/standard_library blorp/test`
at `68a578572`, plus the docs. Most headers are complete on one line, and
this rewrite migrates them. Outside `blorp/src` it reproduces the spike's 62
rewrites exactly; in `blorp/src` it would also rewrite `parse.brp:6602`,
which landing 2 rewords by hand:

```bash
perl -pi -e 's/implements\[([^\]\n]*)\] ([A-Za-z_.]+) for /implements $2 for [$1]/g' <files>
```

**Production (`blorp/src`), by hand:** `parse.brp` (`consume_implementation`,
the help at 6602), `render.brp:3623-3649` (three diagnostics),
`format.brp:495-508`.

**Standard library, 9 headers in 5 files:** `dict.brp:34, 424`,
`list.brp:86, 156`, `non_empty_list.brp:361, 371`, `set.brp:22`,
`sorted_list.brp:254, 259`.

**Docs:** `README.md:1555-1573`, `grammar.ebnf:790-799` and `817`,
`standard_library/README.md:374, 409`. `README.md:584` matches the grep but
is a Markdown link, not a header.

**Tests, 20 files.** The rewrite handles:
`test_check/test_partial_implements.brp` (17, four of them expected help
text), `test_check/test_supertraits.brp` (4),
`test_check/test_permissions.brp` (3), `test_check/test_declaration_bounds.brp` (2),
`test_check/test_name_uses.brp` (1), `test_lsp/test_server.brp` (1),
`test_format/test_layout.brp` (2),
`test_format/fixtures/declarations.input.brp` and `.expected.brp` (1 each),
`test_compile/fixtures/generic/partial_implements.brp` (6),
`test_compile/fixtures/equality/reject_tuple_growth.brp` (1),
`test_compile/fixtures/supertraits/generic_receiver.brp` (1),
`test_compile/trait_inputs/bounds/finite/main.brp` (2),
`test_compile/trait_inputs/derived/` (`library/list.brp`,
`reject_authored_bound.brp`, `semantics.brp`, 1 each) and
`test_compile/trait_inputs/generic_derived/` (`main.brp`, `reject_growth.brp`,
`reject_nested_growth.brp`, 1 each). `test_check/` is
`blorp/test/test_common/test_analysis/test_check/`.

By hand, because a header is split across strings or a position moves:

- `test_partial_implements.brp:545-565`: the unbounded, unused and duplicate
  rejections become `base + "implements Tag for ["`, `"a"`, `"]Box[a]:..."`,
  with the new messages; the four inline-bound helps (`:573-597`); and the
  file's description and comments (`:2`, `:5`, `:524`, `:903`).
- `test_supertraits.brp:696` and `:837`: the prefix ends at `"implements "`,
  and the bounds move into the suffix
  (`"Ordered for [element: Ordered]Box[element]:\n"`), so the asserted span
  of `Ordered` is unchanged.
- `test_lowercase_generics.brp:470`: the prefix ends `implements Tag for [`
  and the suffix is `": Tag]Box[t]:..."`.
- `test_name_uses.brp:577-578`: `v`'s declaration moves from `13:12` to
  `13:21`; its uses do not move.
- `test_lsp/test_server.brp:2231, 2241`: the declaration moves from columns
  11-12 to 20-21; the receiver use stays at 36-37.

## Risks and unknowns

- **Bootstrap trap.** Landing 2 cannot be built by the current seed, which
  rejects the new form in the library. Landing 2 starts only after
  `bootstrap.env` pins a seed published from landing 1.
- **The spike (done).** It asked whether anything outside `parse` depends
  on where the list is written: nothing does. Its patches and logs are in the
  main checkout's `blorp/build/implementation-bounds-spike/`; its diagnostic
  wording predates the reviews. The pinned seed built landing 1, and landing
  1's compiler built landing 2 with the library migrated. Results:
  - every table shape, a space after `]`, a broken list and `private`
    compiled and ran with the expected exit code; an overlap was still
    rejected;
  - landing 2 rejected the old and the inline forms with the errors above;
  - the twelve owning component suites (the Testing commands' and
    `test_permissions`, `test_declaration_bounds`, `test_spans`,
    `test_meaning`, `test_tokens`, `test_grammar/test_conformance`) passed,
    and so did native e2e: 1,560 cases, none failed, no leaks;
  - lines: landing 1 +9/-2 production; both landings +30/-16 production
    (+14 net), +11/-11 library, +72/-72 tests, before new tests and docs.
- **Concurrent work.** Branches that add `implements[` headers collide with
  landing 2. Landing 2's error names the fix, and the `perl` line above
  migrates them.
- **Generic traits, later.** Traits take no type parameters today. If they
  ever do, `implements Convert[t] for [t: Bound]Box[t]` uses `t` before the
  list declares it; that design would settle where such parameters go.

## Dependencies

- Keith's decisions IB1 to IB3, taken on 2026-12-08 as recommended.
- A seed rotation between the landings, through the Seed workflow on main.

## Testing

**Landing 1** adds one component test to `test_partial_implements.brp`,
`test_bounded_parameters_may_precede_the_receiver`, which accepts the new
form for each table row (one bound, two bounds, repeated, concrete argument,
nested, tuple, qualified head) and for each spelling the grammar admits: a
space after `]`, a list broken across lines, `private implements`, and a
default-only header. It fails before the parser change, with the error shown
under "Problem". Its programs are embedded strings, which the format check
does not read.

**Landing 2:**

- Migrates the files in the migration list.
- Adds `old_position` to `test_implementation_header_rejections`:
  `rejects_at(base + "implements", "[", "t: Tag] Tag for Box[t]:...", ...)`
  with the message and help above, and the same with a space,
  `"implements "`.
- Adds `test_implementation_parameters_format_before_the_receiver` to
  `test_format/test_layout.brp`: a space after `]` and a list broken across
  lines both format to `implements Tag for [t: Tag]Box[t]:`, and formatting
  twice is idempotent.
- Updates the inline-bound and header-diagnostic texts in place.

To prove the oracles, restore the old position in `consume_implementation`
and confirm that only `old_position` and the migrated new-form cases fail.
Then emit a space after `]` in `emit_implementation` and confirm that only
the layout test and the format check fail.

Commands, from the repository root:

```bash
make -C blorp compiler
make -C blorp test-target-components TARGET_COMPONENT_SOURCES=blorp/test/test_common/test_analysis/test_check/test_partial_implements.brp
make -C blorp test-target-components TARGET_COMPONENT_SOURCES="blorp/test/test_common/test_analysis/test_check/test_supertraits.brp blorp/test/test_common/test_analysis/test_check/test_lowercase_generics.brp blorp/test/test_common/test_analysis/test_check/test_name_uses.brp blorp/test/test_format/test_layout.brp blorp/test/test_lsp/test_server.brp"
make -C blorp test
gh workflow run blorp.yml --ref <branch>
blorp/scripts/self-compile-cost --rounds 3 <base> <candidate>
```

Landing 2 measures with `--fixed-input candidate`: its base, landing 1's
compiler, accepts both forms, so both compilers compile landing 2's source.

## Acceptance criteria

Landing 1:

- [x] `probe.brp` from "Problem" compiles, and the same file with
      `[t: Describe]` after `implements` still compiles.
- [x] `test_bounded_parameters_may_precede_the_receiver` fails at
      `68a578572` and passes after.
- [x] `make -C blorp test` passes, and the dispatched Seed job is green.
- [x] `self-compile-cost --rounds 3`, fixed-input row: allocations and
      retired instructions within +0.05% of base, and generated C identical.
- [x] Production lines at most +10 net (spike: +7); test lines at most +80
      net.

Seed rotation:

- [x] `bootstrap.env` pins the seed published from landing 1's commit on
      main; the three gates for a rotation pass (`blorp/AGENTS.md`).

Landing 2:

- [x] `git grep -n "implements *\[" -- blorp/src blorp/standard_library blorp/test blorp/packages blorp/README.md blorp/grammar.ebnf`
      prints exactly one line, `blorp/README.md:584`, a Markdown link to
      `Stringable`. The new tests split `implements` from `[` across string
      literals, so they do not match.
- [x] `old_position` and the layout test pass, and fail with the oracle
      breaks above.
- [x] `make -C blorp test` passes, with every migrated e2e fixture keeping
      its expected result, and the dispatched Seed job is green.
- [x] `self-compile-cost --rounds 3 --fixed-input candidate`: allocations
      and retired instructions within +0.05%, and generated C identical.
      Only the syntax changed, so the compiler's own C must not.
- [x] Production lines at most +10 net against landing 1 (spike: +7), +20
      for both landings; test lines at most +60 net.
- [x] `README.md` and `grammar.ebnf` describe only the new form.

## Release strategy

Two squashed commits with a rotation between them:

1. Landing 1, the parser accepting both positions, on main.
2. The Seed workflow publishes a seed from it; a rotation commit pins it.
3. Landing 2: the new position only, the error, the formatter, the
   migration, and the docs, in one breaking commit (`AGENTS.md`, rule 14).

Landing 2 can be reverted while the pinned seed accepts both forms, that is,
until a rotation to a seed built after landing 2. Landing 1 can be reverted
until landing 2 is on main; after that the library needs the new form.

## Handback

Return the commits and each acceptance criterion's evidence (log paths, the
`self-compile-cost` summary, line counts by area), and record the
measurements in a "Results" section of this plan in the landing commit.

Stop and ask the coordinating session when:

- something outside `parse` and `format` turns out to depend on where the
  list is written;
- a ceiling would be exceeded;
- a migrated e2e fixture changes its expected result;
- the old form's error cannot be given at the `[` without new parser
  machinery.

Keith decides any change to the form (IB1 to IB3).

## Results

Evidence is in the main checkout's `blorp/build/implementation-bounds/`
(ignored), one folder per landing.

### Landing 1, 2026-12-08

- **Base:** `d2ee6d390` (String L3, rebased onto `8f0299333`).
- **Test first:** `test_bounded_parameters_may_precede_the_receiver` failed
  with the parser unchanged, alone of the file's 12 tests, and passes after.
  With the list parsed but dropped (`type_parameters` from the first list
  only), it alone fails, so each body needs its bound; the default-only case
  checks parsing only. The module-qualified head is a two-module program.
- **Probe:** `probe.brp` compiles with the list in either position, to the
  same C apart from the module-name comment.
- **Gates:** the owning suites (`test_partial_implements`,
  `test_conformance`, `test_supertraits`, `test_lowercase_generics`,
  `test_name_uses`, `test_permissions`, `test_declaration_bounds`,
  `test_declaration_starts`, `test_method_visibility`, `test_layout`,
  `test_server`) passed. `make -C blorp test`: 4,979 passed, none failed,
  none leaked, in 15 minutes. CI run 48144807184 on
  `land/implementation-bounds-1` passed; GitHub gave its first macOS Seed
  job no runner (capacity), and the job passed when re-run.
- **Cost:** `self-compile-cost --rounds 5 d2ee6d390 <landing 1>` on macOS
  26.7.1 arm64, Apple clang 21.0.0; three rounds first gave fixed-input
  instructions +0.0377%, within 0.05% of the ceiling, so five were run.
  Fixed input: allocations 16,023,985 to 16,024,207 (+0.0014%), peak heap
  +0.0011%, instructions (median of 5) 17,637,543,996 to 17,635,765,148
  (-0.0101%), and the generated C is identical. Own source, reported:
  allocations +0.0119%, instructions +0.0539%.
- **Lines:** production +10/-2, +8 net (ceiling +10); tests +75 (ceiling
  +80); `README.md` +5, `grammar.ebnf` +11/-8.
- **Review:** land with fixes, no blockers or majors. Two minors fixed (an
  over-long grammar comment line; the default-only case now says it checks
  parsing only). Two nits left for landing 2, which replaces both paths:
  writing both lists gets the generic "expected a named implementation
  receiver", and the README's transition sentence about `blorp format`.

### Seed rotation, 2026-12-08

- **Seed:** `blorp-seed-43e2a3e1f6f4`, published by main's push run of
  landing 1 (48161547404); `bootstrap.env` pins it in `740f692af`.
- **Gates:** on `43e2a3e1f`, `make -C blorp test` passed 4,979 tests,
  `scripts/blorp-fixpoint --prove` found B's compiler C to be
  `dd5b396b4fe08f70`, the release's own, with A and B agreeing on all 845
  fixtures, and `test_bootstrap.sh` passed its 40. CI run 48172960224
  passed. Main then moved (integer literals and WAV, to `29e1c0d93`)
  without touching `bootstrap.env`; on the rebased commit `make -C blorp
  test` passed 5,018 tests, A and B agreed on all 846 fixtures, and
  `test_bootstrap.sh` passed.

### Landing 2, 2026-12-08

- **Migration:** the plan's `git grep`, regenerated on the rotation commit,
  found the 9 library headers in 5 files, 2 lines of
  `standard_library/README.md`, 20 test files and the hand-edited sites the
  migration list names; the in-flight `land/` branches added none. The
  `perl` line rewrote all but the split and prose sites.
- **Acceptance grep:** prints only the README's Markdown link to
  `Stringable` (now line 606).
- **Oracles:** with landing 1's `consume_implementation` restored, only
  "implementation header rejections" fails (`old_position`, now also
  `old_position_spaced` and `old_position_private`). With a space written
  after a non-empty list, the format check flags exactly the 15 files with a
  bounds list, and only the 4 layout tests whose headers have one fail.
- **Gates:** the rotated seed builds this commit. On the rotation's first
  base, `make -C blorp test` passed 4,980 tests, none failed or leaked, and
  CI run 48174667703 passed. Main then moved (integer literals and WAV),
  touching `parse.brp`, `render.brp`, `test_layout.brp`, `README.md`,
  `grammar.ebnf` and `NEXT.md`, and the rebase applied cleanly. On the final
  commit `make -C blorp test` passed 5,019 tests, none failed or leaked, and
  `scripts/blorp-fixpoint --prove` had A and B agree on all 846 fixtures;
  there was no second CI round.
- **Cost:** `self-compile-cost --rounds 5 --fixed-input candidate`, the
  rotation (`740f692af`) against landing 2 on the same host; three rounds
  first gave fixed-input instructions +0.0749%, within 0.05% of the ceiling,
  with each side's rounds spread over 0.13 to 0.2%. Fixed input (landing 2's
  source): allocations 16,081,300 to 16,081,072 (-0.0014%), peak heap
  -0.0011%, instructions (median of 5) 17,706,134,214 to 17,697,946,762
  (-0.0462%), and the generated C is identical. Own source, reported:
  allocations -0.0040%, instructions -0.2463%. Before the rebase, three
  rounds gave allocations -0.0014% and instructions -0.2398%.
- **Lines:** production +24/-22, +2 net against landing 1 (ceiling +10;
  +10 for both landings, ceiling +20); library +9/-9; tests +130/-78,
  +52 net (ceiling +60).
- **Review:** land, no blockers or majors. Two minors fixed (comment lines
  over 100 columns in `test_partial_implements.brp`; a `private
  implements[` case added); one nit taken (the old-position comment's
  wording). The plan's `parse.brp` line citations are left as the record of
  2026-12-07.
