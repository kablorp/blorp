# The FFI

Status: revision 3, 2026-12-03, written against origin/main `ff0823351`.
Proposed: Keith decides FX1 to FX6.
- **Revision 1:** the spelling, the `blocking` mark, the contract's
  additions, and landings F0 to F3.
- **Revision 2:** a parser review (0 blockers, 5 should-fixes, 4 nits), a
  soundness review (0 blockers, 9 should-fixes, 5 nits) and an ergonomics
  review (1 blocker, 8 should-fixes, 2 nits). All were taken ("Process").
  The blocker revises G11, so FX6 asks Keith.
- **Revision 3,** 2026-12-03: records Keith's C5 amendment
  (`CAPABILITIES_PLAN.md`): `foreign func` is restricted to application code
  (forbidden in dependencies, gated by `allow Foreign:`), and first-party
  device libraries (windows, audio, etc.) move to core Blorp builtin
  libraries rather than FFI adapters.

This is `GAMES_PLAN.md` W2's own plan, which W2 requires before F1. W2 set
its direction and Keith decided G3 to G11, G23 and G35. This plan settles
what W2 left open. W2's tables (types and copies, the CBOR profile,
`check`'s help lines) still bind every landing, with the changes below.

## The guarantee

Keith, 2026-12-02 (G35, `LIBRARY_DOMAINS_PLAN.md` LD9): **the runtime's
natives are the standard library's way out of Blorp, and `foreign func` is
the only way out a program or its dependencies control.**
**Amendment (Keith, 2026-12-03, `CAPABILITIES_PLAN.md` C5):** `foreign func`
is restricted to **application code** (forbidden in dependencies, and gated
by `allow Foreign:` once capabilities land), so dependencies remain closed
under Blorp's static capability model. First-party device support (windows,
audio, etc.) will ship as core Blorp builtin libraries rather than FFI
adapters, avoiding FFI List-copy latency and exposing narrow device
permissions.
- **Blorp values change only through Blorp code.** C never sees Blorp's
  memory: every List crosses as a fresh copy, both ways (G4).
- **Data crosses only as validated copies of plain types:** Int, Float,
  Int32, Float32, Bool and UInt8, and Lists of the five numbers (G6).
  Blorp checks a List result before copying it, and a Bool result is total.
  A structured result is CBOR, which Blorp decodes; C reads only fixed
  fields (G23).
- **Blorp code stays memory-safe while foreign code keeps within its own
  memory.** A C mistake can crash or corrupt C's own state; it reaches a
  Blorp value only by writing outside its own memory, which the contract
  forbids and `blorp test`'s sanitizers catch.
- **`check` enforces the first half** by rejecting a `builtin(...)` body
  outside the standard library (LD9's own landing). The guarantee holds
  from the later of that check and F2, the first landing that emits a call;
  until F2, `check` rejects every foreign function.

## Problem

A Blorp program cannot call C. A window, an audio device or any C library
needs it, and LD8 puts devices behind adapters outside the standard
library. Today the parser reads neither form:

```blorp
foreign:
    source macos "window_macos.c"


private foreign func native_open(width: Int) -> Int = "window_open"
```

```text
stanza.brp:1:1: error: expected a function declaration at column 1
help: start with func main() -> Int:
```

And the hole G35 closes is open: a user module may bind a runtime native.
This compiles today with no error:

```blorp
private func native_write(text: String) -> Void:
    builtin("string.print")
```

## Background

- **W2's eight rules** (`GAMES_PLAN.md`, "The design"): private
  declarations naming a C symbol, one stanza; every foreign function
  impure; one type set both ways; every List copied; one way to bind,
  through C sources the module declares; handles as an Int in a
  `resource union`; everything else as bytes; a contract for C.
- **Spike W** ("W1 results", `ff0823351`): five window functions in these
  forms on macOS and X11. AppKit requires the main thread and aborts with an
  Objective-C exception C cannot catch. macOS's `poll` is held during a
  live resize; X11's `present` waits while the server reads a frame.
- **Where impure code runs** (`FIBERS_PLAN.md`, choice 1): the carrier is
  the thread that waits on an outermost scope, and `main` is not a fiber,
  so every foreign call runs on the process's main thread until M:N
  (`CONCURRENCY_PLAN.md` landing 7). Fibers run on mmapped stacks.
- **LD2:** what blocks or must be cancellable is a runtime native; a prompt
  platform interface is a `foreign func`. **LD5** adds an adapter-owned
  device thread to the contract.
- **`BYTES_PLAN.md`** (approved): structured arguments are written with
  `binary`'s `_le` writers.
- **The CLI:** `blorp run` and `blorp test` do not exist yet
  (`RUN_AND_TEST_PLAN.md`); F3 follows its CLI landing.
- **`foreign` is already a reserved keyword** (`lex.brp:836`).

## Proposed solution

### The spelling (FX1)

**A module's C, in one optional stanza after its imports and before any
declaration.** Each row names one item, for one platform or, with no
platform, for every platform (FX5):

```blorp
foreign:
    source macos "window_macos.c"
    source linux "window_x11.c"
    framework macos "AppKit"
    framework macos "QuartzCore"
    framework macos "IOSurface"
    library linux "X11"
```

| Item | Names | Becomes |
| --- | --- | --- |
| `source` | a `.c` file beside the module or below it | compiled where it sits, with Blorp's prototypes forced in (FX6) |
| `archive` | a `.a` file beside the module or below it | linked by path: a Rust `staticlib`, a C++ library |
| `library` | a system library's name | `-l<name>` |
| `framework` | a macOS framework's name, on `macos` only | `-framework <name>` |

- **Platforms** are a closed set, `macos` and `linux`.
- **Paths** are relative, with no `..`, no leading `-` or `/`, and no NUL.
  The CLI passes their resolved absolute paths.
- **Names** are letters, digits, `_`, `.`, `+` and `-`, not starting with
  `-`. So no item can inject a flag: W2's "restricted link flags" hold by
  structure.
- **Rows keep their order,** which the linker may need, and the formatter
  keeps it.
- **The words** `source`, `archive`, `library`, `framework`, `macos` and
  `linux` are contextual inside the stanza, as `methods` is in an import:
  six seeded names, not string comparisons.

**Each foreign function is one declaration, without a body:**

```blorp
private foreign func native_open(width: Int, height: Int, title: List[UInt8]) -> Int = "window_open"
```

The grammar, as the parser review wrote it:

```ebnf
foreign_platform = "macos" | "linux" ;
foreign_item     = ( "source" | "archive" ) [ required_spaces foreign_platform ] required_spaces c_path
                 | "library" [ required_spaces foreign_platform ] required_spaces link_name
                 | "framework" required_spaces "macos" required_spaces link_name ;
foreign_stanza   = "foreign" spaces ":" NEWLINE INDENT foreign_item NEWLINE { foreign_item NEWLINE } DEDENT ;
foreign_function = "private" required_spaces "foreign" required_spaces function_signature
                   "=" spaces quoted_c_symbol NEWLINE ;
program          = { import_block } [ foreign_stanza ] { declaration } EOF ;
declaration      = ... | foreign_function ;
```

**Rejected at parse,** each a lexical or placement fact: a missing
`private`; `pure`; a body or colon instead of `= "symbol"`; a missing
symbol; a symbol that is not a C identifier; an interpolated string; a
foreign function inside a function; a stanza after a declaration, a second
stanza or an empty one; a `func` inside the stanza; an unknown item or
platform; `framework` for `linux`; a bad path or name.

**Rejected at check:** a parameter or result outside G6's set, with W2's
help line; foreign functions with no `source` at all, or a stanza with no
foreign function; a symbol outside FX4's rule; two declarations in one
module binding one symbol.

**Reported by `blorp run`** (G8): a reachable module with no `source` for
the host's platform, before the C compiler runs.

**The alternative (FX1 (b)):** a body like `builtin`'s,
`private func native_open(...) -> Int: foreign("window_open")`. It is
smaller in the parser, but adds a body variant every consumer matches, lets
`pure`, `private` and nesting slip through to `check`, and imitates the form
LD9 bans outside the library.

### Where a call runs, and the `blocking` mark (FX2)

- **G10 stands:** inline, on the calling carrier, never on a helper. Calls
  are serialized, so C need not be thread-safe.
- **A checked invariant.** The program records its main thread at start, and
  each foreign call compares, aborting with the function's name on any
  other thread: one comparison, emitted only in programs with foreign
  calls.
- **M:N must keep it so.** `CONCURRENCY_PLAN.md`'s landing 7 now records
  G10's requirement: every foreign call stays on `main`'s carrier, or a
  `main_thread` mark arrives with landing 7.
- **No `blocking` mark** (FX2 (a)). No mark could move Spike W's holds:
  AppKit needs the main thread, and an Xlib connection one thread. A C call
  that waits for I/O is a runtime native's job (LD2), or a later decision
  with a named consumer.
- **What a hold costs, stated:** a held carrier stalls every task, timer and
  `first:` timeout; a stalled X server stalls the program; a live resize
  starves LD5's audio ring, which the carrier refills. Signal handlers still
  run, so Ctrl-C still restores the terminal.
- **The README's rule:** "A foreign call runs on the main thread, and until
  it returns no other Blorp code runs, so concurrent tasks wait too. It must
  not wait for a network, a pipe, a terminal, a lock, a timer or a thread.
  It may read and write local files, as SQLite does; that holds every task
  meanwhile."

### The contract for C

W2's list stands ("The contract for C"), with "keeps no pointer to an
argument" and the rest. Changed or added:
- **An adapter may own a thread** (LD5). Such a thread:
  - never calls into Blorp;
  - shares only lock-free state, such as LD5's ring of atomic counters, with
    the adapter's foreign functions, so no call waits on it;
  - blocks every signal except the synchronous faults (`SIGSEGV`, `SIGBUS`,
    `SIGFPE` and `SIGILL`), so sanitizers and crashes still report: the
    adapter sets that mask around `pthread_create`, and around any call that
    starts a platform thread, and checks `pthread_sigmask`'s result;
  - is stopped and joined by the adapter's own close function.

  A thread the platform owns, such as CoreAudio's, keeps the first two
  rules; its signal mask is the platform's.
- **Nothing unwinds or jumps across the boundary:** no exception, no panic,
  no `longjmp`. A C++ adapter's functions are `noexcept` and catch
  everything; a Rust adapter catches panics with `catch_unwind`. C cannot
  catch an Objective-C exception, so an adapter that calls AppKit checks
  AppKit's preconditions, such as `pthread_main_np()`, and returns an error
  code.
- **The external symbols an adapter defines** are exactly its declared
  foreign functions; everything else is `static` (FX4).

### Emission, in brief

A List argument of length 0 passes NULL and allocates nothing. Any other is
copied into a fresh buffer from the runtime's allocator, so copies count in
the leak check, and freed after the call. A List result follows W2's order:
`*data` set to NULL; the call; the checks (a negative count, NULL with a
count, a result overlapping an argument copy, compared as `uintptr_t`
ranges); a count of 0 gives the empty List and allocates nothing; otherwise
a copy into a fresh List, `free`, then the argument copies. Each check aborts
naming the Blorp function. `own` and `verify` gain no fact. The helpers are
emitted only in programs that call a foreign function, so a program without
one pays nothing.

### Building an adapter (FX6)

**Sources compile where they sit,** with the prototypes header forced in by
`-include` and, with G24 (a), the writer header's directory on `-I`. So a
header beside the source, such as a shared key table or cbindgen's output,
is found. `blorp compile` prints the sources' paths and the flags, instead
of copying the sources (G11 said it writes them).

**One pure function** turns the published stanzas and the host's platform
into the C compiler's arguments. F2's test harness uses it, and F3's CLI
uses it, so they cannot disagree (G11).

**Before linking,** a module's adapter objects must together define its
declared symbols, and no other external symbol. Code that two sources share
goes in a header beside them, as `static inline`. The CLI and the harness
read the objects' symbols; an extra one is reported with the file and
symbol (FX4).

**A Rust library, end to end:**

```blorp
-- gcd.brp. The Rust crate is built with `cargo build --release --target-dir gcd/target`,
-- so its archive sits below this module. The library rows are what
-- `cargo rustc -- --print native-static-libs` lists (often also gcc_s, util, rt, m and c).
foreign:
    source "gcd_adapter.c"
    archive "gcd/target/release/libgcd.a"
    library linux "dl"
    library linux "pthread"


private foreign func native_gcd(left: Int, right: Int) -> Int = "gcd_compute"
```

```c
/* gcd_adapter.c: calls the crate through cbindgen's header, kept beside it. */
#include "gcd.h"   /* int64_t rust_gcd(int64_t, int64_t); a #[no_mangle] function that catches panics */

int64_t gcd_compute(int64_t left, int64_t right) { return rust_gcd(left, right); }
```

A C++ library is the same, with `library macos "c++"` or `library linux
"stdc++"`. A library outside the system's paths, such as Homebrew's, is
vendored beside the module, archive and header.

### `cbor`'s names

W2's names stand, with one change: `PathStep`'s variants become `Item(Int)`
and `Field(String)`, matching `item`, `field`, `MissingItem` and
`MissingField`, and leaving `Key` to W3's keys. F0 implements them. Its
floats use `BYTES_PLAN.md`'s readers: doubles through `float64_be_at`,
halves and singles from their bits. F0's float half waits for W5's L1c and
L2, as `binary`'s does.

### Standard-library modules

G9 lets a library module declare foreign functions. None plans to (LD9
gives the library natives, and LD8 keeps devices out), so F1 to F3 build the
user-module path only, and the embedder learns C sources with the first
library module that declares one. It still embeds `blorp_cbor_writer.h`
with G24 (a); its functions are `static inline`, so it defines no external
symbol.

## Code

**An excerpt of a module, as W3 would write it** (`window.brp`):

```blorp
foreign:
    source macos "window_macos.c"
    source linux "window_x11.c"
    framework macos "AppKit"
    framework macos "QuartzCore"
    framework macos "IOSurface"
    library linux "X11"


resource union Window:
    private Underlying(Int)


private foreign func native_open(width: Int, height: Int, title: List[UInt8]) -> Int = "window_open"
private foreign func native_present(
    window: Int,
    pixels: List[UInt8],
    width: Int,
    height: Int
) -> Int = "window_present"
private foreign func native_poll(window: Int) -> List[UInt8] = "window_poll"
private foreign func native_close(window: Int) -> Int = "window_close"
```

**The C it binds,** checked by the forced prototypes:

```c
int64_t window_open(int64_t width, int64_t height, uint8_t *title, int64_t title_length);
int64_t window_present(int64_t window, uint8_t *pixels, int64_t pixels_length, int64_t width, int64_t height);
int64_t window_poll(int64_t window, uint8_t **data);   /* CBOR, from malloc */
int64_t window_close(int64_t window);
```

**What `emit` writes at a call** of `native_poll(handle)`, sketched; F2
names the helpers:

```c
blorp_foreign_on_main_thread("native_poll");   /* aborts off the recorded thread */
uint8_t *data = NULL;
int64_t count = window_poll(handle, &data);
/* aborts naming native_poll on a negative count, NULL with a count, or a
   result overlapping an argument copy; no argument copies here */
blorp_foreign_check_result(count, data, sizeof *data, NULL, 0, "native_poll");
struct blorp_l_UInt8 *events = blorp_foreign_list_UInt8(data, count);  /* empty root for 0 */
free(data);
```

**An adapter's own thread,** under the contract:

```c
/* The new thread inherits every signal blocked but the synchronous faults. */
static int start_device_thread(pthread_t *thread, void *(*run)(void *), void *ring) {
    sigset_t blocked, previous;
    sigfillset(&blocked);
    sigdelset(&blocked, SIGSEGV);
    sigdelset(&blocked, SIGBUS);
    sigdelset(&blocked, SIGFPE);
    sigdelset(&blocked, SIGILL);
    if (pthread_sigmask(SIG_SETMASK, &blocked, &previous) != 0) return -1;
    int status = pthread_create(thread, NULL, run, ring);
    if (pthread_sigmask(SIG_SETMASK, &previous, NULL) != 0) abort();
    return status;
}
```

**Parse diagnostics,** each spanning the offending token:

```text
window.brp:9:1: error: a foreign function must be private
help: write private foreign func, and call it from a public function that converts its arguments and result

window.brp:9:9: error: a foreign function is never pure: C can do anything
help: remove pure, and decode its result in a pure function

window.brp:9:70: error: a foreign function names its C symbol instead of a body
help: write = "c_symbol" after the result type, naming the C function

window.brp:9:73: error: window-open is not a C identifier
help: use letters, digits and _, not starting with a digit

main.brp:9:5: error: a foreign function is declared at column 1, not inside a function
help: move it to the top level of the module

window.brp:12:1: error: the foreign: stanza comes after the imports and before any declaration
help: move foreign: above the first declaration

window.brp:3:5: error: foreign: lists C files and libraries, not functions
help: declare the function at column 1 below foreign:, as private foreign func

window.brp:3:5: error: link is not a foreign: item
help: the items are source, archive, library and framework; write library linux "X11" for -lX11

window.brp:2:12: error: windows is not a platform
help: the platforms are macos and linux; leave the platform out for every platform

window.brp:4:15: error: a framework is linked only on macos
help: write framework macos "AppKit"

window.brp:3:19: error: a source is a C file ending in .c
help: build C++, Objective-C or Rust into a .a file and list it as archive

window.brp:3:19: error: a path in foreign: is below this module
help: write it relative to this module, without .. or a leading / or -

window.brp:6:18: error: -lX11 is not a library name
help: write library linux "X11"

window.brp:7:13: error: libgcd.a is not a library name
help: list a .a file as archive "path/libname.a"
```

**Check diagnostics,** each spanning the declaration's type or symbol. The
type help lines are W2's table, with "Lists of the five numbers" in the last
row and `append_int64_le` and `.to_list()` in the `binary` row:

```text
window.brp:9:40: error: a foreign function cannot take a String
help: pass its UTF-8: text.to_bytes().to_list(), a List[UInt8]

window.brp:9:9: error: native_open is defined in C, but this module lists no C source
help: add source "file.c" under foreign:, naming the file that defines window_open

window.brp:9:70: error: blorp_window_open does not start with this module's name
help: name the C function window_..., so it cannot clash with the C library, Blorp's runtime or another module
```

**`blorp run`'s diagnostics** (F3), after the C compiler's own output, with
exit status 1, not `RUN_AND_TEST_PLAN.md`'s 4 for a fault in Blorp:

```text
window.brp:9:9: error: no declared source defines window_open
help: define it in a source under foreign:
note: native_open expects int64_t window_open(int64_t width, int64_t height, uint8_t *title, int64_t title_length)

window_x11.c: error: window_x11.c defines close, which is not a declared foreign function
help: make it static; code two sources share goes in a header beside them, as static inline

window.brp: error: window.brp has no source for linux
help: add source linux "file.c" under foreign:, or one with no platform
```

## Scope and non-goals

- **Touches, across F0 to F3:** `lex`, `parse`, the formatter, the
  language server, `load`, `check`, `lower`, `emit`, the test harness, the
  CLI, a new `standard_library/cbor.brp`, G24 (a)'s header, the README's
  FFI section and `grammar.ebnf`.
- **This plan's commit** also renames `GAMES_PLAN.md`'s and
  `LIBRARY_DOMAINS_PLAN.md`'s sketched `blorp_` symbols to FX4's rule, moves
  W2's stanza sketch to this spelling, and records G10 in
  `CONCURRENCY_PLAN.md`'s landing 7.
- **Not here:** LD9's `builtin` check; W3 and the audio adapter; records or
  unions crossing directly, `pure` foreign functions, `@no_copy`, pointers,
  callbacks and exported Blorp functions (W2, "Not planned"); a `blocking`
  mark; library modules' C; include paths, search paths, `pkg-config` and C
  defines, each waiting for a named need.

## Risks and unknowns

- **AppKit on a fiber's stack.** Spike W called AppKit only from the
  thread's own stack. A window adapter called inside `concurrently` or
  `first:` runs on an mmapped fiber stack, which AppKit's deep calls may
  overrun. W3's brief probes it on macOS.
- **The seed never sees FFI syntax:** compiler source keeps to the
  bootstrap subset, so no rotation.
- **GitHub's macOS runner** may not open a window; F2's fixture opens none.
- **Reading object symbols** needs the toolchain's `nm`, present with
  Xcode's tools and binutils. F2 checks both.
- **A sanitizer build of adapters** is `blorp test`'s, so it waits for F3.

## Dependencies

- **F0:** `BYTES_PLAN.md`'s B1 (landed) and B2, W5's L1c, L2 and L3.
- **F1a, F1b:** W5 L3, so G6's set includes Int32 and Float32.
- **F2:** F1b, F0 for its CBOR case, and B1.
- **F3:** `RUN_AND_TEST_PLAN.md`'s CLI landing.
- **The guarantee:** LD9's check.

## Testing

- **Phase tests,** in the folders that mirror each phase: the stanza and
  declaration's parse, and each parse rejection above with exact message,
  help and span; the formatter keeping rows in order; `load`'s published
  stanzas; each `check` rejection; `lower`'s foreign call target; `emit`'s
  copies, checks and thread comparison, read in the generated C.
- **F2's e2e fixture,** W2's list ("Tests and costs"), plus: a zero-length
  List argument; an adapter whose source includes a header beside it; an
  `archive` item; an adapter that defines an extra external symbol, rejected
  with its name; a result overlapping an argument copy at an interior
  offset.
- **F0's `cbor` suite,** W2's list, in `test_standard_library/`.
- **How a break is caught:** dropping one copy fails "the caller's value
  unchanged"; dropping the overlap check double-frees under the strict leak
  check; compiling sources from a copy fails the header case.
- **Commands:** the owning suite with `make -C blorp test-target-components
  TARGET_COMPONENT_SOURCES=<suite>`, then `make -C blorp test`.

## Landings and ceilings

| Landing | Work | Production lines | Self-compile, fixed input |
| --- | --- | --- | --- |
| F0 | `cbor` | 500 | allocations +0; instructions +0.05% |
| F1a | the stanza and `foreign func`: lex, parse, model, formatter, language server, every parse rejection; `check` rejects every foreign function until F2 | 550 | allocations +0; instructions +0.05% |
| F1b | `load`'s publication; `check`'s rules and messages | 450 | allocations +0; instructions +0.05% |
| F2 | lowering, emission, the thread check, the prototypes header, the copies and checks; the compile-arguments function; the symbol check; the harness; G24 (a)'s header; the e2e fixture | 800 | allocations +0; instructions +0.05%; stage-2 rows reported |
| F3 | `blorp run` and `blorp test` build adapters, with their messages and exit status; `blorp compile` prints the sources and flags | 300 | allocations +0; instructions +0.05% |

- **Every line ceiling is an estimate,** most from the parser review's
  breakdown, so each is a growth-audit trigger (root `AGENTS.md`).
- **A program without foreign calls pays nothing** (W2). New parsed-module
  fields and seeded names may move allocations; if F1a's fixed-input row
  moves, it finds the cause at the owning phase before it lands.
- **Run-time costs** are the fixture's own: one allocation and one `memcpy`
  per nonempty List copy. F0 measures decoding's allocations per item and
  sets its ceiling from that.
- **Each landing** updates the README and `grammar.ebnf`, and backs out by
  reverting its commit.

## Acceptance criteria

- [ ] Each landing's suites pass, its fixed-input row is within its
      ceiling, and its lines are within theirs or audited.
- [ ] Every diagnostic above prints exactly as written.
- [ ] After F2, the e2e fixture runs on macOS and Linux with balanced
      allocations.
- [ ] After F3, `blorp run` builds and runs a program whose module declares
      a `source` with a header beside it, and a `library`.

## Process

- **Parser review:** no ambiguity, with one token of lookahead; the grammar
  above is its. Taken: no `extern` message (it would recognise a name), the
  stanza's placement messages, F1 split in two, a generic nesting message,
  and the parse list completed.
- **Soundness review:** G10 and the copy design held. Taken: the guarantee
  dates from F2; synchronous faults stay unblocked; the full no-unwinding
  rule; the holds' costs and the thread check; no allocation for empty
  Lists; F2's dependency on F0 and the shared compile-arguments function;
  path rules; external symbols (FX4); decision names; the nits.
- **Ergonomics review,** its blocker confirmed fixed in a second look, with
  five wording fixes taken. Taken: sources compile in place (FX6); `blorp
  run`'s messages and exit status; every message given its text; the
  README's rule for promptness; FX4's wider rule; the stale `blorp_`
  sketches; a Rust example; `PathStep`'s variants.

## Decisions for Keith

- **FX1. The spelling.** (a) **`private foreign func name(...) -> T =
  "symbol"`,** with a `foreign:` stanza of `source`, `archive`, `library`
  and `framework` rows. (b) A body like `builtin`'s. **Recommended: (a),**
  by all three reviews: parse rejects `pure`, a missing `private` and
  nesting, and principles 13 and 16 name the form.
- **FX2. G10's `blocking` mark.** (a) **None,** with the README's rule
  above, the thread check, and file I/O allowed. (b) A mark that moves the
  call to a helper thread, which AppKit and Xlib cannot use.
  **Recommended: (a),** from Spike W.
- **FX3. G24, the shipped C writer.** (a) **`blorp_cbor_writer.h`,** as W2
  describes. (b) Each adapter brings an encoder. **Recommended: (a).**
- **FX4. Symbols.** (a) **A declared symbol starts with its module's name
  and `_`, and an adapter defines no other external symbol,** so nothing
  clashes with the C library (`close`, `poll`, `main`), the runtime
  (`blorp_`) or another module. (b) Reserve only `blorp_` and `main`.
  (c) Reserve nothing: a clash is a C compile or link error, reported as a
  fault in Blorp. **Recommended: (a).**
- **FX5. Rows for every platform.** (a) **A row that names no platform
  applies to every platform,** as cgo's unconditioned flags do. (b) Every
  row names its platform. **Recommended: (a).**
- **FX6. Building in place,** which revises G11. (a) **Sources compile where
  they sit, and `blorp compile` prints their paths** with the flags. (b)
  G11 as decided: `blorp compile` copies the sources out, and a header
  beside a source is lost. **Recommended: (a).**
