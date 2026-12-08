# Records created only in their module: `private_create record`

Status: revision 2 of 2026-12-07, approved by Keith on 2026-12-08 and
implemented the same day; results below. Keith proposed the feature and settled D1 to D3
below on 2026-12-07. A soundness review (parser input
included) and an ergonomics review found no blocker; their majors and minors
are folded in (see "Review record"). One landing.

## Problem

A record cannot protect its own invariants. Any module that can name a
record type can build any value of it, so every function that receives one
has to re-check what its declaring module meant to promise.

`standard_library/wav.brp:17` is the case in hand:

```blorp
record WavAudio {
    sample_rate: Int,
    channels: Int,
    samples: List[Float32]
}
```

Another module can write `{ sample_rate = -1, channels = 0, samples = [] }`.
So `frame_count` (`wav.brp:358`) returns 0 when `channels <= 0`, `duration`
(`wav.brp:378`) carries 35 lines of overflow-safe division because the rate
may be anything, and `encode` rejects bad audio only when it writes the
header. The review of `wav.brp` on 2026-12-07 found all three.

Reproduction, two files in one directory:

```blorp
-- audio.brp
record Audio {
    sample_rate: Int,
    channels: Int
}

pure func audio(sample_rate: Int, channels: Int) -> Option[Audio]:
    if (sample_rate > 0).and(channels > 0):
        Some({ sample_rate = sample_rate, channels = channels })
    else:
        None
```

```blorp
-- main.brp
import:
    ./audio: Audio

func main() -> Int:
    broken: Audio = { sample_rate = -1, channels = 0 }
    broken.channels
```

`blorp run main.brp` exits 0 today. Expected after this change: a compile
error at the literal, naming the module that creates `Audio` and the
function that does.

Today only a union protects its values: a `private_create` variant
(README, "Private variants") is built only in its module, and a `private`
one is hidden. Both cost a `match` to reach a field, so `wav.brp` left
`WavAudio` a plain record, and the validation study's user-owned
`Validated` wraps values in a union
(`build/validation-study-2026-12-07/kit/app/validation.brp`).

## Background

- **Keith's decisions (2026-12-07):**
  - **D1, syntax.** `private_create record Name { … }`, written where
    `private record` is written today. `private` and `private_create`
    together are rejected, because a private record is already created only
    in its module. `private_create fixed record` is allowed.
  - **D2, unions wait.** `private_create union` (every variant at once) is
    not part of this change; marking each variant stays the way.
  - **D3, the diagnostic names functions.** The help names the declaring
    module and the functions it exports that give back the type.
- **Precedent.** OCaml's private record types (`type t = private { … }`)
  are this feature: fields open, record expressions and `{ r with … }`
  module-only. Kotlin's data-class `copy()` bypassed a private constructor
  until Kotlin began deprecating that, and Haskell's record update still
  works through exported field names. Hence the rule that matters: an
  update is a creation.
- **What creates a record in Blorp.** A literal (`{ field = value, … }`,
  typed by its context) and an update (`{ base | field = value }`). There
  is no field assignment (README, "Records"), no record pattern, and no
  derived construction. Checking makes `CheckedForm.ConstructRecord` and
  `UpdateRecord` (`check/model.brp:1493`, `:1500`) only through
  `plan_known_record` and `plan_record_update` (`check/constructors.brp`); a
  suspended literal (`SuspendedRecord`, `:755`) re-enters the first. Every
  body, including constants, lambdas, trait defaults and `implements`
  blocks, is checked with the context's module set to where it is written.
  Specialization builds records only for tuples and closure environments
  (`specialize.brp:6000`, `:6409`). Those two planning functions are the
  whole enforcement surface; the soundness review confirmed it.
- **The variant check it mirrors.** `is_foreign_private_create`
  (`check/constructors.brp:349`) compares the variant's declaring module with
  the checking module, and `render.brp`'s `build_help` (`:995`) names the
  first function that returns the union.

## Proposed solution

`private_create record` makes three promises:

1. **The type and its fields are public.** Other modules import the type,
   name it in signatures, read `value.field`, compare with `==`, store and
   pass values, and use it as a type argument, exactly as for a plain
   record.
2. **Literals and updates of it are accepted only in the declaring module.**
   The rule is lexical: it asks where the literal or update is written,
   not where the code runs. So a constructor function, a generic function
   or a trait default method written in the declaring module creates values
   for every caller. An `implements` block for the type in another module,
   a constant of the type in another module, and a test in another module
   go through the module's functions like any other code.
3. **Nothing after checking changes.** Specialization, lowering, ownership
   and emission see an ordinary record, so the generated C is byte-identical
   to the same program with the mark removed.

**Phases** (`AGENTS.md`, rule 8). Parse reads the mark into a three-case
`RecordVisibility`. Check records where each record may be created, rejects
a foreign literal or update, and renders the diagnostic. Namespace and type
access see a `private_create` record as a public type. The formatter prints
the mark.

**The check comes before the fields.** A foreign literal with a misspelled
field reports the creation error, not a field error, and never lists the
record's fields to a module that may not build it.

**The diagnostics.** A literal outside the module:

```
error: Audio can only be created in module ./audio
help: build Audio values with a function ./audio exports, such as audio
```

An update outside the module, when the module exports a function that takes
an `Audio` and gives one back:

```
error: Audio can only be created in module ./audio, and a record update creates a new Audio
help: change Audio values with a function ./audio exports, such as with_rate
```

When it exports none, the update's help says so instead of offering a
builder as a change:

```
help: ./audio exports no function that changes Audio values; build new ones with a function it exports, such as audio
```

When the module exports no builder, and for an update no changer either,
the help is:

```
help: only ./audio creates Audio values, and it exports no function that returns one
```

**The help search,** per D3. A *builder* is a public free function of the
type's module that returns the type, an `Option` of it, or a `Result` whose
success type is it, and takes no value of the type. A *changer* returns the
same ways and takes a value of the type among any other parameters, as
`with_rate(audio, rate)` and `checked(audio) -> Result[Audio, e]` do. The
help lists up to three, in declaration order: "such as a", "such as a or
b", "such as a, b or c".

**Variants share the search and the wording.** One help builder serves
both, so a `private_create` variant's help changes from "build the
Validated with a function ./email exports, such as validate" to "build
Validated values with …", with the `Option` and `Result` forms and up to
three names. The tests that pin the old wording change with it.

**Parser diagnostics.** `private_create` is a contextual word, not a
keyword, so `private_create: Int = 1` stays a constant.

| Source | Message | Help |
| --- | --- | --- |
| `private_create` before a union header (`union`, `fixed union`, `resource union`) | private_create applies only to records and union variants | mark each variant that only this module may build, as in private_create Valid(String) |
| `private_create` before anything else that is not `record`, `fixed record` or `:` | private_create applies only to records and union variants | remove private_create; write private to keep a function, trait or constant in this module |
| `private private_create record` or `private_create private record` | a record is either private or private_create | private hides the type from other modules; private_create shares it and keeps creating it here. Keep one |

`fixed private_create record` keeps today's "expected 'record' or 'union'
after 'fixed'".

### Alternatives rejected

- **A `creation` field beside `visibility`.** A `Bool` or a second union
  next to the existing `Visibility` could hold `Private` together with
  `private_create`, a state the parser forbids. One three-case union
  cannot disagree with itself (`AGENTS.md`, "Prefer types that cannot
  disagree with themselves").
- **Widening `Visibility`, or reusing `VariantVisibility`.** The first
  makes every other declaration reject a case; the second's `HiddenVariant`
  hides a constructor, not a type, so its names would mislead.
- **Per-field `private`.** Hidden fields need getters again and give
  records a second visibility model. Keith's proposal keeps fields
  readable, which is the point.
- **Restricting literals but not updates.** That is Kotlin's `copy()`
  hole: any valid value becomes a template for an invalid one.
- **A record-only help.** Less churn, but two searches and two wordings for
  one situation.
- **A special help inside a foreign `implements` block.** The builder help
  already says what to call, and the README states the rule.

## Code

**1. The syntax tree** (`src/common/syntax/syntax.brp:1539`). Today:

```blorp
record ParsedRecord {
    start: Span,
    module: ModuleId,
    visibility: Visibility,
    type_name: WrittenName,
    type_parameters: List[ParsedTypeParameter],
    fields: List[ParsedField],
    fixed: Bool
}
```

After, beside `VariantVisibility` (`syntax.brp:485`):

```blorp
-- Who may name a record type and who may create its values. A
-- `private_create` record shares the type and its fields with every module
-- but keeps literals and updates in the declaring one. Each restricted form
-- carries its mark's span.
fixed union RecordVisibility:
    PublicRecord
    PrivateCreateRecord(Span)
    PrivateRecord(Span)


-- The type's own visibility, which namespace and type access read: a
-- `private_create` record is a public type.
pure func record_type_visibility(visibility: RecordVisibility) -> Visibility:
    match visibility:
        PublicRecord | PrivateCreateRecord(_): Public
        PrivateRecord(mark): Private(mark)
```

`ParsedRecord.visibility` becomes a `RecordVisibility`. Its production
readers are the namespace's export entry
(`analysis/namespace/namespace.brp:889`) and `type_access`
(`check/declarations.brp:830`), which read it through
`record_type_visibility()`, the formatter, and `consume_record`, which
builds it.

**2. The parser** (`src/common/syntax/parse.brp`). The rejection at
`:8264` today:

```blorp
    else if state.at_word(state.recognized_words().private_create_word):
        Err(
            diagnostic(
                state.parser_span(),
                "private_create applies only to union variants",
                "move private_create onto the variant lines inside the union"
            )
        )
```

- `consume_declaration` (`:8039`) reads `private_create` beside its
  `private` branch, before `consume_visible_declaration`. When the word is
  followed by `record`, or by `fixed` and `record` (two `shifted` steps, as
  `fixed record` takes at `:8194`), it calls `consume_record` (`:7274`) with
  `PrivateCreateRecord(mark)`. It passes the mark's span as
  `declaration_start`, so `ParsedRecord.start` and the formatter's
  comment-refusing range begin at the mark.
- When the word is followed by `:`, the existing constant branch reads it as
  a constant's name, as today.
- `private` followed by `private_create` is detected inside
  `consume_visible_declaration`, which receives a `Visibility`; `private_create`
  followed by `private` is detected at the new branch. Both give row 3.
- The rejection at `:8264` becomes rows 1 and 2.
- `consume_record` takes a `RecordVisibility`: `PublicRecord` with no mark,
  `PrivateRecord(mark)` after `private`.

**3. The checked record** (`src/common/analysis/check/model.brp:83`), built
at its one site, `check/declarations.brp:1628`:

```blorp
-- Where values of a record may be created: anywhere, or only in the module
-- that declares it (`private_create record`). Reading fields is never
-- restricted. A `private record` is `CreatedAnywhere`: no other module can
-- name it.
fixed union RecordCreation:
    CreatedAnywhere
    CreatedOnlyIn(ModuleId)


record CheckedRecord {
    id: RecordId,
    type_parameters: List[TypeParameterId],
    requirements: List[TraitRequirement],
    fields: List[CheckedField],
    creation: RecordCreation,
    contains_itself: Bool
}
```

`ConstructionContext` (`check/constructors.brp:127`) already holds the
checked records and the checking module. `CreatedOnlyIn` carries the module
because `CheckedRecord` has no module field and the check needs nothing else.

**4. The check** (`check/constructors.brp`), next to
`is_foreign_private_create` (`:349`):

```blorp
-- Rejects a literal or update of a `private_create` record written outside
-- its declaring module. Both forms create a value, so both are checked, and
-- before the fields, so a foreign module never sees a field diagnostic.
private pure func refuse_foreign_record_creation(
    context: ConstructionContext,
    declaration: CheckedRecord,
    form: RecordCreationForm,
    span: Span
) -> Result[Void, CheckError]:
    match declaration.creation:
        CreatedAnywhere:
            Ok(void)
        CreatedOnlyIn(home):
            if home == context.module:
                Ok(void)
            else:
                Err(constructor_error(span, ForeignRecordCreation(declaration.id, form)))
```

`plan_known_record` calls it with `LiteralCreation` right after its
`declaration` lookup (`:773`), before `admit_record_fields`.
`plan_record_update` calls it with `UpdateCreation` right after its
`declaration` lookup, which follows `record_occurrence()` (`:828`).
`errors.brp` gains `ForeignRecordCreation(RecordId, RecordCreationForm)`
beside `ForeignPrivateCreateVariant` (`:483`), with
`fixed union RecordCreationForm: LiteralCreation | UpdateCreation`.

**5. The help** (`check/render.brp:995`). `build_help` takes the variant's
union and stops at the first function that returns it directly:

```blorp
            check.NominalType(check.UnionAggregate(returned), _): returned == owner
```

It becomes `creation_help(aggregate, wanted, module, context, span)`:
- `aggregate` is the union or the record (`UnionAggregate` or
  `RecordAggregate`), and `wanted` is `Builders` or `Changers`;
- a return type counts when it is the aggregate, an `Option` of it, or a
  `Result` whose success type is it;
- `mentions_union` (`:975`) becomes `mentions_aggregate`, so "takes a
  value of the type" covers records;
- the record's module is spelled through `inventory_records()`
  (`analysis/ids.brp:473`), as `union_module` spells a union's;
- it collects up to three names and joins them as above.

**Option and Result reach the renderer.** `RenderContext`
(`render.brp:115`) takes everything from `CheckFailure`
(`check/check.brp:787` onward), which lacks the designated unions
(`analysis/namespace/builtins.brp:185`). `CheckFailure` gains
`designated: Option[DesignatedUnions]` through `failed()` (`:533`): `None`
from `fail_plain` and the completion-hole failure, `Some` from the rest.
`RenderContext` takes it; the union ids are read as
`check/bodies.brp:3221` reads them. With `None`, only direct returns
count.

**6. The formatter** (`src/format/format.brp:637`). Today
`emit_record` writes `declaration.visibility.visibility_text()`. It gains

```blorp
private pure func record_visibility_text(visibility: RecordVisibility) -> String:
    match visibility:
        PublicRecord: ""
        PrivateCreateRecord(_): "private_create "
        PrivateRecord(_): "private "
```

**7. The grammar** (`grammar.ebnf:821`):

```ebnf
declaration      = [ tail_annotation ] [ "private" required_spaces ] function
                 | [ "private" required_spaces ] ( trait_declaration | implementation | union_decl | constant )
                 | [ ( "private" | "private_create" ) required_spaces ] record_decl
                 | builtin_type ;
```

Its comment says what each mark means for a record, as the variant
comment at `:764` does.

**8. The README.**
- "Records" gains one paragraph after the paragraph on updates. Its example
  is the Problem's `audio.brp`, marked `private_create`, and a second
  module that builds through `audio`, reads `.channels`, and compares two
  values with `==`, followed by the rejected literal with its error and
  help. The paragraph says:
  - an update is a creation;
  - the rule is where the code is written, so a constant, an `implements`
    block or a test in another module builds values through the module's
    functions, and a module that wants a shared constant exports it;
  - the module that declares the record is the one that certifies it.
- "Private variants" (`README.md:1019`) says `private_create` "applies only
  to union variants (not to unions, records, …)". That sentence becomes
  "applies to union variants and to records (README, Records), not to whole
  unions or `resource union` variants", and the help wording example there
  follows the new form.

## Scope and non-goals

**Touches:**
- **Production:** `syntax.brp`, `parse.brp`, `namespace.brp`,
  `check/model.brp`, `check/declarations.brp`, `check/constructors.brp`,
  `check/errors.brp`, `check/check.brp` (`CheckFailure`),
  `check/render.brp`, `format.brp`;
- **docs:** `grammar.ebnf`, `README.md`;
- **tests:** below, plus the `ParsedRecord` literals in `test_syntax.brp`,
  `declaration_inputs.brp`, `test_constant_ids.brp` and
  `test_record_declarations.brp`.

**Does not touch:**
- `wav.brp`. Adopting the feature there is wav fix 1, its own change after
  this lands, with fixes 2 to 4 (`binary`, checked reads, `fourcc`).
- Specialization, lowering, ownership, evaluation or emission.
- The LSP. Its completion may still offer field names inside a foreign
  literal that checking then rejects; that is a follow-up, not a soundness
  gap.
- `private_create union` (D2).

A census of standard library records whose functions guard their own
fields is a follow-up, recorded in `NEXT.md`.

## Risks and unknowns

- **Generic records.** A generic builder in the module stays legal and a
  foreign `Box[Int]` literal does not; the check reads the declaration,
  which carries no type arguments. Tests cover both.
- **Constants.** A foreign constant of the type is a literal and is
  rejected before CTFE runs; one in the declaring module is legal.
- **The seed.** The compiler does not use the mark; no rotation is needed.
- **Help search cost.** Once per diagnostic, as today.

## Dependencies

None. The validate removal stack (`land/remove-validate-3`) touches none of
these files apart from `README.md` paragraphs elsewhere, so it can land
first or after.

## Testing

Write the e2e and check rejections first; they fail today. The parse tests
replace today's parse error at `parse.brp:8264`.

- **Parse** (`test/test_common/test_syntax/test_parse/test_record_declarations.brp`):
  - `private_create record` and `private_create fixed record` parse, with
    the mark's span and `start` at the mark;
  - each row of the parser table, message and help checked, including
    `private_create fixed union` and `private_create resource union`;
  - `fixed private_create record` keeps its existing error;
  - `private_create: Int = 1` is still a constant;
  - `private record` still parses as `PrivateRecord`.
- **Check** (`test/test_common/test_analysis/test_check/test_private_create_records.brp`,
  a sibling of `test_private_variants.brp`), message and help checked on
  every rejection:
  - a foreign literal is rejected, including one nested in another literal,
    one inside a lambda, one whose type is known only later (a suspended
    literal), one typed `Box[Int]` for a generic record, one reached through
    an aliased and a qualified import, and one with a misspelled field,
    which reports the creation error, not the field;
  - a foreign update is rejected, with the changer help when the module has
    a changer and the "exports no function that changes" help when it does
    not; a foreign literal as an update's base reports once, at the literal;
  - a constant and an `implements` block in another module that build one
    are rejected;
  - inside the module, a literal, an update, a generic builder, a trait
    default method and a literal inside a lambda are accepted;
  - outside the module, field reads, `==`, a `List` of the type and the type
    as a type argument are accepted;
  - the help lists one, two and three builders in the stated forms, finds
    builders returning `Option[Audio]` and `Result[Audio, e]`, and gives
    the no-builder text when there are none.
- **Variant help wording.** The pinned strings move to the new form in
  `test_constructor_functions.brp` (`:420`, `:740` to `:763`),
  `test_private_variants.brp` (`:107`, `:151`, `:155`),
  `test_concurrent_blocks.brp` (`:560`) and `surface.brp` (`:3173`). One
  new variant case covers a builder that returns `Result`.
- **Format** (`test/test_format/fixtures/`): a `private_create_records`
  input and expected pair, with `private_create fixed record` and a comment
  before the header.
- **Grammar** (`test/test_grammar/test_conformance.brp`): the new
  declaration form parses under the grammar and the parser alike.
- **e2e** (`test/test_compile/fixtures/records/`): a two-file program in the
  style of `variants/validate_use.brp`, which builds through the module's
  function, reads fields and prints them, and the Problem reproduction as a
  rejection with its exact diagnostic in `surface.brp`.
- **Emission identity.** The e2e program compiled with and without the mark
  gives byte-identical C, checked by hand and reported in the handback.

Removing the update call fails only the update tests; ignoring
`home == context.module` fails the inside-module acceptance tests.

Commands, in a worktree:

```sh
make -C blorp
make -C blorp test-target-components TARGET_COMPONENT_SOURCES="blorp/test/test_common/test_syntax/test_parse/test_record_declarations.brp blorp/test/test_common/test_analysis/test_check/test_private_create_records.brp"
make -C blorp format-check
make -C blorp test
blorp/scripts/self-compile-cost origin/main HEAD
```

## Cost ceilings

Set before implementation, measured with `blorp/scripts/self-compile-cost`
against the landing's base:

- **Self-compile allocations:** at most +0.1%. One field on each checked
  record, no new per-expression allocation.
- **Self-compile retired instructions:** at most +0.2%. One match per record
  literal and update.
- **Production lines:** at most 240 added across `src/`: about 120 for the
  syntax, parser, model, check and formatter, and about 90 for `render.brp`
  and the `CheckFailure` threading, plus margin. Exceeding these sketch
  estimates triggers a growth audit (`AGENTS.md`).
- **Budget correction (2026-12-08, coordinator).** Production lines 240 ->
  360. The implementation stopped at +392 net and a growth audit followed.
  Its cuts (one `Option[FailureScope]` for the two failure fields that were
  always set together, flatter `returns_aggregate` and `creation_help`, one
  parser diagnostic, an inlined helper) brought it to +359 (457 added, 98
  removed). Every remaining line traces to a decision above. The sketch
  under-counted the shared help: `Option` and `Result` returns, changers,
  up to three names, and the record rendering, about 190 net in
  `render.brp`.
- **e2e compile ceilings:** unchanged. The standard library does not change.

Test lines are reported separately and carry no ceiling.

## Acceptance criteria

1. The Problem reproduction fails to compile with exactly the two literal
   lines under "The diagnostics", and `surface.brp` checks them.
2. Every test under Testing passes; the check and e2e rejections fail on
   `origin/main`; the variant help tests pass with the new wording.
3. The e2e program's C is byte-identical with and without the mark.
4. `make -C blorp format-check` and `make -C blorp test` pass on the final
   commit, and CI is green on all platforms.
5. `self-compile-cost` reports allocations and instructions within the
   ceilings, with the full measurement in this plan's results section and
   production and test line counts reported separately.
6. `README.md` and `grammar.ebnf` describe the form, the "Private variants"
   sentence no longer excludes records, and the grammar conformance test
   covers the form.

## Release strategy

One squashed commit on `origin/main` after the local gate, review and CI.
No bootstrap rotation. Backing out is a revert: no other code depends on
the mark until wav fix 1 adopts it.

## Handback

Return:
- the branch and commit;
- evidence for each acceptance criterion;
- the `self-compile-cost` output with production and test line counts;
- the help text for each rejection as rendered;
- anything found but not done.

Stop and ask the coordinator if:
- a record is created by a path this plan does not name;
- the check needs facts that only specialization has;
- threading `designated` into the renderer reaches past `CheckFailure`;
- any ceiling is exceeded.

## Review record

Revision 1 had a soundness review (parser input included) and an
ergonomics review on 2026-12-07; neither found a blocker. Soundness
confirmed the enforcement surface; its majors (no `designated` in the
renderer, an under-specified help search, the literal check after field
admission) and its minors are taken in. Ergonomics judged the semantics
expected; its majors (update wording, the builder fallback, one help form
for variants and records, the stale "Private variants" sentence, the README
paragraph) and its minors are taken in. Its optional `implements`-specific
help is declined (Alternatives rejected).

The implementation's review (2026-12-08) found no blocker, major or minor
issue and six nits. Taken: the README wrapping and a headline number in the
commit message. Declined: a constructor for `FailureScope`, lazy builders, a
shared parser helper for the two mark conflicts and splitting
`foreign_creation`'s tuple; after formatting, none saved lines or made the
code clearer.

## Results

- **Lines.** Production +457/-98 (+359 net, ceiling corrected to 360 above);
  tests +880/-29, most of it the new check suite.
- **Self-compile cost.** `blorp/scripts/self-compile-cost 4a9275856
  774dcdbc6` on an Apple M4, macOS 26.7.1, Apple clang 21.0.0, with the
  script's own flags (the pinned seed builds both, memory diagnostics on);
  medians of 11 samples. Fixed input: allocations 16,001,220 -> 16,001,220
  (+0.0000%, ceiling +0.1%), peak heap unchanged, instructions
  17,681,630,371 -> 17,665,270,511 (-0.0925%, ceiling +0.2%), emitted C
  identical (`a6eb1f6d77bac071`). Own source, which includes the compiler's
  new lines: allocations 16,001,220 -> 16,039,937 (+0.2420%), peak heap
  231,168,956 -> 231,593,691 (+0.1837%), instructions 17,673,152,531 ->
  17,718,266,650 (+0.2553%). Raw samples were in the run's
  `blorp/build/self-compile-cost/4a9275856-774dcdbc6/` directory. The later
  fixes touch only tests and docs.
- **Emission identity.** `fixtures/records/audio_use.brp` compiles to
  byte-identical C (48,505 bytes) with and without the mark.
- **Tests first.** Before the implementation the new check suite failed 19 of
  19 and the new parse rejections 3 of 11.
