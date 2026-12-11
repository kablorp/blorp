# Code Shape

How compiler code should be shaped: what a function takes, when a function or
binding earns its place, and how long names should be. These rules apply to
new code and to reviews.

## 1. Narrowest parameters

A function takes what its task reads, not the container that happens to hold
it. If it needs a span, it takes a `Span`, not the builder or the module.
Passing a whole record to read one field hides what the function depends on
and ties it to that record's shape.

## 2. A function must earn its existence

A function earns its place when it does at least one of these:

- names a concept that is used in more than one place;
- is a recursion boundary or a unit you test directly;
- hides a representation behind a union with a private variant;
- is part of a module's public interface.

If its name tells the reader no more than a comment would, delete it. Write
the comment above one line in the caller instead.

```
-- before
private pure func in_loop_body(context: LoopContext) -> Bool:
	context == InLoopBody
...
if in_loop_body(context):

-- after
if context == InLoopBody:
```

A pure function with no parameters can only ever return one value, so it is
a constant: write `EMPTY_DECODER: KeyDecoder = KeyDecoder.Reading([], NO_WAIT)`,
not `pure func new_decoder() -> KeyDecoder`. Four cases stay functions: a
private helper whose statements compute one constant's value, since an
initializer is a single expression; a value a constant cannot hold, such as
a capturing closure; a generic result, since a constant has no type
parameters; and a test case, which the harness runs.

## 3. Single-use functions are suspect

A function called from one place is inlined unless it meets a reason in
rule 2. Splitting a long function into named steps is fine when each step is
a real concept. It is not fine when the pieces only make sense together.

## 4. Excess bindings are suspect

Do not bind a value that is used once on the next line, unless the name
explains something the expression does not. Do not bind a value only to
return it. Keep a binding when it names an intermediate the reader needs, or
when it is read more than once.

## 5. Do not over-engineer

No generic helpers, traits or configuration for a single caller, and no
layers that only forward. Add the abstraction when the second or third use
appears, not before. Prefer a plain `match` to a dispatch table, and a plain
loop to a visitor.

## 6. Names are descriptive, not long

A name states the concept or the result, not how it is computed. Scope sets
the length: a two-line loop can use `i`, a module export needs a full name,
and nothing needs a sentence. If a name needs a sentence, the function is
probably doing two things. See also "Naming" in `AGENTS.md`.

The compiler enforces case: types, variants and traits are
`CapitalizedCamelCase`; module constants are `UPPER_SNAKE_CASE`; functions,
methods, type parameters, parameters, locals, captures, fields and import
aliases are `lower_snake_case`. The rules and their diagnostics are in the
"Naming" section of [`blorp/README.md`](../blorp/README.md).

## Where these rules do not apply

- Accessors and constructors of unions with a private variant: they exist to hold the boundary.
- Test helpers.
- A stage's public interface.
