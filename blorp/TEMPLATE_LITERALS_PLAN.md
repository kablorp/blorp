# Template literals for SQL and HTML

**Status:** revision 2, 2026-12-22; implementation not started. Revision 1
recorded a design conversation. Keith chose per-language prefixes, `html"..."` and
`sql"..."`, over a single `t"..."`, and asked that they work with multi-line
pipe Strings. Revision 2 fixes the findings of a soundness review and an
ergonomics review (see "Reviews"). Keith decided all six of its open questions
the same day (see "Decisions"). The literal forms still need the parser
specialist's input before implementation (see "Process").

## Problem

Pasting values into SQL or HTML text is how injection happens:

```blorp
query = "SELECT * FROM orders WHERE customer = '${customer}'"
page = "<p>${comment}</p>"
```

A customer named `x' OR '1'='1` reads every order. A comment holding
`<script>` runs in every reader's browser. `private_create` records can
certify that a library built a value, but not that a query's text was written
by the programmer rather than assembled from input. Blorp needs a literal whose
holes stay apart from its text, so the library that receives it decides what
each hole becomes.

## Proposal

A template literal is a template's name followed by a String: `sql"..."` on
one line, or the name ending its line with pipe-String marker lines below.
Its holes are written `${expression}`, as in a String. A library declares the
template, and a program imports it.

This plan covers two templates:

- `sql"..."` builds an `Sql`: a hole becomes a bound parameter, a list of
  parameters, a quoted identifier or a spliced fragment.
- `html"..."` builds an `Html`: a hole becomes text escaped for where it lands,
  or spliced markup.

A String is never trusted by either. In SQL it is always a parameter; in HTML
it is always escaped.

## User code

One program reads orders from a database and shows them as a page.

```blorp
import:
    html: Html, HtmlPart, html, render
    sql: Connection, DatabaseError, DecodeError, Row, Sql, SqlPart, int, optional, query, sql, text

record Order {
    id: Int,
    customer: String,
    total_cents: Int,
    note: Option[String]
}

-- Rows are decoded by hand. A NULL `note` is None; a NULL anywhere else is a
-- DecodeError that names its column.
pure func decode_order(row: Row) -> Result[Order, DecodeError]:
    id ?= row.int("id")
    customer ?= row.text("customer")
    total_cents ?= row.int("total_cents")
    note ?= row.optional("note", text)
    Ok({ id = id, customer = customer, total_cents = total_cents, note = note })

-- SQL keywords from a closed union: only these two texts can ever appear.
union Sort:
    Newest
    Largest

implements SqlPart for Sort:
    pure func to_sql(sort: Self) -> Sql:
        match sort:
            Newest: sql"id DESC"
            Largest: sql"total_cents DESC"

func orders_for(
    connection: Connection,
    customers: List[String],
    sort: Sort,
    limit: Int
) -> Result[List[Order], DatabaseError]:
    recent = sql
        |SELECT id, customer, total_cents, note
        |FROM orders
        |WHERE customer IN (${customers})
        |ORDER BY ${sort}
        |LIMIT ${limit}
    connection.query(recent, decode_order)
```

The query's code is those five lines, with one parameter per customer
(`$1, $2, ...`), `total_cents DESC` for the sort, and the limit as the last
parameter. The customers and the limit travel apart from the code. No value can
become SQL code.

```blorp
pure func order_row(order: Order) -> Html:
    note = match order.note:
        Some(remark): html"<em>${remark}</em>"
        None: html""
    html
        |<tr>
        |    <td><a href="/orders/${order.id}">${order.id}</a></td>
        |    <td>${order.total_cents}</td>
        |    <td>${note}</td>
        |</tr>

pure func orders_page(customer: String, orders: List[Order]) -> Html:
    html"<h1>Orders for ${customer}</h1><table>${orders.map(order_row)}</table>"

func orders_html(connection: Connection, customer: String) -> String:
    page = match orders_for(connection, [customer], Newest, 20):
        Ok(orders): orders_page(customer, orders)
        Err(_): html"<p>Orders could not be loaded.</p>"
    page.render()
```

A customer named `<script>` shows as `&lt;script&gt;`. `note` and the rows
are Html, so they splice as markup rather than being escaped twice. Pipe lines
are verbatim, so the attribute's quotes need no escapes; a one-line literal
needs `\"`, or single quotes, which HTML accepts.

## The language part

### The two literal forms

- **One line:** a name that is not a keyword, followed directly by `"`. The
  lexer emits a template token, so the parser never compares spellings.
  Keywords may already touch a String (`for c in"ab"` is valid), which is why
  they are excluded.

  `test` is an ordinary name, and `pure test"description":` is valid today.
  With templates it becomes an error that says to put a space between `test`
  and its description. The formatter already writes the space.
- **Several lines:** a name that ends its line, with marker lines indented
  deeper than that line:

  ```blorp
  recent = sql
      |SELECT ...
  ```

  This shape is an error today wherever it appears, so it changes the meaning
  of no valid program. Markers at the same indentation as the name keep
  today's meaning, a statement followed by a String. `raw` accepts markers at
  its own indentation today, which makes the same text mean two things. It
  should follow the deeper rule too, in a separate change.

A multi-line template can be an argument, with the comma or closing bracket on
the next line, as pipe Strings already can be. A trailing comma on a pipe line
is text, as it is for pipe Strings today.

A template is written by its imported name only, never through an import
alias.

A hole may hold any expression whose type implements this template's hole
trait, such as `${note}` or `${orders.map(order_row)}`. Every hole goes through
that trait, so an `Html` splices into `html"..."`, while an `Html` in
`sql"..."` is a compile error. A hole may not hold a template literal, as it
may not hold an interpolated String today; the help says to bind the inner
literal to a name first. This is a lexing rule, not a safety one. The lexer
finds a hole's end before parsing it, and a nested literal would be sound.
Lifting it, for templates and Strings alike, would be a separate lexer change.

A pipe line has no escapes, so a literal `${` in a template needs the
one-line form and `$\{`.

### The parsed form

Today an interpolated String parses to a list of expressions, and a quoted
String inside a hole is indistinguishable from the literal's own text. A
template parses to its own node:

```blorp
TemplateExpression(name, parts)
-- each part is Text(String), the literal's own text, or Hole(ValueExpression)
```

So `sql"... ${"O'Brien"}"` keeps `"O'Brien"` a hole, bound as a parameter.

### The declaration

The html module declares its template next to the type, trait and function it
names:

```blorp
private_create record Html {
    pieces: List[HtmlPiece]
}

trait HtmlPart:
    pure func to_html(part: Self) -> Html

pure func trusted_html(markup: String) -> Html:
    { pieces = [Markup(markup)] }

-- Declares html"...": the literal's own text goes through trusted_html, and
-- each ${...} through HtmlPart's one method.
template html:
    text = trusted_html
    holes = HtmlPart
```

A program imports the template by name and writes the literal:

```blorp
import:
    html: html

greeting = html"<p>Hello, ${name}!</p>"
```

- `text` names a public function, `pure (String) -> T`. It receives the
  literal's own text. It is the same function a caller uses to vouch for markup
  that did not come from a literal (see "Vouching for text"). A literal's text
  is the programmer's, so it needs no separate path.
- `holes` names a trait with exactly one method, `pure (Self) -> T`. Each hole
  calls it, as `"${x}"` calls `Stringable.to_string` today.
- `T` must be declared in the template's module and be buildable only there:
  a `private_create` record, or a union whose variants are all
  `private_create`. `T` must implement `Addable`.

Together these rules make the guarantee part of the language. A value of `T`
comes from a literal, from the vouching function, or from the hole trait's
implementations, which cannot build `T` outside its module. Probes confirmed
that a record literal, a record update and a user's trait implementation in
another module are all rejected with "Html can only be created in module
./markup".

A template name is a new kind of declaration in `namespace`. It is imported by
name like a function, but it can only be used before a String or marker lines,
so template names have their own namespace, as Rust's macros do: importing
`html` leaves `html` free as a local name. `template` is a contextual word,
recognised where a declaration begins as `test` and `private_create` are, so
the compiler's own uses of `template` as a name stay valid.

### Checking and desugaring

`html"<p>${name}</p>"` becomes:

```blorp
trusted_html("<p>") + name.to_html() + trusted_html("</p>")
```

The rewrite happens in `check`, at the point where interpolated Strings and
Dict literals are already rewritten. Each hole is checked against the trait as
`Stringable` holes are, including the existing resource rule.

### Errors

| Mistake | Message | Help |
|---|---|---|
| `query("SELECT ...", decode)` | query takes an Sql, found String | write the query as `sql"..."`, so values become parameters |
| `foo"..."`, no such template | foo is not a template | import a template, such as `html` from `html` |
| `print"x"` | print is a function, not a template | call it as `print("x")` |
| `sql "..."` with a space | a template name must touch its String | write `sql"..."` |
| `x = sql` alone, or `sql(...)` | sql is a template, not a value | write `sql"..."`, or put `sql` before `\|` lines |
| a hole of a type from the same module, without the trait | Order does not implement HtmlPart, so it cannot fill a hole in `html"..."` | interpolate a field, as in `${order.id}`, or implement HtmlPart for Order |
| a hole of a type from another module | Duration does not implement HtmlPart | interpolate its text, as in `${value.to_string()}` |
| a hole of an unbounded type parameter | t has no HtmlPart bound | add the bound, as in `[t: HtmlPart]` |
| a template literal inside a hole | a hole cannot hold a template literal | bind the literal to a name first, then put the name in the hole |
| markers at the name's indentation | the `\|` lines of `html` must be indented deeper than `html` | indent them one level |
| `test"x":` | test needs a space before its description | write `test "x":` |
| `page.html"..."`, through an import alias | a template is used by its imported name | import `html` from `html`, then write `html"..."` |
| a malformed declaration | names the broken rule: `text`'s type, `T`'s module, `T` not `Addable`, or the trait's method count | shows the expected signature |

A resource in a hole reuses today's interpolation message.

## The sql module

```blorp
---
A query: SQL code written by programmers, with every value kept apart as a
parameter. Only sql"..." literals and trusted_sql build one.
---
private_create record Sql {
    pieces: List[SqlPiece]
}

union SqlPiece:
    -- SQL code from a literal or trusted_sql.
    Code(String)
    -- A bound value; the driver writes `$1` or `?` for it.
    Parameter(SqlValue)
    -- A table or column name, quoted for the database.
    Name(Identifier)

union SqlValue:
    Null
    Integer(Int)
    Real(Float)
    Text(String)
    Boolean(Bool)
    Binary(Bytes)

template sql:
    text = trusted_sql
    holes = SqlPart

trait SqlPart:
    pure func to_sql(part: Self) -> Sql

-- Types that bind as one value. Only they may be optional or listed.
trait SqlBindable:
    pure func to_sql_value(value: Self) -> SqlValue

implements SqlPart for [t: SqlBindable]Option[t]:
    pure func to_sql(part: Self) -> Sql:
        match part:
            Some(value): { pieces = [Parameter(value.to_sql_value())] }
            None: { pieces = [Parameter(Null)] }
```

- **Scalars.** `Int`, `Int32`, `UInt8`, `Float`, `Float32`, `String`, `Bool`
  and `Bytes` implement both `SqlBindable` and `SqlPart`. An implementation
  names a concrete head type, so each scalar states both.
  - Dates, decimals and UUIDs travel as `Text`. The client leaves the
    parameter's type unspecified, and Postgres infers it from the query. This
    needs verifying when the client is built.
  - `Option` is bounded on `SqlBindable`, so `None` is NULL only for values. An
    optional fragment or identifier is a compile error rather than a NULL
    written where code belongs.
- **NULL in comparisons.** `= ${None}` writes `= NULL`, which is never true.
  The README must say to write `IS NULL`.
- **Lists.** A `List` of a bindable type splices as comma-separated
  parameters, for `IN (${ids})`. An empty list splices `SELECT NULL WHERE
  FALSE`, so `IN` matches nothing and `NOT IN` matches everything, as with an
  empty set. This needs checking against Postgres and SQLite.
- **Fragments.** `Sql` implements `SqlPart` by returning itself, so a fragment
  splices with its own parameters. `Addable` joins two queries' pieces.
- **Identifiers.** `identifier(name: String) -> Result[Identifier,
  IdentifierError]` always quotes the name, doubling any `"`. It rejects only an
  empty name or one holding NUL, each with a help line. `Identifier` is
  `private_create` and implements `SqlPart`. This covers dynamic table and
  column names, the one gap parameters leave.
- **Vouching.** `trusted_sql(code: String) -> Sql` is the template's `text`
  function, and the way to run a migration read from a file.
- **Placeholders.** `Sql` stores pieces, not `$1` text, so fragments join
  without renumbering, and each driver writes its own placeholders: `$1` for
  Postgres, `?` for SQLite.
- **Holes inside quotes.** A hole written inside a quoted SQL string or a
  comment, as in `'${customer}'`, is wrong. Postgres would fail the bind;
  SQLite would silently bind to the wrong placeholder. `query` scans the code
  pieces before sending, and returns a `DatabaseError` naming the hole.

### Reading rows

There is one reader per type, and one way to make any reader optional:

```blorp
id ?= row.int("id")
note ?= row.optional("note", text)
```

`int`, `float`, `text`, `boolean` and `bytes` each return `Result[_,
DecodeError]`. `optional(row, name, reader)` turns NULL into None. A NULL read
without `optional` is a `DecodeError` naming the column. A name that appears
twice in the result, as in `SELECT a.id, b.id`, is a `DecodeError` whose help
says to alias one of them.

## The html module

```blorp
---
Markup from html"..." literals or a caller who vouches for it, with each
value kept apart until render escapes it for where it lands.
---
private_create record Html {
    pieces: List[HtmlPiece]
}

union HtmlPiece:
    -- Markup from a literal or trusted_html.
    Markup(String)
    -- A hole's text, escaped by render for where it lands.
    Hole(String)

template html:
    text = trusted_html
    holes = HtmlPart

trait HtmlPart:
    pure func to_html(part: Self) -> Html

implements HtmlPart for String:
    pure func to_html(part: Self) -> Html:
        { pieces = [Hole(part)] }

pure func trusted_html(markup: String) -> Html:
    { pieces = [Markup(markup)] }

pure func render(page: Html) -> String
```

The numeric types and `Bool` become a `Hole` of their text, and so does a
`Url`, by its text. `Html` splices as itself, and a `List` or `Option` of a
part splices each element in order. `Html`'s `to_string` is `render`, so a page
prints as its markup.

### How render escapes

1. **Every hole escapes `&`, `<`, `>`, `"`, `'`, `=` and the backtick,**
   wherever it lands. That makes element text and quoted attribute values safe.
   In an unquoted attribute value, a hole also escapes tab, LF, FF, CR and
   space, which would otherwise end the value and start another attribute, as
   Go does there.
2. **render follows the markup to find each hole's context.** The spec for
   this is the context state machine of Go's `html/template`, and its tests
   are ported as `render`'s tests. Following the markup must happen in
   `render`, not at compile time, because a fragment's context depends on where
   it is spliced at run time.
3. **Every hole in a URL attribute value** (`href`, `src`, `action`,
   `formaction`, `poster` and the rest of Go's list) **before any literal text
   other than whitespace** is checked. That covers `href=" ${x}"`, whose
   leading space the browser strips, and `href="${a}${b}"`, where `a` could
   supply `java` and `b` the rest. A checked hole must have no `:` before its
   first `/`, which makes it a relative link, or start with `http:`, `https:`
   or `mailto:`. Anything else, including `javascript:`, renders as a fixed,
   visible marker. This is the condition under which Go applies its URL
   filter. Later holes are encoded as Go encodes them. `Url` values pass the
   same check, since `Url` accepts any scheme.
4. **A hole where no escaping is safe renders as the marker:**
   - inside `<script>` or `<style>`;
   - in an `on*` attribute, a `style` attribute or `srcdoc`;
   - inside a comment;
   - in a tag or attribute name;
   - after a literal `javascript:` in a URL attribute;
   - in a URL that loads code into the page: `src` on `<script>`, `href` on
     `<base>`, and `href` on an SVG `<script>`. Go allows these; Blorp does
     not, because any https URL there runs another site's code. The URL can be
     written in the literal itself, or vouched for with `trusted_html`.

The marker is visible text, a named constant, as Go writes `ZgotmplZ`, so a
blocked hole shows up in testing. It cannot be a compile error in general,
because context is only known once fragments are joined.

## Vouching for text

Sometimes a program holds markup or SQL that it trusts but did not write as a
literal: a Markdown renderer's output, or a migration read from a `.sql` file.
Django calls this a `SafeString`, Jinja `Markup` and Go `template.HTML`. Here
the library's own type is that marker, and each module has one function that
vouches:

```blorp
pure func trusted_html(markup: String) -> Html
pure func trusted_sql(code: String) -> Sql
```

Each is also its template's `text` function, so there is one path from a
String to markup or code. A search for the two names finds every place a
program vouches for text, and the names say who is vouching. Most cross-site
scripting in Django and Rails comes from `mark_safe` and `html_safe` applied to
input. Keith judged the two names enough: no block or permission gates them.

## Why not Stringable

`"${x}"` already works this way with one trait, `Stringable`. That trait alone
cannot serve SQL or HTML, because it turns everything into a String and loses
the distinction each library needs:

- HTML must tell a user's String, which it escapes, from an `Html` fragment,
  which it splices. Both would arrive as Strings.
- SQL must bind `limit` as an integer and splice an `Identifier` or a
  fragment as code. `Stringable` gives only text.

So each library's trait returns its own type, which keeps that distinction.
Generic helpers can take the same bounds, as in
`pure func items[t: HtmlPart](values: List[t]) -> Html`.

## What a mistake costs

- A hole of an unsupported type is a compile error.
- A String where SQL syntax was meant, as in `ORDER BY ${direction}`, binds as
  a value: the query sorts by a constant and returns rows in the wrong order.
  It is never injection. A union with `SqlPart`, like `Sort`, is the safe way
  to choose keywords.
- A hole inside SQL quotes is a `DatabaseError` from `query`.
- A hole where HTML cannot be escaped safely renders as the visible marker.

## Cost

The soundness review measured the desugaring with a hand-written stand-in for
the html module.
- Host: macOS 26.7.1 arm64, Apple clang 21.
- Compiler: `build/blorp` at `a5792ed0f`.
- Samples: one of each.
- Probe: `build/template-literals-review/cost/` in the worktree where this
  plan was written.

| Case | Allocations | Retired instructions (-O2) | Max RSS |
|---|---|---|---|
| 8-hole row, template | 21 per row | ≈16,200 per row | — |
| 8-hole row, String | 1 per row | ≈3,500 per row | — |
| 2-hole row spliced into a page, template | 6 per row | ≈5,900 per row | 86 MB at 200k rows |
| 2-hole row spliced into a page, String | 1 per row | ≈2,000 per row | 42.5 MB at 200k rows |

- **Allocations:** each text run and each hole allocates a one-element List.
  `add` takes the accumulated List back to a single owner and appends in place,
  so the chain is linear.
- **Copies:** a spliced fragment is copied again at every level of nesting.
- **Not included:** `render`, a second pass over every markup byte.

The desugaring's shape is sound. The pieces representation must change before
the modules land, so that a value of one piece allocates no List. Allocation
and instruction ceilings are set from a spike of that representation before
implementation, and the generated C is read, since a record holding more than
one counted field is boxed on the heap.

## Alternatives considered

- **One `t"..."` whose type comes from context.** This is Python 3.14's form.
  A template's contents are another language, and the reader should see which
  one at the literal. A prefix also lets editors highlight the embedded
  language, and needs no annotation. Having both forms would be two ways to do
  one job.
- **One shared record with a safe flag:** the text with numbered placeholders,
  plus each hole as a String and a flag. One flag cannot say what a value is
  safe for: a trusted `Html` fragment would be spliced into SQL as code. A
  String also loses what SQL needs: NULL, and a fragment's own parameters. The
  library's own type is the flag, named for its language.
- **A separate `hole` function in the declaration.** It only passed each hole
  to the trait's method, in every case. The trait is the hole rule.
- **A hidden `text` member that only literals may call.** That needs a rule
  hiding the member from calls, UFCS, function values and `mock`, and it would
  duplicate `trusted_html`. Naming the public vouching function gives one
  path, with nothing to hide.

## Later templates

Once the compiler supports templates, a new one is a library change, in the
standard library or a package: a `private_create` type, a hole trait, a
vouching function and a `template` declaration. Each still needs a design of
its own:

| Template | Builds | Needs |
|---|---|---|
| `url"https://api.example.com/users/${id}?q=${query}"` | `Url` | holes encoded by their position in path, query or fragment, and a result that can be invalid |
| `command"git log --oneline ${branch}"` | `process.Command` | each hole as one whole argument, with the literal split at spaces |
| `graphql"query { user(id: ${id}) { name } }"` | a GraphQL document | a declared variable type for each hole: `Int` cannot say `ID` or `Int!` |
| `regex"^${prefix}[0-9]+$"` | a pattern, once a regex module exists | escaped holes wrapped in a group, so `${x}*` repeats the whole value |
| `xml"..."`, `svg"..."` | XML | html's escaping, for a stricter grammar |

A hole's trait sees only its value, so a template that depends on where a hole
falls keeps pieces, and a library function resolves them later, as `render`
does. So `url"..."` builds pieces, and turning them into a `Url` returns a
`Result`, checked at run time. Checking a literal's text at compile time, such
as a malformed URL, is the one thing the design does not give a library. `url`
is the natural second design, and the proof that the declaration is general.
JSON and terminal text are left out: every JSON key would need `\"`, and
terminal escaping belongs to a styled text type in `terminal`.

## Decisions

Keith, 2026-12-22, on revision 2:

1. Template names have their own namespace.
2. `test"x":` becomes an error, whose help says to add the space.
3. `raw` takes the same shape as a template, in a separate change: it may end
   any line, as `text = raw` cannot today, and its markers must be deeper.
4. `trusted_html` and `trusted_sql` are the only gate on vouching.
5. Plain Strings stay as users write them. Inside the compiler, they become the
   built-in case of the same rewrite, keeping String's in-place concatenation
   and its rule that a String hole is used as it is.
6. The declaration is spelled `template html:` with `text =` and `holes =`.

## Precedents

- Scala's string interpolators (doobie's `sql"..."`) and JavaScript's tagged
  templates, which carry most of its safe SQL, GraphQL and HTML libraries.
- Python 3.14's template strings (PEP 750): `t"..."` keeps the text and values
  apart.
- Swift's `ExpressibleByStringInterpolation` (GRDB's SQL literals).
- Go's `html/template`, the spec for escaping by context.
- Julia's backtick commands, whose holes are always whole arguments.
- Java previewed string templates in JDK 21 and 22 and withdrew them to
  redesign. Keep the form small, and leave plain strings as they are.

## Process

- The literal forms and the `template` declaration are new syntax. Before
  implementation they need parser-specialist and ergonomics-expert input;
  afterwards, documenter review (`AGENTS.md`).
- The implementation adds:
  - the grammar in `grammar.ebnf`;
  - a pipe-String token that records its form: plain, `raw`, or a template with
    its name. The formatter recognises `raw` by a spelling prefix today, and
    would print `raw` for a template named `raw_sql`;
  - a semantic token kind for template names, hover and go-to-definition in the
    language server, and `blorp doc` support for `template` declarations.
- The sql module needs a database to drive: a Postgres client in pure Blorp
  over the existing TCP and TLS, since third-party code is ruled out.

## Reviews

**Round 1, 2026-12-22, on `a5792ed0f`:**
- **Soundness and parsing,** by a compiler expert on Opus: approve after
  fixes, with 1 blocker, 9 should-fixes and 5 nits. Its probes and cost
  programs are in `build/template-literals-review/`.
- **Ergonomics and data model,** by a code reviewer on Sonnet: rework the
  declaration and the HTML escaping, with 3 blockers, 8 should-fixes and 5
  nits.

Revision 2 takes every finding but one. The ergonomics review asked for a
blocked HTML hole to be a compile error; context is known only once fragments
are joined at run time, so it stays a visible marker.

The two reviews disagreed on whether the declaration needs a per-hole
function. The soundness review found that it passes through in every case. The
ergonomics review found that later templates need hole positions. Revision 2
drops the function, and moves position handling into each later template's own
design, under "Later templates".

The blockers, and where they are fixed:
- URL-attribute XSS and missing contexts: "How render escapes".
- An unenforced "only a literal can call `text`": "The declaration" and
  "Vouching for text".
- Unproven generality: "Later templates".

**Round 2, 2026-12-22, on revision 2:** the soundness reviewer found every
round-1 blocker fixed, and four soundness gaps in single sentences, fixed
before landing:
- whitespace in unquoted attribute values;
- a scheme check only on the first hole of a URL;
- URLs that load script;
- wording that let one template's result reach another template's holes.
