# Template literals for SQL and HTML

**Status:** revision 2, 2026-12-22; landing 1 landed (see "Landing 1
results"), landing 2, the multi-line form, landed as `8b8b97631` (see
"Landing 2 results"), landing 3, `raw` under the deeper rule, landed as
`3098f619d` (see "Landing 3 results"), and landing 4, editor and `blorp doc`
support, as `517d8eb91` (see "Landing 4 results"). Landing 5's spike chose
the flat pieces representation and set landings 6 and 7's ceilings (see
"Landing 5 results"), and `own` then learned the ownership it found missing
(see "The `own` fix"). Revision 1 recorded a design
conversation. Keith
chose per-language prefixes, `html"..."` and `sql"..."`, over a single
`t"..."`, and asked that they work with multi-line pipe Strings. Revision 2
fixes the findings of a soundness review and an ergonomics review (see
"Reviews"). Keith decided all six of its open questions the same day (see
"Decisions").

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
    non_empty_list: NonEmptyList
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
    customers: NonEmptyList[String],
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
  today's meaning, a statement followed by a String. `raw` followed the same
  rule from landing 3: it opens a raw block, whose `${` is text, exactly where
  a name opens a multi-line template, and a template cannot be named `raw`.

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
| `sql "..."` with a space (landing 2) | a template name must touch its String | write `sql"..."` |
| `x = sql` alone, or `sql(...)` | sql is a template, not a value | write `sql"..."`, or put `sql` before `\|` lines |
| a hole of a type from the same module, without the trait | Order does not implement HtmlPart, so it cannot fill a hole in `html"..."` | interpolate one of its fields, or implement HtmlPart for Order |
| a hole of a type from another module | Duration does not implement HtmlPart, so it cannot fill a hole in `html"..."` | interpolate its text, as in `${value.to_string()}` |
| a hole of an unbounded type parameter | t has no HtmlPart bound | add the bound, as in `[t: HtmlPart]` |
| a template literal inside a hole | a hole cannot hold a template literal | bind the literal to a name first, then put the name in the hole |
| markers at the name's indentation | the `\|` lines of `html` must be indented deeper than `html` | indent them one level |
| `test"x":` | test needs a space before its description | write `test "x":` |
| `page.html"..."`, through an import alias, or `name.html"..."` | a template literal cannot follow a dot | write `html"..."` without the dot, with `html` imported by name |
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
- **Lists.** A `NonEmptyList` of a bindable type splices as comma-separated
  parameters, for `IN (${ids})`. The hole takes a `NonEmptyList`, not a `List`:
  an empty one has no SQL that types on every database, so it cannot be
  spliced, and the caller converts with `to_non_empty_list()` and decides
  what none means ("Landing 7 results" gives why).
- **Fragments.** `Sql` implements `SqlPart` by returning itself, so a fragment
  splices with its own parameters. `Addable` joins two queries' pieces.
- **Identifiers.** `identifier(name: String) -> Result[Identifier,
  IdentifierError]` checks the name, and `statement` quotes it for its
  database: `"` with any `"` doubled for Postgres and SQLite. It rejects only an
  empty name or one holding NUL, each with a help line. `Identifier` is
  `private_create`, holds the raw name and implements `SqlPart`. This covers dynamic table and
  column names, the one gap parameters leave.
- **Vouching.** `trusted_sql(code: String) -> Sql` is the template's `text`
  function, and the way to run a migration read from a file.
- **Dialect.** `Sql` stores pieces, not `$1` text, so fragments join without
  renumbering. `statement(query, dialect: Dialect)` writes a statement for one
  of the closed union `Postgres | Sqlite`, which fixes the placeholder (`$1`
  or `?`), the quoting of a name and the rules the scan follows. A driver for
  another database adds a variant, and every `match` on `Dialect` must then
  answer for it ("Other databases" in "Landing 7 results").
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
   this is the context state machine of Go's `html/template`. `render`'s
   tests are our own, written to cover the cases Go's tests cover; no Go code
   or tests are copied, since third-party code is ruled out. Following the
   markup must happen in
   `render`, not at compile time, because a fragment's context depends on where
   it is spliced at run time.
3. **Every hole in a URL attribute value** (`href`, `src`, `action`,
   `formaction`, `poster` and the rest of the HTML standard's URL attributes)
   **while the value's scheme is still forming** is checked: at the value's
   start, after leading spaces and controls, which the browser strips, or
   after only scheme characters. That covers `href="${a}${b}"`, where `a`
   could supply `java` and `b` the rest, and `href="java${x}"`. A checked
   hole, read with the value before it, must have no `:` before its first
   `/`, `?` or `#`, which makes it a relative link, or start with `http:`,
   `https:` or `mailto:`. A scheme that holes wrote any part of is checked
   again at the literal `:` that completes it, and a literal `&`, tab, LF or
   CR while the scheme forms makes the value code. Anything that fails,
   including `javascript:`, renders as a fixed, visible marker, and so does
   every later hole in the value. Holes after the scheme settles are encoded
   as Go encodes them, in a path case before any `?` or `#` and a query case
   after. `Url` values pass the same check, since `Url` accepts any scheme.
   Landing 6 refined this rule from "before any literal text other than
   whitespace" ("Landing 6 results").
4. **A hole where no escaping is safe renders as the marker:**
   - inside `<script>` or `<style>`, and the other raw text landing 6 lists;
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

## Landings

| Landing | Work | Production lines, estimated |
|---|---|---|
| 1 | one-line literals, the `template` declaration, its namespace, checking and the rewrite shared with Strings | 1,200 (was 1,000) |
| 2 | the multi-line form | 250 |
| 3 | the pipe-String token records `raw` | 100 |
| 4 | language server and `blorp doc` | 250 |
| 5 | spike of the pieces representation | — |
| 6 | the html module, LANDED 2026-12-25 | 910, set by landing 5 (710–910); raised to 1,160, approved by Keith; 1,156 landed ("Landing 6 results") |
| 7 | the sql module, without a driver, LANDED 2026-12-25 | 670, set by landing 5 (540–670); raised to 700 by the coordinator, then to 730, then by Keith to 820; 819 landed ("Landing 7 results") |

- **Line estimates** come from uncompiled sketches, so exceeding one stops the
  landing for a growth audit (`AGENTS.md`).
- **Self-compile ceilings,** fixed-input allocations and retired
  instructions: landing 1, +0.1% and +0.3%; landing 2, +0.05% and +0.15%;
  landings 3 and 4, +0% and +0.05%. Landings 6 and 7 add library code the
  compiler does not import, so they are measured by the spike's ceilings
  instead ("Landing 5 results", "Ceilings").
- **Landing 1 carries the parser-specialist role.** The soundness review
  already probed the lexing (p06) and the ergonomics review the surface, so
  the implementer records the token and node design in landing 1's results
  rather than in a separate round.

## Landing 1 results (2026-12-22)

**Token and node design,** recorded by the parser-specialist role:
- **Token.** The lexer reads a name that touches a quote, and the quote, as
  one `StringStart(TemplateStringForm(WrittenName))` token spanning both. The
  text and holes after it lex as an interpolated String's do. Only the lexer
  sees that no space came between, so touching is a fact of the token, not
  something the parser infers from spans. Keywords are classified first, so
  `for c in"ab"` keeps `in`. The name is interned with the other words, so
  the parser, namespace and diagnostics refer to it by `NameId`. A template
  literal in a hole is refused in the lexer, which finds a hole's end before
  the hole is parsed, as it refuses a nested interpolated String.
- **Parts.** `InterpolatedString` and the new `TemplateLiteral(WrittenName,
  parts)` both hold `List[InterpolationPart[ValueExpression]]`, each part a
  `TextPart(String, Span)` or a `HolePart`. An interpolated String's text used
  to be a `StringExpression` among its holes, so a quoted String in a hole
  looked like the literal's own text. The plan's `TemplateExpression` is
  named `TemplateLiteral`, after the other literal forms.
- **Declaration.** `ParsedTemplate { start, module, visibility, name, text,
  holes }`, with `text` and `holes` as written names. The parser recognises
  `template` by identity where a declaration begins and a name follows it, so
  `template` stays an ordinary name, and reads exactly a `text` line and then
  a `holes` line. `private template` is accepted, as `private` is before
  other declarations.
- **Namespace.** Templates are a third space beside values and types, keyed
  by `TemplateId`, as Rust keeps macros apart from values. An import selects a
  template by name when the module offers no value of that name. A module
  that declares a template and a value of one spelling is rejected.
- **Checking.** `accept_templates` checks every declaration once, before any
  body, and only it builds an `AcceptedTemplate { id, text: FunctionId, hole:
  TraitMethodId, result: TypeRef, add: AcceptedMethodCall }`. T is checked
  before the trait, since T comes from `text`, and `add` is accepted once,
  since T is closed. A literal's target is
  `InterpolationTarget`, `StringTarget` or `TemplateTarget(AcceptedTemplate)`,
  and one fold, `freeze_interpolated`, serves both. Text runs pass through
  `text`, or stay literals in a String; holes pass through the trait's method,
  except a String hole in a String; the parts are joined left to right by
  `StringConcat` or by the result's `add`. The declaration and hole checks
  reuse the canonical members' `has_shape`.
- **Errors.** `TemplateError` has three cases: `BrokenTemplateRule(TemplateId,
  TemplateRule)`, one rule per declaration error; `TemplateNameMisused(NameId,
  TemplateNameMisuse)`, a name used against its kind; and `HoleWithoutTrait`.
  A body's unknown value, call, method or mock target whose spelling names a
  template of its module, and nothing in its value space, becomes "is a
  template, not a value" at the body's boundary (`as_template_error`), so
  the resolvers never consult templates. `HoleWithoutTrait` renders as the
  errors table says: a type parameter needs the bound, a type the literal's
  module declares may implement the trait, and any other type is
  interpolated as text, since only its module or the trait's may implement
  the trait. A String hole's unbounded parameter keeps the ordinary bound
  error, which a test pins.

**Deviations from the plan,** for review:
- Escapes are decoded by the parser, as an interpolated String's are.
- `sql "..."` with a space has no error of its own yet: the parser reports
  today's "expected a newline after the return expression" after the name.
  Landing 2 owns it. It parses the same position for the multi-line form,
  and can word an error after any name followed by a String to name both
  readings, a template literal and a call, without knowing which the name
  is.
- The same-module hole help names no field, since a union has none.
- `page.html"..."` says "a template literal cannot follow a dot", since a
  value before the dot, as in `name.html"..."`, is the same mistake.
- `x = sql` has the help ``write `sql"..."` `` without the `|` clause, since
  the multi-line form is landing 2.
- `foo"..."` has the help "import a template by name, or declare one with
  `template foo:`", since no library module declares a template yet.
- `text` must be public, as "The declaration" says; the brief did not.
- Importing a name a module does not declare still says "declares no public
  function or type", without templates.
- The language server neither completes templates nor records their uses;
  that is landing 4.

**Tests.** Lexer (5), parser (11), namespace (4), check (23) and formatter
(3) component suites, and an e2e suite, `templates`, of 4 cases. Its program
calls `plain` and `to_shout` in written order, with a String hole, an Int
hole, a hole-only literal, the empty literal, a quoted String in a hole and a
template literal in a constant, evaluated at compile time. Its rejections are
the three guarantees: a record literal, a record update and an outside
`implements`. The check suite rejects the declarations that would break the
guarantee: a T that is not `private_create`, a union T with a public
variant, and a `private_create` T from another module. Reversing the holes
of template literals in `FinishInterpolation` fails the program case with `hello 36, you are <ada>`;
reversing every literal's holes first broke the test driver's own path
Strings, since Strings share the rewrite.

**Generated C** (`greeting.brp`): each literal is plain calls in written
order, `plain("hello ")`, `to_shout(name)`, `add`, `plain(", you are ")`,
`add`, `to_shout(36)`, `add`. `HEADER: Shout = shout"x ${1}"` is the static
constant `{"x 1"}`. String interpolation still emits `concat_take_left` and
`append_int_take_left`.

**Lines,** against `d89f800e3`: production +1,416 and −217, net **+1,199**
across 26 files, over the 1,000 estimate; tests +1,184 and −17 across 24
files; `grammar.ebnf` +34 −8; README +108 −3. All production files are as
`blorp format` writes them.

**Growth audit.** The estimate came from an uncompiled sketch, so the
coordinator decides whether to cut, accept or rescope. Net production lines
by concern:

| Concern | Files | Net |
|---|---|---|
| Lexing: the template token, the hole refusal | `lex`, `names`, `naming` | 96 |
| Parsing: shared parts, the declaration, `test"x"`, the dotted error | `syntax`, `parse` | 195 |
| Declaration ids and assembly | `ids`, `assemble` | 37 |
| Namespace: the third space, conflicts, imports | `namespace` | 103 |
| Declaration rules, name lookup and misuse refinement | `templates` | 269 |
| The shared rewrite and its plumbing | `expressions`, `model`, `bodies`, `check` and 3 others | 204 |
| Diagnostics: 11 errors' messages and help, three hole forms | `errors`, `render` | 234 |
| Formatter | `format`, `layout`, `flat` | 25 |
| Exhaustive matches in the language server and name uses | `completion`, `tokens`, `syntax_tokens`, `name_uses` | 26 |
| The canonical members' shape check and the assumed-bound test, shared | `traits` | 10 |

The sketch undercounted the diagnostics, about 200 lines of messages, help
and name lookups for eleven errors, and the misuse refinement, about 45. The
review's fixes came to net +2 (+203 −201): the per-literal Addable
selection, the hole helpers, the lexer's second match and the completion
`Option` went, and the three hole forms, the parameter bound, the accepted
`add` and the reordered T check came in. No further cut is free; each costs
something the brief or the plan asks for:
- Without `as_template_error`, `x = shout` says "unknown value shout"
  instead of "shout is a template, not a value": about −45.
- One message per declaration line instead of one per rule: about −60, but
  the brief asks for each rule to be its own error.
- Dropping `private template`, which neither the brief nor the plan asks
  for: about −10.

**Ceiling correction.** Keith raised landing 1's production-line ceiling
from 1,000 to 1,200 on 2026-12-22. The estimate undercounted the eleven
errors' messages and help, and the code review found cuts of only 30 to 40
lines that keep every planned behaviour, offset by its own fixes.

**Self-compile cost** (`Darwin arm64`, Apple clang 21.0.0, seed
`blorp-seed-e8fad17d6300`, `-O2`, `blorp/scripts/self-compile-cost d89f800e3
07a54b8b4 --rounds 5`, raw samples
`blorp/build/self-compile-cost/d89f800e3-07a54b8b4/run-gdj7yu97`;
`07a54b8b4` differs from the landing commit only in this section). Five
rounds, because the three-round run on `5944ea831` put the instructions at
+0.2574%, within 0.05% of the ceiling, with one candidate sample 1.9% above
the others.
- **Fixed input:** allocations `20,773,164 -> 20,752,007` (`-0.1018%`),
  peak heap `281,417,427 -> 281,199,201` (`-0.0775%`), instructions median of
  5 `23,041,535,857 -> 23,052,801,315` (`+0.0489%`; base `23109963005,
  23049009511, 23041535857, 22977914583, 23013474224`, candidate
  `23061269353, 23052801315, 23165819756, 22989376870, 23011722767`),
  emitted C identical (`5839e2473d41a76c`). Both are within the ceilings,
  +0.1% and +0.3%. Allocations fall because a String's text run is now a
  `TextPart` rather than a whole `ValueExpression`, and checking enters only
  the holes.
- **Own source:** allocations `20,773,164 -> 20,927,481` (`+0.7429%`), peak
  heap `281,417,426 -> 328,792,005` (`+16.8343%`), instructions median of 5
  `23,119,473,079 -> 23,423,384,005` (`+1.3145%`; base `23178691961,
  23119473079, 23098478827, 23182835511, 23119269810`, candidate
  `23488351695, 23412946666, 23443524748, 23388758012, 23423384005`).
- **The own-source peak is a step in the emitted C's String, not this
  change's data.** The emitter appends the whole C to one String, whose
  capacity doubles. Compiled by one test compiler under
  `BLORP_LEAK_CHECK=strict`, `94bbc78ce`'s source peaks at 282,897,570 bytes
  with 45,867,261 bytes of C, and this landing's at 328,778,159 with
  45,880,232. Adding one 4,000-byte String literal to a reachable function in
  `94bbc78ce`'s source, giving 45,880,389 bytes of C, moves its peak to
  328,803,138; twelve small functions, giving 45,867,502, leave it at
  282,940,428. The step, about 45.9 MB, is the C's size: the String outgrew
  its capacity and doubled it. Streaming the C, or sizing its buffer once,
  would remove the step; that belongs to the emitter, not this landing.
- **One allocation more per appended module.** `append_module` copies each
  of the builder's declaration lists with `concat`, which allocates even when
  both lists are empty, and `templates` is one more list. So
  `lookup_errors/append_modules`, which appends 64 empty modules, rose from
  1,091 to 1,155 allocations. The before-landing jobs do not run the language
  e2e suites, so the after-landing run of `bc49e7646` was the first to see
  it, and its fix updated the test's count. A `concat` that returned the
  other list when one is empty would save these copies for every list; that
  belongs to the runtime.

## Landing 2 results (2026-12-23)

**Token design.**
- **Form.** `StringForm` says how a String's text decodes and whether a
  template names it: `QuotedStringForm`, `PipeStringForm`,
  `QuotedTemplateForm(WrittenName)` and `PipeTemplateForm(WrittenName)`, as
  the brief proposed. The decoding switch and the `TemplateLiteral` builder
  each match two variants with one or-pattern, so the four variants read
  directly where a layout and a name product would need a second match.
  Before interning, the scan keeps one `TemplateOpening(ScannedTemplate)`:
  the name, and a `quoted` Bool set by the function that scans the literal,
  which `lexed_program` turns into the matching form. A multi-line opening
  spans only the name, so the formatter's `token_at(span.start)` finds it.
- **The rule.** Only the lexer sees where a line ends and how deep the next
  one is. A word that is not a keyword opens a multi-line literal when
  nothing but spaces follow it to its LF and the next line's code starts
  with `|`, indented deeper than both the physical line holding the word and
  the innermost open level. The second bound keeps a valid program's
  meaning: in `x = f(1,` then `2) + total` on a line shallower than its
  block, markers at the block's level are a String after the statement. The
  test runs in the word arm, so inside brackets it comes before the LF would
  be read as trivia. A continuation line whose indentation is no level
  opens no template, and a completion hole before the LF is a token on the
  word's line, so neither opens one.
- **The block.** `pipe_tokens` takes the opening, as `quoted_tokens` does,
  so a template always has its opening, text segments and `StringEnd`, and
  never collapses into one `PipeString` token. Its last LF is the line's
  Newline, as a pipe String's is, so no Indent or Dedent comes from the
  marker lines.
- **Parsing.** Pipe text is kept verbatim and quoted text decoded, by form.
  `template_at` reads both forms, so `page.shout` above marker lines is also
  "a template literal cannot follow a dot". A name followed by a quoted
  String is rejected where the name is parsed, since nothing continues an
  expression with a String.
- **Formatting.** `is_pipe_string` is true for both pipe forms, so a
  template's last line ends its item as a pipe String's does, but
  `starts_with_pipe` is false for any template literal, which starts with its
  name. The name is written where the line's code puts it, and its marker
  lines one level deeper than that line, through `emit_marker_lines`, which
  the pipe String's emitter now shares.

**Deviations, for review:**
- **One scanned opening, not two.** A first cut gave `ScannedToken` a
  variant per form. That fourth variant made GCC stop inlining the
  scanned token's drop into the list release, and cost +0.95% retired
  instructions over the whole self-compile (`instruction-profile`:
  `blorp_union_drop_at_N` +71M, `word_spellings` +27M, `lexed_program`
  +29M), +0.67% on macOS. Two variants with one payload are a payload and a
  named Bool (AGENTS.md), so the scan now keeps the form as `quoted`, and
  the profile is +0.11%.
- **Markers at the name's indentation** have no error of their own. That
  shape is valid when the name is a value, and the parsed String keeps no
  record that it was a pipe String. The misuse help covers it: `x = shout`
  followed by `|a` says "shout is a template, not a value", with the help
  "write `shout"..."`, or end a line with `shout` and indent `|` lines below
  it". A check test pins it.
- **The space error applies wherever a name is parsed,** as the brief words
  it, so `assert a "why"` now reports "`a` is followed by a String" rather
  than "expected a newline after the assert", and `f(a "x")` reports it
  rather than "expected ')' after the call arguments". Both of those are
  usually a missing comma, so the help names a third reading, `a, "why"` for
  two values, which the code review asked for in place of the assert's lost
  help. The assert line test now writes `assert ok() "why"`, and a test of
  its own checks `assert a == b "why"`. Scoping the error to binding and
  value lines would keep both old messages, at the cost of
  `print(shout "x")`, and would spread one rule over several call sites.
- **`test` ending its line above marker lines** keeps "a test is named by a
  string", with the help ``write test "adds two numbers":``. Otherwise it
  would read as a template named `test` and report "expected 'func' after
  'pure'".
- **The argument form's layout.** A template literal never hugs its
  bracket, as a pipe String never does, so `print(spoken(shout` above its
  marker lines formats to one call per line, with `shout` alone on its line.
- **`x = raw` above deeper markers** now reads as a template named `raw`
  and reports "raw is not a template", with the help "import a template by
  name, or declare one with `template raw:`". Landing 3 and decision 3 own
  `raw`.
- The pipe-String lexer test "pipe string may follow a header line" read
  `f` and a deeper marker line, which is now a template literal; it is
  `f:` now, a header line.

**Tests.**
- **Lexer** (11): the binding form with a hole; a hole-free block keeps its
  opening and `StringEnd`; markers at the same indentation stay a Newline
  and a `PipeString`; a keyword or a comment after the name opens nothing;
  the argument form; the literal ending a block before a Dedent, and ending
  a block lambda inside brackets; markers no deeper than the open level;
  markers no deeper than the continuation line holding the name; and a
  completion hole after the name.
- **Parser** (3, and one case in the dot test): LF-joined text with a
  backslash kept; the space error, after a binding's name and inside a call
  with a hole; `test` above marker lines; and `page.shout` above marker
  lines.
- **Check** (1, and the new help in 5 cases): markers at the name's
  indentation.
- **Formatter** (3): the binding form and the argument form format to
  themselves, and markers two levels deeper are written one level deeper.
- **E2e** (1): `templates/multiline.brp` prints a binding with String and
  Int holes and an argument whose `\n` stays two bytes. Its compile ceiling
  was first set at its measured cost, 60,521 allocations, with no headroom;
  after rebasing onto `7cf43e792` the same compile measured 60,631, so the
  ceiling is now that plus 15%, 69,726, the rule the greeting case and the
  other suites follow.
- **Probes.** Making the parser decode a pipe template's escapes fails only
  the verbatim case. Scanning the multi-line opening as quoted, as the brief
  suggests, fails that case, `test` above marker lines, five lexer
  traces and the three formatter cases, all of which read the form. Dropping
  the open-level bound, the continuation line's tracking or the completion
  hole's bound each fails only its own lexer case.

**Lines,** against `c9e10aeaa`: production +272 and −89, net **+183**
across 7 files, under the 250 estimate (`lex` +96, `parse` +57, the
formatter +23, `syntax` +4, `render` +3); tests +283 and −18 across 10
files; `grammar.ebnf` +20 −7; README +38 −15. All production files are as
`blorp format` writes them.

**Self-compile cost,** base `c9e10aeaa`, candidate `c84adee4f` (the
change before this record; its production and library sources match the
landing commit's but for the space error's help String and its comment,
which the fixed-input compile never reaches), on an Apple M4, macOS 26.7.1, under a load
average near 9 from other sessions:
`blorp/scripts/self-compile-cost c9e10aeaa c84adee4f --rounds 5`.

| fixed input | base | candidate | change |
|---|---:|---:|---:|
| allocations | 20,458,495 | 20,458,495 | +0.0000% |
| peak heap, bytes | 289,640,452 | 289,640,452 | +0.0000% |
| instructions, median of 5 | 23,045,191,652 | 22,982,097,689 | −0.27% |

The emitted C is identical (`c7f392da003cbf80`). The instruction samples
spread by 1.5% under that load: base 22,930,545,137, 23,170,460,655,
23,185,639,827, 23,045,191,652, 22,844,739,933; candidate 22,982,097,689,
23,003,632,300, 23,331,136,951, 22,905,461,264, 22,877,780,801. So the
exact count is cachegrind's, which has no sampling noise:
`blorp/scripts/instruction-profile c9e10aeaa <candidate>`, a Linux GCC -O2
build in Docker of the same source, gives 19,172,736,973 against
19,193,345,229, **+0.11%**, under the 0.15% ceiling. The increase is `template_marker_line` +11.3M (every name not
touching a quote asks it; each test runs only when the one before passed),
`lex_text` +7.7M, and `string_after_name` +5.7M (every name expression);
`lexed_program` is 5.1M lower. Own source: allocations +0.09% and
instructions +0.25%, for the larger source. Raw samples are under
`blorp/build/self-compile-cost/c9e10aeaa-c84adee4f/run-968exbtg/` in the
worktree, and both reports and the profile of the first cut under
`blorp/build/template-literals-l2/`.


## Landing 3 results (2026-12-23)

**Token design.** A raw block is a `PipeString(String, Bool)` token whose
flag says `raw` opened it; a hole-free pipe String's flag is False. It spans
`raw` to the block's end, as a multi-line template's opening starts at its
name, and its last LF is the line's Newline, so the marker lines make no
Indent or Dedent. The lexer opens it in the word arm, where
`template_marker_line` already decides a template's opening: when the word
is `raw` (compared byte by byte, no substring), `raw_block` scans the block
with `pipe_block` instead of `pipe_tokens` opening a template. Deleted:
`raw_block_marker_line` and the raw arm of `line_code`, which no longer reads
a word. The formatter reads the flag (`is_raw_block`), never the spelling;
every other consumer ignores it, and the parser builds the same
`StringExpression`, so checking is unchanged.

The first implementation gave a raw block its own token kind,
`RawString(String)`. That cost +1.06% instructions by exact cachegrind count
(18,899,359,477 to 19,099,245,410) with identical emitted C: with a ninth
payload variant, GCC stopped inlining `parse.current_token` and `lex.token`
and the union's drop grew 73M. That is the cost landing 2 met with a scanned
variant, and the same remedy, a flag in an existing variant, removes it.
`raw` is a `ContextualWords`
member, `raw_word`, minted by the program seed after `sendable_word`; the
template declaration rejects `template raw:` by that NameId ("raw names a raw
block, so it cannot name a template", with the help "give the template
another name, such as `raw_sql`"). `raw"x"` is the lexer's error "`raw` starts
a raw block only at the end of a line".

**Deviations, for review:**
- **The formatter keeps a raw block alone on its line.** The brief had
  `starts_with_pipe` answer False for a raw block, so that `x = raw` formats
  to itself. The pinned seed lexes `raw` only as the first code on its line,
  and the compiler's own sources (149 sites, constants and bindings) are
  built by the seed, so the formatter writing `QUERY: String = raw` would
  break the bootstrap and `format-check`. So a raw block is placed as a pipe
  String is (`x =` then `raw` on the next line), written from the token
  (`is_raw_block`) as `raw` and marker lines one level deeper; no source file
  changes. The one change after a seed lexes the new form is
  `starts_with_pipe`'s raw case. The reproduction's fixture
  (`templates/raw_block.brp`) writes `raw` after `=`, so it is in
  `FORMAT_EXCLUDED`; the formatter's own tests show the canonical form.
- The pipe-String test "raw word may carry trailing spaces" now indents its
  markers four spaces: two is no indentation level, so it opens nothing, as
  for templates.
- `runtime_text.test.brp` reads every `PipeString`, raw or not: one of
  `string.brp`'s seven runtime literals is a plain pipe String.

**Tests.**
- **Lexer** (8 new or changed): `x = raw` above deeper markers is one raw
  `PipeString` with `${` kept; `raw` beginning its line is unchanged; `raw`
  as an argument; `raw` ending a block; same-indentation markers after `raw`
  are a word, a Newline and a pipe String (replaces the case that relied on
  them); `raw"x"` is the error; `raw_sql` above deeper markers is still a
  template opening.
- **Parser** (1): `template raw:` with its message, help and span.
- **Formatter** (4): a binding's raw block is written alone on its line, an
  argument and a constant format to themselves, and markers two levels deeper
  are written one level deeper.
- **E2e** (1): `templates/raw_block.brp` prints the reproduction's
  `SELECT ${not_a_hole}` and an argument's raw text; compile ceiling
  66,051 allocations, its measured 57,435 plus 15%.
- **Probe.** Putting the old `line_code` raw arm back beside the new path
  fails only "raw markers at the word's indentation are a pipe String after
  it".

**Review,** by a code reviewer on Sonnet: approve after fixes, with 0
blockers, 2 should-fixes and 4 nits. Fixed: `NEXT.md` still named
`RawString`, and the commit message is rewritten for the landed design. Three
nits taken: a binding moved into the arm that uses it, a comment rewrapped,
and a comment naming the flag where the formatter reads it. Left for the
seed follow-up: the formatter writes a raw block after other code without the
fault a pipe String gets, which the new lexer accepts.

**Lines,** against `8b8b97631`: production +146 and −94, net **+52** across
8 files, under the 100 estimate; tests +129 and −8.

**Self-compile cost** of the landed design, base `8b8b97631`, candidate
`396644f1a`, on an Apple M4, macOS 26.7.1, under a load average near 20 from
other sessions. `blorp/scripts/self-compile-cost 8b8b97631 396644f1a
--rounds 3`, raw samples under the worktree's
`blorp/build/self-compile-cost/8b8b97631-396644f1a/run-i24q1hdg/`; exact
counts from `blorp/scripts/instruction-profile 8b8b97631 396644f1a`.

| fixed input | base | candidate | change |
|---|---:|---:|---:|
| allocations | 20,733,769 | 20,734,011 | +0.0012% |
| peak heap, bytes | 292,557,931 | 292,557,874 | −0.0000% |
| instructions, median of 3 | 23,072,953,360 | 23,073,163,773 | +0.0009% |
| instructions, exact (cachegrind, -O2) | 18,899,359,477 | 18,878,758,883 | −0.109% |

The emitted C is identical (`2c9310ea2fd36c83`). Own source: allocations
+0.0174%, instructions −0.13% (median of 3). In the exact count,
`raw_block_marker_line` and `line_code` no longer run (−27.4M); the largest
increase is `elaborate_value`, +8.6M. The landing commit differs from
`396644f1a` only by moving a binding into the arm that uses it, two comments
and the documents.

**Ceiling correction.** The allocation ceiling was +0%; the candidate makes
242 more, because a raw block is now recognised in the word arm. The word
`raw` is scanned before the test, so its spelling is sliced (`lex.code_token`)
and joins the interning batch (`dict.appended`), where the old `line_code` arm
read the bytes before any word was scanned. A probe with four raw constants
makes 12 more allocations than the base compiler, and one module or three
without raw blocks make none, so the cost follows raw blocks, of which the
compiler's source has 148, and not program size. Testing for `raw` before the
word scan would split the word arm for 242 allocations in 20.7 million, so the
coordinator corrected landing 3's allocation ceiling from +0% to +0.002%
under the standing delegation for routine corrections.

## Landing 4 results (2026-12-24)

**Design.**
- **Uses.** `PlannedInterpolation` carries a `WrittenUses` as `PlannedLeaf`
  does: `NoUses` for a String, `OneUse(TemplateReferent)` at the literal's
  name for a template, in either form, and the elaboration loop adds it with
  `with_uses`. An import list already yields the template, since
  `resolved_names` holds every entity the namespace resolved, so imports
  needed no change. The declaration's `text` and `holes` lines are uses of
  the function and the trait, made by `template_declaration_uses` from the
  accepted templates and run only when `collect_uses` is set.
- **Declarations.** `declared_referents` lists each template row, so definition,
  references and the `declaration` token modifier follow.
- **Token type `macro`.** A literal is a compile-time rewrite of its text and
  holes, as Rust's `html!` and `sql!` macros are, and themes colour the
  protocol's standard `macro` type apart from functions. It is last in
  `TOKEN_TYPES`, so the other indices stay. A literal's name shares the lexer's
  `StringStart` token with its quote, so `classified_tokens` takes each token
  in two steps that append directly: the name the analysis classifies (an
  identifier, or the name a literal's opening holds), then what the lexer
  alone tells (a one-line literal's quote, from the name's end, is a string;
  a multi-line literal's opening is only its name). Without an analysis the
  name has no colour, where it was a string.
- **Documentation.** `WrittenTemplate`, named `template`; a template's place is
  its whole declaration, to the end of its `holes` line, as a trait's is.
  Hover reads it through the same `written_declaration`.
- **Outline.** `OutlinedTemplate`, SymbolKind 12 (Function) with the detail
  `template`, as rust-analyzer lists a macro as a function.
- **Completion.** A template is a function item (CompletionItemKind 3) at a
  name site, inserting its name alone, and is left out after `alias.`, since a
  template literal cannot follow a dot. Completion tells no expression
  position from a type position, so a template is offered wherever a function
  is.

**Deviations.** None in behaviour. The brief also asked `blorp doc NAME.decl`
to show every declaration of a spelling, for a template and a function that
share one; the grammar forbids that in one module, so the change was dropped.

**Tests.** Tokens 1 (declaration, one-line, multi-line and import-list names;
every token of both literals' lines with and without an analysis) and the
legend; server 5 (definition, references, hover, an import used once, outline);
completion 1; doc 3 (page, JSON kind, `--check`); and the check suite's
imported-template case now sees the import's use and the literal's. Probe: dropping the
`declared_referents` loop fails only the token, definition, references and
hover cases that start on the declaration. The `cli` end-to-end suite's two
`initialize` replies gain `macro`; the first landing attempt failed
`test-e2e-platform` on them, since the focused gates had left that suite out.

**Review,** by a code reviewer on Sonnet: 0 blockers, 4 should-fixes, 4 nits;
approve after the should-fixes. Fixed: the token test now asserts every token
of both literals' lines, with and without an analysis; the import test asserts
one use each through references; the commit subject and these records. Taken
from the nits: the README rewrapped. Left: `template_declaration_uses` stays a
`translated_list` with a fold, since `?=` may not stand in a loop and a hand
loop needs a failure variable besides; the server's long or-pattern line is as
the formatter writes it.

**Lines,** against `3098f619d`: production +137 and −34, net **+103** across
9 files, under the 250 estimate; tests +366 and −6.

**Self-compile cost,** base `3098f619d`, candidate `4df4e1e73`, on an Apple
M4, macOS 26.7.1, under a load average near 16 from other sessions.
`blorp/scripts/self-compile-cost 3098f619d 4df4e1e73 --rounds 3`, raw samples
under the worktree's `blorp/build/self-compile-cost/3098f619d-4df4e1e73/run-9nkwb5gj/`;
exact counts from `blorp/scripts/instruction-profile 3098f619d 4df4e1e73`.

| fixed input | base | candidate | change |
|---|---:|---:|---:|
| allocations | 20,810,445 | 20,810,445 | +0.0000% |
| peak heap, bytes | 294,859,384 | 294,859,384 | +0.0000% |
| instructions, median of 3 | 22,535,409,509 | 22,564,543,380 | +0.1293% |
| instructions, exact (cachegrind, -O2) | 18,223,477,156 | 18,238,020,052 | +0.0798% |

The emitted C is identical (`dcdb6e652d65bf37`). Own source: allocations
+0.0979%, instructions +0.34% (median of 3), from the new code compiled. In
the exact count, `elaborate_value` takes +14,509,029 of the +14,542,896;
`with_uses`, the only work added there, +36,919. The rest is how the C compiler
lays out the worklist loop once its interpolation arm adds the literal's use,
as landing 3's unrelated change moved the same function by +8.6M. The
candidate's later edits touch only the language server's token loop, tests
and documents, none of which the fixed input runs.

**Ceiling correction.** The instruction ceiling was +0.05%; the candidate is
+0.0798% by exact count. Every way to record a literal's use adds a statement
to `elaborate_value`'s loop, the place its name is resolved; the one that does
not, a walk of the parsed bodies run only for the language server, would
resolve each name a second time in an estimated 80 to 150 more lines. The
coordinator corrected landing 4's instruction ceiling from +0.05% to +0.08%
under the standing delegation for routine corrections.

## Landing 5 results (2026-12-24)

**Provenance.** Host: Apple M4, macOS 26.7.1 (25G241), Apple clang 21.0.0
(clang-2100.3.34.2), arm64. Compiler: `blorp/build/blorp` built with
`make -C blorp` at `4a266048c` (origin/main) in the `template-literals`
worktree, seed `blorp-seed-e8fad17d6300`. Each program was compiled with
`blorp compile P.brp --library-root blorp/standard_library -o P.c`, then built
twice: `clang -std=c11 -O2` for retired instructions and max RSS
(`/usr/bin/time -l`), and `clang -std=c11 -O0 -DBLORP_MEMORY_DIAGNOSTICS=1`,
run with `BLORP_LEAK_CHECK=strict`, for exact allocations and peak heap.
Resizes were counted from `BLORP_ALLOCATION_SITES` reports; the leak check does
not count them as allocations (`blorp_memory_resize` never increments
`allocations`). Slopes come from N = 10,000 and N = 100,000; instructions are
the median of 3 runs at each N; max RSS, footprint and peak heap are at
N = 200,000. Every run balanced its allocations and releases. Probes are in
`build/template-pieces/probe/` in the `template-literals` worktree: `r0/`
(the plan's List form), `a/` (candidate A as measured), `a_natural/` (A with
the brief's `add`), `b/` (candidate B), `b_stack/` (B with a render that walks
an explicit stack), `string/` (baselines), `sql_a/` and `sql_b/`, `common/`
(the shared byte-level render pieces, escaping and checksum), `micro/` and
`own_repro/`. Each candidate directory holds the same workload sources
(`rows.brp`, `page.brp`, `orders_page.brp`, `micro.brp`), byte for byte; only
`html.brp` differs. Workloads use real `html"..."` and `sql` pipe literals.
Harness: `build/template-pieces/tools/measure.py` and `tools/resizes.py`;
raw results in `build/template-pieces/results/*.json`.

### Workloads

- **W1**: the 8-hole row
  `html"<tr><td>${a}</td>...<td>${h}</td></tr>"`, four String and four Int
  holes, N times, built only as the soundness review did; "W1 rendered" also
  renders each row.
- **W2**: a page of N rows `html"<tr><td>${name}</td><td>${total}</td></tr>"`,
  spliced as `${rows}` into `html"<h1>Orders for ${customer}</h1><table>${rows}</table>"`,
  built then rendered. The customer `Ada & <Bob>` exercises escaping.
- **W3**: the plan's `orders_for` query with N customers, `Sort` and the limit,
  written out to `$1, $2, ...` code plus the List of parameters.
- **W4** (added): the plan's `order_row` and `orders_page` from "User code":
  a link attribute, a total, and an optional `<em>` note fragment, so
  fragments nest two deep.

### Results

| Workload | Program | Allocs/row | Fixed | Resizes/row | Instructions/row | Max RSS MB | Peak heap MB |
|---|---|---|---|---|---|---|---|
| W1 | String | 1 | 4 | 2 | 3,573 | 1.5 | 331 B |
| W1 | R0 | 21 | 4 | 4 | 16,024 | 1.6 | 1,006 B |
| W1 | A, natural `add` | 20 | 4 | — | 16,294 | 1.6 | 1,006 B |
| W1 | **A** | **5** | 4 | 4 | **9,265** | 1.5 | 966 B |
| W1 | **B** | **5** | 4 | 4 | **9,834** | 1.5 | 1,222 B |
| W1 rendered | String, holes escaped | 1 | 5 | 2 | 3,818 | 1.5 | 404 B |
| W1 rendered | R0 | 22 | 5 | 6 | 22,446 | 1.6 | 1,200 B |
| W1 rendered | **A** | **6** | 5 | 6 | **15,593** | 1.6 | 1,200 B |
| W1 rendered | **B** | **6** | 5 | 6 | **16,444** | 1.5 | 1,456 B |
| W1 rendered | B, stack render | 8 | 5 | 7 | 21,053 | 1.6 | 1,592 B |
| W2 | String, holes escaped | 1 | 11 | 1 | 2,021 | 41.5 | 29.9 |
| W2 | R0 | 6 | 15 | 2 | 7,140 | 90.8 | 66.5 |
| W2 | A, natural `add` | 6 | 13 | — | 347,423, slope from N = 1,000 to 4,000 (quadratic) | — | — |
| W2 | **A** | **2** | 12 | 2 | **5,625** | 95.8 | 70.7 |
| W2 | **B** | **2** | 12 | 2 | **5,638** | 81.4 | 70.9 |
| W2 | B, stack render | 2 | 14 | 2 | 6,432 | 83.0 | 70.9 |
| W2 built only | R0 / A / B | 6 / 2 / 2 | 11 / 8 / 8 | — | 5,856 / 4,332 / 4,162 | 85.1 / 88.5 / 74.0 | 66.5 / 70.7 / 68.8 |
| W4 | String, holes escaped | 1.5 | 11 | 2 | 3,856 | 85.8 | 61.7 |
| W4 | R0 | 13 | 15 | 3.5 | 15,306 | 201.3 | 139.0 |
| W4 | **A** | **4.5** | 12 | 3.5 | **12,005** | 206.3 | **143.2** |
| W4 | **B** | **4.5** | 12 | 3.5 | **11,863** | 186.7 | **172.4** |
| W4 | B, stack render | 4.5 | 14 | 3.5 | 13,490 | 186.7 | 172.4 |
| W4 built only | R0 / A / B | 13 / 4.5 / 4.5 | 11 / 8 / 8 | — | 12,103 / 8,569 / 8,340 | 181.7 / 185.0 / 165.5 | 139.0 / 143.2 / 145.2 |
| W3 | **sql A** | **0** | **10** | 0 | **724** per customer | 30.8 | **27.3** |
| W3 | **sql B** | **0** | **10** | 0 | **855** per customer | 24.4 | **23.3** |

- **Noise.** Half the spread of the three samples is at most ±58
  instructions per row for A and B, ±117 for `b_stack` in W4. Differences
  under about 150 per row are noise.
- **Per rendered byte.** W2 renders 36.0 bytes per row and W4 104.5. Render
  alone, taken as the full run minus the built-only run, costs per row and
  per byte: R0 1,284 and 35.7; A 1,294 and 35.9; B 1,475 and 41.0 (W2); R0
  3,202 and 30.6; A 3,437 and 32.9; B 3,523 and 33.7 (W4). Whole-program
  instructions per rendered byte: String 56.1, A 156.3, B 156.6 (W2); String
  36.9, A 114.9, B 113.5 (W4).
- **Output identity.** Every W2 program prints `33946 1628864004` at N = 1,000
  and `7288946 3877304792` at N = 200,000; every W4 program `98224 419777942`
  and `21166724 1976763522`; both W3 programs `6000 2825104668 1001` and
  `1689004 185122052 200001` (`build/template-pieces/results/checksums.txt`).
- **R0 reproduces the soundness review:** W1 21 allocations and 16,024
  instructions per row (review: 21, ≈16,200); W2 built only 6 and 5,856
  (review: 6, ≈5,900), RSS 85 MB (86 MB).
- **Where A's allocations go** (allocation sites, W2 at N = 1,000): per row,
  one `Int.to_string` and the row's List of two, grown in place twice. The
  fixed 12 are the 3 argument allocations, `rows`, two page-level Lists (the
  header's pair and the spliced rows' List), the output String, the printed
  length's String, and four `byte_slice` segments from escaping the
  customer's `&`, `<` and `>`.

**Micro check.** A loop building `trusted_html("x")`, `word.to_html()` and
`html"x"` each iteration makes 3 allocations in total at N = 1,000 and at
N = 100,000, with A and with B: exactly the empty loop's 3, and the same
170-byte peak heap. R0 makes 3 per iteration (3,003 and 300,003).

### Generated C

**`Html` is a by-value struct in both candidates.** A (`a/micro.c`):

```c
struct blorp_u_3{enum blorp_tag_3 tag;union{struct{struct blorp_string* blorp_uf_0;} blorp_up_0;struct{struct blorp_string* blorp_uf_0;} blorp_up_1;}payload;}; /* HtmlPiece */
struct blorp_u_4{enum blorp_tag_4 tag;union{struct{struct blorp_u_3 blorp_uf_0;} blorp_up_0;struct{struct blorp_l_0_u3* blorp_uf_0;} blorp_up_1;}payload;}; /* HtmlPieces */
struct blorp_r_0{struct blorp_u_4 blorp_rf_0_0;}; /* Html */
```

B (`b/micro.c`) differs only in the List's element type,
`struct blorp_l_0_r0*`, a List of `Html` structs. B's recursion through a List
is accepted and not boxed. A depth-1,000,000 B tree builds and drops cleanly.

**Building a one-piece value calls no allocator** (A and B emit the same):

```c
/* html.trusted_html */ blorp_r_0 blorp_f_15(struct blorp_string* blorp_vl_0){
blorp_string_retain(blorp_vl_0);
const struct blorp_u_3 blorp_vl_1=((struct blorp_u_3){.tag=blorp_v_3_0,.payload.blorp_up_0={.blorp_uf_0=blorp_vl_0}});
const struct blorp_u_4 blorp_vl_2=((struct blorp_u_4){.tag=blorp_v_4_0,.payload.blorp_up_0={.blorp_uf_0=blorp_vl_1}});
const blorp_r_0 blorp_vl_3=((struct blorp_r_0){.blorp_rf_0_0=blorp_vl_2});
return blorp_vl_3;
}
```

**`sql` stays inline** (`sql_a/orders.c`): `Sql` is
`struct blorp_r_2{struct blorp_u_5 blorp_rf_2_0;}`; `SqlPieces` (`u_5`) holds a
`SqlPiece` (`u_4`) inline or a List pointer; `SqlPiece` holds a String, a
`SqlValue` (`u_3`) or an `Identifier` (`struct blorp_r_1{struct blorp_string*
blorp_rf_1_0;}`) inline; `SqlValue` holds an `int64_t`, a `double`, a String,
the `Bool` enum or the `Bytes` List pointer inline. Only `Statement`, the
writer's output with two counted fields, is a heap record: A builds it once,
and B's recursive writer refills its cell in place at each piece.

**Does `add` append in place?**

- **B, as the brief writes it: yes.** `left` is stored whole in the
  `OnePiece` arm, so it is owned. The `Joined` arm drops it before
  appending, so the List is unique:

  ```c
  blorp_selection_3_arm_0:{blorp_record_drop_0(blorp_vl_0);
  blorp_union_drop_4(blorp_vl_2);
  struct blorp_l_0_r0* const blorp_vl_6=blorp_list_append_take_left_0_r0(blorp_vl_5,blorp_vl_1);
  ```

- **A, as the brief writes it (`match left.pieces` in `add`): no, it copies.**
  `left` is inferred borrowed. The `Pieces` arm acquires the List, so the
  List has two owners when `append_take_left` sees it, and every `+` copies
  the whole List. The row costs 20 allocations instead of 5, and splicing N
  rows is quadratic: the slope from N = 1,000 to 4,000 is 347,423
  instructions per row, against an average of 87,214 per row at N = 1,000.

  ```c
  /* html.add */ blorp_r_0 blorp_f_20(blorp_r_0 blorp_vl_0,blorp_r_0 blorp_vl_1){  /* no drop of blorp_vl_0 anywhere */
  blorp_selection_3_node_0:{struct blorp_l_0_u3* const blorp_vl_4=blorp_vl_2.payload.blorp_up_1.blorp_uf_0;
  blorp_list_dup_0_u3(blorp_vl_4);
  ...
  blorp_selection_22_arm_0:{struct blorp_l_0_u3* const blorp_vl_26=blorp_list_append_take_left_0_u3(blorp_vl_20,blorp_vl_25);
  ```

- **A, as measured: yes.** `add` passes the field to a helper that matches
  the union parameter itself:
  `{ pieces = followed_by(left.pieces, right.pieces) }`. `add` then owns
  `left` (`blorp_record_drop_0(blorp_vl_0)` before the call), and
  `followed_by` drops its `left` at the start of each arm before
  `blorp_list_append_take_left_0_u2` or `blorp_list_concat_take_left_0_u2`.

**Smallest program showing the A gap** (`own_repro/`): `push(box: Box, value)`
where `record Box { items: Items }` and `union Items: One(Int), Many(List[Int])`,
with `match box.items: ... Many(items): { items = Many(items.append(value)) }`,
makes one allocation per push (13 at n = 10, 1,003 at n = 1,000). The same
match on a union parameter (`push_union.brp`) makes 4 in total at any n, and
so does the record version if any arm stores `box` whole (`push_stored.brp`).
`blorp/README.md` ("Own") says a parameter is owned "when its value can reach
an in-place update". Here it reaches one through a match on its field, and is
not owned. That looks like a gap in `own`'s parameter inference. It wastes
work but never changes a result.

**Render stand-in, read order.** `{ output = rendered.output + markup, state =
step_markup(rendered.state, markup) }` copies the output String at every
piece: 16 extra allocations per W1 row, and a render quadratic in pieces. The
fix is to read `rendered.state` first, so that the output is the last read.
This is `own`'s documented rule ("an acquisition consumed while its carrier is
still live ... reaches nothing"), but a field's position in a record literal
deciding between append and copy is a sharp edge. Every stand-in render,
including R0's, uses the fixed order.

### Findings beyond the hypotheses

- **B's natural recursive render overflows the C stack.** A page built by
  prepending, `page = html"<p>${i}</p>" + page`, nests one level per step. At
  N = 100,000, B's `render_into` dies with SIGSEGV (exit 139, 8 MB main stack;
  a fiber's stack is smaller). Building and dropping that tree is fine. An
  explicit-stack render (`b_stack/`) fixes it, at +14% instructions on W2
  and on W4 against B's recursive render, and 2 more allocations per render. B's recursive SQL writer has
  the same exposure.
- **A's prepend is quadratic.** The same loop at N = 100,000 retires 446 G
  instructions in A, against 11.4 G for the String version and 0.41 G for B
  with the stack render. A's `[first].concat(rest)` copies `rest`'s elements
  with a retain each, then releases them. String's prepend is also quadratic,
  but it copies bytes with `memcpy`.
- **Escaping allocates per escaped run.** There is no way to append a byte
  range of one String to another without `byte_slice`, so each escaped byte
  in a hole costs one allocation (the 4 in W2's fixed part). User text full of
  `'` or `&` pays this per hole.

### Recommendation: candidate A

Both candidates meet the goal. A one-piece value allocates nothing, `Html` and
`Sql` stay structs, and the per-row allocations are identical: W1 5 (the four
`Int.to_string` Strings and one List), W2 2, W4 4.5, W3 0. The hypotheses hold
for both, with A needing the helper form of `add`. What decides between them:

- **Instructions:** A is equal to or better than B wherever B's walk is safe.
  Against B's recursive render: W1 −6%, W2 0%, W4 +1% (noise), W3 −15%.
  Against B's stack-safe render, which B needs: W1 rendered −26%, W2 −13%,
  W4 −11%.
- **Memory:** B's one-element splice does not pay for B's per-node costs:
  24-byte elements instead of 16, a List header and growth slack for every
  nested fragment, and the whole tree held during render. Peak heap is equal
  in W2 (70.7 against 70.9 MB), B is 20% higher in W4 (172.4 against 143.2),
  and B is 15% lower only in W3 (23.3 against 27.3), where one large List is
  spliced once.
- **Simplicity and safety:** A's walks (render, the SQL writer, any test that
  inspects pieces) are flat loops. Every B walk needs an explicit stack to
  meet "no runtime panics".
- **Against A:** prepending in a loop is quadratic, with 39 times String's
  constant at N = 100,000. The html README should say to build left to right,
  or splice a List, as it should for Strings. A later runtime change that
  moves a uniquely owned right operand's elements in `concat` would bring it
  down to String's cost and help every List.

### Ceilings

The spike proposed these and the coordinator set them unchanged. Counts are A's, from the stand-ins as measured. Allocation counts are exact
and repeat from run to run, since these programs run no tasks. A fixture like
`channels.test.brp` pins its own program's total; the per-row slopes are the
design's invariants.

**Landing 6, html:**

| Ceiling | Value | Measured | Headroom |
|---|---|---|---|
| One-piece values | 0 allocations: total equals the empty loop's | 0 | none |
| W1 row, built | 5 per row; 5,004 at N = 1,000 | 5 | none |
| W1 row, rendered | 6 per row; 6,005 at N = 1,000 | 6 | none |
| W2 page | 2 per row + 12; 2,012 at N = 1,000 | 2,012 | none |
| W4 orders page | 9 per 2 rows + 12; 4,512 at N = 1,000 | 4,512 | none |
| W1 instructions, built | ≤ 10,200 per row | 9,265 | +10% |
| Build instructions in W2 / W4 | ≤ 4,770 / ≤ 9,430 per row | 4,332 / 8,569 | +10% |
| Render instructions | ≤ 65 per rendered byte | 35.9 (W2), 32.9 (W4) | ×1.8 |
| W2 / W4 total instructions | ≤ 7,110 / ≤ 16,220 per row | 5,625 / 12,005 | the two above |
| W2 / W4 peak heap at N = 200,000 | ≤ 74.2 / ≤ 150.4 MB | 70.7 / 143.2 | +5% |

**Landing 7, sql:**

| Ceiling | Value | Measured | Headroom |
|---|---|---|---|
| W3 allocations | 0 per customer; 10 at any N | 10 | none |
| W3 instructions | ≤ 800 per customer | 724 | +10% |
| W3 peak heap at N = 200,000 | ≤ 28.6 MB | 27.3 | +5% |
| Quote and comment scanner in `query` | ≤ 30 per code byte, an estimate: not measured | — | — |

- **Why this headroom.** The build path (`trusted_html`, `to_html`, `add`)
  is the stand-in's code, so +10% covers small differences. Render gets
  ×1.8, because the context machine must track tag and attribute names to
  find URL, `on*`, `style` and `srcdoc` attributes, `<script>`, `<style>`
  and comments, where the stand-in's machine has 4 states. Allocations get
  no headroom: the context machine must not allocate per piece, so a
  higher count is a design change. Peak heap gets +5% for render state that
  does not grow with N. The peak heap follows the List's power-of-two
  growth, so it must be measured at exactly N = 200,000.

**Production lines,** from the stand-ins as compiled:

- html stand-in, A: 261 lines (180 not blank or comment):
  `a/html.brp` 123 and the production part of `common/escape.brp` 138, which
  leaves out the baseline-only `escaped` and `checksum`.
- sql stand-in, A: `sql_a/sql.brp` 176 lines (109).
- For comparison, B: html 246 with the recursive render, 265 with the stack
  render; sql 168, recursive.

Beyond the stand-in, estimates only:

| Module | Addition | Estimate |
|---|---|---|
| html | context machine (Go's states: text, tag and attribute names, quoted and unquoted values, comments, raw text in `script`, `style`, `title` and `textarea`), replacing `step_markup` | 250–350 |
| html | URL attribute check (rule 3: attribute list, literal text before the hole, scheme check, marker) | 80–120 |
| html | rule 4's marker contexts beyond the machine | 40–80 |
| html | `HtmlPart` for `Int32`, `UInt8`, `Float`, `Float32`, `Bool` and `Url`; `Stringable` for `Html` | 40 |
| html | docstrings for the public surface | 40–60 |
| html | **landing 6 total, estimated** | **710–910** |
| sql | `SqlBindable` and `SqlPart` for `Int32`, `UInt8`, `Float`, `Float32`, `Bool` and `Bytes` | 60–70 |
| sql | quote and comment scanner | 80–120 |
| sql | readers: `Row`, `int`, `float`, `text`, `boolean`, `bytes`, `optional`, `DecodeError`, duplicate names | 150–200 |
| sql | identifier error help, the SQLite `?` writer | 30–40 |
| sql | docstrings | 40–60 |
| sql | **landing 7 total, estimated** | **540–670** |

### Not done

- **`own` gap.** The spike changes no compiler code; "The `own` fix" below
  closes the gap, so A's `add` can match `left.pieces` directly without the
  `followed_by` helper (about 6 lines in each module).
- **A's `followed_by` borrows `right`.** Each appended piece is acquired,
  retained by `append`, then released: two atomic operations per `+` that B
  does not pay. It is not investigated.
- **Escaping.** An allocation-free way to append a byte range would be a new
  primitive, which needs a seed rotation. It is not attempted.
- **The SQL quote scanner** is not measured; its ceiling above is an
  estimate.

## The `own` fix (2026-12-24)

Keith chose to fix `own` before landing 6 rather than land the html module
with the `followed_by` helper. `own`'s reach walk already let an acquisition
from a carrier hold the carrier's obligation when the carrier drops before the
acquisition is consumed. It now also hands the carrier's backing to the
acquired value, within the operation list that defines that value, so a
function that matches its record parameter's field and updates the match in an
arm owns the parameter. The spike's `own_repro/push.brp` makes 4 allocations
at any n, down from 13 at n = 10 and 1,003 at n = 1,000.

A wrong label changes where a program copies, never what it computes: the
runtime checks that a List is unique before updating it in place
(`blorp/README.md`, "Own"). So the risk in this pass is wasted copies or
reference counts, not a freed value.

Two corrections came from measuring and review:

- **An owner carries every parameter it takes.** The walk held one parameter
  per owner, and a record that stored two carried neither. With the new
  carriers alone, 18 compiler functions lost an owned parameter: the
  `read_compile_options` closures and their `result.and_then` callers.
  Carriers are now sets of parameters, so a new fact only adds labels.
- **A carrier's drop merges.** It replaced, rather than added to, the
  parameters its acquisition already carried (review). A join of one
  parameter and another parameter's field now owns both.

`owned_parameters.test.brp` gains six tests: a matched, a bound and a nested
field that an arm updates; a parameter read after its field is updated, which
stays borrowed; the join above; and a record that stores two parameters.
`two_parameters_stored_in_one_record_stay_borrowed` becomes
`..._both_reach_its_consumer`. Each owning test failed before its fix. With
`defines_before` replaced by `True`, the read-after test fails, so it covers
the guard.

**Lines.** Production +120 −54, net 66; tests +200 −6. The ceiling was 60,
estimated from a sketch. The coordinator raised it to 66 as a routine
correction: the 6 lines over it are the review's merge, written in the file's
`row_at` form, which reports a missing row as an internal error.

**Cost.** Allocations are deterministic. Measured on an Apple M4 with macOS
26.7.1, with `blorp/scripts/self-compile-cost 3b5c8ad97 27953bda4 --stage2`
and 11 alternating rounds:

| Workload | Base | Candidate | Change |
|---|---|---|---|
| fixed input allocations | 21,127,372 | 21,125,361 | −0.0095% |
| own source allocations | 21,127,372 | 21,134,352 | +0.0330% |
| stage 2 allocations | 20,034,039 | 20,034,036 | −3 |
| fixed input peak heap, bytes | 300,252,501 | 300,256,253 | +0.0012% |
| own source peak heap, bytes | 300,252,500 | 300,401,513 | +0.0496% |

The fixed-input C differs in 48 functions; stage 2's is identical.

Retired instructions are exact under cachegrind. Measured on Linux arm64 at
-O2, with `blorp/scripts/instruction-profile 3b5c8ad97 27953bda4`, they go
from 18,376,466,471 to 18,395,951,082, +0.106%:

| Function | Change, instructions |
|---|---|
| `own.reached_parameters` | +13.9 million |
| atomic reference counts | +4.1 million |
| `own.defines_before` | +2.1 million |
| the carrier sets' helpers | +1.2 million |

Small savings across the rest of `own` offset part of it. The ceiling was
+0.1%. The coordinator raised it to +0.11% as a routine correction: the
excess is 0.006 points, and removing `defines_before`'s scan, a follow-up
below, would bring the change back under the ceiling.

On macOS, whole-program instruction medians stayed inside the machine's
noise. Single rounds varied by 1% at a load average near 25, and the signs
disagree across runs:

| Workload | 3 rounds, `acddf0c23` | 3 rounds, final | 11 rounds, final |
|---|---|---|---|
| fixed input | −0.48% | +0.36% | +0.31% |
| own source | −0.16% | +0.20% | −0.23% |
| stage 2 | −0.79% | −0.38% | +0.21% |

Stage 2's ceiling of no increase is therefore neither shown met nor broken;
`instruction-profile` measures only stage 1. Raw samples are in
`build/own-field-match/` (`cost3`, `cost4`, `cost5`, `profile`), which is
not kept.

**Review.** One soundness review: 0 blockers, 2 majors, 3 minors, 2 nits.
The merge above fixed the first major. The second said the read-after test
never reached the guard; the `defines_before` experiment above disproves it,
and the reviewer's replacement shape owns its parameter on main too, because
each arm reuses the parameter's cell.

**Follow-ups, not done:**

- The pending table holds one acquisition per owner, so a join that inherits
  two from different arms keeps the last. It loses labels only.
- An acquisition consumed into a container that stays live does not keep its
  value counted as shared, so a parameter can be owned while its update still
  copies. The same shape with a plain parameter already does this on main.
- The new labels on `list.any`'s path through `model.implementation_table`'s
  lambda add about 10 reference-count operations per element and buy no
  in-place update, since `patterns_overlap` builds its work list fresh. The
  self-compile still improves.
- `defines_before` scans the operation list each time an acquisition
  resolves: 2.1 million instructions, more than the change's excess over
  its first instruction ceiling.
- `instruction-profile` cannot count a stage-2 compiler, so an ownership
  change's stage-2 instructions are only as exact as the machine is quiet.

## Landing 6 results (2026-12-25)

The html module landed as `blorp/standard_library/html.brp`, 1,156 lines,
of which 774 are code rather than blank lines, comments or docstrings. With
it come the suite `html.test.brp` (72 tests), the suite's line in
`blorp/test/driver/driver.brp`, the "HTML" section of
`blorp/standard_library/README.md`, and a link to that section from
`docs/README.md`.

**Provenance.**
- Host: Apple M4, macOS 26.7.1, Apple clang 21.0.0 (clang-2100.3.34.2),
  arm64, with load averages of 13 to 19 from other sessions.
- Compiler: `blorp/build/blorp`, built with `make -C blorp compiler` at
  `e0177a400` (origin/main) in the `template-literals` worktree.
- Workloads: the spike's `a/` programs, copied to `build/html-module/probe/`.
- Measurement: `build/template-pieces/tools/measure.py`, run as the spike ran
  it:
  - N = 10,000 and 100,000, the median of 3, with `--rss 200000`;
  - micro at N = 1,000 and 100,000, with `--rss 1000000`;
  - `-- render` for W1 rendered and `-- build` for the built-only pages.
- Allocations at N = 1,000: the `-O0 -DBLORP_MEMORY_DIAGNOSTICS=1` builds,
  run with `BLORP_LEAK_CHECK=strict`.
- Raw results: `build/html-module/results/review/`, which is not kept.

### Design

- **Representation.** The module uses candidate A, as the brief gives it.
  `HtmlPieces` is public, with private variants, because the checker refuses
  a private type as a public record's field (rough edge 2 below).
- **The context machine** follows the HTML standard's tokenizer (section
  13.2.5), cut to what the rules need:
  - text;
  - tag open, end tag open, tag name and end tag name;
  - before, in and after an attribute name;
  - before an attribute value, and a quoted or unquoted value;
  - the standard's nine comment states, from markup declaration open to
    comment end bang;
  - raw text in `script`, `style`, `iframe`, `noembed`, `noframes`,
    `noscript`, `xmp`, `title` and `textarea`, which ends at the element's
    close tag matched in any case, and in `plaintext`, which nothing ends.

  `Context` is a fixed union of fixed records, so stepping allocates nothing.
- **Names are compared in place,** by offsets into the output, where `render`
  has already appended the markup. A name split across pieces is read the
  same way as one inside a single piece, so `render` never builds a name as a
  String, although the brief allowed that.
- **A hole's text moves the machine.** In tag, name and comment states and in
  raw text, `render` steps over what it appended, escaped or blocked, since
  that is what the browser reads. In text and attribute values, every escape
  table rewrites the bytes that would end them, so the state stays.
- **Field order.** `render_piece` reads `rendered.context` first. The output
  is then the last read of `rendered`, and is appended in place.
- **Start tag names are dispatched by length.** `element_named` matches the
  name's length, then compares only the names of that length, so a tag like
  `td` compares none ("Ceilings" below).

**URL schemes, by the conservative rule.** Rule 3, as the plan first wrote
it, checked only holes before any literal text other than whitespace. That
left two gaps, found in the growth audit:
- `href="java${x}"` with `x = "script:alert(1)"`: a hole finishes a scheme
  that the literal text began.
- `javascript&#58;`: literal text writes the scheme with a character
  reference.

The coordinator's second decision closes both by tracking the value byte by
byte. Literal text and hole text go through the same rules:

- Leading spaces and C0 controls are skipped.
- While the scheme forms, scheme characters continue it. A literal `:`
  completes it.
  - A literal `javascript:` makes the value code.
  - Any other literal scheme is the author's choice.
- While the scheme forms, a literal `&`, tab, LF or CR makes the value code.
- Any other byte makes the URL relative.
- A hole while the scheme forms is checked as the value so far plus its text,
  by rule 3's test:
  - It passes with no `:` before its first `/`, `?` or `#`, or with a safe
    scheme.
  - A passing hole is path-encoded, and its escaped bytes continue the state.
    So a hole's `&`, written `&amp;`, makes the URL relative.
  - A failing hole renders `BLOCKED_HOLE`, and so does every later hole in
    the value.
- A scheme that a hole wrote any part of is checked again, by the same test,
  at the literal `:` that completes it. If it fails, the value is code (the
  review's blocker, under "Review").

The value so far is read from the output by offset, with no allocation; by
construction it holds only scheme bytes.

The decision said to skip tab, LF and CR, unless skipping cost more lines
than blocking. Skipping needs a comparison that steps over them in two
places: the `javascript` test at a literal `:`, and rule 3's prefix test
across the value and the hole. That was estimated at about 20 lines, which
would have passed 1,080. Blocking is one condition in `ends_scheme`, so they
block.

**Rejected alternative: the exact rule** (option 1 of the second stop), at
1,245 lines with 61 tests passing.
- The first hole in a URL value read the value back from the output. It
  decoded character references: decimal and hex, with or without `;`, and
  `&colon;`, `&Tab;` and `&NewLine;`. It skipped tab, LF and CR, then went on
  into the hole's text.
- Literal text that left a reference open had it finished by the hole's
  bytes.
- Literal URL bytes did no work byte by byte, and `AttributeValue` gained the
  value's start offset.
- The lines split as about 112 for decoding references and 161 for reading
  the scheme across literal text and holes.
- The conservative rule blocks values that the exact rule passes, such as a
  literal whose first `/` is written `&#47;`.

### Growth audit

The landing stopped at 1,003 lines, against the estimate of 910, for a
growth audit. The audit measured the formatted file by section:

| Section | Lines | Code |
|---|---|---|
| Module docstring, imports | 35 | 22 |
| Public types, template, trait, `trusted_html`, `BLOCKED_HOLE` | 58 | 17 |
| `HtmlPart` impls, `add`, `Stringable` | 84 | 52 |
| Byte constants | 28 | 25 |
| Entities, escape tables, URL attribute list, schemes | 69 | 45 |
| `Context` types: 12 states plus element, attribute, URL and comment kinds | 127 | 65 |
| `render`, `render_piece`, `after_hole` | 58 | 33 |
| `append_hole`, `append_value` | 47 | 42 |
| `is_safe_url` (rule 3) | 28 | 19 |
| `append_escaped`, `segment` | 39 | 28 |
| `step` (tokenizer transitions) | 100 | 94 |
| Byte helpers, `after_name`, `after_tag`, `closed_by` | 51 | 31 |
| `element_named`, `tag_name` | 24 | 19 |
| `named`, `loads_code` | 49 | 37 |
| `spells`, `spells_from` | 24 | 14 |
| `url_after`, `scheme_after` (literal `javascript:` tracking) | 43 | 32 |
| Raw-text close tags | 31 | 22 |
| Comment states | 63 | 61 |
| Table builders, `percent_encoded` | 45 | 26 |

Against the plan's estimates, roughly:

| Part | Estimate | Measured |
|---|---|---|
| Stand-in base | 261 | about 240 |
| Extra `HtmlPart` impls | 40 | 37 |
| Context machine | 250–350 | about 470 |
| URL check | 80–120 | about 165 |
| Rule 4 contexts | 40–80 | about 86 |

The machine is larger than estimated for four reasons:
- It follows the standard's tokenizer rather than Go's states. A comment
  that ends at the first `-->` would end later than the browser's comment
  does in `<!--><script>x--><p>${y}`. There the hole is inside `script`, but
  it would be escaped as text.
- Names are compared in place across pieces.
- The byte constants are named, at 28 lines.
- A hole's text moves the machine.

After the audit:

| Change | Lines |
|---|---|
| Scheme tracking: `render_hole`, `value_hole`, `scheme_hole`, `scheme_from`, `opens_with`, `ends_scheme`, `is_scheme_byte` and four byte constants. They replace `after_hole`, `append_hole` and `scheme_after`, and `url_after` takes the output and the byte's offset | +101 |
| The comment states as a table. Each state names its state after `-`, whether `>` closes the comment, and its state after any other byte (`comment_after`, `comment_end_after`). Behaviour is unchanged | −25 |
| **Before the review** | **1,079** |

The review's fixes took it to 1,156 ("Review" below).

**Line ceiling.** The landing reached 1,003 lines against the estimate of
910 and stopped for a growth audit (table above). The coordinator raised the
ceiling to 1,060 as a routine correction. The overrun is the tokenizer states
that safety needs: the standard's comment states, raw-text close tags, and
names compared in place across pieces. It also covers the scheme tracking
that closes `href="java${x}"` and `javascript&#58;`. An exact rule that
decodes character references reached 1,245 lines and was rejected for the
conservative one, which blocks where it cannot read a scheme. That rule
came to 1,079 lines, and the coordinator raised the ceiling again, from 1,060
to 1,080, as a routine correction. No cut keeps the rules exact. The review's
fixes (a hole-written scheme completed by a literal `:`, six raw-text
elements, partial close tags in `title` and `textarea`) and an element-name
dispatch by length, which keeps render under its per-byte ceiling, raised it
again, from 1,080 to 1,160. Together these take the ceiling from the plan's
910 to 1,160, which is more than a routine correction, so Keith decided it:
he approved 1,160 with the landing on 2026-12-25. Final: 1,156 lines.

### Ceilings

| Ceiling | Value | Measured |
|---|---|---|
| One-piece values | total equals the empty loop's | 3 at N = 1,000 and 100,000; the empty loop makes 3 |
| W1 built, allocations | 5,004 at N = 1,000 | 5,004 |
| W1 rendered, allocations | 6,005 | 6,005 |
| W2, allocations | 2,012 | 2,012 |
| W4, allocations | 4,512 | 4,512 |
| Leak check, strict | balanced | every run balanced |
| W1 built, instructions | ≤ 10,200 per row | 9,247 |
| Build, W2 / W4 | ≤ 4,770 / ≤ 9,430 per row | 4,416 / 8,824 |
| Render | ≤ 65 per rendered byte | 52.9 (W2), 52.2 (W4) |
| Total, W2 / W4 | ≤ 7,110 / ≤ 16,220 per row | 6,321 / 14,276 |
| Peak heap at N = 200,000, W2 / W4 | ≤ 74.2 / ≤ 150.4 MB | 70.66 / 143.23 |
| Output identity | the spike's checksums | identical |
| `add` appends in place | yes | yes |
| Production lines | ≤ 1,160, raised from 910; approved by Keith | 1,156 |

- **Per rendered byte.** W2 renders 36.0 bytes per row and W4 104.5. Render
  is the full run minus the built-only run, so noise in either one moves
  it. On this host it varied by about ±2 per byte between runs.
- **Paired runs.** `paired.py` builds W2 and W4 against two modules, then
  alternates their runs at N = 10,000 and 100,000, the median of 5
  (`build/html-module/paired/`, not kept). Before the review, the module
  cost 62 fewer instructions per row in W2 and 108 fewer in W4 than the
  audited one. The final module costs 127 fewer in W2 and 246 fewer in W4
  than the module the review read.
- **Element names by length.** With the review's six raw-text elements,
  `element_named` was a chain of eleven name comparisons, and every start
  tag in W2 and W4 (`tr`, `td`, `em`, `h1`) failed all of them. Paired
  against the module the review read, that cost 201 more instructions per
  row in W2 and 446 more in W4, and render reached 64.5 per byte in W2. A
  guard that skipped names shorter than `xmp` cost 102 and 387 fewer, but
  helped only one- and two-byte names. A loop over a List of the elements
  cost 596 and 1,010 more. Matching the length first helps every tag, so the
  module does that. It states each name's length a second time, and each
  element's test catches a name under the wrong length: filing `xmp` under 7
  fails its test.
- **Where `advanced` lives matters.** An earlier draft merged `url_after`
  into `advanced`. Clang then stopped inlining `advanced` into `step`'s loop,
  and render cost 138 more instructions per row in W2 and 567 more in W4
  than the audited module, though W2 has no attribute at all. Splitting them
  again recovered the cost. `advanced`'s comment says why it stays small.
- **Output identity.** W2 prints `33946 1628864004` at N = 1,000 and
  `7288946 3877304792` at N = 200,000. W4 prints `98224 419777942` and
  `21166724 1976763522`. These are the spike's values.

**`add`'s generated C** (`build/html-module/probe/page.c`,
`/* html.add */ blorp_f_21`) appends in place:

```c
blorp_selection_22_arm_0:{struct blorp_l_0_u2* const blorp_vl_26=blorp_list_append_take_left_0_u2(blorp_vl_20,blorp_vl_25);
...
blorp_selection_22_arm_1:{struct blorp_l_0_u2* const blorp_vl_30=blorp_list_concat_take_left_0_u2(blorp_vl_20,blorp_vl_29);
```

`left` is dropped before the append (`blorp_union_dup_3` of its pieces, then
`blorp_record_drop_0`), and the List's own `blorp_list_dup_0_u2` is matched by
`blorp_union_drop_3`. So the count is 1 when the append runs, and W2's 2
allocations per row show no copy. Each `+` still pays those two
retain/release pairs, so the brief's "no `blorp_list_dup`" is not literally
true. The coordinator accepted them.

**Probe changes.**
- Each probe imports `html: Html, HtmlPart, html, render`.
- `piece_count` is private, so its uses were replaced: rows' else-branch
  prints `0`, and the build modes print `built`.
- The micro loop body became `literal = trusted_html("x"); hole =
  word.to_html(); if (literal == html"x").and(hole != literal): total =
  total + 1`.

### Tests

`html.test.brp` has 72 tests, each checking the exact rendered String. They
cover:
- the brief's expected outputs, and each bullet of rules 1 to 4;
- `title` and `textarea`, including a hole after part of their close tag;
- the raw text of `iframe`, `noembed`, `noframes`, `noscript` and `xmp`, and
  `plaintext`, one test each;
- comments in each state;
- tags, and holes split across pieces;
- how a hole's text moves the tokenizer;
- numbers, Bools, `Url`, and List and Option splicing;
- the scheme rule:
  - a hole that ends a scheme its literal text began;
  - holes that form a scheme together;
  - a blocked hole blocking the later holes in its value;
  - a literal `&`, tab or line break while the scheme forms;
  - literal `\u{1}javascript:`;
  - a hole's `&`, which makes the URL relative;
  - `tel:` and `data:` from literal text;
  - a literal `&` after the scheme settles;
  - a scheme written by holes and completed by a literal `:`, which blocks
    `data` and passes `https`;
- the query case's encoding of `"`, `'`, `<`, `>`, the backtick and `!*()`.

The test for `&#47;a/`, `&amp;`, `&lt;`, `&colon`, `&#0;` and `&#;` says
that it pins the conservative rule: the browser reads each of these as
relative, but `render` blocks the holes after them.

To check the oracles, each of nine behaviours was broken one at a time, and
each break failed between 1 and 3 tests (`build/html-module/mutations/`,
not kept).
The nine:
- a literal `&` makes the URL relative;
- literal tabs and line breaks make it relative;
- only spaces are skipped before the scheme;
- rule 3 ignores the value so far;
- a passing hole always settles the scheme;
- only `/` ends rule 3's relative test;
- a raw-text hole does not move the tokenizer;
- a literal `javascript:` is the author's;
- a failed hole leaves later holes checked.

The audit checked six other breaks the same way, on the module as it was
then.

### Review

The code review of the first landing commit found 1 blocker, 1 major, 4
minors and 5 nits. The landing commit fixes each of them:

| Severity | Finding | Fix | Lines |
|---|---|---|---|
| Blocker | A scheme written by holes and completed by a literal `:` was the author's: `src="${scheme}:${body}"` with `scheme = "data"` rendered `data:text/html,%3Cscript%3E…` in `iframe`, `object` and `a`, and so did `"da"` and `"ta"` in two holes | `UrlPart` tells `LiteralScheme` from `HoleScheme`. At a literal `:`, a scheme a hole wrote any part of stays a URL only if rule 3's check passes it, so only `http`, `https` and `mailto` do, and any other makes the value code | +17 |
| Major | `noscript`, `xmp`, `iframe`, `noembed`, `noframes` and `plaintext` were not raw text, so `<noscript><p title="</noscript><script>${x}</script>">` escaped `x` as text inside a script | Each is a `RawTextElement` whose holes are blocked. The first five end at their own close tag, and no close tag ends `plaintext` | +26 |
| Minor | `<title><${close}>` with `close = "/title"` closed the `title`, so a later literal `<script>` ran | In `title` and `textarea`, a hole after part of the close tag is blocked | +6 |
| Minor | The query table relied on `percent_encoded` to decide which bytes are unreserved | It marks every byte for encoding, then clears exactly the bytes of `UNRESERVED`. `url`'s `percent_encode_bytes` still spells each `%XX`, so a test checks that `"'<>`, the backtick and `!*()` come out encoded | +5 |
| Minor | `segment` relied on `get_or("")` to hide the None of a `byte_slice` that cuts a character | `append_escaped` appends a segment only when it is not empty | +4 |
| Minor | Comments, tests and the README numbered the rules unlike the plan, the README claimed more of the tokenizer than `render` follows, and its `&` sentence left out "literal" | The plan's numbering throughout, and the README lists what `render` does not follow | 0 |
| Nits | `comment_after`'s unlabelled Bool column; `named` read `on` before checking the length, with unnamed `2`s; `scheme_from`'s dead arm; `render_hole`'s two identical arms; an over-long NEXT.md line | Labelled columns; `CLOSE_TAG_OPEN` and `EVENT_HANDLER_PREFIX`; the arm removed and an empty hole handled first; a comment that says why the arms are split; the line rewrapped | +4 |
| — | The six elements made `element_named` too slow for render's ceiling ("Ceilings") | It dispatches by the name's length | +15 |
| | **Final** | | **1,156** |

The reviewer's probes, re-run on the final module, block every case above.
Two of its other cases are recorded below, unverified: SVG animation and
meta refresh.

### Follow-ups

- **3b, foreign content.** `render` does not track `<svg>` or `<math>`. In
  `<svg><title><script>${x}`, the browser parses the `script` as HTML, while
  `render` reads `title` as escapable raw text, so it escapes `x` as text
  inside a script. The README says to put no holes in such markup. Closing
  this means tracking foreign content and its integration points. The
  review found one more case, unverified: in
  `<svg><a><animate attributeName="href" values="${x}">`, `values` is a text
  attribute to `render`, but the animation may set the link's `href` from
  it, so a `javascript:` URL there may run.
- **3c, script-data-escaped states.** `<!--<script>` inside a `script` keeps
  the browser's script open past a `</script>` that `render` takes as the
  end. The README says the same. Closing it means modelling the standard's
  script-data-escaped states.
- **Tab, LF and CR block** while a scheme forms, where the browser skips
  them. This is the conservative half of the decision above.
- **A hole can supply scheme letters before a literal `:`, and the code
  that follows is then the author's literal text.** `href="${s}:x"` with
  `s = "javascript"` renders `javascript:x`. The `:` makes the value code,
  so later holes are blocked, but `s` has already passed rule 3 as a
  relative reference. The review closed the rest: at the literal `:`, a
  scheme that holes wrote must pass rule 3's check, so for `javascript`,
  `data` or any other unsafe scheme every later hole, as `y` in
  `href="${s}:${y}"`, is blocked. Go's URL filter has the same gap. One fix
  is to block a passing hole that leaves the value a prefix of `javascript`.
- **Meta refresh, unverified.** `<meta http-equiv="refresh"
  content="0;url=${x}">` takes `content` as a text attribute, so
  `x = "javascript:alert(1)"` passes. Whether a browser follows a
  `javascript:` refresh is unverified.
- **Query parameters.** After the scheme settles, `?` and `#` are read as
  bytes, so a later hole gets the path case where the browser reads a query.
  That happens in two places:
  - a `?` written as a character reference;
  - a `?` or `#` inside a passing hole's own text.

  The hole's `&` and `=` are escaped as `&amp;` and `&#61;`, which the
  browser decodes, so they can add query parameters. This is not script,
  and the audited module did the same.
- **Compiler work: a comparison with a literal name costs about 8
  instructions when it fails.** `element_named`'s chain of eleven
  comparisons read each literal's length, compared it, and released the
  literal, whose release tests its uncounted flag. Clang also left `spells`
  out of line at 2 of the 11 call sites. That made the chain cost 201 more
  instructions per row in W2 and 446 more in W4 ("Ceilings"), so the module
  dispatches by length instead. A static literal needs no release, so
  eliding it would make such chains cheaper.

**Rough edges, recorded with no change:**
- **2.** A private type cannot be a public record's field: "Pieces is
  private but appears in public declaration". `HtmlPieces` is public with
  private variants, with the same layout.
- **4.** `==` on `Html` compares pieces, not rendered text, so
  `trusted_html("a") + trusted_html("b") != trusted_html("ab")`.
- **5.** The brief's `HtmlPieces` comment said "two or more", but
  `Pieces([])` and one-element Lists occur. The docstring says "any number".
- The brief's narrow-loop command, `TARGET_COMPONENT_SOURCES=… make -C blorp
  test-target-components`, runs every suite: the Makefile's
  `TARGET_COMPONENT_SOURCES :=` overrides the environment. Pass it as a make
  argument instead.
- A subagent's foreground commands over about 180 seconds are moved to the
  background.

## Landing 7 results (2026-12-25)

The sql module landed as `blorp/standard_library/sql.brp`, 819 lines, of which
464 are code rather than blank lines, comments or docstrings. With it
come the suite `sql.test.brp` (44 tests), the suite's line in
`blorp/test/driver/driver.brp`, the "SQL" section of
`blorp/standard_library/README.md`, and a link from `docs/README.md`. It has no
driver. The client will define `DatabaseError`, which wraps `StatementError`,
and will own `query` and `Connection`.

**Provenance.** Host: Apple M4, macOS 26.7.1, Apple clang 21.0.0, arm64, under
load from other sessions (load average 23 during the final runs). Compiler:
`blorp/build/blorp` built from this landing's tree on `e0fd9cfdc`; the module
is library code, which each probe compiles from the tree.
Workload: the spike's W3, copied to `build/sql-module/probe/` with its import
changed, `Postgres` passed to `statement`, whose `Result` it matches, and its
List of customers converted with `to_non_empty_list()`, the path a program
holding a List takes (it costs a copy: 2 allocations and about 15
instructions per customer).
Measurement: `build/template-pieces/tools/measure.py`, N = 10,000 and 100,000,
`--rss 200000`. The W3 instruction figures are the median of 9 on the final
code, after the second review's fixes; the per-context scanner figures are the
median of 3 from before those fixes, which did not change the scanner's loop.
Raw results: `build/sql-module/results/` (not kept).

### Design

- **Representation.** Candidate A, as the stand-in has it. `SqlPieces`'s
  variants are private, as `HtmlPieces`'s are. `add` matches `left.pieces`
  directly.
- **The scanner.** `statement` is the only place that reads code. A hole is
  legal only where the lexer is in plain code, so no scan carries across a
  hole: each run of code between two holes starts in plain code, and only its
  end matters. The run is contiguous in the code being written, so
  `lexing_after` recognises `--`, `/*`, `*/`, doubled quotes and `$tag$` by
  looking at the next byte. A run's last byte has no next byte and opens
  nothing, so `-${x}-` is not a comment and a quote right before a hole is
  closed. The placeholder and the quoted name are never scanned.
- **Where it refuses more than a database.** Block comments nest, as in
  Postgres and not SQLite; a line comment ends at a line feed only; dollar
  quotes are read for SQLite too. It does not model `E'...'`, or SQLite's
  backtick and `[...]` names; the README tells a driver to compare the
  database's parameter count.
- **`statement` keeps `code`, `parameters`, `run_start` and `after_parameter` as
  separate loop variables.** A `Writer` record copied the code String: with
  the `Progress` union it made 2 allocations per customer, and held in a `var`,
  5. Only one field of a record can be its last read, so a second growing
  field is copied.
- **`WrongType(name, held, wanted)`** carries both column types
  (`ColumnType`), and its message names the reader that was called.

### Growth audit

The first scanner stood for the scanner's states: a `Scan` union of 14 states
carried between pieces, with a pending state for each half-read opener. The
landing stopped at 771 lines against the estimate of 670. The table is the
file after the rebuild, at 699 lines, before the review's fixes:

| Section | Lines | Code |
|---|---|---|
| Module docstring, imports | 41 | 21 |
| Types, template, traits, `trusted_sql`, `identifier`, `IdentifierError` help | 106 | 46 |
| `SqlBindable` and `SqlPart` for 8 scalars (estimate 60–70) | 80 | 48 |
| `Sql`, `Identifier`, List, Option, `Addable` | 56 | 37 |
| `Statement`, `Dialect`, `StatementError` and its help | 38 | 18 |
| `statement` | 61 | 38 |
| Byte constants | 18 | 15 |
| Scanner (estimate 80–120; first draft 240 with constants) | 153 | 105 |
| `Row`, `Column`, `DecodeError`, readers (estimate 150–200) | 150 | 84 |

The first draft's scanner was the overrun, about 120 lines. The coordinator
asked for a rebuild with no pending states, on the two facts above, with no
unsafe cut: dollar quotes, nesting comments and the hole-reset cases all stay.
The rebuilt scanner is one function with local state, and every scanner test
passed unchanged. The file went from 771 to 699 lines.

**Line ceiling.** The landing reached 771 lines against the estimate of 670
and stopped for a growth audit. The scanner was rebuilt to scan each run of
code between holes with lookahead, since every hole must land in code, which
removed its pending states. The coordinator raised the ceiling to 700 as a
routine correction. The review's fixes (a `$` before a placeholder, a digit
after one, errors that quote the code, `ColumnType`, and `NonEmptyList` for
list holes) raised it again, from 700 to 730. The fixes came to 819 lines,
beyond a routine correction, so Keith decided it: he approved 820 with the
landing on 2026-12-25. Final: 819 lines. The later requirement for other
databases (`Dialect`, quoting at write
time, `NameBeforeHole`) and the second review's fixes are inside that figure.
Of the 120 lines since the rebuild, 52 are code and 68 are comments,
docstrings and blank lines: more than half the growth is each refusal's
reason, written where its rule is.

### Ceilings

| Ceiling | Value | Measured |
|---|---|---|
| W3 allocations | 0 per customer; 10 at any N, corrected by the coordinator to 12 at any N: Keith chose `NonEmptyList`, and the workload converts its List with `to_non_empty_list()` | 0 per customer; 12 at any N (N = 1,000, 10,000 and 100,000); strict leak check balanced |
| W3 build and write, instructions | ≤ 800 per customer | 773 (scan short-circuited in a scratch copy) |
| W3 total with the scanner | ≤ 800 + 30 per scanned byte = 860 | 838 per customer; single runs on this loaded host moved it by about ±20 |
| Scanner on W3 | ≤ 30 per scanned code byte | 65 per customer, 32 per byte: over by 2 on W3's two-byte runs, where each hole pays the call and the match on its dialect; before the second review's fixes it measured 27, and the difference is inside the noise |
| Scanner, plain code (a 1,020-byte run) | ≤ 30 per byte | 22 |
| Scanner inside single quotes / double quotes / line comment / block comment / dollar quotes | ≤ 30 per byte | 14 / 16 / 11 / 17 / 15 |
| W3 peak heap at N = 200,000 | ≤ 28.6 MB | 27.26 MB |
| Output identity | the spike's checksums | identical: `6000 2825104668 1001` at N = 1,000 and `1689004 185122052 200001` at N = 200,000 |
| `add` appends in place | yes | yes |
| Production lines | ≤ 820, raised by Keith from 730 (670 at first) | 819 |

- **Scanner cost.** The probes are `build/sql-module/probe/sql_a/long.brp`
  and `modes.brp`: N statements, each a code run of 1,000 bytes inside one
  context, less the same program with the scan removed. Short runs cost more
  per byte, as W3's two-byte runs show, because each hole pays a call.
- **Lookahead as a method.** Testing `code.byte_after(position, byte)` from a
  nested `if` rather than `.and(...)` kept the block comment and dollar-quote
  arms under 30: `.and` evaluates both sides, so `closes_tag` ran its loop at
  every byte.
- **`add`'s generated C** (`build/sql-module/probe/sql_a/orders.c`,
  `/* sql.add */`) appends in place, as html's does:

```c
struct blorp_l_0_u6* const blorp_vl_26=blorp_list_append_take_left_0_u6(blorp_vl_20,blorp_vl_25);
struct blorp_l_0_u6* const blorp_vl_17=blorp_list_concat_take_left_0_u6(blorp_vl_16,blorp_vl_15);
```

  It pays the same retain and release pairs around each `+` that html's does.

### The empty List

The plan's form, `SELECT NULL WHERE FALSE` for an empty List, matched nothing
on SQLite 3.51.0 but failed on Postgres 18.6 for any column that is not text:

```
ERROR:  operator does not exist: integer = text
```

A subquery's NULL or `$1` resolves to text, so no subquery form types for
every column. Binding one NULL parameter for the empty List (`IN ($1)`) takes
the column's type, and it matched nothing on Postgres and SQLite for integer,
text and date columns, but then `NOT IN` matches nothing as well, which is
SQL's rule for a NULL in the list and the opposite of the plan's "as with an
empty set". Keith chose `NonEmptyList` on 2026-12-25: a list hole takes one,
so an empty List cannot be spliced, and the caller converts with
`to_non_empty_list()` and decides what none means.

The sessions are under `build/sql-module/results/` (not kept):
`pg_old_form.sql` and `.out` for the failing form, `pg_empty_list.sql` and
`.out` for the NULL parameter on Postgres (single-user mode, `PREPARE` and
`EXECUTE`), and `sqlite_empty_list.txt` and `sqlite_session.txt` for SQLite.
On SQLite, `n = NULL` matches 0 rows and `n IS NULL` 1, the README's advice.

A plain `List[Int]` in a hole is a compile error with the checker's generic
message:

```
error: List[Int] does not implement SqlPart, so it cannot fill a hole in `sql"..."`
help: interpolate its text, as in `${value.to_string()}`
```

The help is wrong advice for SQL. **Follow-up for the checker:** when a hole's
type does not implement the template's hole trait, the help should name the
trait's implementations, not suggest `to_string()`. This landing does not
change the checker.

### Other databases

Keith required on 2026-12-25 that the module must not expose users of MySQL,
Oracle or other databases to vulnerabilities or breakages. A `statement` that
named only its placeholder style (`?`) had read as "any database that takes `?`", and `identifier` always
quoted with `"`. Both are right only for Postgres and SQLite, so
`statement(query, dialect: Dialect)` names the database, in a closed union
`Postgres | Sqlite`. A statement cannot be written for a database the module
does not model, and a new database is a new variant whose every `match` must be
answered.

- `Identifier` holds the checked raw name. `statement` quotes it through one
  private function, `with_quoted`, that matches on the dialect. Its one arm
  names both dialects and writes `"` with `"` doubled, and it allocates only
  in `replace`, when the name holds a `"`.
- Every choice that depends on the database is a `match` on `Dialect` with no
  wildcard arm: the placeholder in `statement`, `joins_placeholder`,
  `with_quoted`, and the scanner, which `refusal_before_hole` picks. A new
  variant does not compile until each answers for it.
- Under `Postgres`, a parameter directly after a letter, digit, `_`, `$` or
  non-ASCII byte is refused as `NameBeforeHole`. This is the review's `x$1`
  finding, below, and it covers `$${a}` and `$tag${a}`, so the scanner's
  `DollarTagUnfinished` state was deleted. `Sqlite` has no such rule.
- The scanner still follows the union of both databases' rules and errs toward
  refusal. **Follow-up:** make it exact per dialect (dollar quotes and nested
  block comments only for Postgres; backtick and `[...]` names for SQLite;
  `E'...'` for Postgres).

**What each later dialect must define** (from each database's documentation,
not run here, since none is installed):

| Database | Placeholder | Quoting and lexing | Limits and other |
|---|---|---|---|
| MySQL, MariaDB | `?` | Names in backticks. `"` is a string unless `ANSI_QUOTES` is on. Backslash escapes in strings. `#` starts a comment, and `--` only before whitespace. | |
| Oracle | `:1` | `q'[...]'` quoting. A quoted name is case-sensitive while unquoted names fold to upper case, so `identifier("orders")` is not the table created as `orders`. | At most 1,000 items in an `IN` list before 23ai. |
| SQL Server | `@p1` in its own protocol, `?` over ODBC | Names in `[...]`; `"` only with `QUOTED_IDENTIFIER` on. | About 2,100 parameters per statement. |

Booleans differ by database, which is each driver's concern.

**What a MySQL statement would have gone wrong on** (from MySQL's documented
rules): `WHERE "status" = ?` compares the text `status`, silently, and
`identifier("x\\\" OR 1=1 -- ")` wrote `"x\"" OR 1=1 -- "`, which MySQL reads as
the string `x"` followed by code.

### Tests

`sql.test.brp` has 44 tests, each checking exact values or exact messages:
every scalar's `SqlValue`; a NonEmptyList (one element, several, spliced twice, in
both styles, and refused in quotes and comments), a List's conversion and Option; fragments, a fragment
spliced twice and `+` in each piece shape; `identifier`'s quoting, both errors
and their messages; `statement` in both placeholder styles; every scanner
context and its escapes (`''`, `""`, `$$`, tagged dollar quotes, nested block
comments); adjacent code pieces, a hole between two bytes of a token, a `$` before a
numbered placeholder, a digit after a parameter, with and without an empty
piece between them; each
reader on its type, NULL, a missing, a duplicated and a wrong-typed column;
`optional`; and every error message.

### Review

The review of the first landing commit found 0 blockers, 3 majors, 6 minors
and 3 nits. Each is fixed in the amended commit.

| Severity | Finding | Fix |
|---|---|---|
| Major | `SELECT NULL WHERE FALSE` fails on Postgres for a column that is not text | A list hole takes a `NonEmptyList`, so no empty case exists; the caller converts a List and decides what none means |
| Major | `x = $${a}` wrote `$$1` and `$tag${a}` wrote `$tag$1`, each a dollar-quote opener | Refused as `NameBeforeHole` (first as a `DollarTagUnfinished` scanner state, then replaced by the name-byte rule below) |
| Major | `${a}0` wrote `$10`, and SQLite reads `?1` as parameter 1 | A Code piece that starts with a digit right after a parameter is `DigitAfterHole` |
| Minor | A hole's number could not be matched to the source | `StatementError` holds the last 24 characters of the code before the hole, and its message quotes them |
| Minor | `WrongType` named only the held type | `ColumnType`; `WrongType(name, held, wanted)`, whose message names the reader that was called |
| Minor | The scanner's gaps were not documented | A comment and the README name `E'...'` and SQLite's backtick and `[...]` names, and tell a driver to compare parameter counts |
| Minor | README example used undefined `send` and `fail`; reader names as bindings | The example says they are the driver's; the README notes the readers' names |
| Minor | "762 instructions" hid the scan | Build and write, and the total with the scan, are each reported against the brief's ceiling above |
| Later | A Postgres `$N` placeholder directly after a name joins it: `prepare q1 as select x$1 from (values (1)) t(x)` gives `ERROR:  column "x$1" does not exist` on Postgres 18.6 (`pg_name_before_hole.out`), so `sql"SELECT x${a}"` wrote one parameter and no placeholder. `5$1` and `$1$2` are syntax errors, and `$$1` is an unterminated dollar quote | `NameBeforeHole` under `Postgres`, with the same tail as the other errors; SQLite needs no rule (`or?1` and `and?1` both evaluate, `sqlite_name_before_hole.txt`), and a quoted name hole after a name byte is allowed |
| Minor | Missing tests | Digit after a hole, `$` before a hole, a NonEmptyList in quotes and in a comment (the empty List's version of this is gone with the empty case), `Sqlite` with a fragment used twice |
| Nits | A refusal block duplicated in two arms; `pieces.is_empty().not()`; missing docstrings | `refusal_before_hole` is shared; `pieces.length() > 0`; `Statement`, `Dialect`, `Column` and `SqlPiece` have docstrings |

`WrongType` has three fields, not the review's two, because the message names
both the held type and the reader's.

**Second review.** Two of the first review's majors were soundness findings,
so the fixes and Keith's two decisions (`NonEmptyList`, `Dialect`) had a
second review. It found 0 blockers, 1 major, 1 should-fix and 3 nits, and
judged the rest sound. It confirmed that `statement` is the only way to get
code text out of a `Sql`. It also checked that 11 names holding quotes,
backslashes, line feeds, comment openers and non-ASCII text read back
unchanged from Postgres 18.6 and SQLite.

| Severity | Finding | Fix |
|---|---|---|
| Major | An empty piece between a parameter and a digit hid the digit: `sql"x = ${5}${nothing}1"`, with `nothing = sql""`, wrote `x = $11` and `x = ?1`, because the flag described the last piece and the empty piece reset it | The flag describes the code written, `ends_in_placeholder`, and an empty piece writes nothing, so it stays set. The new test fails without the fix |
| Should-fix | The scanner took no dialect, so a new `Dialect` variant would have compiled and been read by this scanner | `refusal_before_hole` picks the scanner with a `match` on the dialect |
| Nit | The README stated MySQL's rules as run | It attributes them to MySQL's documentation |
| Nit | The growth audit's table did not say which state it measured | It says the 699-line state |
| Nit | The commit message gave the line count without its ceiling | It gives both |

The reviewer also ran the other ways a placeholder could meet code against
the databases: `$1abc`, `$1.y`, `$1$1` and `$1?$1` on Postgres, and `??`,
`?:y`, `?@y`, `?.y` and `?0` on SQLite, each fail loudly, and `?abc` is an
alias. None binds the wrong value.

### Rough edges, recorded with no change

- A local binding named `text` collides with the public reader `text`
  ("already a function in this module").
- `scan = Code` resolved to `SqlPiece.Code`, so a union's variants need
  distinct names across the module. A bare variant needs its union to
  interpolate (`"${IdentifierError.EmptyName}"`), and `var x: Union = Variant`.
- The callback type is `pure (Row, String) -> Result[...]`, and an unbounded
  type parameter is not declared in brackets.
- A plain String holding `${name}` interpolates, so help text writes `$\{name}`.
- `blorp format` joins a two-line `Some(byte):` arm onto one line, so a
  scripted edit after formatting may not match.
- The brief's narrow-loop command needs `TARGET_COMPONENT_SOURCES` as a make
  argument.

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
