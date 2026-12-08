# Revise non_empty_list and argparse

Status: approved by Keith on 2026-12-07, after a review of both modules
(landed the same day as `6fe60d576` and `df4450270`) and a soundness and an
ergonomics review of this plan (0 blockers each; their majors are taken in).
Keith decided D1 to D9. Two landings.

## Problem

Two modules joined the standard library in the 2026-12-07 batch. A review
found that they fit the library's purpose but not yet its conventions.

**`non_empty_list.brp` (379 lines)** reimplements about twenty List
functions:

- `get` and `get_or`;
- `contains`, `index_of` and `find`;
- `any`, `all` and `filter`;
- `fold` and `join`.

Most of them gain nothing from the list being non-empty, and every future
List function invites a twin. Meanwhile the operations that non-emptiness
makes total, the largest and smallest element, are missing. `singleton(value)` is a generic
free-function name for what `non_empty_list(value, [])` already does.

**`argparse.brp` (944 lines)** has a sound core but these problems:

- **Lookups by string.** `found.has_flag("verbose")` and
  `found.option_value("level")` take names as strings. A typo silently
  answers `False` or `None`, and every value is a String the caller must
  convert.
- **Programmer errors at run time.** `parse` re-checks the spec on every
  call (`argparse.brp:795-800`) and reports a spec bug, such as a duplicate
  name, through the same `ArgumentError` as a user's typo.
- **Duplication.**
  - Six builder functions repeat the same fifteen-line unwrap-and-append.
  - It hand-decodes UTF-8 lead bytes to count characters for help
    alignment, where the `string.codepoint_length` native already counts
    them.
- **The name.** `argparse` is Python's abbreviation. Blorp spells words out
  (`sqrt` became `square_root`) and names modules for their types (Keith,
  2026-12-01).

## Background

- **The representation stays.** `NonEmptyList` is a record of `head` and
  `tail`, not a private variant over a List as `SortedList` is. Blorp has no
  never-returning type (a `NEXT.md` follow-up), so a List-backed version
  could not make `head`, `last` or `reduce` total: the empty case would need
  a value of type `t` that does not exist. The cost is that `to_list` copies,
  O(n).
- **Users of `NonEmptyList`.**
  - `validate.brp`.
  - Tests and fixtures:
    - `test_validate.brp`, `test_hashable.brp` and `test_non_empty_list.brp`;
    - the e2e fixtures `non_empty_list/operations.brp` and
      `validate/person.brp`;
    - the case in `test_compile/lists.brp` that holds `operations.brp`'s
      output.
  - Both READMEs.
- **`argparse`'s consumer** is a separate project of Keith's, outside this
  repository. The rename and the API change break it, as rule 14 accepts. It
  is updated with the landing.
- **`string.codepoint_length` is a native,** but `string.brp` does not
  expose it. `STRING_PLAN.md`'s approved S3 makes `length` count code points
  and adds `byte_length`. A public `codepoint_length` now would be an alias
  that its L3 deletes. So `argument_parser` declares the native privately,
  as `validate.brp:57` already does, and both switch to `length` at L3.
- **What a constant can hold.** A constant may hold named functions and
  lambdas that capture nothing ("`LEVEL` would hold a function that captures
  `default`", probed on `df4450270`). So an option handle stores its
  converter function itself, never a closure built over a default or a
  converter. Closures are built inside `build` and `parse`, at run time.

**Decided (Keith, 2026-12-07):**

- **D1.** `non_empty_list` keeps only what non-emptiness is good at. Other
  needs go through `to_list()`. `filter` goes.
- **D2.** `singleton` goes.
- **D3.** The largest and smallest element are added, as `maximum` and
  `minimum`. Keith chose the names during Part A: a `max` on `NonEmptyList`
  is rejected, because the prelude's `max[t](first: t, second: t)` accepts
  any receiver ("two functions named max can accept the same receiver").
  Haskell splits the names the same way.
- **D4.** `argparse` is renamed `argument_parser`.
- **D5.** Its duplication goes.
- **D6.** A single-value option given twice stays an error
  (`DuplicateOption`).
- **D7.** Keith's separate project is `argument_parser`'s consumer.
- **D8.** Arguments are read through typed handles (Q1 (b)). Keith chose the
  builder's names during Part A: Blorp overloads only on the first
  parameter, so one `with_option` cannot take both a `Valued[t]` and a
  `Repeated[t]`. Each handle type gets its own builder method, named after
  it: `with_flag`, `with_valued`, `with_repeated`.
- **D9.** A spec is checked once, by `build()` (Q2 (b)).

## Proposed solution

### Part A: `non_empty_list`

Keep the operations that are total because the list is non-empty, and those
that keep it non-empty:

| Keeps | Why |
| --- | --- |
| `head` (field), `last`, `reduce`, `maximum`, `minimum` | total: no Option |
| `length` | O(1) and at least 1, where List's `length` would need `to_list()`'s copy |
| `map`, `flat_map`, `append`, `prepend`, `concat`, `concat_list`, `reverse`, `sort`, `sort_by` | the result is non-empty too, so the type survives |
| `non_empty_list(head, tail)`, `to_non_empty_list(values)`, `to_list()` | construction and the way back to List |
| `Equatable`, `Orderable`, `Hashable` | as List's |

**Removed:**

- `singleton` (D2), `filter` (D1);
- `get`, `get_or`, `contains`, `index_of`, `find`, `any`, `all`;
- `fold` and `join`.

Each removed function is `values.to_list().f(...)` with the same result, but
not the same cost. `to_list()` copies, so `get` and `get_or` go from O(1) to
O(n), and the scans gain a copy. The README says so, and says to keep a
`List` for code that reads by index.

- **`maximum` and `minimum`** are `values.reduce(max)` and
  `values.reduce(min)`, over `order.max` and `order.min`, so they agree with
  those by construction. The first of equal elements wins. A comparison that
  is false both ways keeps the element already held, so `[nan, 1.0]` gives
  NaN and `[1.0, nan]` gives 1.0.
- **The docs** say to loop over `head` and then `tail`, which copies nothing,
  when the body is short, and over `to_list()` otherwise. A `for` loop over a
  `NonEmptyList` itself is a follow-up, as are `maximum_by` and `minimum_by`.
- **`reverse`** becomes `to_list().reverse()` split again, replacing its
  index arithmetic. The 1,000-element test in `operations.brp` guards its
  cost.
- **Callers move to `non_empty_list(x, [])`:** `validate.brp` (the call at
  line 252 and the doc at 243), the tests, the fixtures and both READMEs.
  `operations.brp`'s `join` becomes `to_list().join`, and its expected output
  in `test_compile/lists.brp` follows.

### Part B: `argument_parser`

- **The rename (D4).**
  - `argparse.brp` becomes `argument_parser.brp`.
  - Its test becomes `test_argument_parser.brp`, and `test/driver/driver.brp`
    follows.
  - The type that parses is `ArgumentParser`. `ParsedArgs` becomes
    `ParsedArguments`.
  - `SpecError` becomes `SpecificationError`.
- **The duplication (D5).**
  - The private `codepoint_length` native replaces the hand-written UTF-8
    decoding.
  - Handles replace the six builder bodies (D8).
- **The behaviour (D6).** A second value for a single-value option stays
  `DuplicateOption`, documented beside the repeated option.

### Q1. Lookups: string names or typed handles?

**(a) String names, as today.** A typo compiles and silently misreads, and
the caller converts every value:

```blorp
SPEC: ArgumentParserBuilder = argument_parser("pack", "Bundle files")
    .flag("verbose", Some("v"), "Print each file")
    .option("level", None, "N", "Compression level, 0 to 9")

found = ...                                 -- from build() and parse(), below
verbose = found.has_flag("verbos")          -- a typo: always False, no error
level = match found.option_value("level"):  -- a String; the caller converts it
    Some(text): text.parse_int().get_or(6)  -- "--level x" quietly becomes 6
    None: 6
```

**(b) Typed handles.** Each argument is a constant that knows its name and
its value's type. The parser is built from the handles, and reading back goes
through them, one reader per kind:

```blorp
VERBOSE: Flag = flag("verbose", "Print each file").short("v")
LEVEL: Valued[Int] = int_option("level", "Compression level, 0 to 9")
INPUTS: Repeated[String] = variadic_positional("input", "Files to bundle")

SPEC: ArgumentParserBuilder = argument_parser("pack", "Bundle files")
    .with_flag(VERBOSE)
    .with_valued(LEVEL)
    .with_repeated(INPUTS)

found = ...                            -- from build() and parse(), below
verbose = found.is_set(VERBOSE)        -- VERBOS would not compile
level = found.value(LEVEL).get_or(6)   -- an Int: parse rejected "--level x"
inputs = found.values(INPUTS)          -- a List[String]
```

**The handle kinds and readers:**

| Handle | Built by | Added with | Read with | Gives |
| --- | --- | --- | --- | --- |
| `Flag` | `flag` | `with_flag` | `is_set` | `Bool` |
| `Valued[t]` | `string_option`, `int_option`, `float_option`, `custom_option`, `positional`, `optional_positional` | `with_valued` | `value` | `Option[t]` |
| `Repeated[t]` | `repeated_string_option`, `repeated_int_option`, `variadic_positional` | `with_repeated` | `values` | `List[t]` |

A handle knows whether it is an option or a positional, so one builder
method per handle type serves both. Positionals hold text (`Valued[String]`,
`Repeated[String]`); typed positionals are a follow-up.

- **Converters.** A handle stores its converter, a `pure (String) ->
  Option[t]` that is a named function or a lambda that captures nothing, so
  handles can be constants.
- **Placeholders** come from the type (`TEXT`, `INT`, `FLOAT`), so
  `int_option` takes only a name and help. `custom_option(long, help,
  expects, convert)` names its own: `expects` is both the placeholder and
  the message's description.
- **Short names** chain, as `.short("v")`.
- **Bad values.** `parse` reports an unconvertible value as
  `InvalidValue(long, text, expects)`: "option '--level' expects INT, got
  'x'". Each element of a repeated option is checked.

**What (b) costs, and its accepted holes:**

- **Ceremony.** Each argument is declared once more, as a constant.
- **Forgotten handles.** A handle never added to the builder reads as
  absent: `is_set` gives `False`, `value` gives `None`, `values` gives `[]`.
  That is the silent failure (a) has for every name, now confined to the
  builder's few lines. The README says so, and a test covers it.
- **Shared names.** A handle never added, but sharing a name with one that
  was, reads that argument's raw text through its own converter. `build()`
  catches duplicates only among the handles added.
- **Required positionals** still read as `Option[t]`, because the reader
  cannot know the handle was added. Callers write `get_or` or `match` even
  for a required one.
- **Size.** About 60 to 120 more lines, estimated from the probes, not yet
  compiled.

**Decided (D8): (b).** It turns this module's commonest mistakes, a mistyped
name and an unconverted value, into a compile error and a parse error, which
is what Blorp asks of an API ("catch mistakes at compile time"). The
ergonomics review agreed, with no string form beside it, so as not to have
two ways to do one thing.

### Q2. Spec errors: at run time, or built once?

**(a) Run time, as today.** `parse` checks the spec on every call, and the
caller's one `match` mixes the program's bugs with the user's mistakes:

```blorp
match SPEC.parse(arguments):
    Err(ArgumentError.InvalidSpec(problem)):  -- the program's own bug, found by its user
        ...
    Err(error):                               -- the user's mistake
        ...
```

**(b) Built once.**

- `argument_parser(program, summary)` starts an `ArgumentParserBuilder`.
- Its `build()` checks it and returns
  `Result[ArgumentParser, SpecificationError]`.
- Only an `ArgumentParser` has `parse` and `help_text`.
- The public `validate(spec)` goes, since `build()` is the check.

Written flat with `?=` in a function that returns a Result:

```blorp
func read_options(arguments: List[String]) -> Result[Options, String]:
    parser ?= SPEC.build().map_err(pure func(problem: SpecificationError) -> String: "bug: ${problem}")
    outcome ?= parser.parse(arguments).map_err(pure func(error: ArgumentError) -> String: "${error}")
    ...
```

**What it separates:**

- **`build()` checks** all ten `SpecificationError` cases: the empty,
  invalid, reserved and duplicate names, and the positional ordering rules.
- **`ArgumentError` keeps** only the user's six cases (unknown option,
  missing value, unexpected value, duplicate option, missing and unexpected
  positional), plus `InvalidValue`.
- **A test.** A program's tests can call `SPEC.build().is_ok()` once, since
  an invalid spec still surfaces only at run time. Blorp has no compile-time
  assertion that a constant could use.

**Decided (D9): (b).** A program can then never show its user a message
about the program's own bug as if the user had erred. That is root
`AGENTS.md`'s "illegal states first": an unchecked builder has no `parse`.

## Alternatives rejected

- **A `NonEmptyList` over a List with a private variant,** as `SortedList`
  is. Without a never-returning type, `head`, `last` and `reduce` could not
  be total (Background).
- **One handle type, `Argument[r]`,** where `r` is what reading gives
  (`Bool`, `Option[t]`, `List[t]`, or `t` with a default). One `value` would
  read all of them. But a default or a converter would have to be captured in
  the handle, and a constant cannot hold a capturing lambda (Background).
- **Decoding straight into the caller's record,** as Haskell's
  optparse-applicative does. It needs combinators over functions of many
  arguments, which Blorp's generics make heavy.
- **A public `codepoint_length` in `string.brp`.** It conflicts with
  `STRING_PLAN.md`'s S3 (Background).
- **A shim keeping `argparse` as an alias.** Rule 14 rules it out.

## Code

`maximum`, by construction the same as `order.max` over the list:

```blorp
pure func maximum[element: Orderable](values: NonEmptyList[element]) -> element:
    values.reduce(max)
```

A typed handle as the probe compiled it on `df4450270`, its converter held
directly:

```blorp
record Valued[t] {
    long: String,
    help: String,
    convert: pure (String) -> Option[t]
}


pure func int_option(long: String, help: String) -> Valued[Int]:
    { long = long, help = help, convert = pure func(text: String) -> Option[Int]: text.parse_int() }


pure func value(parsed: ParsedArguments, option: Valued[t]) -> Option[t]:
    convert = option.convert

    match parsed.raw(option.long):
        Some(text): convert(text)
        None: None
```

`build` keeps one untyped entry per handle, its `accepts` check closing over
the converter at run time:

```blorp
private record Entry {
    long: String,
    takes_value: Bool,
    accepts: pure (String) -> Bool
}
```

## Scope and non-goals

**The change touches:**

- `standard_library/non_empty_list.brp`, `validate.brp`, and `argparse.brp`
  (which becomes `argument_parser.brp`);
- the tests and fixtures named under Background;
- `test/driver/driver.brp`;
- `blorp/README.md` and `blorp/standard_library/README.md`.

`argparse` in `scripts/` is Python's module and stays.

**Not in scope:**

- Subcommands, as `blorp compile`/`format`/`run` use.
- Counted flags (`-vvv`).
- A never-returning type, and a `for` loop over a `NonEmptyList`.
- `maximum_by` and `minimum_by`.
- ASCII character predicates shared across modules.

## Risks and unknowns

- **Keith's project** breaks at each landing. It is updated in step.
- **D8's size** is estimated, not compiled. Part B's line ceiling is set
  from a compiled spike before its implementation.
- **Closures in builder constants.** `SPEC` holds handles, and the
  `ArgumentParserBuilder` holds no closures: `accepts` checks are built by
  `build()` at run time. The spike confirms this.

## Dependencies

None. Parts A and B are independent. A lands first because it is smaller.

## Testing

- **`test_non_empty_list.brp`:**
  - `maximum` and `minimum` on one element, ties (the first is kept), and NaN in
    each position;
  - the kept functions' existing cases;
  - the removed functions' cases rewritten through `to_list()` or deleted
    where they tested only the removed function.
- **`test_argument_parser.brp`:** the renamed suite, plus:
  - each handle kind and reader;
  - `InvalidValue` for an option and for one element of a
    repeated argument, with each message;
  - a handle never added reading as absent;
  - `build()` rejecting each of the ten `SpecificationError` cases;
  - `ArgumentError` having no spec case left.
- **Mutation checks,** each failing a named test:
  - `maximum` keeping the last of equal elements;
  - `minimum` using `<=`;
  - `reverse` misordering after the rewrite;
  - a converter's failure ignored;
  - `InvalidValue` raised for a flag;
  - a repeated handle keeping only the last value;
  - `build()` dropping a `SpecificationError` case.

Commands: the narrow loop is `make -C blorp test-target-components
TARGET_COMPONENT_SOURCES=<the suite>`. Then `make -C blorp test`,
`blorp/scripts/self-compile-cost origin/main HEAD --rounds 3`, and CI.

## Acceptance criteria

- [ ] **Part A:**
  - [ ] `non_empty_list.brp` holds only the kept functions, plus `maximum`
        and `minimum`;
  - [ ] it shrinks by at least 100 lines from 379;
  - [ ] no `singleton` remains;
  - [ ] the e2e fixture's expected output still matches.
- [ ] **Part B:**
  - [ ] no `argparse` name remains outside `scripts/` and dated history;
  - [ ] there is no hand-written UTF-8 decoding;
  - [ ] it stays within the line ceiling the spike sets.
- [ ] **Each landing:**
  - [ ] the tests above, including every mutation, pass and fail as stated;
  - [ ] `make -C blorp test` passes;
  - [ ] `self-compile-cost` shows identical fixed-input C;
  - [ ] hello world's compile allocations within ±20, since neither module
        is in the prelude;
  - [ ] code review;
  - [ ] CI passes.

## Release strategy

Two landings, Part A and then Part B. Each is reviewed, gated and squashed
alone, and its plan and `NEXT.md` updates go in the same commit. Keith's
project follows each. To back out, revert the landing.

## Part A results (2026-12-07)

Landed in the commit that carries this section, on `68a578572`.

- **Size.** `non_empty_list.brp` went from 379 to 273 lines (−106). Across
  the library, Part A adds 65 lines and removes 166; across the tests, it adds
  107 and removes 123.
- **Behaviour.** `maximum` and `minimum` are new (D3), and eleven functions
  are gone (D1, D2). Each removed name was searched for across `blorp/`. The
  NonEmptyList fixture's program now makes 36 allocations instead of 33,
  because `join` and `reverse` go through `to_list()`. Its expected output is
  unchanged.
- **Mutations.** Each was caught by a named test:
  - `maximum` keeping the last of equal elements fails "keep the first" and
    the NaN test;
  - `minimum` using `<=` fails "keep the first";
  - `reverse` without its `.reverse()` fails "reduce and reverse".
- **Gate.** `make -C blorp test` passed on `34104bd64`. An earlier
  `INSTRUCTION_CHECK=on` run missed 660 instruction ceilings by 6 to 15%,
  nearly all in programs that never import `non_empty_list`: paging under
  memory pressure, which the Makefile documents.
- **Cost.**
  - Hello world compiles with 53,709 allocations, against 53,707 on main.
  - The NonEmptyList fixture compiles with 95,800, against 95,048 (its
    ceiling is 101,579).
  - `self-compile-cost 68a578572 34104bd64 --rounds 3`:
    - fixed-input allocations identical;
    - instructions +0.04%;
    - C identical (`3dd0b8618a99295b`).
- **Review.** The code-reviewer found 0 blockers, majors or minors, and 3
  nits.
  - The double-reverse test now binds `round_trip`.
  - `List.fold` already documents its borrowed accumulator, so that nit
    needed no change.
  - The Haskell aside in the docstrings stays, since it explains the name.
- **Logs:** `build/library-revisions/` in the landing worktree.

## Part B results (2026-12-07)

Landed in the commit that carries this section. A compiled spike set the line
ceiling first.

- **What the spike found.**
  - A module may not define two functions with one name, so `.short("v")` is
    the one method of a public trait, `ShortNamed`. Calling it needs no import.
  - A builder holds closures over its handles' converters, so it cannot be a
    constant. Handles can.
  - `repeated_custom_option` keeps pydead's `GLOB`, `PATH[:SYMBOL]` and `RULE`
    help text.
  - Options and positionals share one namespace (`DuplicateName`).
    `ShortNameOnPositional` replaces `DuplicatePositionalName`.
  - Short clusters stop at the first non-ASCII byte: `-vé` gives "unknown
    option '-é'". No UTF-8 is decoded by hand.
- **Size.** `argument_parser.brp` is 1,167 lines against 944, and its code
  lines went from 701 to 778. The coordinator set the ceiling from the spike
  at 1,180 and 790. The suite went from 496 to 851 lines, in 9 tests.
- **Mutations,** each caught by a named test: a converter's failure ignored,
  `InvalidValue` for a flag, a repeated handle keeping only its last value,
  `build()` dropping `DuplicateShortName`, and a second single-value option
  accepted (D6).
- **Gate.** `make -C blorp test` passed on `f2b4e5a2c`.
- **Cost.** `self-compile-cost b90046d7c 7b3e85bb7 --rounds 3`: fixed-input
  allocations and C identical, instructions +0.03%. Hello world compiles with 53,710 allocations,
  against Part A's 53,709.
- **Review.** 0 blockers or majors, 5 minors and 4 nits.
  - Fixed: `ParserSpec` holds the checked `BuilderSpec`, and
    `ParsedArguments` wraps its map directly (−12 lines). The README lists
    `repeated_custom_option`, explains `ShortNamed`, and warns that readers
    find values by name. Compiling its example showed missing imports.
  - Left as follow-ups: `.short` on a positional is caught by `build()`, not
    by its type, and help does not mark repeatable options.
- **pydead.** Its migrated `cli.brp` passes pydead's CLI suite with no leaks
  and prints the same `check` help. The rest of pydead no longer compiles on
  main, because `2d287f4df` requires return types its lambdas omit.
- **Logs:** `build/library-revisions/` in the landing worktree.
