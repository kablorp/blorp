# Lowercase Generics and Partial Concrete `implements` Receivers

Status: Complete — Landing 1 (`65b8354a0`), seed rotation 1 (`581b5a82f`, `blorp-seed-a0d6d292d6f7`), Landing 2 (`ed281fb41`), Landing 3a (`d4be7d40b`), seed rotation 2 (`23899c8c2`, `blorp-seed-d4be7d40b85f`), and Landing 3b all verified and ready to land on `main`.

Decisions taken by Keith on 2026-12-04:
- **Lowercase type parameters (`lower_snake_case`) everywhere:** `t`, `k`, `v`, `a`, `b`, `element`, `value`, `error`. Case unambiguously separates concrete types, traits, and variants (`CapitalizedCamelCase`) from type variables (`lower_snake_case`) across the whole language surface.
- **`func` / `pure func` brackets only for qualified (bounded) parameters:** unbounded functions omit brackets (`pure func map(values: List[a], callback: pure (a) -> b) -> List[b]:`); bounded functions bracket only bounded parameters (`pure func get[k: Hashable](self: Dict[k, v], key: k) -> Option[v]:`).
- **`record`, `union`, and `type List[t] = builtin` keep explicit `[...]` lists** because parameter order is public API (`union Result[value, error]:`, `union Dict[k: Hashable, v]:`).
- **`implements` receivers allow concrete arguments, nested patterns, and repeated type parameters, with ALL qualifications in `implements[...]` brackets (same rule as `func`):**
  - Bare unbounded parameters (single or repeated) go inline with no brackets (`implements Size for Dict[String, v]:`, `implements Swappable for Pair[a, a]:`).
  - Any qualified (bounded) parameter goes in `implements[...]` and is written bare in the receiver (`implements[v: ToData] ToData for Dict[String, v]:`, `implements[t: Equatable] Equatable for List[t]:`, `implements[t: Equatable] SameCheck for Pair[t, t]:`). No inline bounds appear inside receiver types.
  - Repeated parameters must unify across all occurrences (`Pair[Int, Int]` matches `Pair[a, a]`; `Pair[Int, String]` does not).
- **Bootstrap:** multi-step rollout with seed rotations is acceptable.

## Decisions

- **LG2 — Orphan rule for partial concrete receivers (confirmed **(a)** by Keith on 2026-12-04):**
  - Keep strict trait-or-head ownership (`traits.brp:705`): allowed only in the module defining the trait or receiver head (plus existing foundation rules). Covers `implements[v: ToData] ToData for Dict[String, v]` in `ToData`'s module and guarantees global coherence without cross-module overlap checking.

## Problem

1. **Concrete types and type parameters share `CapitalizedCamelCase`.** Unbounded generic functions repeat `[A, B]`, and readers must scan enclosing headers to distinguish concrete types from type variables:

```blorp
pure func map[A, B](values: List[A], callback: pure (A) -> B) -> List[B]:
```

2. **`implements` forbids concrete, nested, and repeated receiver arguments.** Saving the following as `repro.brp` and running `blorp/build/blorp-self check repro.brp` fails:

```blorp
import:
    dict: Dict

trait ToData:
    pure func to_data(value: Self) -> String

implements ToData for Dict[String, V: ToData]:
    pure func to_data(value: Self) -> String:
        "{}"
```

Actual output (`parse.brp:6026-6027` -> `signatures.brp:809-817`):

```text
error: type parameter `String` has the name of a type
help: `String` already names a type here; give the type parameter another name
```

Repeated parameters (`Pair[T, T]`) fail with `DuplicateReceiverParameter` (`signatures.brp:798`), and nested receivers (`Dict[String, List[V]]`) fail to parse at `[`.

Expected behavior:

```blorp
pure func map(values: List[a], callback: pure (a) -> b) -> List[b]:

pure func get[k: Hashable](self: Dict[k, v], key: k) -> Option[v]:

implements[v: ToData] ToData for Dict[String, v]:
    pure func to_data(value: Self) -> String:
        "{}"

implements[t: Equatable] SameCheck for Pair[t, t]:
    pure func same(value: Self) -> Bool:
        value.left == value.right
```

## Background

- **Reference:** [`docs/README.md`](README.md) (Naming, Generics, Traits) and [`blorp/grammar.ebnf`](../blorp/grammar.ebnf). Calls never pass explicit type arguments (`README.md:1287`), so function type-parameter order is never observable at call sites.
- **Owning passes:** `src/common/syntax/` (`naming.brp`, `syntax.brp`, `parse.brp`), `src/common/analysis/namespace/builtins.brp`, `src/common/analysis/check/` (`check.brp`, `declarations.brp`, `signatures.brp`, `callables.brp`, `model.brp`, `traits.brp`, `supertraits.brp`, `well_formed.brp`, `recursion.brp`, `name_uses.brp`, `constructors.brp`, `errors.brp`, `render.brp`), `src/format/` (`format.brp`, `flat.brp`), and `src/lsp/` (`tokens.brp`, `server.brp`).
- **Bootstrap seed:** `blorp/bootstrap.env` pins `blorp-seed-5f88b74f6b3a`, which requires `CapitalizedCamelCase` for `DeclaredTypeParameter` (`naming.brp:58`) and explicit `[T]` on generic functions. A transition compiler + seed rotation must precede migrating `blorp/src/` and `blorp/standard_library/`.
- **Migration census (`f7c919d6c`):** `blorp/src/` (58 files, 513 headers), `blorp/standard_library/` (41 files, 273 headers), `blorp/test/` (648 files, 1,792 headers, plus inline source strings in compiler tests).

## Proposed solution

Three green landings plus one seed rotation. Each phase keeps its own responsibility (`AGENTS.md`, rule 8).

### 1. Naming, AST, parsing, and foundation payloads (`naming.brp`, `syntax.brp`, `parse.brp`, `builtins.brp`, `flat.brp`)

- **Naming (`naming.brp:56-79`):** Landing 1 temporarily accepts `LowerSnake`, `CapitalizedCamel`, and `SingleCapitalWord` for `DeclaredTypeParameter`. Landing 2 moves `DeclaredTypeParameter` into `LowerSnakeCase` and deletes the transition arm.
- **Explicit AST distinction (`syntax.brp:326-331`):** add `TypeParameterSyntax(WrittenName)` to `TypeSyntax`, mirroring `ParsedPattern`'s `PatternName` vs `PatternVariantName` (`syntax.brp:951-955`). Update exhaustive `TypeSyntax` consumers in Landing 1 (`format/flat.brp:186-201`, `well_formed.brp:136-161`, `declarations.brp`). In `namespace/builtins.brp:1192-1204` (`carries`), accept `[AtomicType(written) | TypeParameterSyntax(written)]` in Landing 1 and narrow to `[TypeParameterSyntax(written)]` in Landing 2 so designated `Option[t]`/`Result[value, error]` in `_base.brp` validate cleanly.
- **Named types (`parse.brp:3483-3530`):** a bare `LowerSnake` identifier not followed by `.` or `[` yields `TypeParameterSyntax(name.name)`. `LowerSnake` followed by `[` (`list[Int]`, `m[Int]`) fails in `parse` (no higher-kinded types; suggest `CapitalizedCamelCase` via `naming.brp`, e.g. `List[Int]`). `alias.Type` stays unambiguous because `reject_unqualifiable_type_qualifier` (`parse.brp:3467-3479`) requires `LowerSnake` before `.`.
- **Inline-bound hints (`parse.brp`):** reject `:` after a type parameter inside `consume_parameter` (`parse.brp:3583`, catching `func f(x: a: Equatable)`) and inside non-receiver `[...]` arguments (`List[a: Equatable]`), hinting `func name[a: Equatable](...)`. Do **not** check `:` inside `consume_named_type` (which would break `-> a:` and `func(x) -> a: x`).
- **Function vs method headers (`parse.brp:5411, 5708, 5906`):** `consume_signature` is shared by free functions, trait methods, and `implements` methods. Keep `[...]` parsed cleanly by role so Landing 2 rejects unbounded parameters in free-function `[...]` (matching `qualified_parameters` in `grammar.ebnf`), while trait and `implements` methods continue reporting `GenericRequirement` and `IndependentImplementationParameters` rather than misleading "drop `[a]`" advice.
- **`implements` headers and receiver patterns (Landing 3, `syntax.brp:1225-1244`, `parse.brp:5939-6045`):**
  - Replace the `implements[...]` rejection (`parse.brp:6009-6016`) with optional `implements[...]` (`qualified_parameters`, bounded-only).
  - Narrow `consume_receiver_head` (`parse.brp:5939-5959`) with `reject_unqualifiable_type_qualifier` and require `CapitalizedCamel | SingleCapitalWord` for the head name (rejecting blanket `implements Foo for t:`, `Mod.Type`, and `alias.t` in `parse`).
  - Because all `implements` qualifications live in `implements[...]` (no inline bounds inside receivers), the receiver after `for` is simply ordinary concrete-headed `TypeSyntax` (`receiver_head` plus optional `[TypeSyntax, ...]`) — no separate `ParsedReceiverPattern` AST type is needed! Inline `:` bounds inside a receiver (`Dict[String, v: ToData]`) hit the same `reject_inline_type_bound` hint pointing to `implements[v: ToData]`. `Self` is not in scope in a receiver header (`implements Foo for Self:` / `Dict[String, Self]` fails cleanly).
  - Because existing `blorp/src/` and `blorp/standard_library/` still contain legacy inline `implements Equatable for List[t: Equatable]:` headers, Landing 3a temporarily accepts both `implements[t: Bound] Trait for Head[t]` and legacy inline `Head[t: Bound]`; after a seed rotation, Landing 3b migrates all `implements` headers to `implements[...]` and removes legacy inline receiver bounds.

### 2. Free-function implicit type parameters & LSP (`declarations.brp`, `signatures.brp`, `name_uses.brp`, `lsp/server.brp`)

- **Collection (`signatures.brp:1227-1264`):** `resolve_free_function` declares explicit `[...]` parameters first (resolving their bounds), then walks parameter types and `return_type` left-to-right: matching `[...]` parameters are marked used, and unseen `TypeParameterSyntax` names append implicit `LocalTypeParameter`s with their first-occurrence `Span`. Landing 2 rejects unbounded or unreferenced `[...]` parameters.
- **Entrypoint and builtins:** check `GenericMain` (`signatures.brp:1234-1246`) **after** collecting implicit parameters so `func main(x: a):` fails at `a`'s span. Unbounded builtins (`list.*` at `signatures.brp:568-591`; `concurrency.parallel_*` and `debug.*` at `677-705`) preserve exact left-to-right parameter order automatically.
- **Scoped rejection of undeclared `TypeParameterSyntax` (`declarations.brp:142-149`):** add an explicit parameter-scope context field on `TypeScope` (free-function signature vs trait method vs `implements` method vs ordinary body/declaration) rather than inferring from `self_binding` (which remains set inside `implements` and trait-default bodies). Undeclared `TypeParameterSyntax` names fail in `resolve_type`: trait methods report that trait methods cannot introduce type parameters; `implements` methods report `IndependentImplementationParameters`; bodies, records, unions, and constants report an unknown type parameter.
- **First-time-user type hints (`render.brp`):** perform case-insensitive visible-type lookup (not just `naming.brp:118`, which turns `uint8` into `Uint8`) when reporting an unknown `TypeParameterSyntax` (`x: uint8 = 1`) or a rigid type parameter failing a bound/type mismatch (`func double(x: int) -> int: x * 2`), suggesting `Int`, `UInt8`, `String`, `Bool`, etc.
- **Dead conflict removal (Landing 2):** lowercase type parameters cannot collide with concrete types, unions, or `Self`; remove unreachable `TypeParameterTypeNameConflict` (`declarations.brp:230`, `signatures.brp:806-815`), the dead check in `constructors.brp:318`, and dead `TypeParameterQualifier` (`errors.brp:447`, `render.brp:1797`). Module aliases live behind `.`, so bare `alias` as a type parameter is unambiguous.
- **LSP spans and references (`name_uses.brp:186-256, 411-430`, `lsp/server.brp:1075-1098`):** store resolved parameter declaration spans on `AcceptedFunction`/`CheckedFunction` (`[...]` spans then first-occurrence implicit spans) and on `ImplementationHeader`, and read them in `type_parameter_span` and `declared_referents` (emitting `ImplementationDeclaration(id)` referents once per impl so default-only impls with 0 methods keep their receiver parameters). Filter out `use.span == declared` in `server.brp:references` so implicit and bare receiver parameters do not duplicate their defining span when `includes_declaration` is true or include it when false.

### 3. Partial concrete `implements` receivers (Landing 3, `check/` and `format/` only)

Verified zero structural changes needed in `bodies.brp`, `specialize`, `lower`, `own`, `verify`, `evaluate`, or `emit`.

- **Model (`model.brp`, `check.brp:237-241`, `render.brp:2738-2774, 3613-3649`):**
  - Add `ImplementationDeclaration(ImplId)` to `TypeParameterOwner` (`model.brp:93-102`) and handle it exhaustively in `declarations.brp:1092`, `name_uses.brp:192`, and `render.brp:2743`. Carry `implementation_headers: List[ImplementationHeader]` on `CheckFailure`, `RenderContext`, and `AnalysisContents` so diagnostics on `ImplementationDeclaration` parameters and `ReceiverBoundUndeclared` (`render.brp:3613-3649`) render accurately without faulting.
  - Store `pattern_owner: TypeParameterOwner` and `receiver_pattern: TypeRef` on `ImplementationHeader` (`model.brp:373-376`, with `parameters: List[WrittenName]`) and `AcceptedImplementation` (`model.brp:416-425`). Authored impls use `ImplementationDeclaration(row.id)`, derived `Equatable` uses `aggregate.aggregate_owner()`, and tuples use `TupleDeclaration(arity)`.
  - Change `ImplementationRows.by_key` (`model.brp:460-464`) to `Dict[ImplementationKey, List[AcceptedImplementation]]`.
- **Header checks, resources, and method contracts (`signatures.brp:829-875, 1006-1053`, `traits.brp:869-877`):**
  - Validate head and nested argument arities and enforce `implements[...]` rules (identical to free `func [...]`): parameters in `implements[...]` must be distinct, bounded, and referenced in the receiver; bare lowercase `TypeParameterSyntax` names in the receiver are collected left-to-right as unbounded parameters.
  - Resolve `receiver_pattern` using `ImplementationDeclaration(row.id)` IDs, then immediately call `receiver_pattern.admit_resource_type(scope.inventory, receiver_span)` (`resource_types.brp:125-162`) so default-only impls like `implements Foo for Box[Reader]` or `List[(Reader) -> Int]` cannot bypass resource containment rules (while top-level `lent_receiver` + `admit_lent_methods` continues gating `Reader` itself).
  - Build `Self` by substituting `header.receiver_pattern` from `header.pattern_owner` to `FunctionDeclaration(function.id)` in **both** `signatures.brp:resolve_implementation_function` (`1031`) and `traits.brp:member_contract` (`874`).
- **Matching (`model.brp`, `callables.brp:639-655`, `traits.brp`, `recursion.brp`):**
  - Add `match_receiver(owner, pattern, count, concrete) -> Option[List[TypeRef]]` checking structural equality and repeated-parameter agreement (`existing == concrete`, working identically on rigid caller type parameters), and `match_implementation(traits, required, receiver) -> Option[MatchedImplementation { implementation, bindings }]`.
  - Switch `model.brp:method_body` (`753-790`, returning `matched.bindings`; `TraitDefault` still passes `[receiver]`), `traits.brp:prove_family` (`1285-1330`), `recursion.brp:append_method_dependencies` (`494`) and `unavailable_goal` (`1032-1061`), and the `Some(family)` arm of `traits.brp:summarize_family` (`1517-1522`; keep `receiver.receiver_arguments()` for its `TupleType` fallback at `1524-1530` and provisional `EqualityCandidate` fallback at `1603-1607`).
  - Update `callables.brp:644` (`provider_owns_method`) to check `families.any(...)` across `by_key` for `(trait_id, edge.receiver)`.
- **Coherence and overlap (`traits.brp:709-720, 1767-1790`):** two impls of the same trait and `receiver_head` conflict iff their `receiver_pattern`s unify under **first-order structural unification with occurs check** (ignoring bounds, matching `README.md:1372`). Distinct `ImplementationDeclaration(impl_id)` owners keep variable domains disjoint; the occurs check ensures `Pair[List[a], a]` vs `Pair[b, b]` terminates as disjoint. Any authored `implements Equatable for Head[...]` suppresses automatic `Equatable` for `Head`.
- **Well-formedness (`well_formed.brp:351-425`):** replace positional `prove_receiver_bound` by reusing `prove_well_formed` directly on the receiver's `TypeSyntax` alongside `header.receiver_pattern` under `header.parameter_bounds` assumptions (`Dict[String, v]` proves `String: Hashable`; `Box[Dict[NotHashable, v]]` fails at `NotHashable`).
- **Supertraits (`supertraits.brp:53-132`, `errors.brp:320-323`):** prove each direct supertrait on `header.receiver_pattern` under `header.parameter_bounds` against a finalized `final.final_traits()` proof helper (never pre-finalization `TraitAvailability`, so pruned non-finite auto-`Equatable`s remain excluded), and extend supertrait diagnostics to carry/render the failing concrete argument or receiver pattern.
- **Finite instantiation (`recursion.brp:539-608`):** in the `ParameterType(_)` branch of `append_method_dependencies`, collect every `ConstructorSlot` path `[slot_0, ..., slot_k]` from root to each `ParameterType(pattern_owner, pos)` in `receiver_pattern`: emit `[Pop(slot_0), ..., Pop(slot_k)]` for authored/structural/tuple bodies (outer-to-inner LIFO order matching `append_dependencies:418-424`), and `[Pop(slot_0), ..., Pop(slot_k), Push(slot_k), ..., Push(slot_0)]` for `TraitDefault`.
- **Formatter (`format.brp:464-494`):** emit `implements[...]` when `header.type_parameters` is non-empty, followed by `trait for receiver` using existing `flat.brp:type_text`.

### Alternatives rejected

- **Inline bounds on `implements` receivers (e.g. `Dict[String, v: ToData]`):** rejected by Keith in favor of requiring all qualifications in `implements[...]` brackets — one uniform rule across `func` and `implements`, no mixed single-use/repeated cliff, and no separate `ParsedReceiverPattern` AST.
- **Explicit `[a, b]` on unbounded functions:** rejected by Keith; lowercase generics make unbounded brackets redundant.
- **Overlapping / most-specific specialization:** rejected; breaks Blorp's coherence rule (`README.md:1372`).

## Code

All "Current" excerpts are from `f7c919d6c`.

### 1. Naming (`blorp/src/common/syntax/naming.brp:56-79`)

Current:

```blorp
private pure func role_style(role: NameRole) -> NameStyle:
    match role:
        DeclaredType | DeclaredVariant | DeclaredTrait | DeclaredTypeParameter:
            CapitalizedCamelCase
        DeclaredConstant:
            UpperSnakeCase
        DeclaredFunction | DeclaredParameter | DeclaredLocal | DeclaredField | DeclaredImportAlias:
            LowerSnakeCase
...
pure func accepts(role: NameRole, form: NameForm) -> Bool:
    match (role.role_style(), form):
        (CapitalizedCamelCase, CapitalizedCamel | SingleCapitalWord): True
        (UpperSnakeCase, UpperSnake | SingleCapitalWord): True
        (LowerSnakeCase, LowerSnake): True
        _: False
```

After Landing 2 (Landing 1 temporarily adds `(DeclaredTypeParameter, LowerSnake): True` in `accepts`):

```blorp
private pure func role_style(role: NameRole) -> NameStyle:
    match role:
        DeclaredType | DeclaredVariant | DeclaredTrait:
            CapitalizedCamelCase
        DeclaredConstant:
            UpperSnakeCase
        DeclaredTypeParameter | DeclaredFunction | DeclaredParameter | DeclaredLocal | DeclaredField | DeclaredImportAlias:
            LowerSnakeCase
```

Moving `DeclaredTypeParameter` into `LowerSnakeCase` updates `misnamed_message`/`misnamed_help` (`naming.brp:82-94`) automatically so writing `T` suggests ``write `t` ``.

### 2. Type-parameter AST & foundation payloads (`syntax.brp:326-331`, `builtins.brp:1192-1204`)

Current (`syntax.brp:326-331`):

```blorp
union TypeSyntax:
    AtomicType(WrittenName)
    AppliedType(WrittenName, List[TypeSyntax], Span)
    QualifiedType(ParsedQualified, List[TypeSyntax], Span)
    CallableTypeSyntax(Purity, List[TypeSyntax], TypeSyntax, Span)
    TupleTypeSyntax(List[TypeSyntax], Span)
```

After Landing 1:

```blorp
union TypeSyntax:
    TypeParameterSyntax(WrittenName)
    AtomicType(WrittenName)
    AppliedType(WrittenName, List[TypeSyntax], Span)
    QualifiedType(ParsedQualified, List[TypeSyntax], Span)
    CallableTypeSyntax(Purity, List[TypeSyntax], TypeSyntax, Span)
    TupleTypeSyntax(List[TypeSyntax], Span)
```

Current (`namespace/builtins.brp:1197-1203`):

```blorp
            match fields:
                [AtomicType(written)]:
                    match row.type_parameters.get(position):
                        Some(parameter): written.id == parameter.name.id
                        None: False
                _:
                    False
```

After Landing 1 (narrowed to `[TypeParameterSyntax(written)]` in Landing 2):

```blorp
            match fields:
                [AtomicType(written) | TypeParameterSyntax(written)]:
                    match row.type_parameters.get(position):
                        Some(parameter): written.id == parameter.name.id
                        None: False
                _:
                    False
```

### 3. Implicit free-function parameters (`signatures.brp:1227-1264`)

Current:

```blorp
private pure func resolve_free_function(
    row: FunctionRow,
    label: FunctionLabel,
    is_entry: Bool,
    scope: TypeScope,
    designated: DesignatedUnions
) -> Result[AcceptedSignature, CheckError]:
    _: Void ?= match row.declaration.type_parameters.get(0):
        Some(name):
            if is_entry:
                Err(signature_error(name.name.span, GenericMain(...)))
            else:
                Ok(void)
        None:
            Ok(void)

    parameters ?= row.declaration.type_parameters.local_type_parameters(
        FunctionDeclaration(row.id),
        scope
    )
    bounds ?= row.declaration.type_parameters.resolve_bounds(parameters)
```

After Landing 2:

```blorp
private pure func resolve_free_function(
    row: FunctionRow,
    label: FunctionLabel,
    is_entry: Bool,
    scope: TypeScope,
    designated: DesignatedUnions
) -> Result[AcceptedSignature, CheckError]:
    gathered ?= row.declaration.collect_free_function_parameters(
        FunctionDeclaration(row.id),
        scope
    )

    _: Void ?= match gathered.first_span():
        Some(span):
            if is_entry:
                Err(signature_error(span, GenericMain(type_parameter_id(FunctionDeclaration(row.id), 0))))
            else:
                Ok(void)
        None:
            Ok(void)

    row.declaration.resolve_signature(
        row.id, label, is_entry, gathered.scope,
        gathered.identities, gathered.requirements, designated, gathered.uses
    )
```

### 4. Pattern-based `ImplementationTable` & `member_contract` (`model.brp:416-464`, `traits.brp:869-877`)

Current (`model.brp:416-425, 460-464`):

```blorp
record AcceptedImplementation {
    span: Span,
    trait_id: TraitId,
    receiver_head: ImplementationHead,
    parameter_bounds: List[List[LocatedTrait]],
    methods: List[ImplementedMethod],
    method_provider: Option[ModuleId]
}

private record ImplementationRows {
    ordered: List[AcceptedImplementation],
    by_key: Dict[ImplementationKey, AcceptedImplementation],
    tuples: List[AcceptedImplementation]
}
```

After Landing 3:

```blorp
record AcceptedImplementation {
    span: Span,
    trait_id: TraitId,
    receiver_head: ImplementationHead,
    pattern_owner: TypeParameterOwner,
    receiver_pattern: TypeRef,
    parameter_bounds: List[List[LocatedTrait]],
    methods: List[ImplementedMethod],
    method_provider: Option[ModuleId]
}

private record ImplementationRows {
    ordered: List[AcceptedImplementation],
    by_key: Dict[ImplementationKey, List[AcceptedImplementation]],
    tuples: List[AcceptedImplementation]
}
```

`method_body` (`model.brp:760-786`) uses `match_implementation` and returns `arguments = matched.bindings`; `traits.brp:member_contract` (`874-877`) substitutes `header.receiver_pattern` from `header.pattern_owner` to `FunctionDeclaration(function.id)`.

### 5. Grammar (`blorp/grammar.ebnf:598-603, 622-634, 761-768`) and Diagnostics

After Landing 3:

```ebnf
named_type           = type_parameter | [ value_name spaces "." spaces ] type_name spaces [ type_arguments ] ;
type_parameter       = value_name ;
qualified_parameter  = type_parameter spaces ":" spaces type_bounds ;
qualified_parameters = "[" spaces qualified_parameter { spaces "," spaces qualified_parameter } trailing_comma spaces "]" spaces ;
function_signature   = [ "pure" required_spaces ] "func" required_spaces value_name spaces [ qualified_parameters ] "(" spaces ... ;
method_signature     = [ "pure" required_spaces ] "func" required_spaces value_name spaces "(" spaces ... ;
receiver_head        = [ value_name spaces "." spaces ] type_name ;
implementation       = "implements" ( spaces qualified_parameters | required_spaces ) type_annotation required_spaces "for" required_spaces
                       receiver_head spaces [ type_arguments spaces ]
                       ( NEWLINE | ":" NEWLINE INDENT method { method } DEDENT ) ;
```

Representative new diagnostics:

```text
-- func f[a](x: a) -> a:
error: unbounded type parameter `a` does not belong in `[...]`
help: remove `a` from `[...]`; only bounded type parameters are declared in brackets

-- func f(x: a: Equatable) -> Bool:
error: type parameter bounds do not belong inside parameter types
help: declare the bound on the function header: func f[a: Equatable](...)

-- implements ToData for Dict[String, v: ToData]:
error: type parameter bounds do not belong inside type arguments
help: declare the bound on the implementation header: implements[v: ToData] ToData for Dict[String, v]

-- func f(x: list[Int]):
error: type parameter `list` cannot take type arguments
help: concrete types are CapitalizedCamelCase; write `List[Int]`
```

## Scope and non-goals

**In scope:** `src/common/syntax/` (`naming.brp`, `syntax.brp`, `parse.brp`), `src/common/analysis/namespace/builtins.brp`, `src/common/analysis/check/` (`check.brp`, `declarations.brp`, `signatures.brp`, `callables.brp`, `model.brp`, `traits.brp`, `supertraits.brp`, `well_formed.brp`, `recursion.brp`, `name_uses.brp`, `constructors.brp`, `errors.brp`, `render.brp`), `src/format/` (`format.brp`, `flat.brp`), `src/lsp/` (`tokens.brp`, `server.brp`), `blorp/bootstrap.env`, and Landing 2 migration across `blorp/src/`, `blorp/standard_library/`, `blorp/test/`, `blorp/README.md`, `blorp/grammar.ebnf`, and diagnostic help strings.

**Non-goals:** blanket impls (`implements Trait for t:`), higher-kinded types, overlapping specialization, generic trait/`implements` methods, a format-agnostic `Data`/`ToData` stdlib module (separate design after Landing 3), and changes to `specialize`, `lower`, `own`, `verify`, `evaluate`, `emit`, or C runtime (other than Landing 2 header migration).

**Concurrent work:** coordinate Landing 2's repo-wide migration around `DEBUG_PLAN.md` D2 (`debug.brp`), `PERMISSIONS_PLAN.md`, `STRING_PLAN.md` L3, and `INT32_FLOAT32_PLAN.md` L1b.

## Cost ceilings

Provisional ceilings (`AGENTS.md`); Landing 3 is a compiler data-model refactor requiring matched before/after `blorp/scripts/self-compile-cost` measurements. Exceeding a line ceiling triggers a growth audit.

| Landing | Production line delta (excl. bulk migration) | Test line delta | Fixed-input `self-compile-cost` (allocs / retired insns) |
| --- | --- | --- | --- |
| Landing 1 (transition) | ≤ +370 *(was +260; routine coordinator adjustment for `Namespace.module_names` visible-type lookup + `type_diagnostic` hint from code review)* | ≤ +570 *(was +450; added visible-type & `type_diagnostic` coverage)* | ≤ +1.0% / ≤ +1.0% |
| Landing 2 (strict + migration) | net ≤ 0 *(was net ≤ −400; routine coordinator adjustment after growth audit: Landing 1's actual transition shims were ~10 lines and removed uppercase-conflict code ~50 lines, balanced by ~55 lines of new free-function `[...]` strict validation, giving −5 semantic / −16 total production lines)* | migration + ≤ +350 new *(was +300; routine adjustment for review-requested span, qualified-type, and `GenericMain` tests)* | ≤ +0.5% / ≤ +0.5% (expected ≤ 0%) |
| Landing 3 (partial `implements`) | ≤ +950 in 3a / ≤ +840 net after 3b *(was +550 uncompiled sketch; routine coordinator adjustment after growth audit: ~132 lines are temporary 3a legacy-inline-bound parse/format support deleted in 3b, +75 lines are stack-allocated `ImplementationBucket`/`ImplementationMatch`/`any_family_for` hot-path indexing that eliminated 4,112 allocs on `sorted_list/searches` and held self-compile to +0.13% allocs, and the remaining +170 lines are full Robinson unification with occurs check, `ImplementationDeclaration` + resource validation, recursive finalized supertrait proof, and multi-slot recursion paths)* | ≤ +1,350 *(was +900; routine adjustment for 11-test partial-implements suite, review-requested indirect recursion and header-rejection assertions, table, name-uses, LSP, formatter, and e2e runtime fixture)* | ≤ +1.5% / ≤ +1.5% |

### Landing 1 results (2026-12-04)

```text
Host:     Darwin 25.6.0 arm64, Apple clang 21.0.0 (-O2 default)
Command:  blorp/scripts/self-compile-cost --rounds 3 02c86fa4e 4c9ca3352 --output blorp/build/landing1-rebased-cost.json
Samples:  fixed-input insns base [13685890929, 13699259817, 13704593718]
                            cand [13702211850, 13700338811, 13724126784]
          own-source  insns base [13727529470, 13716753041, 13718308108]
                            cand [13785728956, 13781105453, 13810391224]
Fixed-input: allocs 13,846,420 -> 13,846,441 (+0.0002%), peak heap +0.0000%,
             median insns 13,699,259,817 -> 13,702,211,850 (+0.0215%),
             generated C identical (b79bec8f5eb74334)
Own-source:  allocs +0.4121%, peak heap +0.2732%, median insns +0.4915%
Lines:       +370 production (463+/93-), +565 test (589+/24-)
Gates:       format-check clean; 2,958 component + 1,500 e2e = 4,458 passes, 0 leaks
Review:      code-reviewer approved after 4 should-fixes + post-rebase collect_uses check
```

### Landing 2 results (2026-12-04)

```text
Host:     Darwin 25.6.0 arm64, Apple clang 21.0.0 (-O2 default)
Command:  blorp/scripts/self-compile-cost --rounds 3 --fixed-input candidate 5d3749a34 859a21029 --output blorp/build/landing2-final-cost-v2
Samples:  fixed-input insns base [13774445579, 13761375205, 13765959060]
                            cand [13775852383, 13766831658, 13764560821]
          own-source  insns base [13813302441, 13818507625, 13810770389]
                            cand [13818417034, 13809765837, 13814129702]
Fixed-input: allocs 13,947,803 -> 13,947,803 (+0.0000%), peak heap 208,065,508 -> 208,065,508 (+0.0000%),
             median insns 13,765,959,060 -> 13,766,831,658 (+0.0063%),
             generated C identical (3f5cb185231cd297); input: candidate's lowercase source
Own-source:  allocs 13,942,678 -> 13,947,803 (+0.0368%), peak heap +0.0189%, median insns +0.0060%
Lines:       -16 net production (+553/-569 across 36 files; -5 net in the 8 semantic compiler files +257/-262),
             +309 net test (+1,549/-1,240 across 286 files; +324 new strict, span & format tests)
Gates:       format-check clean; 2,971 component + 1,500 e2e = 4,471 passes, 0 leaks
Fixpoint:    scripts/blorp-fixpoint --prove: seed_c == a_c == b_c == c_c == 3f5cb185..., 830/830 fixture parity
Bootstrap:   bash blorp/test/test_bootstrap/test_bootstrap.sh: 38/38 passed
Review:      code-reviewer approved after 4 should-fixes + 2 nits (all applied and re-gated)
```

### Landing 3a results (2026-12-04)

```text
Host:     Darwin 25.6.0 arm64, Apple clang 21.0.0 (-O2 default)
Command:  blorp/scripts/self-compile-cost --rounds 3 4ef4086d9 b3005886b --output blorp/build/landing3a-cost
Samples:  fixed-input insns base [14102488115, 14085699853, 14086106563]
                            cand [14138029336, 14118352660, 14124275660]
          own-source  insns base [14084693872, 14092084626, 14086119014]
                            cand [14241789312, 14253596936, 14249864975]
Fixed-input: allocs 14,270,218 -> 14,288,405 (+0.1274%), peak heap 211,554,156 -> 211,556,732 (+0.0012%),
             median insns 14,086,106,563 -> 14,124,275,660 (+0.2710%),
             generated C identical (410d5068e3bd57e3)
Own-source:  allocs 14,270,218 -> 14,416,761 (+1.0269%), peak heap +0.9955%, median insns +1.1625%
Lines:       +934 net production (+1,446/-512 across 16 files; ~132 lines temporary 3a legacy-inline-bounds transition deleted in 3b),
             +1,308 net test (+1,315/-7 across 7 files)
Oracles:     3/3 broken-oracle checks verified (repeated-param agreement, unification occurs check, default-only resource containment)
Gates:       format-check clean; 3,005 component + 1,502 e2e (INSTRUCTION_CHECK=on) = 4,507 passes, 0 leaks
Fixpoint:    scripts/blorp-fixpoint --prove: seed_c == a_c == b_c == c_c == ba56b110..., 831/831 fixture parity
Bootstrap:   bash blorp/test/test_bootstrap/test_bootstrap.sh: 38/38 passed
Review:      code-reviewer: 0 blockers, 5 should-fixes, 3 nits (all 8 applied and re-gated)
```

### Landing 3b results (2026-12-04)

```text
Host:     Darwin 25.6.0 arm64, Apple clang 21.0.0 (-O2 default)
Command:  blorp/scripts/self-compile-cost --rounds 3 --fixed-input candidate 23899c8c2 53c1a2ff4 --output blorp/build/landing3b-final-cost
Samples:  fixed-input insns base [14254470649, 14240920956, 14240241726]
                            cand [14261209111, 14246211823, 14251756214]
          own-source  insns base [14255024321, 14268414925, 14267456153]
                            cand [14242954562, 14246675082, 14265088509]
Fixed-input: allocs 14,401,819 -> 14,401,812 (-0.0000%), peak heap 213,520,464 -> 213,519,736 (-0.0003%),
             median insns 14,240,920,956 -> 14,251,756,214 (+0.0761%),
             generated C identical (7f96552812d2c60b); input: candidate's migrated source
Own-source:  allocs 14,423,031 -> 14,401,812 (-0.1471%), peak heap -0.1117%, median insns -0.1457%
Lines:       3b: -141 net production (+63/-204 across 7 .brp files: -141 compiler, 0 stdlib), +15 net test (+58/-43 across 16 files), +49 docs (+79/-30 across 5 files)
             3a+3b combined: +793 net production (ceiling <= +840), +1,323 net test (ceiling <= +1,350)
Gates:       format-check clean; 3,005 component + 1,502 e2e (INSTRUCTION_CHECK=on) = 4,507 passes, 0 leaks
Fixpoint:    scripts/blorp-fixpoint --prove: seed_c == a_c == b_c == c_c == 7f965528..., 831/831 fixture parity
Bootstrap:   bash blorp/test/test_bootstrap/test_bootstrap.sh: 38/38 passed
Review:      code-reviewer: 0 blockers, 3 should-fixes, 3 nits (all 6 applied and re-gated)
```

## Risks and unknowns

- **Transition shim leak:** Landing 2 must delete all Landing 1 shims and pass fixpoint built from the pinned Landing 1 seed.
- **Inline test fixtures:** `blorp/test/` embeds source snippets and assertions citing `[A, B]`, `Box[T: Equatable]`, `type List[T] = builtin`, `TypeParameterTypeNameConflict`, and `TypeParameterQualifier`; budget a test-driven audit in Landing 2.
- **Unification occurs check & resource containment:** omitting the occurs check diverges on `Pair[List[a], a]` vs `Pair[b, b]`; omitting `admit_resource_type` in `implementation_header` admits default-only `implements Foo for Box[Reader]`.
- **Auto-`Equatable` suppression & fallback:** authored partial `Equatable` suppresses derived `Equatable` (`traits.brp:1767-1790`), while `summarize_family` keeps `receiver_arguments()` for tuple and provisional `EqualityCandidate` fallbacks.
- **Editor & formatter parity:** deduplicating `use.span == declared` in `server.brp:references`, emitting default-only impl referents, and testing `blorp fmt` idempotence prevent regressions.

## Dependencies

- Keith's confirmation on **LG2** before Landing 3 (Landings 1 and 2 have no design blockers; LG1 resolved on 2026-12-04 by requiring all `implements` qualifications in `implements[...]`).
- CI Seed rotation from Landing 1 pinned in `blorp/bootstrap.env` before Landing 2, and from Landing 3a before Landing 3b.

## Testing

Write failing tests first per landing and assert diagnostic text on error paths (`AGENTS.md`, rules 1 and 10).

- **Landing 1** (`blorp/test/cases/`, `blorp/test/components/`): lowercase generics (`func`/`record`/`union`/`implements`/`type List[t] = builtin`, foundation `Option[t]`/`Result[value, error]`); implicit free-function params (`map`, return-only `empty() -> List[a]`, mixed `get[k: Hashable](d: Dict[k, v], key: k)`, callables); rejections (`func main(x: a)`, body `x: foo = 1` / `x: uint8 = 1`, trait/`implements` implicit params, `list[Int]`/`m[Int]`, `func f(x: a: Equatable)`, `List[a: Equatable]`); LSP `SemanticTypeParameter`, definition span, and deduplicated `references`.
- **Landing 2:** strict rejections (uppercase `T` headers, unbounded `func f[a](x: a)`, unused `func f[a: Equatable](x: Int)`, trait/impl method `[a]` keeping `GenericRequirement`/`IndependentImplementationParameters`); `blorp fmt` idempotence.
- **Landing 3:** partial concrete (`implements[v: ToData] ToData for Dict[String, v]`), nested (`implements[v: ToData] ToData for Dict[String, List[v]]`), concrete (`Pair[Int, String]`), tuple (`implements[v: ToData] ToData for List[(String, v)]`), repeated bare (`Pair[a, a]`), repeated qualified (`implements[t: Equatable] SameCheck for Pair[t, t]`), disjoint siblings (`Dict[String, v]` + `Dict[Int, v]`; `Pair[List[a], a]` + `Pair[b, b]`), method imports (`provider_owns_method`), and defaults; finalized supertraits (including failing concrete args); well-formedness (`Dict[NotHashable, v]`, `Box[Dict[NotHashable, v]]`) and default-only resource rejection (`Box[Reader]`); auto-`Equatable` through partial `Equatable` and suppression on authored partial `Equatable`; overlap errors (`Dict[String, v]` vs `Dict[k, v]`, `Pair[Int, a]` vs `Pair[b, String]`, `Pair[a, a]` vs `Pair[Int, Int]`, bound-only); bound-placement/receiver errors (`implements[a]`, unused `implements[a: Equatable]`, inline `Dict[String, v: ToData]` in 3b, `implements Foo for t:`, `implements Foo for Self:`); finite-instantiation growth and bounded nested recursion; LSP (including default-only impls) and `blorp fmt`.
- **Broken-oracle checks:** temporarily disable (1) post-implicit `GenericMain` (Landing 1), (2) repeated-param agreement in `match_receiver`, (3) unification occurs check, and (4) `admit_resource_type` in `implementation_header` (Landing 3); verify only targeted tests fail, then revert.
- **Commands:** narrow loop `blorp/build/blorp-self check <case.brp>` or targeted component binary; focused `make -C blorp test-components` and `make -C blorp test-cases`; final gate `make -C blorp test`, fixpoint, bootstrap, matched `blorp/scripts/self-compile-cost` (Landing 3), and code review.

## Acceptance criteria

- [x] **Landing 1:** lowercase generics, foundation `Option[t]`/`Result[ok, err]`, and implicit free-function parameters pass new tests while existing uppercase sources stay green under `make -C blorp test` (4,458 passes, 0 leaks; fixed-input C identical, +0.0002% allocs / +0.0215% insns). CI fixpoint/Seed workflow runs when pushed.
- [x] **Seed rotation:** CI Seed workflow published `blorp-seed-a0d6d292d6f7` (`581b5a82f`, descending from Landing 1 `65b8354a0`); `blorp/bootstrap.env` pins its tag and SHA-256s.
- [x] **Landing 2:** zero uppercase type parameters or unbounded `func [...]` brackets remain across `blorp/src/`, `blorp/standard_library/`, `blorp/test/`, `blorp/README.md`, and `blorp/grammar.ebnf`; strict rules reject old syntax; `make -C blorp test` (4,471 passes, 0 leaks), fixpoint (`3f5cb185...`, 830/830), bootstrap (38/38), and fixed-input `self-compile-cost` (+0.0000% allocs / +0.0063% insns, C identical) pass within ceilings.
- [x] **Landing 3:** all partial-receiver, resource, overlap, supertrait, well-formedness, recursion, LSP, and formatter tests pass; legacy inline receiver bounds deleted and migrated; `README.md` and `grammar.ebnf` match parser; `make -C blorp test` (4,507 passes, 0 leaks), fixpoint (`7f965528...`, 831/831), bootstrap (38/38), and matched `self-compile-cost` (3a `+0.1274%` allocs / `+0.2710%` insns; 3b `-0.0000%` allocs / `+0.0761%` insns fixed-input, `-0.1471%` allocs / `-0.1457%` insns own-source, C identical) pass within ceilings (`+793` net prod <= `+840`, `+1,323` net test <= `+1,350`).

## Release strategy

1. **Landing 1 (transition):** `TypeParameterSyntax`, dual `builtins.brp:carries` and `DeclaredTypeParameter`, implicit free-function params, `flat.brp`/`well_formed.brp` arms, LSP span/reference fixes.
2. **Seed rotation:** pin Landing 1 CI seed in `blorp/bootstrap.env`.
3. **Landing 2 (migration & strict):** migrate all code, tests, help text, `README.md`, and `grammar.ebnf`; remove Landing 1 shims, `TypeParameterTypeNameConflict`, and `TypeParameterQualifier`; enforce strict rules (rule 14).
4. **Landing 3a (partial `implements` + `implements[...]` transition):** `implements[...]` + ordinary `TypeSyntax` receiver patterns alongside legacy inline `Head[t: Bound]`, `ImplementationDeclaration`, resource check, `member_contract`, `provider_owns_method`, matching/unification, finalized supertraits, well-formedness, recursion paths, `render.brp`, formatter, LSP, tests.
5. **Seed rotation + Landing 3b (strict `implements[...]`):** pin Landing 3a seed, migrate existing `implements` headers in `src/`/`standard_library/`/`test/` to `implements[...]`, delete legacy inline receiver-bound support, and update `README.md`/`grammar.ebnf`.
6. **Back-out:** single `git revert` per landing; Landing 2 and Landing 3b each revert atomically while their preceding transition seed compiles both forms.

## Handback

Report branch and commit SHA, evidence for each acceptance criterion (test counts, fixpoint/bootstrap status, matched `self-compile-cost` for Landing 3, production/test line deltas), and untouched adjacent findings.

Stop and ask the coordinator (or Keith for language rules) if any landing exceeds its line/cost ceiling, collides with `PERMISSIONS_PLAN.md`, reaches Landing 3 with LG2 undecided, or exposes an unaddressed parse/check ambiguity.
