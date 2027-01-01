# `yaml` package

Pure YAML 1.2.2 Core Schema parsing (`parse`, `parse_documents`) and rendering
(`render`, `render_documents`) in [`src/yaml.brp`](src/yaml.brp).

`yaml` requires no permissions: callers read files with `files/read.read_text`
and pass the text to `parse` or `parse_documents`. See
[`examples/inspect.brp`](examples/inspect.brp) for a runnable CLI inspector.

## Installing

Declare `yaml` in `blorp.toml` using the URL and pinned `sha256:` hash from the
[`yaml` GitHub Releases](https://github.com/kablorp/blorp/releases?q=yaml-v)
(or the repository's [package catalog](https://github.com/kablorp/blorp/blob/main/packages/README.md)):

```toml
[dependencies]
yaml = { from = "https://github.com/kablorp/blorp/releases/download/yaml-v0.0.1/yaml-0.0.1.blorpkg", hash = "sha256:<digest-from-release>" }

[programs.app]
main = "src/main.brp"
dependencies = ["yaml"]
restrict_to = ["Console"]
```

Fetch the verified archive once and run offline:

```sh
blorp dep install
blorp run --program app
```

## A whole program

```blorp
import:
    yaml:
        Yaml(Mapping, Number, Sequence, Text),
        get_field,
        get_number,
        get_text,
        integer,
        number_int,
        parse,
        render


private pure func summarize(config_text: String) -> String:
    match parse(config_text):
        Err(err):
            "parse error at character ${err.offset}: ${err}"
        Ok(doc):
            host = doc
                .get_field("server")
                .and_then(pure func(server): server.get_field("host"))
                .and_then(get_text)
                .get_or("localhost")

            port = doc
                .get_field("server")
                .and_then(pure func(server): server.get_field("port"))
                .and_then(get_number)
                .and_then(number_int)
                .get_or(8080)

            "${host}:${port}"


func main() -> Int:
    config: Yaml = Mapping([
        (
            Text("server"),
            Mapping([(Text("host"), Text("127.0.0.1")), (Text("port"), Number(integer(9000)))])
        ),
        (Text("tags"), Sequence([Text("api"), Text("v2")]))
    ])

    rendered = render(config)

    allow Console:
        print(summarize(rendered))

    0
```

## Semantics to know

- **Strict YAML 1.2.2 Core Schema (not YAML 1.1):** Only `true`/`True`/`TRUE`
  and `false`/`False`/`FALSE` parse as `Boolean`. Strings like `yes`, `no`,
  `on`, `off`, `<<`, and ISO dates remain `Text`. Leading zeros (`0777`) are
  base-10 (`0o777` is octal, `0x10` is hex).
- **Single vs. multi-document streams:** `parse` reads one document and returns
  `Ok(Null)` for an empty, whitespace-only, comment-only, or bare-`...` input,
  failing with `MultipleDocuments` if a second document starts. `parse_documents`
  returns `Ok([])` for an empty stream and `Ok([Null])` for an explicit `---`.
  `render_documents([])` returns `""`, and non-empty lists prefix every document
  with `"---\n"` so `parse_documents(render_documents(docs)) == Ok(docs)` holds
  for every list of parsed documents, including `[]`, `[Null]`, and
  `[Null, Null]`.
- **Rendering & round-trip guarantee:** `render` emits readable 2-space block
  style (`[]`/`{}` for empty collections, explicit `?` / `:` for collection keys
  or rendered keys longer than 1024 code points, and `!!float ` when a float
  spelling matches an integer). Every value returned by `parse` round-trips
  losslessly (`parse(render(value)) == Ok(value)`), except `%TAG`-expanded
  non-`!!` global tags whose shorthand suffix decoded to non-URI bytes (which
  render as valid percent-encoded verbatim tags because `render` does not emit
  `%TAG` directives). Caller-constructed `Mapping`s containing duplicate
  canonical keys, nested `Tagged` values, or custom-tagged
  `Null`/`Boolean`/`Number` values still render as valid YAML 1.2.2, though
  parsing them back will not produce the identical caller tree.
- **`Some(Null)` vs. `None`:** On a `Mapping`, `get_field("key")` returns
  `Some(Null)` when `"key"` is present with a null value and `None` when
  `"key"` is absent (or the receiver is not a `Mapping`).
- **Exact `==` vs. canonical `get_entry` / `DuplicateKey`:** `Yaml`'s `==`
  compares exact `YamlNumber` spellings (`0x10 != 16`) and `Mapping` insertion
  order. `DuplicateKey` rejection and `get_entry` use YAML 1.2.2 Core Schema
  canonical equality (`0x10` matches `16`, `1e0` matches `1.0`, `{b: 2, a: 1}`
  matches `{a: 1, b: 2}`, while `!!int` never equals `!!float`).
- **Custom tags (`Tagged`):** Local tags keep their leading `!` (`!Ref` →
  `Tagged("!Ref", ...)`), `%TAG` shorthands expand to their full URI, and
  verbatim `!<uri>` tags keep their URI verbatim. Custom-tagged scalars always
  wrap `Text` without running Core Schema implicit typing.
- **Safety bounds:** Nesting deeper than `MAX_NESTING_DEPTH` (512) fails with
  `TooDeep`, cyclic aliases fail with `CyclicAlias`, and stream-wide alias
  expansion past `MAX_ALIAS_NODES` (1,000,000) fails with `TooManyAliasNodes`.
