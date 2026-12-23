# Generated C: bloat and readability in `emit`

**Status:** planned and measured on 2026-12-22 at `098049cec`. Landing 1
(a function only constant initializers reach is not emitted) was rejected by
the coordinator on its numbers and is not landed; it stays on branch
`claude/generated-c-bloat-db6a12` (`41d2d1ac5`). Landing 2a (no `(void)x;`,
one warning pragma around the function bodies) landed as `4c435761c`. Landing
4 (a String literal's bytes as a C string literal) landed as `0b04068fb`.
Landing 2c (a decision node that only enters an arm is not written) landed as
`5161ed29f`. Landing 2d (a loop falls into its labels) landed as `5cf942213`.
Landing 3 (a line for each operation) landed as `ff3b321df`. Landing 2b (no
parameter copies) is this commit. `static` on every function is held for Keith.
Landing 5 is not started. Six questions wait for Keith.

## Problem

`emit` writes the C of the compiler's own build, and the C is larger and
harder to read than it needs to be. The compiler compiled by itself
(`blorp compile blorp/src/main.brp`, a stage-2 file) is 46,896,222 bytes in
23,026 lines. The longest line is 3,868,533 bytes: every function is one
line. It holds 7,386 functions.

To reproduce, from a worktree:

```bash
make -C blorp compiler
blorp/build/blorp compile blorp/src/main.brp --library-root blorp/standard_library -o /tmp/self.c
```

Seven things in that C were read by hand and then counted:

| # | What | Count in the baseline C | Bytes |
|---|---|---|---|
| 1 | One line per function | 23,026 lines | longest line 3.9 MB |
| 2 | `(void)x;` after every binding | 213,142 | 3,814,257 (8.1%) |
| 3 | Decision nodes that only `goto` an arm | 23,896 | 1,376,611 (2.9%) |
| 3 | A parameter copied to a first local | 17,147 | 1,021,204 (2.2%) |
| 3 | A trailing `goto break;` before `break:;` | 2,379 | 107,286 (0.2%) |
| 4 | Text as decimal byte arrays | 8,232 strings of at most 4,095 bytes | 1.78 MB of C for 394 KB of text |
| 5 | Helpers nothing calls | 2,751 functions | see Landing 5 |
| 6 | A function only a folded constant's initializer calls | 18 in this source | 0.1% |

The loop snapshots (6,268 sites, 254 KB), transfer locals (15,680) and join
`done` labels (14,360) are smaller or needed, and are not proposed for removal.

## What decides the order

Each candidate was measured as a what-if on the baseline C before any code
was written. The measure is the instructions the C compiler retires compiling
the file (`clang -cc1`, found with `clang -### ...` and run under
`/usr/bin/time -l`), because user seconds on a machine at load 7 to 50 are
not evidence: an earlier round of this plan read `static` as a 12 to 15%
`-O2` compile-time gain from seconds, and the instruction counts say the
opposite. Even instructions drift with load: the same baseline file measured
538.95, 541.72, 549.69 and 551.71 G at `-O2` in four runs, so a difference
under 2% between runs is noise, and the rows that matter were rerun side by
side. Apple clang 21, arm64, `-std=c11 -Wall -Wextra -pedantic
-fstack-check`; the rows marked `-w` add `-w`, because a what-if that
removes `(void)x;` otherwise spends its time printing warnings.

| What-if | C bytes | `-O0` compile (G instr.) | `-O2` compile (G instr.) | Binary `-O2` |
|---|---|---|---|---|
| baseline | 46.90 MB | 113.33 | 538.95 to 551.71 (four runs) | 10,848,728 |
| reach only (Landing 1) | 46.86 MB | 113.61 (+0.2%) | 549.65, base 551.71 beside it (-0.4%) | 10,828,168 (-0.2%) |
| `blorp_f_N` `static` | 47.0 MB | 104.03, base 103.80 (`-w`) | 607.42, base 549.69 beside it (+10.5%) | 10,040,976 (-7.5%) |
| reach and `blorp_f_N` `static` | 46.96 MB | 112.79 (-0.5%) | 606.24, same batch (+10.3%) | 10,041,224 (-7.4%) |
| every function `static` (`-w`) | 47.15 MB | 100.67 (-3.0%) | 585.33, base 541.72 (+8.1%) | 8,360,704 (-23%) |
| no `(void)x;` (`-w`) | 43.08 MB (-8.1%) | 100.17 (-3.5%) | 532.26, base 541.72 (noise) | same |
| a newline per statement (`-w`) | 48.09 MB (+2.5%), 1,217,508 lines | 103.15 (-0.6%) | not measured | same |
| strings of at most 4,095 bytes as literals (`-w`) | 45.90 MB (-2.1%) | 99.08 (-4.5%) | not measured | same |

The `-w` rows' baseline is 103.80 G at `-O0` and 541.72 G at `-O2`.

Reading the table:

- `static` on `blorp_f_N` gives a smaller binary and costs `-O2` compile
  time: the C compiler inlines every single-caller function it can now see
  is internal, and the inlined functions are large. It changes nothing at
  `-O0`. The compiler's own run time is unchanged by it: 23.6 and 24.0
  billion instructions for the base's `-O2` build against 23.7 and 23.3 for the
  `static` one (a repeat spread of 1.7%). So `static` is a trade of compile
  time for binary size, not a win, and it is Landing 1b below.
- Voids and string literals save C bytes and `-O0` time; voids do almost
  nothing for `-O2`.
- A newline per statement costs 2.5% of bytes and no compile time.
- A 4,095-byte limit applies: `-Woverlength-strings` under `-pedantic` is an
  error in CI for a longer literal (C11's minimum for an implementation), so
  only the 8,232 shorter strings can become literals. The 90 longer strings
  hold 1.44 MB of text and 5.03 MB of C, mostly embedded library files, and
  stay decimal arrays.

## Reachability belongs to `emit`, not `specialize` (rule 8)

*Landing 1 was rejected (see its section), so none of this is in the code. It
is kept for a later landing that needs the reachability walk.*

A function is dead only after `evaluate`: it exists because specialization
reached an instance a constant's initializer calls, and evaluation then ran
that initializer. Specialization cannot know it, since the evaluator runs
after it and needs its output. Emit already owns what the emitted program
needs (`program_inventory`, which skipped initializers and read constants
before this change), so the rule stays there. A separate prune phase would be
a new pipeline layer, which needs Keith's approval and renumbers the phases,
and would build a second program for emit to read.

One authority names a call's targets: `call_target_instances` in
[specialize.brp](../blorp/src/common/codegen/specialize/specialize.brp), which
`expression_steps` already walked to expand instances and which emit's
reachability now calls. A new call target is therefore added in one place.

Function numbers (`blorp_f_N`) are instance numbers. Dropping a function
leaves a gap; it does not renumber, so the labels of the C that is left do
not change.

## Landings

### Landing 1: functions only initializers reach are not emitted (rejected)

**Rejected on 2026-12-22 by the coordinator, not corrected.** Its gain is
negligible: -65,983 bytes of C (-0.14%), -0.2% binary and an `-O2` compile
change that is noise (under 2%). Its costs are permanent, paid on every
self-compile: +167 production lines over the +150 ceiling, +0.20% allocations
and +0.26% to +0.64% instructions. Nothing later depends on it: Landing 1b is
held and the 2,718 dead helpers of Landing 5 are a different set. The code
is kept on `claude/generated-c-bloat-db6a12` (`41d2d1ac5`), with its tests, so
the walk is there if Landing 5 or 1b ever needs it. The record, with the
measurements, is under Records.

Items 5 (the instance part) and 6.

**Owning code.**
[emit.brp](../blorp/src/common/codegen/emit/emit.brp): `reach` and `reached_program`
(`ProgramInventory.reached`), `program_inventory` and `emit_program`
(both function loops). The shared call-target authority is
`call_target_instances` in specialize.brp.

**Behaviour.** An instance is emitted unless some initializer reaches it and
no instance that is emitted does. An initializer reaches what it calls,
starts, or holds as a callable, and what a constant it reads holds. A
constant no emitted instance reads writes no static data (as before).

Why "reached only by initializers" and not "not reached from the entrypoint":
specialization roots the program at the entrypoint and every module
constant, so in a real program the two sets are equal; the compiler's own C
loses the same instances either way. The narrower rule keeps the synthetic
programs of the emit tests valid without a call from `main` to each helper
(a reach from the entrypoint alone fails 23 of them), and a function no
initializer reaches is always emitted. An edge the walk misses can still
drop a function an initializer also reaches, so `function_references` lists
every operation, and the walk's edges are the ones specialization itself
expands (`call_target_instances`). The entrypoint is a root of the second
pass because the C's `main` names it, and an initializer may call it.

**Before and after.** `ex.brp` (below) reads `LIMIT`, whose initializer calls
`seven`.

```blorp
pure func seven() -> Int:
    7

LIMIT: Int = seven()
```

```c
-- before
int64_t blorp_f_3(void);
/* ex.seven */ int64_t blorp_f_3(void){const int64_t blorp_vl_0=INT64_C(7);(void)blorp_vl_0;return blorp_vl_0;}

-- after: neither line exists, and the other functions keep their numbers
```

**Tests.** In constant_statics: a function only an initializer reaches is not
emitted; one an initializer and emitted code both reach is; the entrypoint an
initializer also calls is; a function an initializer calls and `main` holds as
a callable is; a function a read constant holds is, and one an unread constant
holds is not. `direct_builtin_calls` now uses its builtin from `main` as well,
since evaluation alone ran its constant's call. The direct C runtime suites
(seven) take `aggregates_without_constants` because `aggregate_runtime` now
needs the evaluated constants to know what is reached. The job arms of
`call_target_instances` (join, fibers, race, map, filter, simulate) share
specialization's own list, and the reviewer probed them by hand with
concurrent, parallel and mock programs; no new end-to-end fixture was added.

**Cost.** The walk reads every function's blocks. A first version built them
again in `reach`, a third time after own's pairing walk and the inventory's:
+166,886 allocations (+0.80%) on the fixed input, 100,442 of them in
`own.append_block`, 41,707 in `function_references` and 26,303 in
`call_target_instances`. The blocks are now built once, in `program_inventory`,
and `reach` and the inventory both read them; `reach` appends numbers
directly instead of mapping a list per call. That is +41,394 (+0.20%) and the
peak heap does not grow.

**Ceilings** (set from the compiled spike): production lines at most +150
(`emit.brp` and `specialize.brp` together); self-compile allocations and
retired instructions each within +0.5% of the base's; the compiler's `-O2`
and `-O0` compile instructions no more than the base's.

### Landing 1b: `static` on every function (held for Keith)

Item 5, second half. Every generated `blorp_f_N`, prototype and definition,
gets internal linkage in `append_signature`; each is called from the
emitted C, so `-Wunused-function` stays quiet, and the runtime's `main` and
named helpers are not instances. Spiked and measured, not landed:

| | base | with `blorp_f_N` `static` |
|---|---|---|
| binary at `-O2` | 10,848,728 | 10,041,224 (-7.4%) |
| `-O2` compile of the compiler's C, run side by side | 549.69 G instr. | 607.42 G (+10.5%); 606.24 G (+10.3%) with Landing 1 |
| `-O0` compile | 113.33 G | no change (112.79 G with Landing 1) |
| compiler self-compile at `-O2` | 23.6, 24.0 G instr. | 23.7, 23.3 G (within noise) |

`make test-compiler` and every release build link the compiler at `-O2`
(`TEST_COMPILER_FLAGS`), so the extra 10% is paid on each; the compiler runs no
faster. **Recommendation:** do not land it by itself. It pays for itself only
together with exact helpers (Landing 5), which `-Wunused-function` already
forces, and only if a 7% smaller binary matters more than the build time.
It is Keith's call.

### Landing 2: drop the scaffolding

Item 3. Four independent changes, each landed alone.

**2a: no `(void)x;`. Landed as `4c435761c`.** Owning code, all in emit.brp:
`append_regular_value`, `append_boolean`, `append_optional_value`,
`append_result_call`, `append_task_join`, `append_fiber_start`,
`append_list_construction` and `append_loop` (the snapshots) wrote
`(void)blorp_vl_N;` after a binding, and `append_input_uses` wrote one for
every join output and arm input. Of the 213,142 voids only 12,347 (5.8%)
guard a local nothing else reads, so the statement is almost always dead
weight. Two forms need no per-binding statement; the choice was made here:

- one `#pragma GCC diagnostic` pair around the generated function bodies,
  ignoring `-Wunused-variable` and `-Wunused-but-set-variable`; 2b adds
  `-Wunused-parameter` and 2d `-Wunused-label`. The runtime, the constants,
  the jobs and adapters and the wrapper stay checked. Clang 13 and later and
  GCC honour it (CI uses clang 18 or 21 and GCC 15).
- compute which locals nothing reads and keep a `(void)` for those. That needs
  a use set over about forty operation kinds in `emit`; a miss is an
  `-Werror` failure in CI, never a wrong program. It is the larger change for
  the same bytes.

**Chosen: the pragma.** The generated C is not read for warnings; the
diagnostics the pragma hides are the ones its own scaffolding was written to
silence. It is `FUNCTION_BODIES_BEGIN` and `FUNCTION_BODIES_END`, public
constants of emit.brp that `emit_program` writes around the function loop and
the tests name instead of repeating. The 7,236 `(void)` casts that remain in
the compiler's C are runtime helpers' unused parameters (`depth`, `value`) and
the results of calls whose value is dropped.

**Test.** `function_warnings.test.brp` checks that the pragma encloses the
function bodies and nothing else: the runtime and a constant's static object
come before it, the first body follows it at once, and the entrypoint follows
its end. That the warnings stay quiet is checked by every e2e program, which
the driver compiles under `-std=c11 -Wall -Wextra -Werror -pedantic` at
`-O0` to `-O3`; the compiler's own C was also compiled by GCC 13.3 at `-O0`
and `-O2` with `-Werror`. `managed_union` and `builtin_functions` pinned whole
expected C and now take out the guards and wrap the bodies in the constants.

Ceiling: production lines at most +30. Result: -18. Measured results are
under Records.

**2b: no parameter copies. Landed in this commit.** `ParameterDefinition(index)`
emitted `const T blorp_vl_N=blorp_p_<index>;`, a copy of every parameter into the
local its value is read by. The signature now names each parameter by the value
that defines it, so nothing copies it: `parameter_names` reads the names from the
function's top-level `ParameterDefinition`s (`defined_parameter`), which `verify`
proves are all there, defined once and in position order, and `append_function`
writes the operations without them (the `ParameterDefinition` arm of
`append_operation` is now an `InvalidOperationShape` error). The mock
trampoline passes the same names. `append_parameter_list` takes the names, so a
list shorter than the parameters is a `MissingParameterName` error, not a silent
default. `blorp_p_` stays in the guard walkers and the callable adapters, which
have no value to name their parameters after. The pragma gains
`-Wunused-parameter`, since a parameter nothing reads is now a parameter.

*Cost.* A parameter is no longer `const`: the copy was `const T`, and a
parameter is `T`. Nothing in the IR writes to a defined value, so no program
changes; the loss is the C compiler's check on an emitter bug that would. Adding
`const` to the definition's parameters costs 6 bytes on each of the 17,525
removed copies, 0.1 MB of the 0.72 MB saved (a prototype needs no top-level
`const`); it is a question for Keith, under question 5 below. Estimate: -1.0 MB (2.2%), and a
smaller frame at `-O0`, where each C local has its own stack slot
([STACK_FRAMES_PLAN.md](STACK_FRAMES_PLAN.md)). Ceiling: production lines at
most +40, raised to +49 (see below). Result: -1.79% of the C in +49 lines.
Measured results are under Records.

*Budget correction.* Production-line ceiling: old +40, new +49. The +40 came
from an uncompiled sketch that did not count the `MissingParameterName`
diagnostic, its message and the `names` argument, and 13 of the 49 lines are
comments and blanks; the change cuts the C by 1.8% with self-compile
allocations inside their +0.5% ceiling. A routine correction under the standing
budget delegation, approved by the coordinator 2026-12-23.

**2c: decision nodes jump straight to their target. Landed as `5161ed29f`.**
A node that is `own.EnterArm(edge)` with no edge operations and no arm inputs
only does `goto arm`. A private record `SelectionEmissionContext` (scope,
selection, arms) is built once in `append_selection`; `direct_arm` says which
arm a node enters for nothing but the jump, `append_jump_target` writes that
arm's label in its place, and the node loop skips such a node. The branches of
`c_selection_branch` and the selection's entry jump go through
`append_jump_target`. Estimate: -1.4 MB (2.9%). Ceiling: production lines at
most +60. Result: -3.6% of the C and 26,017 node labels fewer, in +49 lines.

**2d: a loop falls into its labels. Landed in this commit.** `append_loop` wrote
`goto header;header:{body}goto break;break:;`, each goto to the label that
follows it, so that both labels always had a lexical use. The pragma of 2a
needs no use, so both gotos go, with the `-Wunused-label` line added to the
pragma, and no "has a Break exit" fact is needed. A loop whose body always
breaks leaves its header unused; the e2e fixture `source_loops/exits.brp`
builds one under `-Werror`, and without the pragma line clang fails it with
"unused label". Estimate: -107 KB. Ceiling: net -4 production lines. Result:
-0.30% of the C, in -2 lines.

All four: self-compile allocations and instructions within +0.5%; the
fixpoint holds; the C compiler's warnings under the CI flags (`-std=c11 -Wall
-Wextra -Werror -pedantic`) stay at zero.

### Landing 3: a line for each operation. Landed as `ff3b321df`.

Item 1. The first sketch put a newline after every `;` and brace, at the 165
emitters that write a string ending in one, and measured +1.2 MB (+2.5%) and
1,217,508 lines. The lines can follow the IR instead, with a handful of sites:
`append_ownership_operations`, the one place a body's operations are joined,
puts each operation on a line; `append_selection` ends the entry `goto` and each
node, `append_selection_body` each arm, and `append_join` does not end `done:`
(the operation join does); `append_loop` ends the loop's block;
`append_function` puts the signature, the return and the closing brace on lines
of their own; and the prototype loop ends each prototype with one. The
statements of one operation (`const T x=...;retain(x);`) stay on its line. The
operation lines are joined by one `join("\n")` (`append_operation_lines`), not
by appending a newline to each operation's text, which cost 1.4% more
self-compile allocations. Ceiling: production lines at most +30. Result: +5,
and 384,678 lines for 23,385; the longest line left is a 333 KB static text.

The comment in `emit_program` said that one line per body kept Clang's
`-Wmisleading-indentation` check cheap. Measured on the compiler's own C, a
line per operation is better for both compilers: GCC 13 at `-O0` takes about a
third of the wall time, and clang `-O0` 4% fewer instructions (Records). The
cause on the GCC side was not isolated; the comment now says only what was
measured.

Several tests found a function by its line (`straight_line_arms.test.brp`,
`direct_builtin_calls.test.brp`): they now read from its label to the line
before the next label or the pragma that ends the bodies. A closing `}` line is
not a safe end, since a loop body that ends in a match leaves a bare `}` line
inside the function. `function_lines.test.brp` checks the layout itself.
`blorp/scripts/allocation-sites` reads the C as text and is unchanged. The
attribution tool's marker patcher replaces `append_ownership_operations`, so
its template puts the operations on their lines by calling
`append_operation_lines`.

### Landing 4: text as string literals

Item 4. Owning code in emit.brp: `append_static_string` (a String literal's
`BLORP_STATIC_STRING`), `append_byte_array` (an exact-bytes pattern's array) and
their shared `append_byte_initializer`, which writes `append_string_literal`
for at most `C11_STRING_LITERAL_LIMIT` (4,095) bytes and the old
`append_byte_list` beyond it. The macro already takes the initializer as
`__VA_ARGS__`, so a literal fits it unchanged, and an `unsigned char` array
can be initialized by a string literal.

The limit is C11's minimum for a literal, 4,095 characters: both `gcc` and
`clang` warn past it under `-pedantic` (`-Woverlength-strings`), measured with
4,095 and 4,096 bytes and with two adjacent literals that together pass it,
which warns as well. A longer text therefore stays a list.

The bytes: a printable ASCII byte is itself, a quote, a backslash and a
question mark have a backslash before them, and every other byte is a
three-digit octal escape. The question mark is the one that is not obvious:
strict `-std=c11` replaces a trigraph even inside a literal, so `"??/"` ends
the literal early (measured with clang, and the `??=` case is in the byte
test below). A three-digit octal cannot be extended by a digit that follows
it. A run of plain bytes is appended as one `byte_slice`, as
`debug_quote_constant` in evaluate.brp does, not byte by byte; an empty run is
skipped, because it can start inside a multi-byte character, where a slice is
None, and a non-empty one is all ASCII.

*The 90 long strings.* Of the compiler's own 8,321 String literals only 90 are
over the limit: the standard library's sources and the runtime's C text, which
the compiler embeds. They hold 5.0 MB of the 6.8 MB the decimal lists took, so
they stay the biggest single thing in the C (12%): Landing 4 touches the 1.8 MB
of the other 8,231. The runtime could take them as a literal if
`-Woverlength-strings` were ignored for the file; that is design question 5, and
it would save a further 3.5 MB (-8.5%) of C, estimated from the escaped
length and not measured.

Estimate: -1.0 MB (-2.1%) and `-O0` compile -4.5%, from the sketch. From the
compiled spike: -1.0 MB (-2.4%), `-O0` compile -4.3%, `-O2` -1.0%.
Ceiling: production lines at most +90, set from the compiled spike (the sketch
said +40 and left out the escape rules and their reasons: the correction is
the implementer's, from the spike, and is flagged to the coordinator),
self-compile allocations +0.5%. Result: +84 lines (emit.brp +99 -16,
runtime/string.brp +5 -4), about 40 of them comments.

### Landing 5: exact per-type helpers, then `static` on every helper

Item 5 (the helpers). 2,751 helpers nothing calls: 1,153 `blorp_union_dup_`,
748 `blorp_record_dup_`, 410 `blorp_list_repeat_`, 208 `blorp_list_length_`,
51 union drops, 43 list dups, 42 record drops, 37 `drop_at`, and callable and
runtime fragments. Making every function `static` gave a 23% smaller binary
(8,360,704 bytes) and `-O0` 3.0% cheaper to compile, and `-O2` costs more,
as in Landing 1b. The helpers must be emitted exactly (by what the program
calls) before they can be `static` under `-Werror`, because
`-Wunused-function` rejects an unused `static`. The record, union, list and
callable generators each emit a fixed set today, and the seven direct C
runtime suites call helpers by name. That is a refactor of the layout
generators, so it is a separate plan if Keith wants it. Not started.

## Emit functions each landing rewrites

The attribution tool's emit patcher replaces `append_ownership_operations` and
`append_ownership_operation` whole and needs their names and their
`(output, operation(s), ...)` parameters kept, so a landing that touches them
says so. `blorp/scripts/attribution/run --stage build --stage markers` runs
after each landing. Landing 2a is done; the others name the functions from the
owning code above. All are in [emit.brp](../blorp/src/common/codegen/emit/emit.brp) unless named.

| Landing | Rewritten or new |
|---|---|
| 1 (rejected) | on `claude/generated-c-bloat-db6a12`: new `reach`, `reached_program`, `function_references`; changed `program_inventory` and `emit_program` |
| 1b (held) | `append_signature` |
| 2a (done) | `append_regular_value`, `append_boolean`, `append_optional_value`, `append_result_call`, `append_task_join`, `append_fiber_start`, `append_list_construction`, `append_loop` (snapshots), `append_selection_body` and `append_join` (the removed `append_input_uses` call), the race switch in `append_race_start`, and `emit_program`, which writes `FUNCTION_BODIES_BEGIN` and `FUNCTION_BODIES_END` around the function loop. `append_ownership_operation(s)` are untouched. |
| 2b (done) | `append_operation` (the `ParameterDefinition` arm), `append_signature`, `c_parameters`, `append_parameter_list`, `append_guard_walker`, `append_mock_trampoline` and `append_function`; new `defined_parameter`, `parameter_names` and the `MissingParameterName` diagnostic |
| 2c (done) | `append_selection`, `c_selection_branch`, `append_selection_node`; new `SelectionEmissionContext`, `direct_arm`, `append_jump_target` |
| 2d (done) | `append_loop`, `FUNCTION_BODIES_BEGIN` |
| 3 (done) | `append_ownership_operations` (new `append_operation_lines`), `append_selection`, `append_selection_body`, `append_loop`, `append_function`, the mock trampoline and the prototype loop in `emit_program`; the attribution marker patcher |
| 4 (done) | `append_static_string`, `append_byte_array`; new `append_byte_initializer`, `append_string_literal`, `append_plain_run`, `literal_escape` and the byte constants; `append_byte_list` now writes its own braces. The macro in runtime/string.brp is unchanged |
| 5 | the record, union, list and callable helper generators |

## Design questions for Keith

Each is a decision about the language's C, not a mechanical change. None
is started.

**1. Names in the C.** Types are `struct blorp_u_7`, variants `blorp_v_7_3`, the
baseline C has 1,887 unions (5,547 variants) and 1,750 records, and nothing
says which is `Option[Int]`.

| Option | Cost | Effect |
|---|---|---|
| A. A comment on each type and variant definition, as functions have `/* module.function */` | +0.15 MB (about 3,600 comments of 40 bytes); no change to a name | the reader sees the type next to each `struct` |
| B. Readable suffixes (`blorp_u_7_Option_Int`) | every identifier grows; a generic like `Result[List[Dict[...]]]` needs a length cap and a collision rule; `allocation-sites` and attribution read names | readable in every use, not only at the definition |
| C. Nothing | 0 | as now |

Recommendation: A. It reuses the device functions already have and cannot
collide.

**2. `#line` back to the `.brp`.** Debuggers and profilers could then
show Blorp source. A `#line N "file"` per function is about 7,400 lines
(+0.3 MB); per statement is about 8 times that. Emit needs each definition's
span resolved to a path and line, which it has in `module_source` but does not
use today. Recommendation: per function if wanted at all; it does nothing for
a reader of the C.

**3. `switch` for multi-way tag tests.** A match on a union now tests
`if(tag==X)goto node;` in a chain (14,191 such tests in the baseline).
At `-O1` the C compiler rebuilds a jump table from the chain, and at `-O0`
nothing does, so the gain is for `-O0` run time and for the reader. A
`switch` changes the shape of the decision nodes (Landing 2c's threading
also touches it); a match on a String stays a linear `memcmp`.
Recommendation: not now; revisit after Landing 2c, when a node is one
statement and the choice is visible.

**4. `Bool`'s encoding.** `Bool` is `fixed union Bool: True False`
([_base.brp](../blorp/standard_library/_base.brp)), so `True` is variant 0, which is C
`0`, while the runtime's own flags use 1 for true (`blorp_list_get` returns 1
for found). A reader of the C, or a future `foreign func`, sees `0` for `True`.

| Option | Cost |
|---|---|
| A. Leave it, document it in the README's C conventions | none |
| B. Declare `Bool: False True` so `True` is 1 | one line in `_base.brp` and `builtins.brp:1849`, if nothing depends on the order of the variants in the declaration: needs a probe |
| C. Emit `Bool` as `uint8_t` with its own tags, whatever its declaration | a special case in the C types, the exception rule 14 says to avoid |

Recommendation: B if the probe finds no dependence on variant order, else A.

**5. Whether a pragma may silence warnings in generated code (Landings 2a and
4).** Landing 2a's pragma, around the function bodies, trades the
unused-variable diagnostics for 8% of the C. Landing 4 leaves 90 String
literals as decimal lists because they pass C's 4,095-character limit, 5.0 MB
of the C (12%). Adding `-Woverlength-strings` to the pragma would let them be
literals too, saving an estimated 3.5 MB (8.5%) more, and both compilers
accept a literal of any length; the limit is C11's minimum for a compiler to
support, as the 127 macro arguments the old list already passed were. The 90
are embedded library sources and runtime text; most are constants' statics,
which are outside the function bodies, so it would also need a pragma pair
around them. Recommended: the pragma for unused variables yes; the overlength
one yes, if Keith accepts relying on compilers' limits as the runtime already
does. This question is more mechanical than design, and is listed so Keith
sees it. Landing 2b adds a related choice: a parameter is no longer `const`
(the copy was). Keeping `const` costs 0.1 MB; recommended: leave it off, since
no value is written after its definition.

**6. `static` on every function (Landing 1b).** It shrinks the binary 7.4%
and costs the `-O2` compile of the compiler's C about 10%, as measured under
Landing 1b. Recommendation: not by itself; decide it with Landing 5, where
`-Wunused-function` makes exact helpers necessary anyway.

## Found, not done

- A `static` single-caller function that `-O2` inlines loses its own profile
  attribution; its callers carry the cost.
- The brief's `emit.brp:1089` `Ok("(void)")` is the empty parameter list of a
  C function, not the scaffolding; the scaffolding sites are listed under 2a.
- The `own.ownership_blocks` allocation cost and the copy-pasted helpers in the
  compiler (`byte_is`, `within`, `rendered`, `loop_exit_reads`) go to Keith as
  follow-ups from the coordinator, not to this plan.
- Items 7 to 10 of the review (names, `#line`, `switch`, `Bool`) are the design
  questions above.
- After 2c, 7,745 selections still start with `goto node;node:{`, the entry
  jump to the label that follows it (238,539 bytes, 0.6% of the C); 2d removes
  the same shape from loops. In those the entry node is the first one
  written, so skipping the jump when the entry is the first written node
  removes it; it is a candidate 2e, not started.
- The `edge.operations.is_empty()` clause of `direct_arm` has no test and no
  program reaches it: of the 15,143 nodes 2c still writes in the compiler's own
  C, every one assigns an arm input. It stays because `own` is free to put an
  ownership operation on an edge with no input, and a missing clause would
  drop it silently. A selection whose entry node is itself an `EnterArm` is
  likewise untested: a one-arm match on an Int or on a union compiles to no
  decision node at all.
- Nothing runs `attribution/run` automatically, so the permission-guards
  landing (`f2af0f37c`) broke its marker patcher unnoticed (`PushMocks`
  renamed `PushFrame`) until `e0ed5845c` fixed it. A gate that runs
  `--stage build --stage markers` would catch the next rename.
- `body_of`, `main_lines` and `definition` are three tests' ways to read one
  function's lines out of the C; a shared helper in `support/text_search` is a
  follow-up.

## Records

**Landing 1 (2026-12-22), rejected, `41d2d1ac5`**, from base `098049cec`. Host: Apple
M4, macOS 26.7.1, Apple clang 21, load 14 to 50 throughout. Raw samples:
`blorp/build/self-compile-cost` runs, not kept; the numbers below are copied
from the tool's reports.

*What it removes.* On the base compiler's own source, the new compiler writes
7,368 functions where the old one wrote 7,386: the 18 that only initializers
reach (`dict.empty` 2, `list.map` 6, `parse.BUILTIN_LABELS` lambda 3,
`tokens.TOKEN_LEGEND` lambda 2, `dict.dict`, `names.seeded_program_names`,
`names.seed_word`, `tokens.type_name`, `hex.byte_spellings`). The C goes from
46,896,222 to 46,830,239 bytes (-65,983, -0.14%) and 23,025 to 23,005 lines;
the longest line is unchanged at 3,868,533 bytes. The compiler's own new
source adds 7 functions, so compiling the landed source gives 7,375 functions
and 46,878,031 bytes. (The first draft counted 19; that was a different source
revision.)

*Cost*, base `098049cec` against the candidate, `self-compile-cost --rounds 3
--stage2` on `326b0521b`. That commit differs from the landed one in a pairing
of each function with its blocks (+8,238 allocations, counted below) and
comments:

| row | base | candidate | change |
|---|---|---|---|
| fixed input allocations | 20,912,396 | 20,953,790 | +0.198% |
| own source allocations | 20,912,396 | 20,978,137 | +0.314% |
| peak heap, fixed input | 332,586,391 | 332,475,345 | -0.03% |
| fixed input instructions, median of 3 | 23,227 M | 23,376 M | +0.64% |
| own source instructions, median of 3 | 23,230 M | 23,294 M | +0.27% |
| stage 2 (the same program in both) | 23,362 M | 23,328 M | -0.15% |

The landed source counts 20,962,027 allocations on the fixed input (+0.237%,
a diagnostics build at `-O0`; the tool's own figure for that commit was not
rerun). The instruction row is noisy: the three samples of one side differ by
up to 2%, and the stage 2 row, a program compared with itself, moves by 0.15%
in either direction between runs. A first version, which built the blocks a
third time, measured +0.80% allocations and +0.54% instructions, so the
instruction row did not move with the 0.6% allocations the fix removed. The
paired measure is steadier: the two compilers built at `-O1` and run in
alternation five times on the same input give +0.21% to +0.32%
(sum +0.26%) retired instructions; built at `-O2`, five pairs give -0.60% to
+1.29% (sum +0.11%). The tool's median row (+0.64%) is above the +0.5%
ceiling and its minimum-of-3 (+0.50%) is on it; both paired measures are
under it. The coordinator rejected the landing on these numbers together.

*Compile cost and size of the compiler's C* (the first version's C, which is
0.04% smaller than the landed one; CI flags, `-w` off): `-O0`
113.33 G instructions against 113.61 G (+0.2%); `-O2` 551.71 G against
549.65 G run side by side (-0.4%, noise). The `-O2` binary is 10,848,728
bytes against 10,829,272 (-0.2%). Zero warnings and errors at `-O1` with
`-std=c11 -Wall -Wextra -pedantic`.

*Fixpoint.* The seed-built compiler compiles the source to stage 1; stage 1
(`-O1`) compiles it to stage 2; stage 2 (`-O1`) compiles it to stage 3; stage 2
and stage 3 are byte-identical, on the landed source.

*Lines.* Production `emit.brp` +190 -28 and `specialize.brp` +25 -20: net
+167, over the +150 ceiling. Net code is +105 and comments and blank lines
+63. The reachability machinery is 150 lines of it (`ReachedProgram` 12,
`constant_functions` 31, `FunctionReferences` 7, `function_references` 27,
`reach` 44, `reached_program` 29, of which 30 are comments); the rest is the
inventory's use of it and `call_target_instances`. Growth came from the
review: the explicit variant list in `function_references` (a missed edge is an
undeclared function), the iterative `constant_functions`, and the second pass
that keeps the entrypoint and uncalled helpers. The coordinator rejected the landing on
these numbers together. Tests: +121 -25 (`constant_statics` +84 -10, `aggregates.brp`
+20, seven suites +-2 each, `direct_builtin_calls` +3 -1).

*Tests.* `make -C blorp test`: components, format-check and `test-e2e` (platform
and language, 1,377 passed, 0 failed) pass on the reviewed commit; one
`tcp_suite` case failed once (`blorp_tcp_connect` to a listener-less IPv6
port, a runtime-C test no emit change reaches) and passed in two reruns and in
the full e2e rerun. The emit suites (188) and the seven direct C runtime
suites (60) pass on the landed source. A first `make test` also timed out in
`test_check` (`mock.test.brp`) under load 50; it passed on rerun.

*Review.* code-reviewer: first round approve after six should-fixes, all fixed;
delta round approve after two plan-record should-fixes (this section) and three
nits, all applied.

*Attribution.* The markers stage failed on `main` at the time and was not part
of this gate; it was repaired afterwards (`66800e073`).

**Landing 2a (2026-12-22)**, base `01c8de157`, Apple M4, macOS 26.7.1, Apple
clang 21, load 7 to 10. The C is the compiler's own source compiled by the base
compiler and by the candidate.

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 45,534,814 | 41,784,356 | -3,750,458 (-8.2%) |
| lines | 22,957 | 22,962 | +5 (the four pragma lines and a newline) |
| longest line | 3,868,533 | 3,864,900 | -0.1% |
| functions | 7,409 | 7,409 | 0 |
| `(void)x;` statements | 209,672 | 0 | -3,750,624 bytes |
| `-O0` compile of the C, instructions | 106.65 G | 101.93 G | -4.4% |
| `-O2` compile, two runs each | 476.03 G, 474.53 G | 471.24 G, 471.13 G | -1.0%, -0.7% |
| `-O2` binary | 10,292,848 | 10,292,848 | 0 (same machine code) |
| self-compile allocations, fixed input | 20,773,164 | 20,773,164 | 0 |
| self-compile peak heap, fixed input | 281,418,332 | 277,888,132 | -1.25% |
| self-compile instructions, fixed input, median of 3 | 22,944 M | 22,826 M | -0.51% |
| self-compile instructions, own source, median of 3 | 22,954 M | 22,835 M | -0.52% |

The tool's stage 2 row (the same program in both) moves by +0.03%, the noise
floor. The compile-cost rows add `-Wall -Wextra -pedantic -fstack-check` to
`clang -cc1`. Production lines: `emit.brp` +37 -55, net -18, against a ceiling
of +30. Tests: `function_warnings` +57, `managed_union` +37 -58,
`builtin_functions` +9 -2, the driver list +1; the README gains a bullet.

*Gates.* Fixpoint: stage 2 and stage 3 are byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`.
GCC 13.3 in the Linux arm64 image compiles the stage-2 C at `-O0` and `-O2`
under `-Werror -pedantic` with no output; GCC 15 is the CI lane's. `make -C
blorp test` (components, format check, platform and language e2e): 5,587
passed, 0 failed. The attribution tool's `--stage build --stage markers`
passes: the marked C, stripped, is byte-identical to the normal C.

*Review.* code-reviewer: changes requested (one blocker: the new test was in no
driver list; and six should-fixes: a `(void)` left after the race switch, a
test that would not catch a partial wrap, a sentinel in the test helper,
the unexplained leading newline, a README bullet, nits). All fixed.

**Landing 4 (2026-12-23)**, `4c435761c` to the landing commit. Host: Apple M4,
macOS 26.7.1, Apple clang 21; the machine's load average was 20 to 350
throughout, from other sessions, so wall-clock times are not recorded and
retired instructions are the signal, with their own noise of about 1%. The C is
the compiler's own source compiled by the base compiler and by the candidate.

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 42,251,657 | 41,240,858 | -1,010,799 (-2.4%) |
| lines | 23,391 | 23,392 | +1 |
| longest line | 3,864,900 | 3,675,319 | -4.9% |
| `-O0` compile of the C, instructions | 104.97 G | 100.58 G | -4.2% |
| `-O2` compile, instructions | 496.69 G | 488.41 G | -1.7% |
| object size, `-O0` and `-O2` | 14,376,632 and 13,284,848 | +232 and +240 | none that matters |
| self-compile allocations, fixed input | 21,010,965 | 21,030,246 | +0.09% |
| self-compile allocations, own source | 21,010,965 | 21,040,092 | +0.14% |
| self-compile peak heap, fixed input | 287,040,444 | 287,040,444 | 0 |
| self-compile instructions, fixed input, median of 3 | 23,574 M | 23,448 M | -0.54% |
| self-compile instructions, own source, median of 3 | 23,351 M | 23,585 M | +1.0% |
| stage 2 instructions, median of 3 | 21,585 M | 21,574 M | -0.05% |

The own-source instruction row is noise: its samples are 23,326 to 23,781 M for
the base and 23,397 to 23,802 M for the candidate, which overlap. The fixed
input is the same work for both compilers, apart from the emitter, and is the
row to read. The allocations are exact: about 1.8 more per literal, from the
`byte_slice` of each run; they are not a regression worth a rewrite, and the
change is under its +0.5% ceiling. Production lines +84 (ceiling +90). Tests:
`string_literals` +37 -4, a new fixture `string_literal/bytes.brp` +46 and its
case +15, the C fixture `string_literal_test.c` +19 -3, three pinned
expectations changed.

*Gates.* Fixpoint: stage 2 and stage 3 are byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`. GCC
13.3 compiles the stage-2 C at `-O0` and `-O2` under `-Werror -pedantic` with no
output. Emit suites 180 pass; the strings e2e, `string_literal_suite` and
`static_object_suite` pass. The attribution tool's markers stage fails on `main`
since the permission-guards landing renamed `PushMocks` and `PopMocks` to
`PushFrame` and `PopFrame` (its patcher writes the old names); with that
rename applied locally, which is not in this commit, the stage passes: the
marked C, stripped, is byte-identical to the normal C.

*Review.* code-reviewer: approve after three should-fixes. The slice comment was
false for an empty run (a slice that starts inside a multi-byte character is
None); the run is now skipped when empty and the comment says why, as
`debug_quote_constant` does. Nothing tested exact-bytes patterns; the byte
fixture now matches on them, including the empty text and a prefix. The plan
was not current. All fixed; the reviewer's nits on a single `Option[String]`
escape and README wrapping are done as well.

**Landing 2c (2026-12-23)**, `4c435761c` to the landing commit (`535d04a5a`, a
lexer change, moved main in between and does not touch `emit`). Apple M4, macOS
26.7.1, Apple clang 21, load average 30 to 70 from other sessions, so retired
instructions are the signal and wall-clock times are not recorded. The C is the
compiler's own source compiled by the base compiler and by the candidate.

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 42,251,657 | 40,726,858 | -1,524,799 (-3.6%) |
| lines | 23,391 | 23,391 | 0 |
| longest line | 3,864,900 | 3,859,036 | -0.2% |
| decision-node labels | 65,392 | 39,375 | -26,017 |
| `-O0` compile of the C, instructions | 106.10 G | 105.46 G | -0.6% |
| `-O2` compile, instructions | 508.87 G | 503.71 G | -1.0% |
| object size, `-O0` and `-O2` | 14,376,632 and 13,284,848 | 14,272,696 and 13,291,264 | -0.7% and +0.05% |
| self-compile allocations, fixed input | 21,010,965 | 20,975,853 | -0.17% |
| self-compile allocations, own source | 21,010,965 | 20,982,278 | -0.14% |
| self-compile peak heap, fixed input | 287,040,775 | 287,040,775 | 0 |
| self-compile instructions, fixed input, median of 3 | 23,541 M | 23,549 M | +0.04% |
| self-compile instructions, own source, median of 3 | 23,372 M | 23,520 M | +0.63% |
| stage 2 instructions, median of 3 (the same program in both) | 21,772 M | 21,985 M | +0.98% |

The stage 2 row runs one program under two compilers and still moves by 1%, with
samples from 21.68 to 22.27 G in the candidate, so +0.63% on the own-source row
is noise; the fixed input is the same work for both and moves by +0.04%. The
allocations fall because a node that is not written is not allocated.
Production lines: `emit.brp` +87 -38, net +49, against a ceiling of +60.
Tests: the new `jumps.test.brp` +68 (two programs, one with a three-arm match
and one whose arm binds a value; they count `_node_`: 10 and 6 before the change,
4 and 4 after) and the driver list +1.

*Gates.* Fixpoint: stage 2 and stage 3 are byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`. GCC
13.3 compiles the stage-2 C at `-O0` and `-O2` under `-Werror -pedantic` with no
output. Emit suites 180 pass. The attribution tool's `--stage build --stage
markers` passes only with its patcher's `PushMocks` and `PopMocks` renamed to
`PushFrame` and `PopFrame`, as the permission-guards landing renamed them (a
local edit, not in this commit): the marked C, stripped, is byte-identical to
the normal C. `make -C blorp test` runs in `scripts/land`'s before-landing jobs.

*Review.* code-reviewer, on this change and 2d together: approve after three
should-fixes and six nits. Done: the two landings are two commits (the reviewer
and AGENTS.md rule 2 asked for it; 2d is the next landing); the pragma line's
test is 2d's. The clauses of `direct_arm` no program reaches are recorded under
"Found, not done" instead of tested, since no source builds them. Nits applied:
`SelectionJumps` is now `SelectionEmissionContext`, and `entered_directly` is
`direct_arm`, and the test's comment says the checker builds the nodes.

**Landing 2d (2026-12-23)**, `5161ed29f` (Landing 2c) to the landing commit.
Same host and load as the 2c record. The C is the compiler's own source compiled
by the base compiler and by the candidate.

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 40,736,417 | 40,614,795 | -121,622 (-0.30%) |
| lines | 23,400 | 23,401 | +1 |
| `goto` to a loop label | 10,926 | 6,066 | -4,860 (2 per loop, 2,430 loops) |
| `-O0` compile of the C, instructions, median of 3 | 105.44 G | 103.96 G | -1.4% |
| `-O2` compile, instructions, one run | 485.79 G | 489.19 G | +0.7% |
| object size, `-O0` and `-O2` | 14,276,232 and 13,293,592 | the same | 0 |
| self-compile allocations, fixed input | 20,982,278 | 20,974,988 | -0.03% |
| self-compile allocations, own source | 20,982,278 | 20,974,058 | -0.04% |
| self-compile peak heap, fixed input | 287,123,084 | 287,123,084 | 0 |
| self-compile instructions, fixed input, median of 3 | 23,875 M | 23,589 M | -1.20% |
| self-compile instructions, own source, median of 3 | 23,933 M | 23,816 M | -0.49% |
| stage 2 instructions, median of 3 (the same program in both) | 21,762 M | 21,554 M | -0.96% |

The instruction rows are not a gain: `cc1cost.sh` repeated on one unchanged file
at `-O0` gives 103.7 G, 104.4 G and 105.0 G (and the rows above are medians of
three such runs), and the stage 2 row, which runs one program, moves by 1%. The
change removes tokens the C compiler parses and branches it never needed, so a
real effect is small and bounded by the 0.3% of C text. The allocations are
exact. Production lines: `emit.brp` +11 -13, net -2, against a ceiling of -4,
which was set from an uncompiled sketch; two comments (the loop's and the
pragma's) say why the labels may be unused, and I kept them. Tests: the loop
case in `jumps.test.brp` +27 -1, the e2e fixture `source_loops/exits.brp` +35 and
its case in `control.test.brp` +18.

*Gates.* Fixpoint: stage 2 and stage 3 are byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`. GCC
13.3 compiles the stage-2 C at `-O0` and `-O2` under `-Werror -pedantic` with no
output. Emit suites (183) and the `control` e2e suite (47) pass. The attribution
tool's `--stage build --stage markers` passes with the same local rename of
`PushMocks` and `PopMocks` as for 2c: the marked C, stripped, is byte-identical.
`make -C blorp test` runs in `scripts/land`'s before-landing jobs.

*Review.* The reviewer's findings on 2d: the pragma line had no test that fails
without it (the e2e fixture is that test), the two changes were one commit (they
are two), and the pragma comment line was over 100 columns (rewrapped).

**Landing 3 (2026-12-23)**, `5cf942213` (Landing 2d) to the landing commit. Same
host as the 2d record, under load average 35 to 60. The C is the compiler's own
source compiled by the base compiler and by the candidate
(`own-source-base.c`, `own-source-candidate.c` of the cost run).

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 39,598,083 | 39,959,967 | +361,884 (+0.91%) |
| lines | 23,385 | 384,678 | +361,293 |
| longest line, bytes | 3,669,455 | 332,935 | -91% |
| GCC 13.3 `-O0` compile, wall seconds, two interleaved rounds | 280 and 246 | 104 and 80 | about a third |
| clang `-O0` compile of the C, instructions, two runs | 98.99 G and 99.00 G | 94.52 G and 94.74 G | -4.4% |
| clang `-O2` compile, instructions, one run | 481.77 G | 478.60 G | -0.7% |
| object size, `-O0` and `-O2` | 14,274,736 and 13,292,032 | the same | 0 |
| self-compile allocations, fixed input | 20,333,859 | 20,285,198 | -0.24% |
| self-compile allocations, own source | 20,333,859 | 20,285,964 | -0.24% |
| self-compile peak heap, fixed input | 287,176,103 | 287,176,103 | 0 |
| self-compile instructions, fixed input, median of 5 | 22,757 M | 22,703 M | -0.24% |
| self-compile instructions, own source, median of 5 | 22,780 M | 22,767 M | -0.06% |
| stage 2 instructions, median of 5 (the same program in both) | 20,838 M | 20,846 M | +0.04% |

The cost rows are five rounds from base `e0ed5845c` (the commit this change
rebased onto); a first three-round run from `5cf942213` had read +0.56% on own
source, inside the 0.8% spread of that row's samples, and does not repeat. The
allocations are exact. The C rows (bytes, lines, the compile counts) come from
that first run's two C files, which differ from a run on the new base only
by the changes since. The `-O0` row is `cc1cost.sh` on those two files. The
`-O2` row is the same count on the C of the spike's candidate, which wrote the
newline by mapping each operation (the C above except 1,715 bytes); repeats
vary by about 1%, so only the `-O0` gain is more than noise. The GCC row is the
point of the landing: the same C, two interleaved rounds on the same machine,
`-O0` and `-Wall -Wextra -pedantic`. Production lines: `emit.brp` +22 -17, net
+5, against a ceiling of +30 set from an uncompiled sketch. Tests:
`function_lines.test.brp` and the other emit and specialize tests are listed
by `git show --stat`; their expected C now has the line breaks.

*Gates.* Fixpoint: stage 2 and stage 3 byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`. GCC
13.3 compiles the stage-2 C at `-O0` and `-O2` under `-Werror -pedantic` with
no output. Emit suites with `direct_builtin_calls` (192) and the `control`,
`strings` and `lists` e2e suites (74) pass. The attribution tool's
`--stage build --stage markers` passes.
`make -C blorp test` runs in `scripts/land`'s before-landing jobs.

*Review.* The reviewer's findings on Landing 3: `definition` in
`direct_builtin_calls.test.brp` ended a function at the first `}` line, which a
loop body ending in a match also writes (it now ends at the next label or the
pragma, as `body_of` does); the `emit_program` comment described the layout
this landing removes and claimed more than was measured (rewritten); the
README bullet was too broad (a guard walker, job, adapter and runtime helper
stay one line); `function_lines.test.brp` kept a hand-counted bound and had no
loop (replaced by a count of definition lines and a loop, with messages); and the
attribution patcher copied the newline instead of calling the one emitter's
helper (it calls `append_operation_lines`).

**Landing 2b (2026-12-23)**, `ff3b321df` (Landing 3) to the landing commit. Host:
Apple M4, macOS 26.7.1, load average 3 to 16. The C is the compiler's own source
compiled by the base compiler and by the candidate (`own-source-base.c`,
`own-source-candidate.c` of the cost run).

| What | base | candidate | change |
|---|---|---|---|
| C bytes | 40,356,358 | 39,634,880 | -721,478 (-1.79%) |
| lines | 388,863 | 371,338 | -17,525 |
| lines naming `blorp_p_` | 32,973 | 61 | the guard walkers and adapters |
| clang `-O0` compile of the C, instructions, two runs | 94.80 G and 94.99 G | 93.10 G and 92.64 G | -2.1% |
| clang `-O2` compile, instructions, one run | 481.74 G | 482.74 G | +0.2% |
| object size, `-O0` | 14,433,648 | 14,268,072 | -1.1% |
| object size, `-O2` | 13,454,032 | 13,492,488 | +0.3% |
| self-compile allocations, fixed input | 20,462,295 | 20,534,433 | +0.35% |
| self-compile allocations, own source | 20,462,295 | 20,541,866 | +0.39% |
| self-compile peak heap, own source | 289,693,529 | 289,797,125 | +0.04% |
| self-compile instructions, fixed input, median of 5 | 22,871 M | 22,891 M | +0.09% |
| self-compile instructions, own source, median of 5 | 22,858 M | 22,904 M | +0.20% |
| stage 2 instructions, median of 5 (the same program in both) | 20,971 M | 20,882 M | -0.43% |

The saving is 0.72 MB against an estimate of 1.0 MB; the difference is not
traced. The `-O0` compile gains 2.1% and the `-O0` object 1.1%, as the frames
shrink; `-O2` does not move beyond its spread (+0.2% instructions, +0.3% object
size). The self-compile allocations are the lists `parameter_names` and the
filter in `append_function` build for every function; the instruction rows
move by less than their spread. Production lines:
`emit.brp` +65 -20 and `diagnostics.brp` +4, net +49, against a ceiling of +40
set from an uncompiled sketch that did not count the diagnostic and its
message; the 13 comment and blank lines among them say why a parameter has two
naming schemes and why the pragma now ignores unused parameters. The ceiling is
now +49 (budget correction under 2b above). Tests: `managed_union.test.brp` +16 -28.

*Gates.* Fixpoint: stage 2 and stage 3 byte-identical, and stage 2 built at
`-O1` has 0 warnings and 0 errors under `-std=c11 -Wall -Wextra -pedantic`. GCC
13.3 compiles the stage-2 C at `-O0` and `-O2` under `-Werror -pedantic` with
no output. Emit suites with `direct_builtin_calls` (192) and the `mock_e2e`,
`permission_guards_e2e`, `calls`, `jobs`, `control` and `concurrency` e2e suites
(138) pass; the mock trampoline, the callable adapters and a guard walker are
among what they run. The attribution tool's `--stage build --stage markers`
passes. `make -C blorp test` runs in `scripts/land`'s before-landing jobs.


**Runtime cost: a join with an empty operand (2026-12-23).** From base
`ab2d3f15b`. Host: Apple M4, macOS, Apple clang, load 20 to 40 throughout.
A copying List concat with an empty operand, and a String concat with one,
returns the other operand with its own count; an empty List suffix is the
shared `[]`. The consuming String helper shares only when its left operand
has another owner: a unique empty String keeps its buffer and is appended to
in place, since sharing there made the next append copy. In a self-compile
647k of 775k copying List concats and 734k of 1.07M copying String concats
had an empty left operand. `self-compile-cost ab2d3f15b b4a479689 --rounds 3
--stage2`:

| row | base | candidate | change |
|---|---|---|---|
| stage 2 allocations | 20,736,945 | 19,386,565 | -6.51% |
| stage 2 peak heap, bytes | 292,601,019 | 292,588,046 | -0.004% |
| stage 2 instructions, median of 3 | 20,866 M | 20,196 M | -3.21% |

The stage-2 C is identical (`defb16994b544347`); the stage-1 rows run the
seed's runtime and do not move. Production +15 lines (`runtime/list.brp`,
`runtime/string_concat.brp`); tests +75 net, most of them hand-kept
allocation counts going down. Raw samples were under the session's scratch
directory and are not kept.

**Runtime cost: the in-place List helpers' rare paths (2026-12-23).** From
base `091b89d64`, the first version of the record above. The take_left
append, set and concat helpers held the copy for a shared root and the
resize inline, so clang never inlined them; each rare path is now a
`BLORP_COLD` function, one `_shared` per helper and one `_grow` per append
and concat helper, and the count test and capacity test inline at the call
site. Retired instructions of the benchmarks at `-O2`, this change together
with the record above, against `ab2d3f15b`, outputs identical:

| benchmark | base | candidate | change |
|---|---|---|---|
| `list_ops` | 2,274.7 M | 1,608.7 M | -29.3% |
| `dict_ops` | 1,495.8 M | 1,143.5 M | -23.6% |
| `binary_trees` | 3,098.1 M | 3,076.9 M | -0.7% |

The compiler itself does not move: `self-compile-cost 091b89d64 46ad397be
--rounds 3 --stage2` gives stage 2 allocations 19,388,528 on both sides and
instructions +0.19%, inside the noise, with identical stage-2 C. Production
+21 lines (`runtime/list.brp`); tests +41.

**Runtime cost: a Dict's growth with no dead entry (2026-12-23).** From base
`ab2d3f15b`. `dict.rebuilt` copied every key and value into fresh Lists at
each growth; with `dead_count == 0` it now keeps the entry Lists and fills a
new index (`fresh_index`, which the compacting path uses too).
`benchmarks/blorp/dict_ops.brp` at `-O2`, output identical: 1,493 M to
1,287 M instructions (-13.8%), 14,008 to 7,408 allocations, peak heap
1,136,395 to 1,049,019 bytes. Building 65,536 keys allocates 37 times, from
112. The compiler does not move: `self-compile-cost ab2d3f15b 5ae633cd7
--rounds 3` gives fixed-input allocations -0.056%, peak heap unchanged,
instructions inside the noise, identical C. Production +18 lines
(`standard_library/dict.brp`).

**Compile cost: the emit inventory holds each type once (2026-12-23).** From
base `ab2d3f15b`. `program_inventory` kept the type of every defined value,
so `list_layouts` sorted 28,925 rows three times to find 465 layouts; the
inventory's types are now a Set. `self-compile-cost ab2d3f15b 3488d247e
--rounds 3`: fixed-input allocations 20,736,945 to 20,652,032 (-0.41%), peak
heap unchanged, instructions -1.68% (median of 3 at load 30; two profiles put
the function at 3% to 5% of samples), identical C (`defb16994b544347`).
Production +3 lines (`emit/emit.brp`).
