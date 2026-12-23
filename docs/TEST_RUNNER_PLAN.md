# First-class tests and `blorp test`

Status: revision 9, 2026-12-15, written against `14f4f86c3` after four
independent reviews of revision 6 and a second round on their serious findings.
Keith settled D1 to D9 on 2026-12-14, K1 to K6 on 2026-12-15 and K7 and K8 on 2026-12-16
([Decisions](#decisions)). Landings 1 to 13 are done.

It completes the `blorp test` half of
[`RUN_AND_TEST_PLAN.md`](RUN_AND_TEST_PLAN.md), and changes how T5b of
[`TEST_SPEED_PLAN.md`](TEST_SPEED_PLAN.md) marks pure tests.

## Problem

Blorp has purity, permissions and `mock`, but tests are a library convention
that the compiler does not know about.

1. **There is no command that runs tests.** Landing 2 added one for the suites
   below; finding them is landing 7.

2. **A test says only `True` or `False`, and registers itself by hand.** Every
   suite keeps a `TESTS` list beside its functions. To say *why* it failed, a
   test must print, so it needs `Console` and stops being pure. 247 of Blorp's
   865 impure component tests are impure for that reason alone
   (`TEST_SPEED_PLAN.md`, "T5b design").

   ```blorp
   private func test_tax() -> Bool:
       got = compute_tax(1000, 8)

       if got != 80:
           allow Console:
               print("got ${got}, want 80")

       got == 80


   TESTS: TestSuite = {
       description = "billing",
       tests = [("computes tax in cents", test_tax)]
   }
   ```

3. **A crash hides everything.** A suite with a passing test and one that
   overflows the stack exits with status 139. With its output sent to a file, as
   CI does, it printed nothing: not the passing test, and not which test crashed.
   Since landing 2 it keeps the results before the crash.

4. **`mock` is allowed by build mode, not by place.** The language server
   guesses that mode from a `TESTS` constant, so it rejects a shared helper such
   as `test/support/mock_fs.brp` when that file is opened alone.

Wanted:

```blorp
-- src/billing.test.brp
import:
    ./billing: compute_tax


pure test "computes tax in cents":
    for (cents, rate, want) in [(1000, 8, 80), (0, 8, 0), (250, 10, 25)]:
        assert compute_tax(cents, rate) == want
```

```text
$ blorp test
[FAIL] src/billing.test.brp:6:1 "computes tax in cents"
  src/billing.test.brp:8:9: assert compute_tax(cents, rate) == want
  left:  81
  right: 80
  where: cents = 1000, rate = 8
total: 0 passed, 1 failed
```

## Background

| Area | Where it is |
| --- | --- |
| Commands | `src/main.brp`, `src/test/test_command.brp`, `src/run/run_command.brp`, `src/compile/compile_command.brp` |
| Linking and running a program | `src/common/launch/launch.brp`, which `blorp run` and `blorp test` share |
| Today's test entry | `prepare_test_entry` in `src/common/analysis/assemble.brp` |
| Module roles | `ModuleKind` in `src/common/syntax/source.brp`, assigned in `load.brp` |
| `?=` | `resolve_scoped_stream` and `finish_propagation` in `src/common/analysis/check/bodies.brp` |
| What a module offers importers | `offer` and `variant_offer` in `src/common/analysis/namespace/namespace.brp` |
| Today's runner | `standard_library/test.brp` |
| Blorp's own test driver | `test/driver/` |

Facts this design rests on, each checked on `14f4f86c3`, on an Apple M4 with
macOS. The programs are in the main checkout's
`build/reviews/2026-12-14-test-runner-plan/probes/`, which Git ignores.

| Fact | Evidence |
| --- | --- |
| `assert` needs no change after `check` | Its translation, written by hand, compiles and runs today in pure and impure bodies, nested loops, `match`, `mock`, `allow`, `concurrent:` and generic helpers, with no leak (`assert_loop.brp`, `hybrid.brp`, and the soundness review's programs) |
| A long test is not a problem | 1,000 `?=` in one function: 0.22 s in `blorp`, 0.38 s in Apple clang at `-O0`. 2,500 compile; 3,000 overflow the compiler's stack. The same holds for `assert`: 2,000 compile and 3,000 do not. GCC was not tried. |
| `alarm` stops a test that never yields | A pure endless loop ends with `SIGALRM`, status 142 (`hang.brp`) |
| The emitted C changes only when the program does | Editing a comment gives the same bytes. In a test file a moved line does not, because failure messages hold line numbers. |
| Linking, not compiling, is the cost of a small run | One-test suite: compile 11–14 ms, link 67–69 ms, first run 185–189 ms, later runs 2–6 ms (`steps.py`) |
| Compiling stays cheap for a large suite | The checker's 78 suites, which pull in the compiler: 1.8 s for 46 MB of C |

The large first run is macOS checking a new executable. It happens once per
linked file.

## The language

### Test files

A test file's name ends in `.test.brp`. It sits beside the code it tests or in a
separate directory.

- It is a new module role, `TestModule`, assigned when the file is loaded. Later
  phases read the role and never the name. Test files are always roots, and
  `load.brp` gives a root the fixed role `UserModule` in two places today; both
  change, as does the match in `seal_program` that accepts only that role.
- No module can import a test file.
- `blorp run` and `blorp compile` reject a test file and name `blorp test`. The
  exception is `blorp compile --test-suite`, the build-only form that the test
  driver uses.
- `testing` is available without an import, as `debug` is (D5). As with `debug`,
  a name or alias `testing` of the file's own is an error. An ordinary module
  that holds a `test func` imports it.

### `test` and `pure test`

```ebnf
test_declaration = [ "pure" required_spaces ] "test" required_spaces
                   string_literal spaces ":" NEWLINE
                   INDENT function_statement { function_statement } DEDENT ;
```

- `test` is a contextual word (D1), so `for test in tests:` stays valid. At
  column 1 nothing else starts with a lower-case name.
- The description is a plain quoted string, which excludes `${`. It is not
  empty, and it is unique in its file.
- `pure test` has the rules of a `pure func` body, and a plain `test` those of an
  impure one: it starts with no permissions and takes them with `allow`. The
  README teaches `pure test` first, and `test` for a test that needs `allow` or
  `mock`.
- A test stands only at the top level. `private` and `@tail_recursive` are
  rejected on it.
- `test` outside a test file is an error after parsing, so `blorp format` still
  formats the file.

**A test body is a list of statements. It has no value (K5).** Today a discarded
value is an error in the middle of a body, but not on the last line of a `Void`
function, where `x == 2` passes silently. In a test, and in a `Void` `test
func`, the last line has the same rule as the others. So has the last line of a
`Void` lambda written inside one.

A test passes when its body reaches the end. It fails at its first failed
`assert`.

### `assert`

```ebnf
assert_statement = "assert" required_spaces expression
                   [ spaces "," spaces expression ] NEWLINE ;
statement        = assert_statement | ... ;
```

`assert` is a reserved word. Nothing in `src/`, `standard_library/`,
`packages/` or `test/` uses the name.

It takes one of two things:

- **A `Bool`.** The condition is resolved as the condition of an `if` is. For a
  comparison (`==`, `!=`, `<`, `<=`, `>`, `>=`), each side is evaluated once and
  both are shown. Any other condition, such as `(a == 1).and(b == 2)`, shows no
  sides, so the README teaches one `assert` for each condition.
- **A `Result[Void, TestFailure]`,** which is what the checks in `testing`
  return. An `Err` fails the test with that failure:

  ```blorp
  for (celsius, want) in [(0.0, 32.0), (37.0, 98.6)]:
      assert testing.expect_close(to_fahrenheit(celsius), want, 0.001)
  ```

Any other type is an error. A `Result` with another payload is rejected because
`assert is_valid(x)` on a `Result[Bool, e]` would pass on `Ok(False)`.

The optional second part is a `String`, evaluated only on failure.

A failure shows the source text, both sides, and a `where` line with the locals
that the condition names. Values are written by `debug.to_string`. A local is cut
at 200 characters. The sides are not cut, because what differs may be anywhere in
them. A local that is a whole side is not repeated. Functions are left out, since
there is nothing to show, and so are resources, since `debug.to_string` cannot take
them.

**Where it is allowed.** In a test body, in a `test func` that returns
`Result[_, TestFailure]`, and in any statement nested in them. It is rejected
when a lambda, a concurrent task or a block that produces a value stands anywhere
between it and the body, even with a loop in between. The rule for `break` is not
enough: a `break` may leave a loop inside such a block, but the failure must leave
the block too.

A block produces a value when something takes it: a binding, an argument, or the
end of a `test func` that returns one. The last `if` or `match` of a test body is
a statement (K5), so it may hold an `assert`. An `allow`, `disallow` or `mock` used
as a statement is never the reason to reject one, at any depth. Directly in the
body, so may be one that holds the last value, as for `?=` in a function.

**Format.** A condition too long for the line is wrapped in parentheses, as a
binding's value is, and the message follows the closing one. A string is never
split.

```blorp
assert (
    orders
        .filter(is_overdue)
        .length()
    == 3
), "only the three March orders are overdue"
```

### `?=` in a `test func`

A plain `test` cannot use `?=` (K7): a test has no result for it to return. The
parser refuses it at every depth. The message is the same in the body, a branch
and a loop; a lambda, a `concurrent:` task and a value in a loop keep the message
they have everywhere. A test compares the whole value, uses `match`, or asserts a
helper.

In a `test func` that returns `Result[_, TestFailure]`, `x ?= value` accepts any
`Result` or `Option`. Where there is no value the helper returns a failure. It
shows the location, the statement as written, `value: None` or `value: Err(...)`
with `debug.to_string` of the error, and a `where` line with the locals that the
right side names. An `Err` that already holds a `TestFailure` is shown as `assert`
shows it: its own message, then the right side and the `where` line, at its own
location if it has one.

```blorp
pure test func expect_order(text: String) -> Result[Order, TestFailure]:
    order ?= parse_order(text)
    assert order.quantity > 0
    Ok(order)
```

Elsewhere `?=` keeps today's rule, where the error types must match. That includes
a `test func` that returns anything else, and an ordinary function in a test file.
It stays forbidden in loops and branches (`COST_QUIRKS_PLAN.md`).

The code was built for a plain `test` before K7, as `5efa67784` on the local branch
`claude/propagation-in-tests`: 117 net lines in `src/`, reviewed and measured. It
moves here with its tests.

**Inference.** Today the function's return type supplies the error type, so
`propagation_expectation` can build a full expected type from an annotation. That
stays as it is for ordinary functions. In such a `test func` neither the error
type nor the choice of `Result` or `Option` is known first. So there the checker
resolves the right side with no expectation, chooses `Result` or `Option` from its
type, and then checks the annotation against the payload. When the right side
needed the annotation, as in `items: List[Int] ?= decode(text)`, the error's help is
to bind it first: `decoded: Result[List[Int], DecodeError] = decode(text)`. There
the choice moves from `resolve_scoped_propagation`, which makes it before entering a
`mock` or `allow`, to `finish_propagation`.

The README teaches `assert` for checks, and a `test func` with `?=` for taking a
value out.

### The `testing` module

```blorp
record TestFailure {
    message: String,
    detail: Option[String],
    -- Set by the `assert` or `?=` that the failure first passes through.
    location: Option[String]
}

pure func fail(message: String) -> Result[Void, TestFailure]
pure func expect_equal[t: Equatable](actual: t, expected: t) -> Result[Void, TestFailure]
pure func expect_close(actual: Float, expected: Float, tolerance: Float) -> Result[Void, TestFailure]
pure func expect_none(option: Option[t]) -> Result[Void, TestFailure]
pure func expect_err(result: Result[t, e]) -> Result[e, TestFailure]
```

These are the functions that D4 names. `test.brp` stays until landing 13, as D2
says.

### `test func` helpers

`[private] [pure] test func` declares a helper that only tests and other
`test func`s may call or refer to (D3). It may be in any user module, including
an ordinary `.brp` file.

- `mock` is allowed in an impure `test` or `test func`, and in lambdas inside
  them, and nowhere else. The place decides, so the language server no longer
  guesses.
- An application build checks the header and records the body as
  `BodyNotReached`, as it does for library functions that nothing reaches. This
  is safe only if every production use is an error, so the rule reads the list of
  what each checked body reaches, the one that decides which bodies are checked
  next: calls, function values and constants (`refused_test_func`). As a second check,
  `resolve_functions` ends with an internal error if an application build resolved
  the body of a `test func` (`reached_test_func`). D3 asked `verify` for this, but no
  phase after `check` knows the build mode or which functions are tests.
- `blorp test` and the language server check every `test func` body.
- It is called like any other function, so `text.expect_order()` works wherever
  `expect_order(text)` does (K8). A method call from production code is rejected
  like every other production use.
- It also clashes like any other function. Importing a type brings the public
  functions on it, so a public `test func summary(order: Order)` beside `Order`
  and an ordinary `summary(order: Order)` in a module that imports `Order` give
  today's error, "two functions named summary can accept the same receiver".
  Rename one, or make the helper private.
- In production code, completion and the helps that list methods leave it out. After
  a module alias, and where the text does not check, completion answers from the last
  analysis, which cannot say what is around the cursor. There an ordinary file is
  offered none, even inside its own `test func`s, and a test file is offered all.
- It cannot be a trait method or stand in an implementation.

### Private access

A test file may use the `private` declarations of any **user** module, and build
its `private_create` values (D6), by selecting them
(`import: ./billing: round_half`) or through an alias (`billing.round_half`).

One predicate decides: `may_use_private` ([Code](#code)). Today the rule is
enforced in several places, and each must ask it:

| Place | What it decides |
| --- | --- |
| `offer` and `variant_offer`, `namespace.brp` | selected and qualified names |
| `visible_variants`, `check/model.brp` | variants in matches, exhaustiveness and `Union.Variant` |
| `is_foreign_private_create`, `check/constructors.brp` | building a `private_create` variant |
| `refuse_foreign_record_creation`, `check/constructors.brp` | building a `private_create` record |

What stays closed:

- The standard library, packages and, later, dependencies.
- Doctests and ordinary modules, including modules that hold a `test func`.
- `resource union`s. `refuse_outside_module` in `check/bodies.brp` already rejects
  a `match` on one outside its module, and does not change. Only visibility stops
  another module from building one or naming its variants, so `visible_variants`
  and `variant_offer` must also know that the union is a resource. Neither has the
  inventory that says so. The fact is read from it once (`is_resource_union`) and
  carried to both, and a union that the inventory does not know is an internal
  error, not a "no".
- Trait rules: a test cannot write an implementation that the declaring module
  alone may write.
- Methods that come with a type. Importing a public type brings only its public
  methods, so `offered_function` and `receiver_clashes.brp` keep today's rule.

What keeps it predictable:

- `==` and `to_string` work on an imported private type, as they do on a public
  one. Methods of other traits are imported by name.
- If a module has a public and a private variant with one name, the bare name
  means the public one.
- A declaration in a test file may mention a private type without being
  `private`, since nothing can import it.

### Doctests

A ` ```blorp ` fence in a `---` docblock that contains a `test` or `pure test` is
run by `blorp test` (D7).

- Each fence is its own module, with the role `DoctestModule`, in the program of
  its directory. It sees only the public names of the module it documents, plus
  that module's `test func`s.
- It receives `testing`, the documented module under its file name, and the
  public declaration that follows the docblock. A name that the fence declares or
  imports itself is not supplied.
- A fence without a test is prose. A fence with a malformed `test` header, or an
  `assert` outside a test, is an error rather than a silent skip.
- Errors and failures point at the line in the original file.
- `blorp compile` and `blorp run` do not read fences.

### Error messages

Before landing 4, `test adds:` said "start with func main() -> Int:", and
importing a test file said "import paths omit file extensions". These are the new
words. A help names only what exists: words in *italics* come with `test func`, in
landing 10.

| Written | Error | Help |
| --- | --- | --- |
| `test adds:`, `test("adds"):` | a test is named by a string | write `test "adds":` |
| `test 'adds':` | as today, from the lexer: Char literals hold one character | as today, and: or text between double quotes |
| `test "":` | a test needs a description | say what it shows |
| `assert` alone, `assert a,` | expected a condition after `assert`, expected a message after the comma | write `assert condition` or `assert condition, message` on a line of its own |
| a second `test "adds":` | this file already has a test named "adds" | give each test its own description (a note shows the first) |
| `private test`, `@tail_recursive` | a test cannot be `private` | remove `private`: nothing can call a test |
| `test` in `billing.brp` | a test belongs in a test file | move it to `billing.test.brp` |
| `import: ./billing.test: x` | a test file cannot be imported | move what you share to an ordinary `.brp` file*, as a `test func`* |
| a test file without a test | this test file has no tests | write one, such as `test "adds two numbers":` |
| `blorp run` or `blorp compile` on a test file | this is a test file | run its tests with `blorp test` |
| `blorp test billing.brp` | this file has no tests | name it billing.test.brp and write tests in it, such as `test "adds two numbers":` |
| a function, alias or local called `testing` | testing is available in every test file | give it another name |
| an unused `Bool` | this Bool is not checked, so the test would pass either way | write `assert` before it |
| an unused check, `Result[Void, TestFailure]` | this Result is not checked | write `assert` before it |
| another unused `Result` | this Result is not checked | compare it with `==` in an `assert`, or assert its `.is_ok()`; in a `test func`, *or take its value with `x ?= ...`* |
| another unused value, in a test | this value is not used | write an `assert` about it, or bind it with name = expression |
| `assert x = 3` | `=` gives a name to a value | write `==` to compare |
| `assert a == 1 and b == 2` | `and` is a method | write two asserts |
| `assert (a, b)` | `assert` takes a Bool, not a tuple | write `assert a, b`, without parentheses |
| `assert parse(x)`, a `Result[Int, e]` | `assert` takes a Bool | compare it with `==`, or write `assert parse(x).is_ok()`; in a `test func`, *or take its value with `n ?= parse(x)`* |
| `assert total`, an `Int` or another type | `assert` takes a Bool | compare the value, as in `assert total == 3` |
| `assert` in a lambda, a `concurrent:` task, a `first:` branch, or a block used as a value | `assert` cannot end the test from a function value, a task or a block that gives a value | assert the result after it, directly in the test or `test func` |
| `assert` in a `test func` that returns `Void` | `assert` needs somewhere to report a failure | return `Result[Void, TestFailure]`, with `TestFailure` from `testing` |
| `x ?= parse(text)` in a test, a branch or a loop | a test cannot use `?=` | compare the whole value, as in `assert parse_int(text) == Some(3)`, or use `match`*; steps that need `?=` go in a `test func` that the test asserts* |
| `_ ?= check` in a test, a branch or a loop | a test cannot use `?=` | write `assert` in place of `_ ?=` |
| `assert` in an ordinary function | `assert` belongs in a test | move it into a `test` in a file whose name ends in .test.brp*, or declare it `test func`* |
| `expect_order(text)` or `text.expect_order()` in an ordinary function or a constant | `expect_order` is a `test func`, so only tests may use it | use it in a test or in another `test func`, or remove `test` from its declaration |
| `mock` in an ordinary function | `mock` belongs in a test | put it in a test or a `test func`, or take what it calls as a function parameter |
| `test func main()` | main cannot be a `test func` | remove `test`: a program starts at main, and only tests use a `test func` |
| `test func` in a library or a package | a library cannot declare a `test func` | declare it in the module of the program whose tests use it |
| `order.round_half()`, a private method | `round_half` is private to `./billing` | import it by name |

## How `assert` is checked

The translation is made in `check/bodies.brp`, from pieces that exist.

**Directly in the body,** `assert c` is a propagating statement: the checker
builds a `Result[Void, TestFailure]` from the condition and continues as for
`_ ?= ...`. That path already splits `allow`, `disallow` and `mock` scopes, and
handles a helper that returns a value.

**Inside a nested statement** there is no early return to use, so the outermost
statement that holds the `assert` runs inside a loop of one pass. An `allow`,
`disallow` or `mock` that the first path splits never counts as that statement.
Written as source:

```blorp
pure test "parses integers":
    for (text, want) in [("0", Some(0)), ("x", None)]:
        assert parse_int(text) == want

    assert parse_int("7").is_some()
```

becomes

```blorp
var failure: Option[TestFailure] = None

while True:
    for (text, want) in [("0", Some(0)), ("x", None)]:
        left = parse_int(text)
        right = want

        if (left == right).not():
            failure = Some(comparison_failure(...))
            break

    if failure.is_some():
        break

    break

_ ?= failure_result(failure)
_ ?= condition_result(parse_int("7").is_some(), ...)
Ok(void)
```

This is a picture, not the method. The checker resolves the whole comparison
first and then binds its checked operands. Binding the source of one side alone
would make `7` an `Int` beside a `UInt8`, and could not type `[]`.

One rule covers every nested position. A failed `assert` records the failure and
breaks. Each source loop that holds an `assert` is followed by the same check. An
`if` or `match` needs nothing extra, because the break leaves the one-pass loop.
`break` already unwinds `mock` scopes, and `verify` already checks that. A user's
own `break` outside a loop is still an error, because the parser reports it.

`comparison_failure` and the other helpers are private functions of
`testing.brp`, which any module that can hold an `assert` has loaded. The checker
finds them and `TestFailure` by designation, as `designate_race` in `check.brp`
does for `first:`.

**Alternatives rejected.** An early return in the IR touches `lower`, `own`,
`verify`, `evaluate` and `emit`. A soft `assert` that records and continues runs
the rest of a test on values already known to be wrong, and D4 chose fail-fast.
Nesting the rest of the body inside each branch duplicates it in every arm.

## Running tests

### Selecting and grouping

`blorp test` with no path walks the current directory, as `blorp format` walks
its arguments: hidden entries are skipped, and `--exclude` leaves out a file or
directory. The walk is in `src/common/cli/`, and both commands use it. A path that
names a file runs that file alone.

Each directory's test files make **one program**, in path order. This matches
Blorp's driver (`group_sources` in `test/driver/selection.brp`). It bounds the
size of each program, names the directory that leaks, and relinks only what
changed. The cost is one link for each directory on a first run. Tests run one at
a time, in file order (K6).

A directory that does not compile is reported, the others still run, and the
command fails.

The loaded program publishes its list of tests: number, file, position and
description. `--list` and `--filter` read that list, so neither needs a run. A
directory where nothing matches is not checked or linked.

### The test program

The program's entry calls `_test_runner`, which user code cannot import.
`blorp test` starts it as

```text
program --blorp-test REPORT SECONDS quiet|verbose [NUMBER ...]
```

and the program runs the tests with those numbers, or every test when none is
given. `blorp test` starts no program when it selected no test. `REPORT` is a
file in the run's temporary directory. The runner appends a line with how many tests
it runs, and then one when a test starts and one when it ends:

```text
tests 5
start src/parse.test.brp:40:1 "deep nesting"
pass
start src/parse.test.brp:52:1 "unterminated string"
fail
```

The runner prints failures itself, right after anything the test printed. Output
from tests passes straight through. `blorp test` reads the report for the counts
and prints the total. A program built by `blorp compile --test-suite` and started
without `--blorp-test` as its first argument runs every test, shows each one, and
writes no report. The word is there so that a program is never made to write a report
by whatever arguments a person happens to give it.

One builtin, `test.record`, appends a line and sets the time limit, so that no call can
do one without the other. It opens the report at its first call. A line is recorded
before the result it stands for is shown, and standard output keeps no whole line back,
even in a pipe, and is flushed before a test
starts, so a later crash cannot take earlier results with it. If a line cannot be
written, the program ends with a status of its own, so that a full disk is not blamed
on a test, and the builtin says on the error stream why it could not write, since the
status does not. The builtin needs `FileWrite`, as any other that writes a file does. The
entry allows it, with `Console`, to the function that shows and records a result, and
to nothing else: a test that uses either without its own `allow` is refused.
Neither `test.record` nor the runner needs a seed rotation: the compiler holds the
library as text, and `945c7b952` and `f904b864f` added library builtins without one.

### Crashes and hangs

The time limit is an `alarm` in the test program, set when each test starts and
cancelled when it ends. It is 60 seconds for each test; `--timeout SECONDS`
changes it, and 0 turns it off. A test that runs longer ends the program with
`SIGALRM`. `blorp test` starts no task and stays single-threaded, as D8 requires.

When the program ends early, the report says which test had started and not
ended. `blorp test` names that test, says how many in the directory did not run,
and goes on to the next directory:

```text
[FAIL] src/parse.test.brp:40:1 "deep nesting"
  crashed: signal 11 (often a stack overflow)
src: 12 passed, 1 failed, 6 not run
```

A test stopped by the limit says `stopped after 60 s` instead. One whose program exits
before the test ends, as the runtime does when a write to standard output fails, says
`ended the program with status 1`.

Go treats a crash the same way. Revision 6 started the program again for the
remaining tests. The reviews found three faults in that loop, one of them an
endless restart. Crashes should be rare in Blorp, and `--filter` runs the rest.

### Keeping linked programs

`blorp test` still compiles every directory on every run, then links only when
the C is new:

```text
.blorp-cache/                  # in the current directory
  .gitignore                   # "*", so that the directory is never committed
  test/<hash of the directory's path>/
    program-<digest>
```

The digest covers the C, the C compiler's path, what `cc -v` prints, and the link
arguments other than the two paths, which come first. `cc -v` names the target;
`cc --version` does not, and GCC prints the same version text on arm64 and amd64.
The C holds everything the compiler and the library contributed, so the cache needs
no compiler fingerprint and no list of source files. `cc -v` is asked before the
temporary directory is made, so that Ctrl-C then leaves nothing behind; if it fails,
nothing is kept.

- The C and the report go in a temporary directory, as for `blorp run`. Two runs
  at once therefore never share a report.
- A link writes to a name of its own, the random name of the run's temporary
  directory, and then renames. A partial file is therefore never used. The run
  writes that name before the C compiler starts, so that a cache it may not write
  sends it to the temporary directory without a word from the C compiler, and
  removes it if the link fails. After the rename, the other programs in the
  directory are removed. Only programs: another run's partial file, or its
  linker's own temporary file, is left alone. The cache holds one program for each
  directory, and needs no index, clock or eviction rule.
- **One rule covers every fault.** If a link into the cache fails for any reason,
  or a kept program does not start, `blorp test` removes the kept program, links
  in the temporary directory and runs that, once. "Did not start" means that it
  left no report: it was missing, damaged, removed by another run, or on a volume
  that forbids running programs. A failure there is status 4. A program that
  Ctrl-C or Ctrl-\ ended is never tried again; that is checked first. The run
  after a damaged program keeps a new one. A run killed with `SIGKILL` while it
  links leaves its partial file, as it leaves its temporary directory: nothing can
  tell it from a run still linking without a clock or a lock.
- `--no-cache` goes straight to the temporary directory. Deleting the cache is
  always safe.

For the one-test suite this takes a repeated run from about 275 ms to about
35 ms, 13 to 19 ms of which is asking the C compiler for its version. For the
checker's suites, hashing 46 MB of C adds about 0.26 s to the 1.8 s compile.

**Every selected test runs on every run.** No result is stored, so `blorp test`
cannot report a pass that did not happen. Running only the affected tests may come
later as an option, never as the default (K1, [Later](#later)).

### Command

```text
blorp test [OPTION ...] [PATH ...]

  --filter TEXT             run tests whose `FILE "DESCRIPTION"` contains TEXT
  --list                    list the selected tests and stop
  --timeout SECONDS         stop a test that runs longer (default 60; 0: never)
  --verbose                 also print each passing test
  --exclude PATH            leave a file or directory out of the walk
  --no-cache                link each program in a temporary directory, and keep none
  --release                 drop debug.log and link at -O2
  --cc PATH                 the C compiler (default: cc on PATH)
  --library-root DIRECTORY  --packages-root DIRECTORY   as for blorp run
```

A failure's first line and a line of `--list` both hold `FILE:LINE:COLUMN
"DESCRIPTION"`, so tools can read them. `--filter '"adds"'`, with the quotes, selects one description
exactly, and a whole line of `--list` selects its test. A run where everything passes prints a line for each directory, when there are
several, and the total.

| Status | When |
| ---: | --- |
| 0 | every selected test passed |
| 1 | a compile error; a test that failed, crashed or ran too long; a leak; no test selected |
| 2 | wrong usage |
| 3 | a path or report that cannot be read or written, or no C compiler |
| 4 | a fault in Blorp: the C does not compile, the program does not start, or its status and report disagree |
| `SIGINT` | Ctrl-C stops the whole run, and `blorp` ends by that signal, as `blorp run` does |
| 131 | Ctrl-\\ stops the whole run, as in `blorp run` |

With several directories, the highest status wins, as in `blorp format`. "No test
selected" is 1 so that a mistyped filter in CI does not pass.

Leak checking stays on (R4 of `RUN_AND_TEST_PLAN.md`). `BLORP_LEAK_CHECK=strict`
prints two lines even when nothing leaks, so a second value, `quiet`, makes the
same check but prints only on a leak. The driver keeps `strict`.

## Code

The module role (`src/common/syntax/source.brp`), with the helper that replaces
each `== UserModule`:

```blorp
fixed union ModuleKind:
    ...
    UserModule
    TestModule
    DoctestModule


-- Whether a module is the user's own source.
pure func is_user_code(role: ModuleKind) -> Bool:
    match role:
        UserModule | TestModule | DoctestModule:
            True
        FoundationTypesModule | FoundationPreludeModule | FoundationMethodsModule | LibraryModule | InternalLibraryModule | PackageModule | InternalPackageModule:
            False
```

A match without `_` fails to compile until it handles a new role. An `==`
comparison and a match with `_` do not, so landing 3 made the five that mean "the
user's own source" ask this helper: two each in `check.brp` and `bodies.brp`, and
the one in `seal_program`. `is_readonly_module` is now its opposite. The
`UserModule` defaults in `permissions.brp` stay: they are read only where the real
role is. `DoctestModule` arrives with doctests.

The parsed declaration (`src/common/syntax/syntax.brp`). It has its own list in
the module, so no existing union grows:

```blorp
record ParsedTest {
    start: Span,
    module: ModuleId,
    purity: Purity,
    description: String,
    description_span: Span,
    body: ParsedBlock
}
```

Assembly turns each test into a function that returns `Result[Void,
TestFailure]` and whose name no source can spell, as it does for today's entry.
From specialization on, a test is an ordinary function. `check_permissions` treats
each one as it treats `main`, as a place that starts with no permissions, so a
missing `allow` is reported at the test's own call and not at the runner's.

The predicate for private access, as landing 11 built it. The namespace keeps
each module's role, copied once from the loader, so every context that holds the
namespace can ask; none holds a record of its own:

```blorp
-- `source.brp`: every role is listed, so a new role must be placed here.
pure func opens_private_of(asking: ModuleKind, declaring: ModuleKind) -> Bool:
    match asking:
        TestModule:
            match declaring:
                UserModule: True
                FoundationTypesModule | ... | TestModule: False
        FoundationTypesModule | ... | UserModule:
            False


-- `namespace.brp`: None for a module the namespace does not know, which the
-- caller reports as a compiler fault, not as a "no".
pure func may_use_private(
    namespace: Namespace,
    asking: ModuleId,
    declaring: ModuleId
) -> Option[Bool]


-- `check/constructors.brp`, today
if home == context.module:
    Ok(void)

-- after
match context.namespace.may_use_private(context.module, home):
    Some(True): Ok(void)
```

## Landings

Each is one squashed commit, useful alone and reversible. The brief for each one
is written when its turn comes, from the sources of that day.

| # | Landing | Needs | Lines in `src/` |
| ---: | --- | --- | ---: |
| 1 | `blorp run`: Ctrl-C during the link stops the C compiler and removes its files | – | 50 |
| 2 | `blorp test FILE...` for today's `TESTS` suites, sharing the C compiler code, with the quiet leak check | 1 | 200 |
| 3 | Role checks ask `is_user_code`; identical C | – | 80 |
| 4 | Test files, `test`, `pure test`, `testing`, and `assert` directly in a body | 2, 3 | 1,500 |
| 5 | `assert` in nested statements, and the `where` line | 4 | 450 |
| 6 | `?=` is refused in a `test` (K7) | 4 | 50 |
| 7 | Discovery, one program for each directory, `--filter`, `--list`, `--exclude` | 4 | 350 |
| 8 | Reports: totals, crashes, the time limit | 7 | 250 |
| 9 | Kept programs (`.blorp-cache`) | 8 | 200 |
| 10 | `test func`, `?=` for any `Result` or `Option` in one, and `mock` by place | 4, 6 | 750 |
| 11 | Private access from test files | 4 | 400 |
| 12 | Language server: completion, tokens and outline in test files | 4 | 300 |
| 13 | Blorp's own suites move to test files; `TESTS` and `test.brp` are removed | 5 to 11 | fewer |
| 14 | Doctests | 5, 6, 8, 10, 11 | 800 |

- **Landing 1** (done) fixed a fault in `blorp run`. It linked through
  `process.capture`, which puts the C compiler in its own process group, so Ctrl-C
  ended `blorp` but left the compiler running and `/tmp/blorp-run-*` behind. It
  now links through `terminal.run`. The C compiler therefore writes its errors
  straight to the terminal. `-w` keeps its warnings about the generated C off it; a
  warning from the linker itself would now show.
  Apple clang, GCC 13 and Clang 18 each end by `SIGINT`. Two small limits remain. A
  Ctrl-C in the few milliseconds when `blorp` itself writes the C, outside any
  child, still leaves the directory. A compiler wrapper that answers Ctrl-C with an
  exit status of its own is reported as a rejected compile.
  Cost (`self-compile-cost 3693bd97d f455c61a0 --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, allocations and peak heap, and -0.03% instructions;
  on own source, -0.01% allocations. `src/` gained 45 lines and lost 26.
- **Landing 2** (done) has no report yet, so a crash gives 1 and
  `the tests crashed: signal 11`, without the name of a test. Its help points to
  the first test without a result line, so `write_test_line` now flushes each
  line; before, a crash with the output in a pipe lost them all. Landing 8 adds
  the name. A first commit, with no change in behavior, moved what `blorp run`
  does after its options, and its reader of the four options both commands take,
  to `src/common/launch/`.
  Cost (`self-compile-cost dd0b715c4 75913cb2c --rounds 3 --stage2`, Apple M4,
  macOS): on fixed input, one allocation, the same peak heap and +0.02%
  instructions; on own source, +0.15% allocations, +0.14% peak heap and +0.26%
  instructions. The C is not identical, as the ceiling asks, because the runtime
  in it knows `quiet`; nothing else in it differs.
  Size: `src/` gained 739 lines and lost 451, so 288 net against an estimate of
  200, which set off the growth audit. It found the option reader written twice,
  now shared, and nothing else to cut. The ceiling became 300: the estimate left
  out the command's help text and the exit statuses each with its own message.
- **Landing 3** (done) was checked by giving roots a stand-in role in a scratch
  build. All 1,163 `.brp` files then gave the same C, messages and status as
  without it; with the old checks, 1,098 did not. Undoing any one of the five
  fails a suite or changes a result.
  Cost (`self-compile-cost c5adfe631 5526b49f6 --rounds 5`, Apple M4, macOS):
  identical C, allocations and peak heap on fixed input, and +0.01% on every
  measure of own source or less. `src/` gained 31 lines and lost 18, against an
  estimate of 80.
- **Landing 4** (done) rejects an `assert` in a nested statement until landing 5,
  with a message, and says nothing of `test func` in its helps until landing 10.
  The language server analyses an open test file, and shows its made-up function
  names nowhere; landing 12 adds the conveniences. A condition on several lines is
  shown on one.
  Left for later: in a test file, a first line from another language, such as
  `def test_x():`, still gets the help "start with func main() -> Int:", because
  the parser does not know the role of the file it reads. A comment inside a
  condition on several lines is shown with it.
  Adding tests to the assembly is a step of its own, only for a module that has
  some, and nothing is looked up for each function unless `testing` is loaded. An
  `assert` finds its line in a table, not by counting from the start of the file.
  A first commit, with no change in behavior, moved `positions.brp` from
  `src/lsp/` to `src/common/syntax/`.
  Cost (`self-compile-cost bae344d34 89470f57c --rounds 5`, Apple M4, macOS): on
  fixed input, identical C, +0.0016% allocations, the same peak heap and -0.05%
  instructions; on own source, +1.2% allocations, +0.2% peak heap and +1.3%
  instructions. `src/` gained 1,643 lines and lost 245, so 1,398 net.
- **Landing 5** (done) needed no change after `check`. A test body cannot hold a
  resource yet, only a lambda or a helper can, so the rule that the `where` line
  leaves resources out comes with `test func` in landing 10. The last statement of
  a permission or mock block now goes through the same path as the others, which
  replaced a second copy of it.
  Since `e88c66bce`, a loop hands out only the `var`s read after it. The checker
  writes some reads itself, of the recorded failure and of the locals in the
  `where` line, so it notes them. One that it missed would be a compiler error,
  not a lost failure.
  Cost (`self-compile-cost 571435523 e3669bc67 --rounds 5`, Apple M4, macOS): on
  fixed input, identical C, the same allocations and peak heap, and -0.01%
  instructions; on own source, +0.37% allocations, +0.41% peak heap and +0.32%
  instructions. `src/` gained 684 lines and lost 260, so 424 net.
- **Landing 6** (done) was first built as `?=` for any `Result` or `Option` in a
  `test`, until K7. Since landing 4 a test had taken the `Result` of a check from
  `testing` with `?=`, which is refused now. Only an `assert` ends a test, so a
  failure always has its location, and `run_tests` no longer gets a place for each
  test to fall back on.
  Cost (`self-compile-cost 7a5f4bf4c aaf1fc751 --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, the same allocations and peak heap, and +0.04%
  instructions; on own source, the same allocations to 0.01%, +0.01% peak heap and
  +0.01% instructions. `src/` gained 44 lines and lost 28, so 16 net.
- **Landing 7** (done) passes the program the numbers of the selected tests as its
  arguments. Landing 8 puts the path of the report and the limit before those
  numbers. Paths are shown
  normalized, as `blorp format` shows them, and not as they were written. Named
  files of several directories used to be one program, and are now one for each
  directory. A missing C compiler, or a temporary directory that cannot be made,
  ends the run at the first directory, since every other would fail the same way.
  Until landing 13, `--filter` and `--list` refuse a file with a `TESTS` suite,
  whose tests only its program knows.
  Cost (`self-compile-cost 65f48af64 f8677b12f --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, the same allocations and peak heap, and -0.18%
  instructions; on own source, +0.37% allocations, +0.27% peak heap and +0.43%
  instructions. `src/` gained 541 lines and lost 213, so 328 net.
- **Landing 10** (done) came before 7. Its figure was 600; the `?=` code added the
  117 lines it took, and some for asking what the helper returns. `testing.brp` is
  found where any module imports it, not only a test file, and a module with a
  `test func` keeps its source for the places that failures show.
  Until landing 13, an ordinary function outside a test file may still `mock` in a
  program built for tests, since the suites' shared helpers do (`suites_may_mock`).
  There it can also name a `test func` as what it mocks.
  The reviews found no way for an application to use or hold a `test func`. They led
  to one rule for who may `mock`, which constants had escaped, and to clearer helps
  where following the advice did not fix the program.
  Cost (`self-compile-cost 227363f41 4f099dfbb --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, +0.03% allocations, the same peak heap and +0.05%
  instructions; on own source, +0.48% allocations, +1.17% peak heap and +0.60%
  instructions. `src/` gained 1,044 lines and lost 526, so 518 net.
- **Landing 8** (done) differs from revision 9 in three ways. One builtin does the work
  of two. It needs `FileWrite`, not an authority of its own: no manifest can yet say
  which modules may use one, and the entry's narrow `allow` keeps it from tests. And a
  failure's first line gives the place of the test, not of the `assert`, whose place
  follows: the two lines then read the same for a crash, which has only the first, and a
  failure in a `test func`, whose `assert` may be in another file.
  Suites and test files go through one runner, which replaced `run_tests` and
  `suites_exit_status` in `test.brp`. A suite's tests are named in results and crashes
  too, without a file, which the assembled program does not know for them.
  For a directory that did not compile, `blorp test` says that its tests did not run:
  the compiler's message names only the broken file, and not the sound ones beside it.
  `SIGALRM` is among the signals on which a program restores the terminal, and is reset
  and unblocked before use, in case a parent ignored or blocked it.
  The reviews led to `--blorp-test`, so that a program does not decide from the
  number of its arguments whether to write a report; to a check that the program
  planned every test that `blorp test` selected; to standard output kept line by line,
  so that a crash keeps what the test printed; and to no directory line when the run
  has one directory, which the total already describes.
  Cost (`self-compile-cost a88134b29 3c8538b40 --rounds 5`, Apple M4, macOS, idle): on
  fixed input, identical C, the same allocations and peak heap, and +0.03%
  instructions; on own source, +0.29% allocations, +0.96% peak heap and +0.44%
  instructions. A first run with three rounds, beside the Docker jobs, gave +0.66%
  on fixed input, where the base alone varied by 0.9% between rounds.
  `src/` gained 676 lines and lost 334, so 342 net, over the figure of 250, which
  came from a sketch. The growth audit: `directory_end.brp` is 238 lines, of which 95
  judge each pair of a program's end and its report, 37 read the report and 44 count
  and word the totals; `test_command.brp` grew by 102 for `--verbose`, `--timeout`,
  reading the report and the directory and total lines; the C of `test.record` is
  44, and wiring the builtin 33; the entry in `assemble.brp` shrank by 76. Each part
  is a case the plan or a review asked for, so the figure is corrected to 342.

- **Landing 9** (done) keeps one program for each directory in
  `.blorp-cache/test/<sha256 of the directory's path>/program-<digest>`. It differs
  from revision 9 in four details, now written into
  [Keeping linked programs](#keeping-linked-programs). After a link, only the other
  programs are removed, not every other file, so that one run never deletes
  another's partial file or its linker's temporary file. A run writes its own name
  into the cache before the C compiler starts, so that a cache it may not write
  sends it to the temporary directory without a word from the C compiler. `cc -v`
  is asked before the temporary directory is made. A damaged program is removed and
  the run links in the temporary directory, as the fault rule says, so the run
  after keeps a new one; row 9 of [Testing](#testing) had said that it links
  nothing. The C compiler now gets the two paths first, so that the flags are the
  same on every run. Every older case of `blorp test` in `test/test_main/cli.brp`
  passes `--no-cache`, since the suite starts `blorp` in the driver's directory.
  With the digest made to ignore the C, the case for a change of code failed:
  landing 8's check that a program plans every selected test caught the stale
  program, with status 4.
  The reviews found no blocker. The soundness review's one finding to fix, the
  partial file of a run killed with `SIGKILL`, is documented in the README, since
  telling it from a run still linking needs a clock or a lock, which K4 leaves out.
  Its nits stay as they are: a directory spelled two ways, such as relative and
  absolute, keeps two programs; a directory named as the program makes every run
  link in the temporary directory; and the digest leaves out environment variables
  that steer the C compiler, such as `SDKROOT`, which `--no-cache` or deleting the
  cache covers. The ergonomics review led to the README and help saying that
  switching `--release` or the C compiler links again, and that each current
  directory has its own cache.
  Time (Apple M4, macOS): for a one-test suite, a repeated run takes 0.02 to 0.04 s
  with its kept program, and 0.27 to 0.32 s with `--no-cache`; for
  `test_asserts.brp`, with 24.7 MB of C, 4.3 s and 7.7 s. The run that links into
  the cache takes as long as one with `--no-cache`, so hashing the C costs little.
  Cost (`self-compile-cost ff965b13f 66f8ea3b7 --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, the same allocations and peak heap, and -0.10%
  instructions; on own source, +0.57% allocations, +0.45% peak heap and +0.63%
  instructions.
  `src/` gained 405 lines and lost 75, so 330 net, over the figure of 200, which came
  from comparing with other landings. The growth audit: in `launch.brp`, 86 lines
  link into the cache under the run's own name, rename and remove the older
  programs; 52 apply the fault rule and the check for Ctrl-C; 47 name the program
  by its digest; about 40 split linking from starting, which both the kept and the
  temporary paths use; and 35 are imports, records and fields. `test_command.brp`
  gained 72: 45 for the place in `.blorp-cache` and its `.gitignore`, 10 for
  `--no-cache`, and the rest for help and fields. Each part is a case that the plan
  or a review asked for, and no simpler form was found, so the figure is corrected
  to 330.

- **Landing 11** (done) opens a user module's `private` and `private_create`
  declarations to a test file. It differs from revision 9 in where the roles live.
  The plan put a `PrivateAccess` record in each checking context; every context
  that asks already holds the namespace, so the namespace keeps each module's role
  instead, and [Code](#code) now shows that. A qualified name asks once per import:
  the alias records whether it opens privates (`AliasedModule.opens_private`), which
  also serves `resolve_trait`, a query that cannot report a fault. A module the
  namespace does not know is a compiler fault (`UnknownModuleRole`), as is a union
  that the inventory does not know (`InvalidUnionInventory`). Each variant records,
  when it enters a scope, whether its union is a resource; the checker asks the
  inventory once per union (`opens_private_variants`), and `visible_variants` takes
  the answer. A test file gets `round_half is private to ./billing` for a private
  method it did not import, with help that repeats its own import line, as in
  `import it by name, as in ./billing as billing: round_half`; an ordinary module
  keeps its message. A test file cannot write `./billing: Order methods` for a type
  of that same module ("not independently visible"), so the case that only public
  methods come with a type is tested through `./billing: Int methods`.
  The suite `test_private_access.brp` has 25 programs. On `a8444a8ab`, 10 of the
  first 16 failed. Opening user modules to each other failed 6 closed cases, and
  ignoring the resource flag in the namespace or in the checker each failed the
  resource case.
  The reviews found no blocker. The soundness review asked for four more closed
  cases, now tested: a package's private declaration, a name a module imports but
  does not declare, the methods that come with a type, and `testing.passed`. The
  ergonomics review asked for the import line in the help and for the README to
  cover a private trait's methods and the alias form. Its third request, the
  message for a private trait's method that was not imported, cost 51 lines and
  was moved to [Later](#later): it shows only when the type was not imported, and
  there a public trait's method gets the same generic message.
  Cost (`self-compile-cost a8444a8ab 90d120e92 --rounds 3`, Apple M4, macOS; the
  landing commit has the same tree): on fixed input, identical C, +1 allocation
  (the list of roles), the same peak heap and -0.13% instructions (+0.13% in an
  earlier run, so noise); on own source, +0.21% allocations, +0.17% peak heap and
  +0.36% instructions. `src/` gained 616 lines and lost 232, so 384 net, under the
  figure of 400.
- **Landing 12** (done) brought three things the language server lacked in a
  test file. The word `test` had no colour: the parser now records its span
  (`ParsedFunction.test_keyword: Option[Span]` replaces `for_tests: Bool`), and
  the tokens colour it as they colour `first`. Completion offered neither
  `assert` nor `test`. A probe's hole is now checked as an `assert` written there
  would be, so `may_assert` comes from the checker's own rule, and `assert` is
  offered only where one would be accepted. `test` is offered with the other
  words that start a declaration. There was no outline for any file.
  `textDocument/documentSymbol` now answers a flat list of the root's functions,
  types, constants and tests, a test named by its description and paired with
  assembly's `FileTest`, never by the shape of its made-up name. It is answered
  from the last analysis that checked, through the line map.
  Two calls were the coordinator's. The outline is for every file, since the
  server had none, and it lists nothing inside a declaration until extents are
  recorded. `fixed`, `private_create` and `@tail_recursive` stay uncoloured and
  unoffered in every file, and the declaration words are offered in bodies too;
  both are `LSP_PLAN.md` follow-ups.
  On `08df46169`, 13 of the new and changed cases failed. The soundness review
  compared 67 probe positions with the base compiler and found no lost local,
  and at 41 statement starts found `assert` offered exactly where a written one
  is accepted. Dropping the span from the tokens, offering `assert` everywhere,
  listing no tests, or skipping the line map each failed only its own tests.
  The reviews found no blocker. Their fixes: a README sentence split, the
  outline's test lookup moved into a helper, and `x = ¦` pinned as a place with
  no `assert`.
  Cost (`self-compile-cost 08df46169 49b99d4bf --rounds 3`, Apple M4, macOS): on
  fixed input, identical C, the same allocations, +0.052% peak heap and -0.23%
  instructions; on own source, +0.21% allocations, +0.20% peak heap and +0.20%
  instructions. The peak heap is 32 bytes more for each of 4,363 parsed
  functions, the inline `Option[Span]`. The coordinator raised this landing's
  fixed-input peak-heap ceiling from +0.05% to +0.06% as a routine correction
  (2026-12-18): the C and allocations are unchanged, and boxing the span to move
  the figure would bend the design to the layout. `src/` gained 312 lines and
  lost 69, so 243 net, under the figure of 300.
- **Before landing 13** (done), `debug.to_string`, and so a failed `assert`,
  shows a `Dict` as its literal, `{"a" => 1}`, not its hash table. `dict.brp`'s
  private `debug_text` writes it. Checking finds it with the functions a Dict
  literal calls, and reaches its body from any `debug.log` or `debug.to_string`,
  since a generic call may be given a Dict. Every compile reads the function:
  the terminal fixture measures 140,162 allocations, under its ceiling of 144,300
  since `list.slice` (on `08df46169` it needed 144,522).
  Cost (`self-compile-cost 6e5fe2113 0a26c204e --rounds 3 --fixed-input
  candidate`, Apple M4, macOS; the candidate needs its own library, and the
  landing commit has the same `src/`): on fixed input, identical C, +608
  allocations (+0.0031%, the body of `debug_text`, which the compiler's own
  `debug.to_string` in `assemble.brp` now reaches), the same peak heap and
  +0.097% instructions (-0.28% on `9ddec4651`, so noise); on own source, +0.036%
  allocations, +0.020% peak heap and -0.042% instructions. Keith accepted these
  allocations (2026-12-18): skipping the body where no Dict can reach a debug
  call would take a walk of field types only to move this figure. `src/` gained
  83 lines and lost 26, so 57 net.

- **Landing 13a** (done) made the driver run test files and added the
  converter. `is_test_source` accepts `test_*.brp` and `*.test.brp`, so the check
  that every suite is listed covers both. Each component program now runs with
  `--blorp-test DIR/report 0 verbose`, after the last run's report is removed,
  since the runtime appends to it. A crash or timeout reads the report with
  `read_report` from `src/test/directory_end.brp` and adds the test that started
  and did not finish: `all_suites: killed by signal 11, in FILE:L:C "name"`. The
  per-program `N passed, M failed` line is no longer printed; the driver's own
  totals and the exit status are unchanged. `blorp/scripts/migrate-test-files`
  converts a suite: `git mv` to `NAME.test.brp`, one `test` or `pure test` per
  case, the `COMPONENT_SOURCES` entry renamed, the file formatted. A case's
  function is written inline when it is declared in the file, takes nothing,
  returns `Bool`, is used once and has no `?=`; its last line becomes `assert e`,
  inside a final `allow`, `disallow` or `mock` block if it ends in one. A function
  that ends in a `match` stays, as `assert test_x()`. A file is refused, and left
  as it was, when another file imports it, `TestSuite` is used beyond `TESTS`, or
  a kept function holds a `mock` block. `test_utils/` and `test_doc/` were the
  pilot: 50 cases before and after, a broken case failing both ways, and a crash
  naming its test. Over the other suites the converter writes four cases in
  five inline. The review found no blocker; its fixes made each file
  all-or-nothing, taught the scanner Char literals, kept trailing comments with
  their case and updated the docs that named only `test_*.brp`. No `src/` file
  changed, so there is no cost to measure.
- **Landing 13b** (done) converted 347 suites with the script, 3,919 cases, of
  which 3,129 are written inline. First the lexer and emit suites' shared helpers
  moved into plain modules, `test_lex/traces.brp` and `test_emit/emission.brp`,
  since a test file cannot be imported. Each file's case count before equals its
  passing tests after, and the component run passes all 4,054 cases, with
  no failure and no leak. The script refused six suites, which 13c and 13d
  convert by hand: three use `TestSuite` beyond `TESTS` and three keep a
  function with a `mock` block.
- **Landing 13c** (done) lets only a `test`, a `test func` that is not `pure`,
  and the function values inside them hold `mock`, in every build.
  `place_may_mock` decides from the place alone, so `blorp compile --test-suite`,
  `blorp test`, the editor and completion agree. `suites_may_mock` is gone, and
  so is the editor's guess at a `TESTS` suite from the spellings `TESTS`,
  `TestSuite` and `test` (`root_declares_test_suite`). The leak was an ordinary
  function of an imported module, which a build for tests let `mock`.
  `mock_fs.brp`'s three loaders became `test func`s, and so did the functions
  in 14 files that call them and could not be written inline. The three suites
  the script refused for a `mock` block, and `test_lsp`'s mock suite, were
  converted by hand, and the mock tests' embedded programs became test files.
  New cases refuse `mock` in an ordinary function of the root test file and of
  an imported module, in an impl method, in a trait's default method and in a
  lambda inside an ordinary function, each through `check` and `analyze`. A
  method is now refused before its mock target is read, so `mock id[Self]`
  cannot be written: two cases went, and `first_parameter_written` no longer
  looks for `Self`. The library and package helps say "a `test` or a
  `test func`". The review found no blocker; its fixes pinned those places and
  removed the dead `Self` arm. Cost (`self-compile-cost 707fb02e8 977cc295d
  --rounds 3`, Apple M4, macOS): on fixed input, identical C, the same
  allocations and peak heap, and -0.01% instructions; on own source, -0.04%
  allocations, -0.03% peak heap and -0.10% instructions. `src/` gained 18 lines
  and lost 90.
- **Landing 13d** (done) removed `TESTS` suites. `blorp compile --test-suite`
  takes test files only, and refuses any other root with "this file has no
  tests" and the help "name it X.test.brp and write tests in it, such as
  `test "adds two numbers":`". `TESTS` is an ordinary name: `root_tests` no
  longer looks for it, and `suite_tests`, the `<suite N>.TESTS` access and "a
  test file cannot declare TESTS" are gone. So is the permission pass's search
  through the constants a made-up entry reads (`pinpoint_suite_callback_error`),
  since a test is its own function with its own spans. `standard_library/test.brp`
  became `test/driver/suites.brp`, the driver's runner for its e2e cases; three
  fixture programs that compile against a copied library get it as a library
  module (`SUITES_SOURCE` in `harness.brp`). The last two suites were converted
  by hand. The `TESTS` fixtures and embedded programs became test files, or went
  where they checked only `TESTS`. The driver selects only `*.test.brp`, and skips
  `fixtures` folders, whose test files e2e cases build. `--test-suite` has a
  README section of its own in place of "Suites", and `migrate-test-files` is
  deleted. The review found no blocker; its fixes restored that description and
  named test files in the load message. Cost (`self-compile-cost f6538f2e1
  d60f47fe8 --rounds 3`, Apple M4, macOS): on fixed input, identical C, the same
  allocations and peak heap, and -0.01% instructions; on own source, -0.21%
  allocations, -0.17% peak heap and -0.26% instructions. `src/` gained 30 lines
  and lost 290, and the standard library lost 129.
- **After landing 13** (done), a test file records no name use that its source
  does not spell. Assembly writes the return type of each test's function,
  `Result[Void, testing.TestFailure]`, and the value it passes with, `Ok(void)`,
  and checking recorded those five names at the compiler's span; 13d had weakened
  the name-uses test to allow them. Checking now reads `ProgramTests.functions`,
  assembly's record of those functions, by identity: their signatures record no
  use, as the synthesized entry's did not, and a test's last value records none
  (`CheckedTest.assembled_tail`). A `test func` writes the same names and keeps
  them. The language server's references already left out spans in no file, so
  what an editor shows does not change. Cost (`self-compile-cost 8a4f7f5b6
  64792710f --rounds 3`, Apple M4, macOS): on fixed input, identical C, the same
  allocations and peak heap, and -0.03% instructions; on own source, +0.02%
  allocations, +0.01% peak heap and +0.09% instructions. Both compilers
  compiling `test_check`'s 82 test files, about 1,080 tests, as one program:
  identical C, the same allocations, 33 more bytes of peak heap and +0.05%
  instructions (median of 3), so looking each function up in the list of tests'
  functions costs nothing measurable. `src/` gained 39 lines and lost 5.

**Landing 13 in more detail.**

- 349 files under `test/` hold a `TESTS` suite. They move one directory at a
  time, since each directory is one program, and `test_parse.brp` becomes
  `parse.test.brp`. A script turns each registered case into a declaration,
  starting from T5b's `build/candidates-2026-12-10/t5b/tools/test_cases.py` in
  the main checkout. Better failure messages come later, as people edit.
- The driver stays, with its shards, sanitizer builds, `-Werror` flags and e2e
  cases. It builds test files through `blorp compile --test-suite`, starts each
  program with a report and no numbers, and reads the report, so a crash in CI
  names its test. `blorp test` does not replace it: one shard took 177–226 s
  where four took 93–107 s (T5b's baseline).
- The driver's check that every test file belongs to a suite recognizes only
  `test_*.brp` (`is_test_source` in `selection.brp`). It changes with the first
  directory. Otherwise a renamed file would silently stop running.
- The driver's e2e cases are `TestSuite` values built at run time. They keep the
  small runner in `test.brp`, which moves to `test/driver/`.
- `mock_fs.brp` becomes a `test func` after its last caller has moved, since an
  ordinary function may not call one. Then the rule that ordinary functions may
  use `mock` in a test build goes, with the `TESTS` guess in `check.brp`.

### Ceilings

The line figures of landings 6 to 14 come from comparing with other landings, not
from compiled code, so each is a trigger for a growth audit (`AGENTS.md`). They may
be far too low: `mock` was estimated at 2,500 lines and needed 5,700.

Landings 4 and 5 have ceilings from a trial build (2026-12-15, on a local branch
that never lands). It runs `assert_loop.brp` and `hybrid.brp` written with real
`test` and `assert`, and it needed no change after `check`. `src/` gained 1,594
lines and lost 93, so 1,501 net, of which about 280 are for nested asserts:

| Landing | Estimate | In the trial, net | Not in the trial, estimated | Ceiling, net |
| ---: | ---: | ---: | ---: | ---: |
| 4 | 1,200 | 1,220 | 200 | 1,500 |
| 5 | 400 | 280 | 100 | 450 |

The trial leaves out of landing 4 the rows of [Error messages](#error-messages)
for unused values, `private` and `@tail_recursive` tests, `assert x = 3`, `and`,
tuples and imports of test files; paths as the command line wrote them; the
location of a failure that has none; a line table; and the filter that keeps the
made-up names out of completion. It leaves out of landing 5 the `where` line and
the 200-character cut.

Cost (`self-compile-cost bae344d34 7490cd1b3 --rounds 5`, Apple M4, macOS): on
fixed input, identical C, +0.023% allocations, +0.001% peak heap and +0.03%
instructions; on own source, +1.34%, +0.44% and +1.46%.

For every landing:

- Fixed input: at most +0.05% allocations and peak heap, at most +0.40%
  instructions, and identical C.
- Own source: reported. `blorp run` cost +1.05% allocations for 380 lines, so
  expect roughly +0.3% for each 100 lines. More than twice that is investigated.

## Testing

Each landing starts with a failing test and adds both accepted and rejected
programs, with exact messages. Suites live where `blorp/AGENTS.md` puts them:
`test/test_test/` mirrors `src/test/`, and the command as a user runs it is in
`test/test_main/cli.brp`, as for every command. Landings
4 to 6, 10 and 11 update the README and `grammar.ebnf`, and add their rows of
[Error messages](#error-messages).

| Landing | What its tests must show |
| ---: | --- |
| 1 | Ctrl-C while a slow C compiler runs: the compiler is gone, the directory is gone, and `blorp` ended by `SIGINT` |
| 2 | Pass, fail, leak, crash, compile error, missing `cc` and failing `cc` each give their status; nothing is left under the temporary directory; a clean run prints no leak line |
| 3 | The whole suite passes with identical C |
| 4 | `assert` first, middle and last, and inside a top-level `allow` and `mock`; a failure inside `mock` restores the real function; each side evaluated once; `UInt8` and `[]` beside a literal; an unused value on the last line, and in a lambda; `for test in tests`; `testing` without an import, and the error for reusing its name; formatting twice changes nothing |
| 5 | `assert` in `if`, `match`, `for`, `while` with `continue`, and loops inside them; in an `allow` and a `mock` inside a loop, with the real function restored after a failure; in the last `if` of a body; each rejected position, also with a loop in between; the locals of a condition, each once, cut, and as they were before the message ran |
| 6 | `?=` in a test is refused in its body, in an `allow` or `mock`, in a branch and in a loop; a function beside it keeps `?=`, and a loop in it keeps `break` |
| 10, `?=` | Each error type; `Result` and `Option`; an annotation that decides nothing and one that the right side needed; a helper's own location is kept; inside `mock` and `allow`; annotated `?=` in ordinary functions is unchanged |
| 7 | A directory that fails to compile does not stop the others; a filter that matches nothing exits 1; a file path runs that file alone |
| 8 | A stack overflow, a pure endless loop and a blocked read are each named; tests before them are counted and those after are "not run"; the next directory runs; the terminal is restored; a report that cannot be written gives 3 and blames no test |
| 9 | A counting C compiler runs 0 times on an unchanged second run, and again after a change of code, flag or `cc -v`; a missing, truncated or unrunnable program and a read-only directory all still pass; two runs at once both pass; a damaged program is removed, so the run after keeps a new one; Ctrl-C during the first launch ends the run |
| 10 | A production call, method call, function value and constant are each rejected; a test calls a helper both ways, declared beside it, imported by name and brought by a type; a helper that clashes with a production method gives today's error, and a private one does not clash; production completion and method lists leave helpers out; the helper adds no C to an application; a module with a mocking `test func` opens without errors in the language server; a resource and a scoped function in a condition are left out of the `where` line |
| 11 | Each kind of private declaration opens, through each row of the table under [Private access](#private-access); each closed case has a failing program, with `ResourceMatchedOutsideModule`'s message for a `match` on a resource union |
| 12 | The existing LSP suites, with a test file open |
| 13 | For each directory, the same number of cases before and after, and one broken case that fails in both |
| 14 | A failure points into the original file; private names stay closed; a malformed header is an error |

Prove each oracle by breaking the code it protects. For landing 9, make the
digest ignore the C and watch the code-change test fail.

## Risks

- **Landing 4 is large.** Syntax, formatter, checker and runner only make sense
  together. The spike tests the uncertain part first.
- **A test that starts a process.** The limit kills the test program, not the
  processes it started, because `process.capture` cleans up from inside that
  program. Such a process can outlive `blorp test` and hold a CI pipe open.
- **Tests that handle signals.** A program that can reach
  `wait_for_termination` records the first Ctrl-C instead of ending, so
  `blorp test` continues after it. A test that calls `terminal.exit_interrupted`
  looks like Ctrl-C. Such tests belong in a directory of their own.
- **Ctrl-Z.** The limit counts time while the program is stopped, so a test
  continued after the limit is ended at once.
- **Work nearby.** `MANIFEST_PERMISSIONS_PLAN.md` plans a module
  `_test_output.brp` for runner output. Whichever plan lands second uses the
  first one's module. T5c, the loader's pure core, shares no code with this plan
  except the code that assigns module roles.

## Not in this plan

Watch mode, coverage, benchmarks, fuzzing, snapshot files, tests inside ordinary
`.brp` files outside doctests, JSON output, one process for each test, Windows,
and moving the e2e driver onto `blorp test`.

## Later

**The variables of a loop in a failure.** The `where` line shows the locals that
the condition names. After `got = tax(cents, rate)` in a loop, `assert got == want`
names neither `cents` nor `rate`, so the failure does not say which case it was
unless the message does. Showing the variables of every loop around the `assert`
would say it, and would make other failures longer. Decide it from real tests,
once suites have moved (landing 13).

**Parallel pure tests.** `pure test` says which tests may run together, so T5b
needs no `PureTest` or `ImpureTest` type. But T5b's spike measured about 1 s
saved for Blorp's suite, because 64.9 of its 72.1 s are in impure tests. Keith
approved T5b only together with T5c, which makes many of those pure (D12 of
`TEST_SPEED_PLAN.md`). It also needs a rule for a crash among tests that run
together, and a report that pure code can write to.

**A trait's methods through its type or bound.** With a type imported, its
trait implementations bring their methods; without it, as after `./billing: make`,
and on a bound `[t: Priced]`, a trait's method must be imported by name, for a
public trait as for a private one, and the message is the generic "no method
price for Order is in scope". Landing 11 left a private-only message out for that
reason. Decide one rule for both.

**Private variants that share a spelling.** In a test file, two private variants
spelled `Heads` in two unions of one module give `Heads is private to module
./billing` for a bare selection and "unknown constructor pattern" for
`billing.Heads` as a pattern, though `Coin.Heads` works. Report them as several
public variants are reported, naming each union. The older wording also differs:
"private to ./billing" for a function, "private to module ./billing" for a
variant.

**Running only the affected tests.** A goal, and an option when it comes (K1).
Revision 5 planned a manifest of source files, a hash of each test's call
graph, and a store of results. No landing here builds them, for three reasons:

- The kept program already saves the link and the first run, which are 250 of the
  275 ms. Running the small suite again costs a few milliseconds.
- A build of only the affected tests is a new program, so it pays the link and
  the first run that it was meant to avoid.
- An error in that hash would leave out a test that should have run.

It becomes worth building when running the tests, not linking them, is the slow
part. Its design then keeps three rules:

- `blorp test` without the option runs every selected test.
- A test that was left out is counted as not run, never as passed.
- When it is unclear whether a test is affected, the test runs.

The cheapest first step leaves out a directory's pure tests when the same program
has passed them before. It keeps the linked program, and needs no call graph.
It should come with a measurement from a project that needs it.

## Decisions

**Settled by Keith, 2026-12-14.**

| # | Decision |
| --- | --- |
| D1 | `test` is a contextual word |
| D2 | The library module is `testing`; `test.brp` retires after the migration |
| D3 | `[private] [pure] test func`, in any user module |
| D4 | Failures are values; `?=` takes any `Result` or `Option` in a test (K7: only in a `test func`); `assert`; a small `testing` |
| D5 | `testing` is available in test files and doctests without an import |
| D6 | Test files may use `private` and `private_create` items of user modules |
| D7 | A doctest receives its module and the public declaration that follows |
| D8 | `blorp test` itself stays single-threaded |
| D9 | `.blorp-cache` for `blorp test` |

**Settled by Keith, 2026-12-15.** Each changes one of the decisions above or an
older plan's, or adds a mechanism, which `blorp/AGENTS.md` asks him to approve. He
approved K2 to K6 as proposed.

- **K1. Running only the affected tests is a goal.** The proposal was to leave it
  out (revision 5's phases 3 and 4, with `--affected`, `--since`, `--rerun` and the
  hermeticity classes). Keith: "That's something we can aspire to or make
  optional." This plan reads that as: no landing below builds it, and when it is
  built the user asks for it. [Later](#later) says when it is worth building and
  which rules it keeps.
- **K2. A crashed or stopped test is a failed test, so `blorp test` exits 1.** R5
  of `RUN_AND_TEST_PLAN.md` gives `128 + signal`. That fits one program, but here
  other directories run after the crash, and the message names the signal.
- **K3. New mechanisms:** the report file, the two builtins behind it, a default
  limit of 60 seconds for each test, and `BLORP_LEAK_CHECK=quiet`. Without the
  report a crash cannot be named.
- **K4. A smaller cache than D9 approved:** the newest program for each
  directory, with no index, eviction, stored results, `--cache-dir` or
  `--clean-cache`. It keeps D9's repair of damaged files and its fallback.
- **K5. A test body has no result value.** D4 let a body end in a
  `Result[Void, TestFailure]`. Writing `assert` before that line does the same,
  and then no last line can pass unchecked.
- **K6. Pure tests do not run in parallel yet.** D8 expected it inside the test
  program. This waits for T5c, as D12 of `TEST_SPEED_PLAN.md` already says, and
  then uses `pure test` in place of D13's `PureTest` and `ImpureTest`.

**Settled by Keith, 2026-12-16.**

- **K7. `?=` works in a `test func`, not in a plain `test`.** D4 gave it to both.
  Keith: "?= should only work in test functions; not a plain `test`." So `?=` always
  returns from the function it stands in. The cost: a test that needs a value out of
  a `Result` uses `match` or a helper.

- **K8. A `test func` can be called as a method.** The plan had proposed that it
  could not, so that a helper never clashes with a production method. Keith:
  "Seems like method syntax would be less confusing to users -- not having to be
  aware of some arcane rule." So it has no rule of its own, in calls or clashes.

One detail of D3 changed, as Keith agreed on 2026-12-16: the second check against
production use sits at the end of `check`, not in `verify`.

## Handback

For each landing, return the commit, the evidence for its row under
[Testing](#testing), the cost measurement, and the line counts for source and
tests. Stop and ask if a landing needs a change after `check` that this plan does
not name, passes its line figure, or meets a rule here that proves ambiguous.
