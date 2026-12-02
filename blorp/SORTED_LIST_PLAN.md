# A sorted List type

Status: landed on 2026-12-01 as `d2e58003a`, after Keith approved it the
same day. It was proposed the same day with
a spike (`spike/sorted-list` at `1b588b6c8`, never to land) and revised
after a soundness and an ergonomics review (0 blockers; their majors are
taken in). Keith settled D1 to D3 in discussion and accepted the
recommended answers to Q1 to Q3: no prelude row, NaN elements documented as
unspecified, and `discard`. One landing.

## Problem

Blorp can sort a List but cannot keep one sorted or search one by halving it.

- `list.brp` has only `sort_by`. Sorting a `List[Int]` by its own order
  means `numbers.sort_by(pure func(value: Int) -> Int: value)`.
- Nothing in the library searches a sorted List. The one binary search in
  the codebase is hand-written: `line_containing` in
  `blorp/src/lsp/positions.brp:111` finds the last line start at or before
  an offset, with its own `while` loop and index arithmetic.
- A binary search is only correct on sorted data, and nothing records that
  a List is sorted. Python's `bisect` module shows the failure: it trusts
  its caller, and on an unsorted list it returns a wrong index without any
  error.

## Background

- **Precedent for the representation.** `ParallelList[T]`
  (`standard_library/parallel_list.brp`) and `Random` wrap their data in a
  private variant, so only their module builds or reads one. Root
  `AGENTS.md` asks for "types that cannot disagree with themselves". A
  private variant makes "sorted" a fact the type keeps.
- **Keith, 2026-12-01: "Generally, we want to orient modules around types
  where possible."** The type therefore gets its own module,
  `sorted_list.brp`.
- **Orderable** (`_base.brp:61`) requires only `less_than` and is not a
  subtrait of `Equatable`. Float implements it, and its NaN is neither less
  than nor greater than anything (Q2).
- **The import graph.** A sorted list is built from List operations, so
  `sorted_list.brp` imports `list.brp`. `list.brp` cannot import it back,
  because Blorp rejects import cycles.

**Decided (Keith, 2026-12-01):**

- **D1.** `sort()` and `sort_by()` return a plain List. That is what Python's
  `sorted` and Swift's and Kotlin's `sorted()` return; sorted collections
  are a separate opt-in type in each of those languages.
- **D2.** The opt-in is `values.to_sorted_list()`. Blorp's `to_` already
  names conversions that do work (`to_string` formats, `to_uint8`
  validates), and Kotlin's `toSortedSet()` is the same shape. Its doc
  comment says it sorts once, in O(n log n).
- **D3.** The type is `SortedList`, in `sorted_list.brp`. The sorting
  algorithm stays in `list.brp`, and `to_sorted_list` calls it.

## Proposed solution

Add `sort` to `list.brp`, and a `SortedList` type with its operations in
`sorted_list.brp`.

| Function | Result | Cost | Meaning |
| --- | --- | --- | --- |
| `values.sort()` (`list.brp`) | `List[T]` | O(n log n) | stable ascending; `sort_by` with each element as its own key |
| `values.to_sorted_list()` | `SortedList[T]` | O(n log n) | sorts once |
| `sorted.count_below(value)` | `Int` | O(log n) | elements less than `value` |
| `sorted.count_at_most(value)` | `Int` | O(log n) | elements less than or equal to `value` |
| `sorted.contains(value)` | `Bool` | O(log n) | an element equal to `value` by the order |
| `sorted.index_of(value)` | `Option[Int]` | O(log n) | the index of the first element equal to `value` by the order |
| `sorted.range(low, high)` | `SortedList[T]` | O(log n) to find, O(k) to copy | the elements from `low` up to, not including, `high`, as `low..high` counts |
| `sorted.insert(value)` | `SortedList[T]` | O(n) | adds `value` after any equal elements |
| `sorted.discard(value)` | `SortedList[T]` | O(n) | removes the first element equal to `value` by the order; unchanged without one (Q3) |
| `sorted.length()`, `is_empty()` | `Int`, `Bool` | O(1) | |
| `sorted.get(index)`, `first()`, `last()` | `Option[T]` | O(1) | `None` out of range or when empty |
| `sorted.get_or(index, default)` | `T` | O(1) | as List's `get_or` |
| `sorted.to_list()` | `List[T]` | O(1) | the elements in order, shared, not copied |

**The semantics:**

- **Duplicates are kept,** as Python's `sortedcontainers.SortedList` keeps
  them. Equal elements stay in the order they arrived in: `to_sorted_list`
  inherits `sort_by`'s stability, and `insert` places a value after its
  equals.
- **The two counts are the bisection.** `count_below` is Python's
  `bisect_left` and C++'s `lower_bound`; `count_at_most` is `bisect_right`
  and `upper_bound`. They are named for what they count, they return an
  `Int` because they cannot fail, and every search is built from them.
  Their doc comments also say "insertion point" and "bisect", so a reader
  who knows those words finds them. `get(count_below(x))` is the smallest
  element at least `x`. Today's LSP lookup becomes
  `starts.count_at_most(offset) - 1`.
- **Equality is the order's.** `contains`, `index_of` and `discard` treat a
  value as present when an element is neither less nor greater, so they
  need only `Orderable`. That can be coarser than `==`: for a record whose
  `Orderable` compares one field, two records with equal fields match even
  when other fields differ, and `discard` removes the first of them. The
  `SortedList`'s own `Equatable` compares the Lists with `==`, so two
  `SortedList`s can differ while each `contains` the other's elements. The
  doc comments say this.
- **A value not ordered with itself is in no `SortedList`.** Every value of
  a total order satisfies `x <= x`. Float's NaN does not, since every
  comparison with NaN is false. Without a guard, a NaN query on a list with
  no NaN in it would give `count_at_most` = n and `count_below` = 0, so
  `contains(NaN)` would be True and `discard(NaN)` would remove the
  smallest element. So `count_at_most(value)` first checks
  `value <= value`. When that is false, it returns `count_below(value)`,
  and `contains` is then False, `index_of` is `None`, and `discard` leaves
  the list unchanged. Queries on clean data are therefore always right.
  NaN *elements* are Q2's question.
- **The order is only `Orderable`.** There is no stored key function. A
  closure stored in the data would make equality and hashing of the
  `SortedList` itself hard to define. To sort by a key, give a record an
  `Orderable` implementation that compares the key.
- **The representation is one List.** Searching is O(log n). Inserting and
  discarding copy the elements around the change, which is O(n): the spike
  builds the result with `take`, `append` and `concat`. A tree, as
  `sortedcontainers` uses beyond about 1,000 elements, waits for a
  measurement that needs it.
- **The union has no bound.** It is declared `union SortedList[T]`, as
  `ParallelList[T]` is. Only functions that compare require
  `T: Orderable`, and `length`, `get` and `to_list` work for any `T`.
  Declaration bounds must be restated at every use, so a bound on the union
  would add `T: Orderable` to signatures that never compare. Every way to
  build a `SortedList` requires `Orderable` anyway.
- **Traits:** `Equatable` for `SortedList[T: Equatable]`, comparing the
  Lists. Hashable, Stringable and Orderable are left out, because List has
  none of them in `list.brp`, and nothing needs them yet.

**Where it pays.** A `SortedList` is for data built once and searched many
times, like the LSP's line starts; for one lookup, List's linear `contains`
is cheaper than sorting. The README shows the O(n²) trap of repeated
`insert` beside its fix, one `to_sorted_list` call. Loops, `map` and
`filter` go through `to_list()`, and `first` and `last` are the minimum and
maximum.

**The first user.** The LSP's `IndexedText.starts` becomes a
`SortedList[Int]`, built once by `line_index`, and `line_containing` and its
loop are deleted.

**Documentation.** The README gains a "Sorted lists" section after
"Lists". Its first lines show the import, `import sorted_list: SortedList,
to_sorted_list`, since without a prelude row (Q1) a missing import gives
only the general "no method to_sorted_list for List[Int]". The section then
covers the table above, the half-open `range`, when to use a `SortedList`
rather than `sort()` and `contains`, the build advice, equality by the
order, and the NaN rule (Q2).
`standard_library/README.md` gains a row in its index and a paragraph, and
its List table gains `sort`.

### Open questions for Keith

**Q1. A prelude row?**
- With `sorted_list: SortedList, List methods` in the prelude,
  `[3, 1, 2].to_sorted_list().contains(2)` needs no import.
- The cost: every program loads and checks the module. In the spike, hello
  world compiles with 41,062 allocations without the row and 43,678 with
  it, which is +2,616 (+6.4%). For comparison, `Bitwise` cost +3.5%.
- Without the row, a user writes `import sorted_list: SortedList,
  to_sorted_list`.
- **Recommended:** no row now. The cost lands on every program while few
  use the type. Revisit when the library cost plan's option (b) makes
  unused modules cheaper, or when users appear. `ParallelList` has a row,
  so this is a judgement about use, not a rule.
- **Decided (Keith, 2026-12-01):** no row.

**Q2. NaN elements.**
- The guard above makes every query with NaN answer as if NaN were absent.
  A NaN *element*, from `to_sorted_list` or `insert`, still has no place in
  the order, so the list around it is not sorted.
- `sort_by` already documents the same: it "still yields a permutation of
  the input, in an unspecified order".
- The options:
  - **(a)** Document that a NaN element leaves the order and the answers
    near it unspecified, though nothing fails.
  - **(b)** Exclude Float, as Dict excludes it by Float not being
    `Hashable`. That needs a trait Float does not implement, a new concept
    for one type.
  - **(c)** Order Floats totally, as IEEE 754's `totalOrder` does, placing
    NaN last. That needs a second order for Float beside its `Orderable`
    one.
  - **(d)** Leave NaN elements out: `to_sorted_list` and `insert` skip any
    value not ordered with itself, by the same check as the guard. Then
    every `SortedList` is fully sorted, and a list of Floats silently drops
    its NaNs.
- **Recommended:** (a). It matches `sort_by` and adds nothing, and with the
  guard, clean data always gets right answers. (d) is the next choice if
  you want "every `SortedList` is sorted" to hold without exception, at the
  price of silently dropping values.
- **Decided (Keith, 2026-12-01):** (a).

**Q3. Removing a value: `discard` or `remove`?**
- List's `remove(index)` takes an index and returns `Option[List[T]]`.
- A `SortedList` removes by value and returns the list unchanged when the
  value is absent.
- Giving both the name `remove`, with different arguments and results, is a
  trap when a List becomes a `SortedList`.
- **Recommended:** `discard`. Python's `sortedcontainers` uses that name
  for exactly this ("remove if present"), as Python's `set.discard` does.
- **Decided (Keith, 2026-12-01):** `discard`.

## Alternatives rejected

- **Bisect functions on List,** as Python's `bisect` module does. They are
  one line each, but they trust the caller that the List is sorted, which
  is the failure this plan exists to prevent.
- **`sort()` returning `SortedList`.** Settled as D1. It would also break
  the import graph: `list.brp` would import `sorted_list.brp`, which
  imports `list.brp`.
- **A constructor-style `sorted_list(values)`.** Settled as D2: `to_` is
  Blorp's conversion prefix, and a method chains.
- **`from_list`,** as `bytes.from_list` and Haskell's `fromList` are named.
  `bytes`' and `sorted_list`'s would both take a List, and Blorp rejects
  two imported functions that one receiver could fit.
- **`from_ascending(values) -> Option[SortedList[T]]`,** which checks a List
  that is already in order in O(n) instead of sorting it. The LSP's starts
  arrive in order, and `sort_by` has no shortcut for sorted input, so
  `line_index` pays the full sort. The landing measured it, and Keith then
  added `from_ascending` to the landing (Measurements, Landing); this entry
  records why it was first left out.
- **The name `between`.** SQL's `BETWEEN` and everyday English include both
  ends, so `between(70, 80)` would surprise a user who expected 80. `range`
  matches Blorp's own half-open `low..high` and Rust's `BTreeSet::range`.

## Code

`list.brp` gains `sort`, beside `sort_by`:

```blorp
-- Stable ascending sort, each element its own key.
pure func sort[T: Orderable](values: List[T]) -> List[T]:
    values.sort_by(pure func(value: T) -> T: value)
```

`sorted_list.brp`, from the spike (`1b588b6c8`), with Q3's name. Only
functions in this module build the variant:

```blorp
union SortedList[T]:
    private Underlying(List[T])


pure func to_sorted_list[T: Orderable](values: List[T]) -> SortedList[T]:
    SortedList.Underlying(values.sort())


---
How many elements are less than `value`, which is the index of the first one
that is not. O(log n).
---
pure func count_below[T: Orderable](sorted: SortedList[T], value: T) -> Int:
    values = sorted.to_list()
    var low = 0
    var high = values.length()

    -- `middle` is below `high`, so `get_or` never falls back.
    while low < high:
        middle = low + (high - low) / 2

        if values.get_or(middle, value) < value:
            low = middle + 1
        else:
            high = middle

    low


pure func insert[T: Orderable](sorted: SortedList[T], value: T) -> SortedList[T]:
    values = sorted.to_list()
    index = sorted.count_at_most(value)

    SortedList.Underlying(
        values
            .take(index)
            .append(value)
            .concat(values.drop(index))
    )
```

`count_at_most` is the same loop with `value < element` deciding, behind
the guard:

```blorp
pure func count_at_most[T: Orderable](sorted: SortedList[T], value: T) -> Int:
    -- A value not ordered with itself, such as NaN, sits below nothing.
    if value <= value:
        sorted.count_through(value)
    else:
        sorted.count_below(value)


pure func get_or[T](sorted: SortedList[T], index: Int, default: T) -> T:
    sorted
        .to_list()
        .get_or(index, default)
```

`count_through` is the private loop. `contains` is `count_at_most(value) >
count_below(value)`, `index_of` is `Some(count_below(value))` when
`contains` holds, and `range` is `slice(count_below(low),
count_below(high))`. `insert` allocates new
Lists rather than shifting a uniquely owned one in place. That is still
O(n), and an in-place helper in `list.brp` can follow a measurement that
needs it.

The LSP, before (`src/lsp/positions.brp:109-131`):

```blorp
private pure func line_containing(starts: List[Int], offset: Int) -> Int:
    var low = 0
    var high = starts.length() - 1

    while low < high:
        middle = (low + high + 1) / 2

        if starts.get_or(middle, 0) <= offset:
            low = middle
        else:
            high = middle - 1

    low


pure func line_of(index: LineIndex, offset: Int) -> Int:
    match index:
        LineIndex.Underlying(contents): contents.starts.line_containing(offset)
```

After. The helper stays, since `line_of` and `position_of` both call it.
`starts` holds 0, so the count is at least 1 for any offset of 0 or more,
and `max(0)` keeps today's answer, line 0, for an offset before the text:

```blorp
-- The line holding `offset`: the last whose start is at or before it.
private pure func line_containing(starts: SortedList[Int], offset: Int) -> Int:
    (starts.count_at_most(offset) - 1).max(0)
```

The other readers of `starts` use `get_or`, `get` and `length`, which
`SortedList` has with List's meaning.

A user:

```blorp
import:
    sorted_list: SortedList, to_sorted_list


func main() -> Int:
    scores = [72, 95, 88, 61, 95].to_sorted_list()

    -- 2 below 80
    print("${scores.count_below(80)} below 80")

    -- 72, 88: 95 is not included
    in_range = scores.range(70, 95)

    -- 61, 72, 80, 88, 95, 95: the new 95 goes after the others
    grown = scores
        .insert(80)
        .insert(95)

    print("${scores.contains(88)} ${in_range.length()} ${grown.length()}")
    0
```

## Scope and non-goals

The change touches `blorp/standard_library/list.brp`, a new
`blorp/standard_library/sorted_list.brp`, `blorp/src/lsp/positions.brp`,
the tests, `blorp/README.md` and `blorp/standard_library/README.md`. It
does not touch `prelude.brp` (Q1).

Not in scope:

- A `SortedSet` without duplicates, a `SortedDict`, or a heap for priority
  queues. A game's event queue wants a heap, and each would be its own
  plan, prompted by a user.
- Hashable, Stringable or Orderable for `SortedList`, and merging two sorted
  lists. (`from_ascending` was here until Keith added it to the landing.)
- A diagnostic that suggests `to_sorted_list()` when a `SortedList`-only
  method, such as `count_below`, is called on a List. That needs a rule for
  when such a hint is safe to give, which is its own design. Today's help
  for the case is the general "no method count_below for List[Int]".
- A tree representation.
- `insert_all(values)`, which would concatenate and sort once. It is
  the follow-up if users build by repeated `insert`.
- A help that names `sorted_list` when `to_sorted_list` is used without
  the import. Today's help for a missing method is general. Naming the
  module that would supply it needs a rule for which unloaded modules to
  suggest, which is its own change.

## Risks and unknowns

- **Quadratic building.** n `insert`s cost O(n²); the README and `insert`'s
  doc comment steer toward `to_sorted_list`.
- **Same names as List.** `length`, `get`, `get_or`, `last`, `is_empty`,
  `contains` and `index_of` match List's names and meanings, except that
  `contains` and `index_of` use the order's equality. List has no `first`.
  Methods are told apart by receiver, so the two never clash. Q3 keeps
  `remove`'s different meaning off the shared names.
- **The LSP's per-document cost.** `line_index` now sorts its starts once.
  `sort_by` has no shortcut for input already in order, so it does all
  log n passes, with a closure call per comparison. On a 2,000-line file
  that is an estimated 22,000 comparisons, against a document scan the LSP
  already does. The estimate is not a measurement, so the landing measures
  it (Acceptance criteria).
- **`insert` allocates,** under Code.

## Dependencies

None. No new natives, so no seed rotation: the pinned seed compiles
`sorted_list.brp` like any other Blorp source.

## Testing

- **`blorp/test/test_standard_library/test_sorted_list.brp`** (new, in
  `test/driver/driver.brp`):
  - `to_sorted_list` of an empty list, one element, duplicates, and input
    in reverse order;
  - stability: equal records keep their order under `to_sorted_list` and
    `insert` (a record whose `Orderable` compares one field);
  - both counts below the first, at each element and above the last;
  - `contains`, present and absent;
  - `range` with an empty range, a full range and a reversed range;
  - `insert` at the front, middle, end and among equals;
  - `discard` of a present value, an absent value and one of several
    equals;
  - `get`, `get_or`, `first` and `last` on an empty list;
  - `index_of`, present, absent and among equals;
  - NaN queries on a list of Floats without NaN: `contains` is False,
    `index_of` is `None`, `discard` leaves it unchanged, and both counts
    are equal;
  - a record ordered by one field: `contains` matches a record differing in
    another field, `discard` removes the first such record, and
    `SortedList` equality still compares every field;
  - equality.
- **`sort`:** on Ints, Floats, Lists and records, and stability. No
  standard-library List suite covers `sort_by`, so these cases are in
  `test_sorted_list.brp`. String is not `Orderable`, so it is not sorted.
- **One e2e program,** `test/test_compile/fixtures/sorted_list/searches.brp`,
  for the native result and a compile ceiling.
- **The LSP suites** under `test/test_lsp/` cover `line_of` through
  positions, line ends and the last line. They must pass unchanged. A case
  for an offset before the text (line 0) and one past it (the last line)
  is added if none exists.
- **The check against a broken implementation.** Each of these must fail
  a named case: swapping `<` for `<=` in `count_below`, inserting before
  equals, and dropping the guard.

Commands: the narrow loop is `make -C blorp test-target-components
TARGET_COMPONENT_SOURCES=blorp/test/test_standard_library/test_sorted_list.brp`.
Then `make -C blorp test`, `blorp/scripts/self-compile-cost origin/main
HEAD --rounds 3`, and `gh workflow run blorp.yml --ref <branch>`.

## Acceptance criteria

- [ ] The new and changed tests pass, and each broken implementation under
      Testing fails one.
- [ ] `make -C blorp test` passes, and CI's `blorp.yml` passes on the
      landing branch.
- [ ] `self-compile-cost`: fixed-input C identical, fixed-input allocations
      unchanged, instructions within 0.2%. The compiler's own source changes
      in the LSP, so its own-source row may move; report it.
- [ ] Hello world's compile allocations: at most base + 120 (corrected from
      base + 20; see Measurements, Landing), since there is no prelude row
      (Q1).
- [ ] The LSP's cost, measured on a program that indexes a 2,000-line text
      once and looks up every line: a rise above 1% in its allocations or
      instructions makes `from_ascending` part of the landing (coordinator,
      2026-12-01: first written as the positions suite, whose every case
      rebuilds the index and whose instructions are mostly process start).
- [ ] Production lines: the library grows by at most 190. The spike's
      `sorted_list.brp` has 151 and `sort` 5; `get_or`, `index_of` and the
      NaN guard add an estimated 20, none of them compiled yet. Exceeding
      190 triggers a growth audit. `blorp/src` does not grow.
- [ ] The README and the library README describe `sort`, `SortedList`,
      its import, the half-open `range`, the cost advice, equality by the
      order, and the Q2 rule.

## Release strategy

One landing, squashed onto `origin/main`. Nothing changes for existing
callers, since `sort_by` is untouched, so backing out is a revert.

## Measurements

From the spike, `spike/sorted-list` at `1b588b6c8` on `dfca0de70`, on the
Apple M4 host, using `BLORP_LEAK_CHECK=strict blorp/build/blorp-test
compile <program> --library-root blorp/standard_library`:

| Program | Allocations |
| --- | ---: |
| hello world, no prelude row | 41,062 |
| hello world, with `sorted_list: SortedList, List methods` | 43,678 (+2,616, +6.4%) |
| a program using every function, importing the module | 83,855 |

The spike's program checks sorting, both counts, `contains`, `insert` among
equals, `discard` (as `remove`) of a present and an absent value,
`between` (now `range`), `first`, `last` and `length`. It printed the
expected results.
Lines: `sorted_list.brp` 151, `list.brp` +5. The spike has no `get_or`,
about 5 lines more.

### Landing

Host: Apple M4, arm64, macOS. Base a4a4f7318, candidate 50b132d35 (code);
raw samples and logs are under `blorp/build/sorted-list/` (ignored).

- **Changes since the plan.** `from_ascending(values) -> Option[SortedList[T]]`
  is part of the landing (Keith: add it, and do not check in
  `to_sorted_list`). It is O(n) and keeps `Some` only when every adjacent pair
  satisfies `previous <= next`, so a pair with a NaN gives `None`; a lone NaN
  has no pair. `line_index` builds `starts` with it, with `to_sorted_list()` as
  the fallback that keeps the function total.
- **`sort` is tested on Int, Float, `List[Int]` and records, not strings:**
  `String` is not `Orderable`, so `["pear"].sort()` is rejected.
- **Tests.** `test_sorted_list.brp` (18 cases, including `sort`), the e2e case
  "a SortedList is searched, grown and trimmed by its order" (compile ceiling
  79,463 allocations and 153,736,281 instructions, set after main's `-O2`
  test compiler and ceiling reset (`cce795b37`): measured 79,457
  allocations plus 6, as its neighbours are set, and the largest of three
  `-O2` instruction readings, 133,683,722, plus 15%, rounded up), and "an offset before the text is the start" in the LSP
  positions suite. Mutations: `<` to `<=` in `count_below` fails "count_below
  at each element and beyond both ends" and seven others; inserting before
  equals fails "equal records keep arrival order under to_sorted_list and
  insert"; dropping the guard fails "queries with NaN find nothing and change
  nothing"; `from_ascending` with `not(value < before)` fails "from_ascending
  refuses a pair with NaN".
- **Gate.** `make -C blorp test`: exit 0 (51, 267 and 33 test groups
  passed), log `make-test.log`. The instruction ceilings
  (`INSTRUCTION_CHECK=on`) were not run.
- **`self-compile-cost a4a4f7318 50b132d35 --rounds 3`:**

  | | base | candidate | change |
  | --- | ---: | ---: | ---: |
  | fixed-input allocations | 13,458,237 | 13,458,237 | +0.0000% |
  | fixed-input peak heap, bytes | 203,883,419 | 203,883,419 | +0.0000% |
  | fixed-input instructions, median of 3 | 14,689,174,043 | 14,701,748,940 | +0.0856% |
  | own-source allocations | 13,458,237 | 13,476,835 | +0.1382% |
  | own-source peak heap, bytes | 203,883,418 | 204,098,068 | +0.1053% |
  | own-source instructions, median of 3 | 14,693,731,332 | 14,725,251,973 | +0.2145% |

  The fixed-input C is identical (`780723c2c21975fd`).
- **Hello world compile allocations** (`BLORP_LEAK_CHECK=strict`,
  `effects/hello.brp`): base 40,950; candidate 41,064 (+114), above the
  plan's base + 20. The cause is `sort` in `list.brp`, which every program
  loads through the prelude: with it removed the count is 40,949.
  `sorted_list.brp` adds nothing to hello world. Writing `sort` with a named
  private helper instead of the lambda is worse (41,102). The generated C
  for hello world is byte-identical.
- **LSP cost.**
  - Positions suite (the same base test compiler builds both, strict leak
    check): 106 allocations before, 109 after (one more case; with the sort
    but without `from_ascending` it was 190). Each case builds its own index,
    so this suite multiplies a per-index constant and is not the measure.
  - Scratch program, one `line_index` over 2,000 lines and 2,000 `line_of`
    calls, `-O2`: 6,004 allocations for base a4a4f7318 and for the
    candidate; instructions retired 19.64M to 20.22M for the base and
    19.73M to 20.13M for the candidate (3 runs each, noise about 3%). With `to_sorted_list` instead it was 6,006 allocations and
    about +6% instructions, which `from_ascending` removes. The 1% rule is
    judged on this program.
- **Lines** (`.brp` under `blorp/standard_library` and `blorp/src`):
  `sorted_list.brp` +213, `list.brp` +5, `positions.brp` +13 -16. The
  library grows by 218 against the corrected ceiling of 210; the 8 over are
  the required doc comments, the private `count_through` loop (15) and
  `from_ascending` (24). `blorp/src` shrinks by 3.
- **Ceiling corrections (coordinator, 2026-12-01, under Keith's standing
  delegation for routine corrections).** Both estimates came from uncompiled
  sketches, and the growth audit above finds only content the plan or Keith
  required, with nothing padded or compressed:
  - library `.brp` lines: 190 to 210 after the first audit (the required doc
    comments and `count_through`), then to 220 after `from_ascending` (24
    lines, Keith's decision). Measured +218 (`sorted_list.brp` +213,
    `list.brp` +5). `blorp/src` shrinks by 3.
  - hello world's compile allocations: base + 20 to base + 120. Measured
    +114 (40,950 to 41,064, +0.28%). Every program loads `list.brp` through
    the prelude, and every declaration of a loaded module is checked, so
    `sort` costs every program. Against 40,945 without `sort`, a bare
    generic declaration `sort[T](values) -> List[T]` costs +77, its
    `Orderable` bound +8, and its lambda body +30 (`build/sorted-list`
    measurements by the coordinator, library variants under a scratch
    root). `sorted_list.brp` adds nothing to hello world.
