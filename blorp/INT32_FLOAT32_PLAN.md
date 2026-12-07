# Int32 and Float32

Plan revision 2, 2026-11-29, written against origin/main `7618bcbaa`.
`GAMES_PLAN.md` W5 owns the decisions (G12, G13); this plan turns them into
landings with ceilings set from a spike that never lands (S0, below).
Revision 2 takes one soundness and one ergonomics review: 3 blockers, and
should-fixes and nits, all folded in.

**Status:** approved, 2026-11-30. Keith accepted every recommendation, Q1 to
Q5 (below); Q6 was already decided. A round-2 soundness check found no
blockers, and its four should-fixes are folded in. L0 landed as `b686a1d5e`
on 2026-11-30, L1a as `3d2fb0d41` on 2026-12-01, L1b + L1c (the float-bit
labels) landed on 2026-12-04 (`5f58c6a59`), L2 (seed rotation to
`blorp-seed-5f58c6a59213`) landed as `b13f4f0e5` on 2026-12-05, and L3 + L4
(library + constants) complete W5 on 2026-12-05 (results below). On
2026-12-01 Keith settled
the open conversion question: Float to Int32 or UInt8 composes a named
rounding with Int's `clamped_to_int32` or `clamped_to_uint8`, so L1a has no
Float primitives ("Conversions"). He also folded UInt8's native bit
operations into W5: L1a adds them and L3 uses them.

## Problem

Blorp has `Int` (64-bit), `UInt8` and `Float` (64-bit). Games and the FFI
need 32-bit numbers both ways (`GAMES_PLAN.md`, W5 and G6):
- a `List[Float32]` is a C `float` array, so vertex and sample buffers
  cross to C with no conversion;
- C APIs that take `int32_t` and `float` need one-line adapters, with no
  conversion loops;
- large arrays take half the memory bandwidth and fit twice the SIMD lanes.

Today none of this can be written. At `7618bcbaa`:

```blorp
func main() -> Void:
    vertices: List[Float32] = [0.0, 0.5, -0.5]
    print("${vertices.length()}")
```
```
problem.brp:2:20: error: unknown type
help: declare or import this type; builtin types and declared type parameters are also available
```

and a `_base` cannot declare the type either: `type Float32 = builtin` is
"unknown builtin type".

After W5, a first program reads like this. It is checked against the spike,
with `index.to_float().to_float32()` standing in for Q4's
`index.to_float32()`, and prints `4 4`:

```blorp
func main() -> Void:
    vertices: List[Float32] = [0.0, 0.5, -0.5, 0.5]
    var scaled: List[Float32] = []
    var index = 0

    for vertex in vertices:
        scaled = scaled.append(vertex * 2.0 + index.to_float32())
        index = index + 1

    print("${scaled.length()} ${scaled.get_or(3, 0.0)}")
```

A literal bound to a name is a Float, so it does not mix with Float32. The
help names the fix:

```blorp
    gain = 0.5
    total = total + vertex * gain
```
```
error: argument type does not match the parameter type
help: Float32 and Float do not mix: convert the Float with to_float32(), or the Float32 with to_float(); or declare gain: Float32 = 0.5
```

## Decisions

Settled; not reopened here.

- **G12, one conversion family** (`GAMES_PLAN.md`, W5). On an Int
  receiver, a narrowing, `to_int32()` is an `Option`, `wrapped_to_int32()` wraps modulo
  2^32 and `clamped_to_int32()` saturates. `to_int()` and `to_float()`
  widen and are total. `to_float32()` rounds to nearest, and overflow gives
  infinity. On a Float, every conversion to an integer width is total: it
  truncates, saturates, and gives 0 for NaN. UInt8 gets `wrapped_to_uint8`
  and `clamped_to_uint8`. "Conversions", below, gives every pair.
- **G13, literals and order.** `x: Float32 = 0.1` rounds; a literal that
  overflows to infinity is rejected; an unconstrained literal takes its type
  from context, so `a32 * 0.5` is Float32. The math functions compute in
  Float and round back. `UInt32` waits. W5 lands before the FFI.
- **UInt8's pattern** (`UINT8_BYTES_PLAN.md`): literals typed by context, no
  implicit conversion, the arithmetic and comparison traits, `type X =
  builtin` in `_base` after a seed rotation, and landings L0 to L3.
- **G1 lands first, now,** as `9a40adea0` on `games/g1-float-functions`.
  It moves `math` into `float.brp` and `int.brp`, deletes `math`, and
  renames `sqrt` to `square_root`. It need not wait for
  W5's rotation: the pinned seed `blorp-seed-1ecf1a4690c8` already hosts the
  math labels (their commit `db6f29133` is an ancestor of its source,
  `1ecf1a469`). `GAMES_PLAN.md`'s G1 text ("until W5's seed rotation") and
  `NEXT.md`'s games entry say otherwise and are stale.
- **Principles:** no runtime panics, so Int32 division by zero gives 0,
  overflow wraps and `INT32_MIN / -1` wraps; no type erasure.
- **Float bits** (`BYTES_PLAN.md`'s B6; Keith, 2026-12-02: "Accept all
  six"). W6's `to_bits(Float) -> Int` and `float_from_bits(Int) -> Float`,
  and Float32's `to_bits(Float32) -> Int` and `float32_from_bits(Int) ->
  Float32`, are natives. Their labels reach the compiler in L1c, before
  L2's rotation, so the seed hosts them when L3's library uses them. Each
  is exact both ways, a NaN's sign and payload included, quiet or
  signalling on the supported targets, x86-64 and arm64, which return a
  float in a vector register (32-bit x86's x87 return would quiet one).
- **The bits' sign** (coordinator, 2026-12-02). `to_bits` reads a value's
  bits as a signed integer of its width, so a negative Float32 gives a
  negative Int, as a negative Float does, like Java's `floatToRawIntBits`.
  `float32_from_bits` takes an Int's low 32 bits, so it is total, and the
  values of both `int32_le_at` and `uint32_le_at` round-trip.

### Questions

**Keith, 2026-11-30:** "1. We'll just deal with the cost for now 2. yes
3. ok 4. agree, agree, agree 5. ok". Each recommendation below is decided.

- **Q1, the prelude's cost.** L3 puts `int32` and `float32` in the prelude,
  as `uint8` is, so every program reads them. Measured with the spike's L3
  library:
  - hello world compiles in 69,999 allocations instead of 59,418
    (**+17.8%**), and about 92M more instructions (**about +21%**);
  - an e2e run exceeds **79** of the 698 allocation ceilings, which
    `make test` always holds;
  - **about 650** instruction ceilings, which only `INSTRUCTION_CHECK=on`
    holds, have less headroom than 92M.

  The cost is about 30 allocations per prelude line, and the same for every
  program that reads the prelude (9,101 to 10,651 across 16 sampled
  fixtures).
  - **(a)** As UInt8: both modules in the prelude, and L3 re-derives the
    ceilings that move.
  - **(b)** The types stay visible from `_base`, and a module that uses them
    imports `float32: Float32 methods` or `int32: Int32 methods`. Only
    programs that use them pay. Without the import, the operators fail too,
    with a help that points the wrong way (spike, Float32 in `_base` but not
    imported):

    ```
    noimport.brp:3:20: error: receiver does not implement Multipliable
    help: declare a matching implementation; generic functions must declare their required trait bounds
    ```

    (b) would need that help to name the import.
  - **Decided: (a).** The types are as basic as UInt8, and their
    operators should work without ceremony. A possible later idea, not part
    of this plan, is to make checking cost follow the program rather than
    the library (`LIBRARY_COST_PLAN.md`).
- **Q2, constants.** `evaluate` delegates each operation to the seed's own
  primitive (`CTFE_PLAN.md`, "Changing a primitive"). Compiler source may
  not hold an Int32 or Float32 (`blorp/AGENTS.md`, "Scope"), so before L4
  every Int32 and Float32 operation in a constant is rejected. A literal
  constant, such as `HALF: Float32 = 0.5`, works.
  - **(a)** L4: the bootstrap subset gains Int32 and Float32, and
    `evaluate` delegates their operations (step 3).
  - **(b)** Emulate them in Int and Float inside `evaluate`. Rejected: a
    second implementation, which CTFE's rule exists to prevent.
  - **(c)** Leave constants on these types to literals.
  - **Decided: (a), landing with L3 as its second commit.** L4 cannot
    come first: compiler source names the types only once L3's `_base`
    declares them. Landing them together means no release rejects
    `FRAME: Float32 = 1.0 / 60.0`. If they must land apart, L3 says in the
    README that Float32 and Int32 constants are literal-only until L4, and
    the rejection must not leak builtin labels, as today's
    "`float32.multiply` is not yet available while compiling a constant"
    does:

    ```
    error: `*` on Float32 is not yet available in a constant
    help: write the value as a literal, such as `FRAME: Float32 = 0.016666668`, or compute it in `main`
    ```
- **Q3, the Float32 literal's conversion.** The compiler cannot call a
  `strtof` primitive before the rotation, so the spike converts in Blorp: the
  nearest binary64 (the existing `strtod`), rounded again, except when that
  binary64 is exactly halfway between two binary32s, where an exact decimal
  comparison decides ("Soundness", 2). It is about 180 lines of the 293 in
  `float32_rounding.brp`.
  - **(a)** Keep it: exact, no rotation, no dependence on the host's
    `strtof`.
  - **(b)** After L4, replace the comparison with a `strtof` primitive,
    which would also give users a correctly rounded `parse_float32`.
  - **Decided: (a)**; revisit (b) when a consumer needs
    `parse_float32`.
- **Q4, conversions G12's table leaves out.** Decided as recommended:
  - **Yes** to `count.to_float32()` on an Int, as its own primitive, a C
    `(float)` of the `int64_t`, which rounds once.
    `count.to_float().to_float32()` rounds twice above 2^53, and
    `index.to_float32()` is the common game idiom.
  - **Yes** to `parse_int32`, as `parse_uint8` is.
  - **Not yet** to `parse_float32`. When it comes, it must be a native
    `strtof`. Meanwhile the README says that `parse_float()` followed by
    `to_float32()` rounds twice in rare halfway cases.
- **Q5, the mixing help.** UInt8's help, which Int32 inherits, says "convert
  the Int with to_int32()", but that returns an `Option`.
  - **(a)** Keep UInt8's text (decided under U4).
  - **(b)** Name every form, on one line, for both types: "convert the Int
    with to_int32() (an Option), clamped_to_int32() or wrapped_to_int32(),
    or the Int32 with to_int()".
  - **Decided: (b).** Int32's lands in L1a. UInt8's lands in L3, when
    `clamped_to_uint8` and `wrapped_to_uint8` exist, so the help never names
    a missing function. README.md:427 changes with each.
- **Q6, names the prelude reserves. Decided: (c),** as G1 decided. A prelude
  module's free function takes its name from user trait methods. The spike
  showed `effects/trait_methods.brp` failing on its trait method `log` once
  Float32's `log` is in the prelude, and G1 hits it first with Float's `log`.
  G1 renames that fixture's `log` to `write`. Narrowing the clash rule is an
  optional follow-up, not a precondition. Today's help is wrong for a
  prelude function, since the user cannot rename it:

  ```
  trait_methods.brp:2:10: error: trait method family conflicts with a free function
  help: rename the free function, or import one declaration through a module alias
  prelude.brp:33:14: note: previous declaration or import here
  ```

  When the free function arrives through the prelude, the help should read
  "`log` is also a function in the prelude; rename the trait method" (L3's
  acceptance, unless G1 lands it first). Done on 2026-11-30, before L3: the
  error names the trait, gives that help, and notes Float's `log` itself.

## The design, phase by phase

Every fact about a format comes from one exhaustive projection in the phase
that owns it, as UInt8's L0 set up. L1 adds one arm to each.

### Parse

- `IntegerFormat` (`syntax.brp:522`) gains `Int32Format`. A new
  `FloatFormat: Float64Format | Float32Format` sits beside it, and
  `FloatBuiltin(WrittenName)` (`syntax.brp:529`) carries one.
- The seeded words `Int32` and `Float32` follow `run` in `names.brp`, so
  every earlier seed keeps its id. `BUILTIN_TYPE_HELP` (`parse.brp:6415`)
  and the grammar's `builtin_type` (`grammar.ebnf:779`) name them.
- **Labels:**
  - `int32.{equals, less_than, add, subtract, multiply, divide, remainder,
    to_string, to_int}` and `int.wrap_to_int32`;
  - `float32.{add, subtract, multiply, divide, remainder, to_string, equals,
    less_than, to_float}` and `float.to_float32`;
  - `uint8.{bit_and, bit_or, bit_xor, shift_left, shift_right}`, with
    `IntegerBitwiseBuiltin` carrying the `IntegerFormat` its other integer
    operations carry (Keith, 2026-12-01);
  - `int.to_float32`, if Q4 agrees.
- **Float conversions name their direction.** A conversion between Float
  formats is `FloatConvertBuiltin(FloatConversion)`, never a pair of
  formats, so an identity conversion cannot be represented:

  ```blorp
  fixed union FloatConversion:
      -- Exact: every Float32 is a Float.
      WidenToFloat
      -- To the nearest Float32, with an infinity beyond range.
      NarrowToFloat32
  ```
- **The literal.** `FloatExpression(Float)` (`syntax.brp:381`) becomes
  `FloatExpression(WrittenFloat)`, which parse builds from the digits:

  ```blorp
  -- A Float literal as written, and its nearest value in each format.
  -- `nearest` is authoritative; the spelling is display text for
  -- diagnostics only, and includes a folded `-`. Parse builds every
  -- WrittenFloat through one constructor, from the digits through
  -- `float32_literal`, and tests build them the same way, so the two
  -- fields cannot disagree.
  record WrittenFloat {
      spelling: String,
      nearest: FloatLiteralValue
  }

  -- The nearest binary32 is not always the nearest binary64 rounded again.
  fixed record FloatLiteralValue {
      float64: Float,
      float32: Float
  }
  ```

  Parse still rejects a literal beyond binary64 (`parse.brp:1106`). A
  binary32 value beyond range is an infinity, which check rejects once the
  format is known. The spike carried `FloatLiteralValue` alone, inline. The
  spelling makes `WrittenFloat` a counted record per Float literal, which L1b
  measures; Float literals are rare in compiler source.

### Check

- **Format arms:** limits (`builtins.brp:171`), primitive, role, spelling,
  fixed storage, pattern domain, render spelling and the conversion
  names. `integer_limits` gives `Int32Format` its range, so the literal
  pattern `fits` rule (`patterns.brp:920`) and verify's range check need no
  new code.
- **The deferred literal** generalizes UInt8's. `UnboundIntegerVariable`
  (`inference.brp:1123`) becomes a literal variable with a kind:

  ```blorp
  union InferenceVariableState:
      UnboundVariable(Int)
      UnboundLiteralVariable(Int, LiteralKind)
      BoundVariable(InferenceType)
      LinkedVariable(InferenceVariableId)

  -- Which formats a literal may take: an integer literal any integer format,
  -- defaulting to Int, and a Float literal any Float format, defaulting to Float.
  fixed union LiteralKind:
      IntegerLiteralKind
      FloatLiteralKind
  ```

  One kind accepts only its own formats, and two literal variables of
  different kinds do not merge, so `1 + 0.5` keeps today's message. The four
  defaulting points (a call, variant, record or list finishing; lambda
  resolution stalling; publication) now default every literal variable.
- **One fact for the planned literal.** `PlannedIntegerLiteral(Int)`
  (`constructors.brp:1428`) becomes `PlannedLiteral(DeferredLiteral)`. The
  kind and the pending base are both derived from it, so they cannot
  disagree, and `PlannedLiteral(AcceptedString(_), FloatLiteralKind)` cannot
  be built:

  ```blorp
  -- A literal whose expected type is an unsolved variable.
  union DeferredLiteral:
      DeferredInteger(Int)
      DeferredFloat(WrittenFloat)
  ```

  `AcceptedFloat` carries the `WrittenFloat`. Its format is fixed when its
  type publishes: `LiteralFloat` then holds that format's value, or check
  reports the range error with the spelling.
- **Range messages,** exact. The Int32 and UInt8 helps gain their last
  clause in L1a:

  ```
  error: 2147483648 does not fit in Int32
  help: Int32 holds -2147483648 to 2147483647; use an Int for values outside it

  error: 300 does not fit in UInt8
  help: UInt8 holds 0 to 255; use an Int for values outside it

  error: 1e39 does not fit in Float32 (it would round to infinity)
  help: Float32 reaches about 3.4028235e38; use a smaller magnitude, or use a Float, which reaches about 1.8e308
  ```

  A literal that underflows to zero is accepted, as Float accepts `1e-400`.
- **Mixing,** "Soundness", 4.

### Specialize and lower

- `FloatType` (`model.brp:109`, `specialize.brp:256`) becomes
  `FloatType(FloatFormat)` in both TypeRefs, with its own type hash.
- `FloatValue(FloatFormat, Float)` in lower and `FloatDefinition(FloatFormat,
  Float)` in own carry the format, as `IntegerValue` does since UInt8's L1.

### Verify

- An Int32 literal fits its format through `integer_fits`.
- A Float32 literal must be exactly a binary32: zero of either sign, or
  finite with magnitude at most `FLT_MAX` and `v / 2^-149` an integer whose
  odd part (the significand `m`, normalized odd) is below 2^24. Verify
  computes this with its own normalization, not with parse's
  `nearest_float32`, so a wrong rounding cannot verify itself. Its tests
  cover 2^-150 (rejected), 2^-149, `FLT_MAX`, `FLT_MAX` plus one binary64
  ulp (rejected), and -0.0; its mutation drops the exponent bound, after
  which 2^-150 verifies.

### Evaluate

- `Int32Constant(Int)` and `Float32Constant(Float)` hold literal values.
  Compiler source holds no Int32 or Float32 until L4 (Q2).
- Every Int32 and Float32 operation returns `OperationNotHostedYet` until
  L4.

### Emit

- **C types:** `int32_t` and `float`.
- **List keys:** `IntegerElement(Int32Format)` with suffix `i32`, and
  `FloatElement(Float32Format)` with suffix `f32`, plus their ranks. No type
  suffix starts with a digit, so these cannot collide (`list.brp:171`). A
  `List[Int32]` is `struct blorp_l_0_i32 { ...; int32_t values[]; }`, a
  contiguous `int32_t` array, as the FFI needs. A fixed record of two
  Float32s and an Int32 is `struct { float; float; int32_t; }`.
- **Literals follow the format.** The integer case was fixed by UInt8's L1:
  `IntegerDefinition(Int32Format, v)` emits `((int32_t)v)`. The Float
  equivalent was the risk: `FloatDefinition` (`emit.brp:1335`) wrote a
  `double` literal. A `Float32Format` definition now emits the binary64 hex
  form with an `f` suffix, `0x1.99999a0000000p-4f`. That form is exact, and C
  converts a hex constant exactly. Static constants (`emit.brp:4771`) do the
  same.
- **Conversions:** into Int32 calls `blorp_int32_wrap`, because C makes an
  out-of-range conversion into a signed type implementation-defined
  (`emit.brp:1394` already says so). Each `FloatConversion` calls its
  helper.
- **Requirements:** a Float32 type selects `FLOAT_RUNTIME` (its checks and
  contraction policy) and `FLOAT32_RUNTIME`; `to_string` selects
  `FLOAT32_STRING_RUNTIME`; any Int32 arithmetic selects
  `INT32_ARITHMETIC_RUNTIME`.

### Runtime

```c
/* Int32: a sum, difference or product is exact in int64_t and then wrapped;
   division and remainder guard zero and the one overflowing quotient. */
int32_t blorp_int32_wrap(int64_t value){uint32_t bits=(uint32_t)value;return bits<=INT32_MAX?(int32_t)bits:-INT32_C(1)-(int32_t)(UINT32_MAX-bits);}
int32_t blorp_int32_add(int32_t first,int32_t second){return blorp_int32_wrap((int64_t)first+second);}
int32_t blorp_int32_divide(int32_t first,int32_t second){if(second==0)return 0;if(first==INT32_MIN&&second==-1)return INT32_MIN;return first/second;}
int32_t blorp_int32_remainder(int32_t first,int32_t second){if(second==0||(first==INT32_MIN&&second==-1))return 0;return first%second;}

/* Float32, after FLOAT_RUNTIME: */
_Static_assert(FLT_MANT_DIG==24&&FLT_MIN_EXP==(-125)&&FLT_MAX_EXP==128&&FLT_HAS_SUBNORM==1&&sizeof(float)==sizeof(uint32_t),"Blorp Float32 requires binary32 with subnormals");
float blorp_float32_divide(float first,float second){return second==0.0f?0.0f:first/second;}
float blorp_float32_remainder(float first,float second){return second==0.0f?0.0f:fmodf(first,second);}
double blorp_float32_to_float(float value){return (double)value;}
/* 0x1.ffffffp127 is halfway between FLT_MAX and 2^128: the least magnitude
   that rounds to infinity. */
float blorp_float_to_float32(double value){
if(value>=0x1.ffffffp127){return INFINITY;}
if(value<=-0x1.ffffffp127){return -INFINITY;}
if(value>(double)FLT_MAX){return FLT_MAX;}
if(value<-(double)FLT_MAX){return -FLT_MAX;}
return (float)value;
}

/* 2026-12-01, not spiked: UInt8's shifts, as Int's are. A count outside 0
   to 7 gives 0; and, or and xor are the plain operators. */
uint8_t blorp_uint8_shift_left(uint8_t value,int64_t count){return count<0||count>=8?0:(uint8_t)(value<<count);}
uint8_t blorp_uint8_shift_right(uint8_t value,int64_t count){return count<0||count>=8?0:(uint8_t)(value>>count);}
float blorp_int_to_float32(int64_t value){return (float)value;}
```

Subtract and multiply follow add, and Float32's add, subtract and multiply
are the plain operators. `blorp_float32_to_string` is Float's loop over
`%.*g` from precision 6, up to `FLT_DECIMAL_DIG` (9), reading back with
`strtof` and comparing the 32 bits.

## Conversions

Every pair across the five types. A module may declare only one function of
each name, and imports may not form a cycle (README, "Modules"). So
`to_int32` on Int, Float, Float32 and UInt8 must live in four modules, and
`float.brp` cannot import `int32`. Where a module needs a primitive whose
module it cannot import, it declares the builtin privately, as
`string.brp` already does for `uint8.to_int`.

| From \ to | Int | Int32 | UInt8 | Float | Float32 |
| --- | --- | --- | --- | --- | --- |
| **Int** | — | `to_int32` (Option), `wrapped_to_int32`, `clamped_to_int32`: `int32` | `to_uint8` (Option, exists), `wrapped_to_uint8`, `clamped_to_uint8`: `uint8` | `to_float` (nearest; `int` after G1) | `to_float32` (one rounding, `int.to_float32`, Q4): `float32` |
| **Int32** | `to_int`: `int32` | — | `to_uint8` (Option), `wrapped_to_uint8`, `clamped_to_uint8`, through `to_int()`: `int32` | `to_float` (exact): `int32` | `to_float32` (one rounding: exact to Float, then narrowed): `int32` |
| **UInt8** | `to_int` (exists): `uint8` | `to_int32` (total): `uint8` | — | `to_float` (exact): W6, or L3 if W6 has not landed it | `to_float32` (exact, for colours): `uint8` |
| **Float** | `truncate`, `floor`, `ceiling` and `round` (`float`, 2026-11-30; `to_int` before) | a rounding, then Int's `clamped_to_int32`: `x.round().clamped_to_int32()` (2026-12-01) | a rounding, then `clamped_to_uint8` | — | `to_float32` (nearest, infinity beyond): `float` |
| **Float32** | `truncate`, `floor`, `ceiling` and `round` (through Float): `float32` | a rounding, then `clamped_to_int32` | a rounding, then `clamped_to_uint8` | `to_float` (exact): `float32` | — |

**Decided, Keith, 2026-12-01: compose.** Float's conversion to Int names its
rounding (`floor`, `ceiling`, `round`, `truncate`, all returning Int). Float
and Float32 get no `to_int32`, `to_uint8` or `to_int` of their own, which
would truncate without saying so. A rounding composes with Int's narrowing:
`x.round().clamped_to_int32()`. Rounding to Int saturates and gives 0 for
NaN, and clamping then saturates at the narrower ends, so the result is the
one a direct saturating conversion would give. The `float.to_int32` and
`float.to_uint8` primitives, and their C helpers, are gone from L1a.

The README says that `to_int32()` returns an Option on Int, where a value
can be out of range without a rounding question, and is total on UInt8.
Float and Float32 compose a named rounding with `clamped_to_int32()`. `UInt8.to_int32` and `UInt8.to_float32` are
widenings, every UInt8 fitting exactly, so they are total under G12's
widening row; G12's table names only `to_int()` and `to_float()` there, and
this extends the row to the new widths (coordinator, 2026-11-30, round-2
review).

## Soundness

Each point has a probe or a test. The probes, their logs and an exact
oracle (Python `fractions`, independent of any libc) are under
`build/games/w5/probes/` and `build/games/w5/scratch/` in the main checkout.
The review's own probes agree.

1. **Int32 arithmetic has no undefined behaviour.**
   - Add, subtract and multiply compute exactly in `int64_t`: no Int32 sum,
     difference or product overflows it. `blorp_int32_wrap` keeps the low 32
     bits, through a conversion to `uint32_t` that C defines, and converts
     back only representable values, as `blorp_int_signed` does.
   - Division and remainder stay 32-bit and guard zero and `INT32_MIN / -1`
     (which wraps to `INT32_MIN`, and whose remainder is 0), as Int's do. A
     64-bit form also works, but it costs a 64-bit `idiv` on x86-64.
   - **Evidence:** 14,000,847 checks per configuration against oracles that
     the compilers' `__builtin_*_overflow` provide, with
     `-fsanitize=undefined,integer,implicit-conversion` and no recovery, on
     clang arm64, clang x86-64 (Rosetta), and GCC 16 arm64, at `-O0` and
     `-O2`: 0 failures, 0 reports. At `-O2`, clang compiles `add` and
     `multiply` to single `add w0` and `mul w0` instructions.
   - **Shifts:** Int32 does not implement `Bitwise` in W5; Int and UInt8 do
     (the `Bitwise` trait replaced `bits` on 2026-11-30). A later
     implementation in `int32.brp` shifts the `uint32_t` bits, and a count
     outside 0 to 31 gives 0.
2. **A Float32 literal rounds once.**
   - **The argument** assumes, as Float literals already do, that the
     host's `strtod` is correctly rounded. Rounding the nearest binary64
     again then errs only when that binary64 is exactly halfway between two
     binary32s. Every halfway point is a binary64, so no halfway point can
     lie strictly between the decimal and its nearest binary64.
   - The compiler resolves exactly that case by comparing the decimal with
     the halfway point as exact integers. The same rule covers the overflow
     edge, the halfway point between `FLT_MAX` and 2^128.
   - **The probe** (`probes/literal_compare.out`) shows the problem is real:
     decimal to binary64 to binary32 differs from the exact result on 7 of
     15 cases. It errs above and below a halfway point, at the overflow
     edge (it would reject `3.4028235677973366e38`) and among subnormals.
     macOS `strtof` is exact on all 15.
   - **The corpus:** 10,867 generated literals near halfway points, exact
     halfway points (ties to even), truncations just below, values just
     above, the 17-digit text that lands on a halfway point, subnormals,
     the top binade and random decimals, a seventh of them negative. The
     spike gets 0 wrong.
   - **The review's added classes:** 3,172 more literals, with 0 wrong:
     - halfway points on both sides of every power of two binary32 has (2,014);
     - 2^-150 exactly and from above (79);
     - `E`, `e+`, `e-0N` and no-point spellings on the halfway path
       (1,177);
     - the overflow edge from below (2).

     Ten overflow cases, both signs, are each rejected with the range
     message, and three spellings of the edge's lower side are accepted as
     `FLT_MAX`.
   - **The mutant,** with the halfway resolution removed, gets 3,685 of
     10,863 wrong. It ran on 4 fewer cases than the corpus: the four whose
     answer is ±`FLT_MAX`. The mutant rejects those as overflow, which stops
     the program compiling, and that rejection is itself a failure.
3. **Float32 arithmetic rounds at every operation.**
   - `FLOAT_RUNTIME` asserts `FLT_EVAL_METHOD==0`: a `float` operation is
     evaluated in `float`. It is 0 on arm64 and on x86-64, whose SSE is the
     default there. Float32 relies on the same assertion.
   - Contraction into fused multiply-adds is off by `#pragma STDC
     FP_CONTRACT OFF` (clang) and `#pragma GCC optimize
     ("fp-contract=off")`. Both stay active for later functions, so they
     cover `FLOAT32_RUNTIME`.
   - **Evidence, from a probe and not a suite:** a Blorp `a * b + c` whose
     exact product needs 48 bits, with inputs parsed at run time. It prints
     0, the twice-rounded result:
     - under GCC 16 `-O2` and `-O3 -march=armv8.2-a`;
     - under clang `-O2` on arm64;
     - under clang x86-64, with and without `-mfma`.

     With the pragmas removed, only GCC in its default gnu mode at `-O2`
     fuses it, printing 5.9604645e-08. Under `-std=c11`, or at `-O0`, it
     does not, and clang never does.
   - **No suite can test this.** The e2e harness compiles with `-std=c11
     -O0` (`harness.brp:168`), where nothing fuses, so a mutation removing
     the pragmas would pass. Risks records it.
   - **Caveat:** an explicit `clang -ffp-contract=fast` overrides both
     pragmas, and `#pragma clang fp contract(off)` too. No macro reveals
     the flag, so `FLOAT_RUNTIME` cannot reject it, as it rejects
     `__FAST_MATH__`. This is true of Float today.
4. **Mixed expressions.** No implicit conversion. A literal takes the other
   side's format:

   ```blorp
   step: Float32 = 0.25
   half = step * 0.5        -- Float32
   ```

   A Float value does not. These are the spike's messages; the hint now
   echoes the literal as written:

   ```blorp
   a32: Float32 = 2.0
   x64 = 3.0
   print("${a32 * x64}")
   ```
   ```
   error: argument type does not match the parameter type
   help: Float32 and Float do not mix: convert the Float with to_float32(), or the Float32 with to_float(); or declare x64: Float32 = 3.0
   ```
   ```blorp
   step: Float32 = 0.25
   var speed = 0.0
   speed = speed + step
   ```
   ```
   help: Float and Float32 do not mix: convert the Float32 with to_float(), or the Float with to_float32(); or declare var speed: Float32 = 0.0
   ```

   - **The hint stores the literal's values**,
     `DeclaredFloat(FloatLiteralValue)`. It offers the Float's shortest text
     only when that text gives the same finite Float32 as the literal, and no
     declaration otherwise, so it never suggests a different value. The
     spike printed the binary64 again unchecked, so
     `x64 = 1.0000000596046447753906` suggested `1.0000000596046448`, a
     different Float32; that literal now gets the conversions alone.
     `3.4028235677973366e38`, whose Float is infinite in Float32 although
     the literal is not, is offered as `3.4028235677973366e+38`, the same
     largest Float32.
   - **Changed at L1b** (Keith, 2026-12-02: "Accept e3"). Revision 2 stored
     `DeclaredFloat(WrittenFloat)` and echoed the literal as written. Its
     String made `DeclaredLiteral` a heap union, so every literal-declared
     local allocated in check: fixed-input allocations +174,674 (+1.29%) and
     instructions +0.35% to +0.42%, against L1b's +100 and +0.15%. The
     implementer's experiment e3 kept the union fixed. Echoing the spelling
     is a follow-up.
   - **Int32,** with Q5: "Int32 and Int do not mix: convert the Int with
     to_int32() (an Option), clamped_to_int32() or wrapped_to_int32(), or
     the Int32 with to_int(); or declare count: Int32 = 7".
   - **Unchanged:** `1 + 0.5` keeps today's "use an expression of type Int
     here", and `count = 7` then `0.5 + count` keeps "use an expression of
     type Float here".
   - **A weak help:** `count32 * 0.5`, an Int32 times a Float literal, says
     "use an expression of type Int32 here".
   - **Operators:** for an operator, "cannot multiply Float32 by Float" would
     read better than "argument type does not match the parameter type".
     It is not cheap here. The conflict carries only Addable's member, for
     the text-join help (`inference.brp:1617`), so every arithmetic member
     would need threading through `GenericConflict`. It is recorded as a
     follow-up for every format, UInt8 and Int included, with
     `count32 * 0.5`.
5. **Printing.** `to_string` gives the shortest `%g` text from 6 to 9
   significant digits that `strtof` reads back to the same bits, so a Float32
   prints as a Float32, not as its widened Float. `print` takes a String, so
   a Float32 prints through interpolation:

   ```blorp
   a32: Float32 = 0.1
   third: Float32 = 1.0 / 3.0
   print("${a32} ${a32.to_float()} ${third}")
   ```
   ```
   0.1 0.10000000149011612 0.33333334
   ```

   **Evidence:** 4,025 values went through `to_float32`, `to_string` and
   `to_int32`: halfway points, their binary64 neighbours, random binary32s
   and binary64s, and range ends. On arm64 and x86-64, under
   `-fsanitize=undefined,float-cast-overflow`, they match the oracle's
   shortest text. The one flagged line is the oracle's: `Fraction` drops
   zero's sign, and Blorp correctly prints `-0`.
6. **Traits.**
   - `Equatable` and `Orderable` as Float's: every comparison with NaN is
     false, so `less_than_or_equal` and `greater_than_or_equal` ask `equals`
     (`float.brp`).
   - All five arithmetic traits, and `Negatable` as `value.multiply(-1.0)`,
     which flips zero's sign. Int32's `Negatable` wraps, so `-INT32_MIN` is
     `INT32_MIN`.
   - Dict keys require `Hashable`; there is no `DictKey` trait. Int32
     implements it as `value.to_int()`, as UInt8 does. Float32 does not, as
     Float does not.
   - `Stringable` for both, so interpolation works.
7. **The conversions' C.**
   - Float to Int32 and to UInt8 are two small primitives written as
     `blorp_float_to_int` is: NaN gives 0, the ends saturate, and only an
     in-range value is cast (C11 6.3.1.4). The spike composed them from
     `to_int()` and the clamps instead. Its probe of the semantics stands,
     but `float.brp` cannot import `int32` without a cycle. A Float32
     widens exactly first.
   - Float to Float32 takes the ends itself, since C11 6.3.1.5 leaves a
     conversion from beyond `float`'s range undefined without Annex F.
     Within range, the hardware rounds to nearest, which `FLOAT_RUNTIME`
     already assumes for every Float operation.
   - Probed with the 4,025 values above: `(-1.0e300).to_int32()` is
     `-2147483648`, `(1.0e39).to_float32()` is `inf`, and nothing traps.

Two examples a reader might misread, both correct:

```blorp
edge: Float32 = 3.4028235677973366e38      -- FLT_MAX: the literal rounds once
(3.4028235677973366e38).to_float32()       -- inf: that Float is exactly halfway
big: Float32 = 16777216.0
print("${big + 1.0} ${big + 2.0}")         -- 16777216 16777218
```

## S0 results

The spike ran on 2026-11-29 on branch `spike/w5-int32-float32` (never
pushed). Raw data is in the main checkout's ignored `build/games/w5/`:
`cost/` (self-compile samples), `compare/` (fixture comparisons), `probes/`,
`scratch/` (the libraries, corpora and programs) and `logs/`.

- **Host:** Apple M4, macOS 26 (Darwin 25.6.0), Apple clang 21.0.0, Homebrew
  GCC 16.2.0; seed `blorp-seed-1ecf1a4690c8`. Two other implementers shared
  the machine.
- **Revisions:** base `7618bcbaa`; spike commits `49d612f25` (L0),
  `fb68a466d` (Int32), `859b1c686` (Float32 and the deferred literal).
- **Commands:**
  - `blorp/scripts/self-compile-cost BASE CANDIDATE --rounds 3` for each
    commit against its parent, and `--rounds 5` for the whole spike;
  - `tools/compare_fixtures.sh`, a scratch script in `build/games/w5/`. It
    compiles every one of the 803 e2e fixtures and the compiler's
    `main.brp` with two compilers, and compares exit status, stdout, stderr
    and C, as `blorp-fixpoint`'s fixture rung does for its own pair.
    Committing it as a script needs Keith's approval (`blorp/AGENTS.md`,
    "Get approval before adding mechanisms"). Without that, each landing
    reruns the same loop from this description.
- **Output identity:** each step's fixed-input C is byte-identical to its
  base's (`self-compile-cost`). Against base `7618bcbaa`, all 804 inputs are
  identical for each of the three spike compilers: 669 accepted fixtures emit
  the same C, every rejection prints the same diagnostic, and every existing
  Float literal keeps its type.

| Step | Production lines | Fixed-input allocations | Fixed-input instructions | Own-source allocations | Own-source instructions |
| --- | --- | --- | --- | --- | --- |
| L0, the float format | +243 −160 (+83 net, 403 gross) | +0 | +0.065% | +0.19% | +0.25% |
| Int32 | +150 −16 (+134) | +10 (+0.0001%) | +0.042% | +0.21% | +0.20% |
| Float32 and the deferred literal | +886 −145 (+741) | +56 (+0.0004%) | +0.058% | +0.80% | +0.84% |
| **Whole spike, `--rounds 5`** | +1,279 −321 (+958) | +66 (+0.0005%) | **+0.164%** | +1.20% | +1.35% |

- **Noise.** Single steps' instruction medians sit inside their own samples'
  spread: base samples alone vary by 0.14%, and one Float32 candidate sample
  read 15.10G against about 14.68G. In the five-round row every candidate
  sample (14.589G to 14.609G) is above every base sample (14.568G to
  14.588G), and the three steps' medians sum to the same +0.165%.
- **Where the instructions go,** a hypothesis for L1b's brief: UInt8's
  `integer_action` let a bind to an integer type skip the slot lookup;
  `literal_action` looks the variable's kind up on every bind.
- **Where Float32's lines go:**
  - `float32_rounding.brp`, 293: about 70 for `nearest_float32`, 180 for
    the exact halfway comparison, and the rest blank lines and comments;
  - literal kinds in check, +190 −96;
  - render (mixing, the declaration hint for Float literals, the range
    error), +132 −20;
  - emit and runtime, +114 −8;
  - format arms elsewhere, about +135 −16.
- **e2e runs** (`make -C blorp test-e2e`, logs under `logs/`):
  - The spike compiler with today's library: 1,346 pass, 1 fails. The one
    is the `lookup_errors/append_modules` pin, 1,405 to 1,415 strict
    allocations for the two seeded words, as UInt8's L1 moved it by 7. No
    allocation ceiling moves.
  - With the L3 library swapped in: 79 allocation ceilings are exceeded,
    listed with each one's excess in `l3-moved-ceilings.txt`. The pin
    fails as above, and Q6's `effects/trait_methods.brp` fails.
- **Hello world**, compiled by the spike with the base library: 59,427
  allocations, against 59,418 (+9). With the spike's L3 library: 69,999
  (Q1). With the instruction check, 412M to 441M instructions became 503M
  to 536M. Wall time on the loaded machine was 77 ms against 108 ms.
- **What the spike did not build,** and L1 must:
  - the tests;
  - `float.to_int32`, `float.to_uint8` and `int.to_float32` (Q4);
  - `WrittenFloat`'s spelling, `DeferredLiteral` and `FloatConversion`,
    which the review asked for;
  - verify's own representability check;
  - the Q5 wording and the new range helps;
  - the grammar's `builtin_type` names and `BUILTIN_TYPE_HELP`;
  - L3's mandatory roles.
- **Spike shortcuts L1 must not copy:**
  - The midpoint's digits reuse `DecimalNumber` with a dummy exponent; give
    the binary side its own record.
  - Render's `float_literal_text` uses byte codes 46 and 101; name them.
  - Evaluate's `converted` has unreachable Int32 arms returning
    `mismatched`; make the Int32 check exhaustive instead.
  - `publish_inference_type` calls `literal.get_or(IntegerLiteralKind)`
    after `is_some()`; match on the Option.
  - `c_float32_literal` and two places in render test finiteness as
    `value - value == 0.0`; call `is_finite()`.
  - `float32_rounding.brp` and the scratch library import `math`, which G1
    deletes; they import `float` instead.
- **Measured at `7618bcbaa`.** Main has moved under files the spike edits:
  - `655b5158a` changes `program_names()`, which the seeded words edit;
  - `1fe75bbd0` changes `check/signatures.brp`, which L0 and L1b edit;
  - G1 (`9a40adea0`) rewrites `float.brp`, `int.brp` and the prelude,
    which L3 extends.

  The `append_modules` pin and every delta here were measured at the old
  base, so each landing rebases onto main first and re-measures there
  before any ceiling binds.

## L0 results

L0 landed as `b686a1d5e` on 2026-11-30, on top of `97cdc616b`, which raised
four e2e instruction ceilings that the `Bitwise` trait had used up (below).
Brief, logs and samples are in the main checkout's ignored
`build/games/w5-l0/`.

- **Host:** Apple M4, macOS 26 (Darwin 25.6.0), Apple clang 21.0.0; seed
  `blorp-seed-1fe75bbd0706`. Up to five other sessions' gates shared the
  machine.
- **The change:** the spike's `49d612f25`, ported unchanged and checked
  against this plan, then rebased six times as main moved. Over the
  concurrency kernel (`040f5d358`), five conflicts were resolved by hand;
  `float_role` now returns the kernel's `FoundationTypeRole`.
- **Lines:** production +246 −160 (406 gross, +86 net, against 450 and
  +100); tests +218 −20.
- **Cost,** `self-compile-cost 4a60de9e1 45a8fa346 --rounds 5`:
  - fixed-input C identical (`eb2bfd73e948e44f`), allocations +0,
    instructions +0.075% (ceiling +0.1%);
  - each side's five samples spread about ±0.4% on the loaded machine; the
    implementer's quieter run against `8a26f5b70` read −0.028%;
  - own source: allocations +0.20%, instructions +0.38%;
  - the final commit differs from `45a8fa346` only by making `float_c_type`
    public, two comments and the tests.
- **Hello world,** strict-leak-check compilers on both sides, equal output
  path lengths: 44,345 allocations on both, identical C; instructions 465.2M
  against 465.5M.
- **Mutation:** `float_c_type` returning `"float"` for `Float64Format`
  changes the fixed-input C (`23b32b87def33ddd` to `2c3344f6f368dca7`) and
  fails six e2e tests and `test_float64_is_a_c_double`.
- **Review:** 0 blockers, 1 should-fix (a direct test for `float_c_type`,
  added), 5 nits (3 fixed; one is the `static_shape` note in L1b; one asked
  for this record).
- **Gates:** `make -C blorp test INSTRUCTION_CHECK=on` exited 0 on the
  stack `91be1432c` and `d5ff8f899`, and CI run 46552082823 was green on
  every job. The landed commits differ only by main's `72371ed32`, a script
  and docs change. Before the ceiling correction, the gate failed only the
  four instruction ceilings below.
- **The ceilings Bitwise used up.** `12fa4b870` adds about 30M compile
  instructions to every program, measured serially at each main commit
  since G1. The 64-module chain went from 1,078M to 1,208M, over its
  1,197M ceiling, so main failed the instruction check. `ordering/operators`
  (551M to 581M), `current_directory/basic` (621M to 653M) and
  `join/carried_int` (441M to 470M) kept about 5% headroom, which a loaded
  gate's readings exceed by about 6%. L0 moves none of them: the chain
  1,212.6M to 1,217.0M, the others within ±0.2%. Keith approved raising the
  chain's ceiling; the coordinator raised the other three under the standing
  delegation. Each is its highest reading +15%:

  | Test | Old ceiling | Highest reading | New ceiling |
  | --- | --- | --- | --- |
  | direct module chain | 1,197,088,571 | 1,224,099,779 (serial) | 1,407,714,746 |
  | ordering operators | 611,302,050 | 619,231,162 (gate) | 712,115,837 |
  | current directory | 685,578,666 | 692,759,831 (gate) | 796,673,806 |
  | statement match carries its Int | 490,016,155 | 501,625,327 (gate) | 576,869,127 |

## L1a results

L1a landed as `3d2fb0d41` on 2026-12-01, on `c9e0e28e9`, with UInt8's native bit
operations folded in as Keith decided that day. The brief, logs and samples
are in the main checkout's ignored `build/games/w5-l1a/`.

- **Setup:** Apple M4, macOS 26 (Darwin 25.6.0), Apple clang; the test
  compiler at `-O2` since `cce795b37`. Other sessions' gates shared the
  machine.
- **What changed:**
  - `Int32Format`, the seeded `Int32` word, and the ten Int32 labels;
  - `INT32_ARITHMETIC_RUNTIME`, with conversions into Int32 through
    `blorp_int32_wrap`;
  - `Int32Constant`, whose operations are unhosted;
  - `BitwiseFormat` (`Int64Bits | UInt8Bits`) on the bit builtins, and the
    five `uint8.bit_*` labels with `UINT8_BITS_RUNTIME`. A shift by a count
    outside 0 to 7 gives 0;
  - UInt8's range help now ends "use an Int for values outside it".
- **Cost,** `self-compile-cost <base> <candidate> --rounds 3`, measured on
  the commit before the last rebase. The rebase touched only `evaluate`'s
  constant runner on main's side.
  - The fixed-input C is identical, allocations are +0, and instructions
    are +0.0066%.
  - Own source: allocations +0.30%, instructions +0.27%.
  - Hello world: 41,648 allocations on both sides, with identical C.
- **Lines:**
  - production +342 −79 (+263 net);
  - tests +2,362 −66, including the `integer_inputs` rename of
    `uint8_inputs`, a C runtime suite and an Int32 `evaluate` suite.

  The coordinator corrected the ceiling under the standing delegation,
  from +210 through +250 and +259 to +263. The audit found:
  - about 24 lines of formatter-forced import wraps;
  - about 80 lines of UInt8 bit operations, against an estimate of 45;
  - `evaluate`'s exhaustive arms, in place of the spike's unreachable ones;
  - then the review's `BitwiseFormat` and a rebase.
- **e2e:** two new programs, `int32/values` and `int32/bits`, run under the
  sanitizers and the strict leak check. Their compile ceilings, re-derived
  at `-O2`, are 24,675 and 11,481 allocations. No existing ceiling moved.
- **Mutations,** each failing its test, then restored:
  - the `INT32_MIN / -1` guard;
  - an `INT_MAX` limit;
  - an `INT64_C` Int32 definition;
  - a cast in place of `blorp_int32_wrap`;
  - each UInt8 shift's count guard;
  - `uint8.bit_and` emitted as Int's helper;
  - an Int32 `evaluate` arm returning the mismatch.
- **Review:** 0 blockers.
  - Two should-fixes, both fixed. Int32's `evaluate` arms gained a direct
    suite. The impossible Int32 bit operation became unrepresentable through
    `BitwiseFormat`, which replaced an explicit invariant.
  - Four nits: the UInt8 help change is now in the commit body. The
    hand-copied label-help strings in four test files predate L1a, so they
    are left for a follow-up.
- **Rebases:** four, as main moved. A blame of every removed line against
  main's recent commits found only deliberate edits: the four label-help
  strings and two `specialize` lines.
- **Gates:** `make -C blorp test INSTRUCTION_CHECK=on` exited 0 on the final
  commit (307 suites, 4233 tests), and Seed CI run 46777345595 was green.

## L1b results

L1b landed on 2026-12-02 as two commits on `6b94e964e`: "Generalize the
integer literal variable to a literal kind", then "Teach the compiler Float32
and the deferred Float literal". Brief, logs and samples are in the main
checkout's ignored `build/games/w5-l1b/`, and the landing's in its
`landing/`.

- **Setup:** Apple M4, macOS 26 (Darwin 25.6.0), Apple clang 21.0.0; the
  test compiler at `-O2`. Several other sessions' gates shared the machine.
- **History:** implemented and gated on 2026-12-01 on branch
  `games/w5-l1b` (`270efb948`, on `0f7c79c9c`), then left unlanded when its
  session failed. Replayed onto main without conflicts; main had gained U2's
  ownership change and the fiber scheduler's runtime in between.
- **What changed:** as the L1b landing below lists, with one deviation, the
  declaration hint ("Soundness", 4), which Keith accepted.
- **Cost,** `self-compile-cost 5624ebccd <L1b> --rounds 5`. The final base,
  `6b94e964e`, differs from it in compiler source only by a two-line rename
  in `lsp_command.brp`:
  - fixed-input C identical (`bd5041f3a254a3d2`), allocations +57
    (13,737,416 to 13,737,473), peak heap +1,153 bytes;
  - fixed-input instructions +0.063%: base samples 14.832G to 14.844G,
    the candidate's 14.842G to 14.862G;
  - seven 5-round readings of the same self-compile path (the e3 and final
    commits differ only in comments, line breaks and an error-path render
    function): +0.074% (e3 against `77263ec88`), +0.186% and +0.148% (the
    final commit against `77263ec88`), +0.158% (against `ff0823351`),
    +0.1785% (against `67dd91df9`), +0.117% (against `6eb2acaf8`) and
    +0.063% (against `5624ebccd`, after the concurrency kernel's removal).
    Several other gates ran during most of them, and each side's samples
    spread about ±0.3%;
  - the coordinator's routine corrections (standing delegation): +0.15% to
    +0.16% to +0.18%, on the first five readings, with allocations +57 and
    the C identical;
  - own source: allocations +0.79%, instructions +0.83%;
  - the preparatory commit against its own parent, `--rounds 3`: C
    identical, allocations +0, instructions +0.47% fixed input and +0.010%
    own source. The fixed-input reading is noise, since the candidate's three
    samples spread 0.6%; before the replay it read +0.003%.
- **Hello world:** 41,747 allocations against 41,746, with identical C: the
  seeded `Float32` word.
- **Lines:**
  - production +847 net (+1,067 −220): the preparatory commit +28, the main
    commit +819;
  - tests +3,330 −24.

  The coordinator's routine correction (standing delegation): the ceiling
  moves from +840 to +847, measured net of both commits. The spike's +741
  included the literal-kind generalization, so the ceiling covers both
  commits, and the commit messages report them apart.
- **Fixtures:** all 830 inputs (the e2e fixtures and the compiler's
  `main.brp`) are identical against main's compiler: exit status, output
  and C, 694 of them accepted.
- **Corpora,** rerun on the landing's compiler: 10,867 literals and the
  review's 3,172, 0 wrong; the 10 overflow literals each rejected with the
  range message.
- **Mutations,** each failing its test, then restored:
  - no halfway resolution: the unit suite, and 3,687 of the corpus's and
    1,194 of the review classes' literals wrong;
  - no overflow check: the overflow-edge unit case and both range
    rejections;
  - no `f` suffix: both `test_emit` literal cases;
  - a Float kind taking an integer format: two check cases;
  - verify without its exponent bound: 2^-150 verifies;
  - the hint without its same-Float32 check: "no declaration is offered
    when the Float's text is another Float32".
- **Review:** 0 blockers; four should-fixes, resolved as recorded here: the
  hint (Keith), the line ceiling (the coordinator), the instruction reading,
  and this record. Three nits: the emit suite's helper returned `""` on a
  failed compile, so its absence checks could pass vacuously, and now
  returns an Option (proved by a program that does not compile); a comment
  overstating `WrittenFloat`'s guarantee is reworded; a `deferred_kind`
  helper was declined, since the kind is derived in one place.
- **e2e ceilings:** the seeded word adds one allocation to every compile.
  `sorted_list/searches`, whose ceiling U2 had set at its exact count,
  failed on all four Seed CI platforms (run 46975282621) at 79,491 against
  79,490. The coordinator approved 79,491, but `print_inline`'s landing
  (`69cafa80f`) then set that ceiling to 79,666 over its own 79,664, so L1b
  replayed onto it changes no ceiling. At a harness-shaped output path both
  compilers read 79,664 there; at another path they read 79,673 and 79,674,
  so the one allocation depends on the path and the library. A loaded local
  gate also read three compile-instruction
  ceilings over (ordering operators 146.7M against 140.3M, the constant
  keyword table 163.6M against 154.6M, the carried Int 120.3M against
  107.2M). Serial medians of five, base against L1b, are 119.9M and 120.3M
  (+0.4%), 132.4M and 133.2M (+0.6%), and 90.5M and 91.5M (+1.1%), each
  about 15% under its ceiling, so those ceilings stay.
- **Gates:** `make -C blorp test INSTRUCTION_CHECK=on` exited 0 on the final
  code (319 suites, 4,373 tests), and Seed CI run 47016856320 was green on
  every job. Main moved six times while L1b gated, the last removing the
  concurrency kernel; each replay was gated again, and only this record
  changed after the last gate.
- **2026-12-04 rebase onto `d4be7d40b`:** replayed after Permissions C0/C1 and
  lowercase generics landed on main (adapting `RuntimeEffect`, `finish_new_binding`,
  `ParsedBuiltinBody`, seeded `fault`, and lowercase test generics). Initial
  fixed-input instructions read `+0.3742%` (`run-vv_kxbae`) because
  `literal_action` looked up `InferenceSlot` a second time on every
  `BindInference` and `MergeInference`. Folding the literal check directly into
  `BindInference` and `link_inference_variables` removed the duplicate lookup
  and brought the combined L1b + L1c stack down to `+0.1147%` fixed-input
  instructions, `+50` allocations, `-0.0303%` stage-2 instructions, and
  identical C (`run-_f7dnb88`). Preparatory commit alone (`d4be7d40b` ->
  `5881ac33e`, `--rounds 3`, `run-gw5l0pwz`): C identical (`891046040a6ce83d`),
  allocations `+0`, peak heap `+0`, instructions `+0.0568%`. Production lines:
  `+842` net with the preparatory commit (`+28` + `+814`).

## L1c results

L1c landed on 2026-12-02 as "Teach the compiler the float bit labels for the
next seed", on L1b. Logs and samples are in the main checkout's ignored
`build/games/w5-l1c/`.

- **Cost,** `self-compile-cost <L1b> <L1c> --rounds 3`: fixed-input C
  identical (`1e0b5869d45c7ac1`), allocations +0, instructions −0.097%
  (noise); own source allocations +0.14%, instructions −0.005%.
- **Hello world:** 41,921 allocations on both, with identical C.
- **Lines:** production +92 net (+95 −3); tests +344 −11. No ceiling was
  set before L1c; these are its measurements.
- **Fixtures:** all 831 inputs identical against L1b's compiler, 696 of
  them accepted.
- **e2e:** `float32/bits` prints the bits of Floats and Float32s, quiet,
  signalling and negative NaNs among them, and reads them back, matching
  Python's `struct` packing. Its compile ceilings are its measured 14,968
  allocations and 59.7M instructions plus 15%; it runs in 27 allocations.
- **Mutations,** each failing only its own test, then restored:
  - Float32's `to_bits` zero-extending (a `uint32_t` read): the C probe's
    `float32_bits`;
  - a value cast in place of `memcpy` in `blorp_float_from_bits` or
    `blorp_float_to_bits`: the C probe's `float_bits`;
  - Float32's `to_bits` emitted as Float's helper: "each bit operation
    calls its helper";
  - Float32's bit operations selecting Float's runtime: "a bit operation
    selects only its format's runtime";
  - the `to_bits` contract taking an Int: "a bit contract trades its
    format's value for an Int".
- **Review:** 0 blockers; one should-fix, fixed: the README's list of
  labels the library does not declare yet gains the four. Three nits: the
  signalling-NaN claim now names the targets it holds on, here and in the
  runtime's comment; the commit message gained its body; marking
  `GAMES_PLAN.md`'s W6 row waits for L3, which declares the functions.
- **Gates:** `make -C blorp test INSTRUCTION_CHECK=on` exited 0 on the final
  code (319 suites, 4,381 tests), and Seed CI run 47016860430 was green on
  every job. Only this record changed after the gate.
- **2026-12-04 rebase onto `d4be7d40b`:** replayed cleanly on top of L1b
  (adapting `FloatToBits`/`FloatFromBits` to `RuntimeEffect`; production `+92`
  net, `+96 -4`; tests `+343 -11`). Combined stack measurement (`Darwin 25.6.0
  arm64`, `Apple clang version 21.0.0`, seed `blorp-seed-a0d6d292d6f7`, `-O2`,
  `blorp/scripts/self-compile-cost d4be7d40b 7cfaf77aa --rounds 5 --stage2`,
  raw samples `blorp/build/self-compile-cost/d4be7d40b-7cfaf77aa/run-_f7dnb88`,
  identical compiler source/tests to the final commit):
  - **Fixed input:** allocations `14,423,031 -> 14,423,081` (`+50`, `+0.0003%`),
    peak heap `213,757,835 -> 213,758,923` (`+0.0005%`), instructions median of
    5 `14,334,617,385 -> 14,351,063,147` (`+0.1147%`; base `14293523306,
    14341932915, 14341054144, 14316479545, 14334617385`, candidate `14347456769,
    14386954348, 14374181008, 14350210313, 14351063147`), emitted C identical
    (`891046040a6ce83d`).
  - **Own source:** allocations `14,423,031 -> 14,551,627` (`+0.8916%`), peak
    heap `213,757,834 -> 215,089,349` (`+0.6229%`), instructions median of 5
    `14,321,228,654 -> 14,486,242,274` (`+1.1522%`).
  - **Stage 2:** allocations `14,423,031 -> 14,423,031` (`+0.0000%`), peak heap
    `213,757,838 -> 213,757,838` (`+0.0000%`), instructions median of 5
    `14,318,920,010 -> 14,314,583,564` (`-0.0303%`; base `14285744410,
    14334013664, 14323475311, 14310841773, 14318920010`, candidate `14269891253,
    14295578103, 14319987012, 14321859755, 14314583564`), emitted C identical
    (`891046040a6ce83d`).
  - **Gates (2026-12-04):** `make -C blorp test` exited 0 on the final code
    (335 suites, 4,589 tests, 0 failures, 0 leaks); code review passed with 0
    blockers (2 docs/commit-message should-fixes applied, no `.brp` source
    changed after the gate); CI run 47495667480 green across all 4 test targets
    and all 3 Seed fixpoint targets (`aarch64-apple-darwin`,
    `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`).

## L2 results

L2 landed on 2026-12-05 as `b13f4f0e5` ("Pin the seed built from 5f58c6a59"),
updating only `blorp/bootstrap.env` (+5 −5) to pin `blorp-seed-5f58c6a59213`
(source `5f58c6a59213d7b597a4516b43b32708bb07a357`, verified against release
`SHA256SUMS` across macOS arm64, Linux x64, and Linux arm64; compiler C
identical across all three platforms, `ca79a100...`).

- **Review:** 0 blockers, 2 should-fixes applied before final gating (removed
  gate list and bare `L3`/`L4` labels from the commit message; rebased onto
  `db6b3d22e` after Permissions C3 landed on `origin/main`).
- **Gates on `b13f4f0e5`:**
  - `bash blorp/test/test_bootstrap/test_bootstrap.sh`: 38/38 passed.
  - `scripts/blorp-fixpoint --prove`: exited 0, `seed == a == b == c`
    (`c7e960d2e15c6219d0abd185356cd5d52036532831625775c75536309b4f7d2f`),
    811/811 maintained fixtures identical.
  - `make -C blorp test`: exited 0, 338 suites, 4,615 tests passed, 0 failures,
    0 leaks.
  - Branch CI run `47537849525` green across all 4 test targets and all 3 Seed
    fixpoint targets (`aarch64-apple-darwin`, `x86_64-unknown-linux-gnu`,
    `aarch64-unknown-linux-gnu`).

## L3 results

L3 implements the standard library for `Int32`, `Float32`, `UInt8`'s native
`Bitwise` operations and clamped/wrapped narrowings, `parse_int32`, and the
`Float`/`Float32` `to_bits`/`from_bits` functions, makes `Int32Role` and
`Float32Role` mandatory in `_base.brp`, updates UInt8's mixing help (Q5), and
migrates all Int32/Float32 fixtures onto the standard library. Conversions live
in their receiver's module (`int.brp`, `uint8.brp`, `int32.brp`, `float.brp`,
`float32.brp`) and parsers (`parse_uint8`, `parse_int32`) in `string.brp`, so
`prelude.brp`'s `T methods` imports stay acyclic with zero duplicate private
builtins.

- **Host & toolchain:** `Darwin 25.6.0 arm64`, `Apple clang version 21.0.0
  (clang-2100.3.34.2)`, seed `blorp-seed-5f58c6a59213`, `-O2`.
- **Cost,** `blorp/scripts/self-compile-cost b13f4f0e5 e4b735578 --fixed-input
  candidate --rounds 3` (raw samples
  `blorp/build/self-compile-cost/b13f4f0e5-e4b735578/run-qi98dejb/`):
  - **Fixed input (candidate source):** allocations `15,416,308 -> 15,416,308`
    (`+0`, `+0.0000%`), peak heap `224,093,453 -> 224,093,453` (`+0.0000%`),
    instructions median of 3 `15,419,727,192 -> 15,422,769,764` (`+0.0197%`;
    base `15361979647, 15419727192, 15440584633`, candidate `15366005499,
    15422769764, 15433073517`), emitted C identical (`42e95f775a95dee0`).
  - **Own source:** allocations `15,404,074 -> 15,416,308` (`+0.0794%`), peak
    heap `223,924,429 -> 224,093,452` (`+0.0755%`), instructions median of 3
    `15,403,112,101 -> 15,414,864,345` (`+0.0763%`; base `15403112101,
    15397480549, 15411282659`, candidate `15414864345, 15420780658,
    15413221032`).
- **Hello world** (matched embedded-library `-O2` diagnostic binaries, median
  of 5 rounds): allocations `42,187 -> 47,793` (`+5,606`, well under the
  `+12,000` ceiling thanks to lazy library body checking), instructions
  `90,879,657 -> 101,247,448` (`+11.4%`), emitted C identical
  (`dd02f0314889e541`).
- **Lines and library growth audit:**
  - compiler production (`blorp/src/`): `+7 −5` (`+2` net, within the `+10`
    ceiling);
  - standard library (`blorp/standard_library/*.brp`): `+533 −15` (`+518` net
    across 8 files: `_base.brp` +14, `prelude.brp` +4, `int.brp` +55,
    `uint8.brp` +24, `float.brp` +22, `string.brp` +11, `int32.brp` +148,
    `float32.brp` +240);
  - tests (`blorp/test/`): `+664 −794` (`−130` net, after removing the
    temporary `int32_inputs/` and `float32_inputs/` test libraries and adding
    `test_int32.brp`, `test_float32.brp`, and `fixtures/float32/first_use.brp`).
  - **Library ceiling correction (coordinator standing delegation):** the
    2026-11-29 spike set L3's library ceiling at `380` before repo-wide
    mandatory `---` doc blocks (`965a06d90`) and post-spike feature additions
    (`Exponentiable` from `72f7edbe6`, L1c/B6 float-bit functions, and
    `Float32.copysign`). In L3's `+518` net library lines, `122` lines are
    mandatory `---` doc blocks and `45` non-doc lines are those post-spike
    additions (`Exponentiable` 20, float-bit functions 18, `Float32.copysign`
    7), leaving `351` non-doc lines for the original spike scope (under `380`).
    The library ceiling moves from `380` to `520`.
- **e2e ceilings that moved:** only 2 existing ceilings moved (down from the
  spike's 79 thanks to lazy library body checking), both re-derived as max of
  3 serial readings + 15%:
  - `sorted_list/searches` (`lists.brp`): allocations `85,479 -> 105,148`
    (measured `91,433`), instructions `153,736,281 -> 223,069,869` (measured
    `193,973,799`);
  - `concurrency/filter_block_strings` (`concurrency.brp`): allocations
    `64,111 -> 76,312` (measured `66,358`), instructions `122,356,145 ->
    153,164,902` (measured `133,186,871`).
  - Migrated `int32/*` and `float32/*` fixtures (plus `float32/first_use`)
    received fresh measured + 15% ceilings against the full standard library.
- **Mutation oracle:** changing `Int.to_float32` in `int.brp` to double-round
  via `value.to_float().to_float32()` failed only `Int.to_float32 rounds once`
  in `test_float32.brp`, then restored.

## L4 results

L4 adds `Int32` and `Float32` to the bootstrap subset (`blorp/AGENTS.md`),
replaces `Int32Constant(Int)` and `Float32Constant(Float)` with
`Int32Constant(Int32)` and `Float32Constant(Float32)` in `evaluate.brp` and
`emit.brp`, delegates `Int32`, `Float32`, `FloatConvert`, and `IntToFloat`
operations natively in `evaluate.brp` (leaving raw float-bit operations
unhosted to preserve K5 cross-platform NaN determinism), and adds differential
oracle fixtures (`constant/oracle/int32` and `constant/oracle/float32`).

- **Host & toolchain:** `Darwin 25.6.0 arm64`, `Apple clang version 21.0.0
  (clang-2100.3.34.2)`, seed `blorp-seed-5f58c6a59213`, `-O2`.
- **Cost,** `blorp/scripts/self-compile-cost 877c5f8d4 6af165a00 --rounds 3
  --stage2` (raw samples
  `blorp/build/self-compile-cost/877c5f8d4-6af165a00/run-b0x0j4tu/`, identical
  `.brp` source and tests to the final commit):
  - **Fixed input:** allocations `15,416,308 -> 15,416,308` (`+0`, ceiling
    `+0`), peak heap `224,092,823 -> 224,092,823` (`+0.0000%`), instructions
    median of 3 `15,345,562,635 -> 15,344,432,458` (`-0.0074%`; base
    `15352876126, 15341750613, 15345562635`, candidate `15365761933,
    15342114646, 15344432458`), emitted C identical (`42e95f775a95dee0`).
  - **Own source:** allocations `15,416,308 -> 15,422,434` (`+0.0397%`), peak
    heap `224,092,822 -> 224,158,577` (`+0.0293%`), instructions median of 3
    `15,341,765,873 -> 15,353,146,666` (`+0.0742%`; base `15338521178,
    15348982252, 15341765873`, candidate `15357455515, 15353146666,
    15351612437`).
  - **Stage 2:** allocations `15,416,308 -> 15,416,308` (`+0`), peak heap
    `224,092,826 -> 224,092,826` (`+0.0000%`), instructions median of 3
    `15,341,921,457 -> 15,351,315,132` (`+0.0612%`, within the overlapping
    0.12% run spread; base `15359948233, 15341921457, 15340817456`, candidate
    `15357861593, 15345514445, 15351315132`), emitted C identical
    (`42e95f775a95dee0`).
- **Hello world** (matched `-O2` diagnostic binaries, median of 5 rounds,
  before deleting the dead `unhosted_label` arms): allocations
  `47,793 -> 47,793` (`+0`, ceiling `+0`), instructions `101,247,448 ->
  101,426,623` (`+0.18%`), emitted C identical (`dd02f0314889e541`).
- **Lines:** compiler production `+125 −111` (`+14` net, well under the `+120`
  ceiling); tests `+422 −224` (`+198` net).
- **Generated C:** inspected static constant output for `constant.brp`
  fixtures (`static const float blorp_k_0=0x1.1111120000000p-6f;` and
  `static const int32_t blorp_k_1=((int32_t)2);`).
- **Review (L3 + L4):** 0 blockers, 2 should-fixes, 3 nits. Both should-fixes
  and two nits applied before the final gate: removed 19 dead hosted arms from
  `unhosted_label` in `evaluate.brp` (restoring the invariant fault and
  cutting 38 lines), updated trait/`Stringable`/`Hashable`/`Dict`/NaN-sign/CTFE
  documentation in `blorp/README.md` and `blorp/standard_library/README.md`,
  included `POWER` in `test_int32_constants.brp`'s `TEXT` and asserted
  `NARROWED` directly in `test_float32_constants.brp`, and updated the stale
  comment in `fixtures/int32/bits.brp`. The third nit (a K5-specific CTFE
  diagnostic for `to_bits`/`from_bits`) is recorded under Follow-ups.
- **Gates (L3 + L4):** `make -C blorp test` exited 0 on the final code
  (`577d95db9`; 340 suites, 4,634 tests passed, 0 failures, 0 ceiling
  failures, 0 leaks), and branch CI run `47550990751` was green across all 4
  test targets (`Linux x64 Clang`, `Linux x64 GCC`, `Linux ARM64 Clang`,
  `macOS ARM64 Clang`) and all 3 Seed fixpoint targets (`aarch64-apple-darwin`,
  `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`). Only this record
  changed after the gate.

## Native numeric ops follow-up results

Follow-up after W5 (`1096a64af`) eliminating non-conversion numeric widening:
Commit 1 replaces `Int32.power` and `UInt8.power` in the standard library with
native repeated squaring, and Commit 2 parameterizes `FloatCopySign`,
`FloatUnary`, `FloatBinary`, and `FloatToInt` by `FloatFormat` across `syntax`,
`namespace`, `check`, `specialize`, `evaluate`, `runtime/float`, and `emit`,
adding the 12 `float32.*` builtin labels (`float32.copy_sign`, `float32.sqrt`,
`float32.floor`, `float32.ceil`, `float32.round`, `float32.sin`, `float32.cos`,
`float32.tan`, `float32.log`, `float32.atan2`, `float32.pow`, `float32.to_int`)
with conditional `FLOAT32_COPY_SIGN_RUNTIME` and `FLOAT32_TO_INT_RUNTIME` C
helpers.

- **Host & toolchain:** `Darwin 25.6.0 arm64`, `Apple clang version 21.0.0
  (clang-2100.3.34.2)`, seed `blorp-seed-5f58c6a59213`, `-O2` (normal and
  `-DBLORP_MEMORY_DIAGNOSTICS=1` with `BLORP_LEAK_CHECK=strict`).
- **Cost,** `blorp/scripts/self-compile-cost 1096a64af HEAD --rounds 3 --stage2`
  measured on `1096a64af -> 9f542f1b9` (raw samples
  `blorp/build/self-compile-cost/1096a64af-9f542f1b9/run-0_09o6vj/`; only
  documentation, one emit comment, and test assertions changed after the run):
  - **Fixed input:** allocations `15,422,434 -> 15,422,434` (`+0`, `+0.0000%`,
    ceiling `+10`), peak heap `224,167,473 -> 224,167,473` (`+0.0000%`),
    instructions median of 3 `15,366,724,138 -> 15,365,996,300` (`-0.0047%`,
    ceiling `+0.10%`; base `15381051757, 15366724138, 15365980028`, candidate
    `15374363902, 15361585510, 15365996300`), emitted C byte-identical
    (`787a40fa1d7d09d1`).
  - **Own source:** allocations `15,422,434 -> 15,447,116` (`+0.1600%`), peak
    heap `224,167,472 -> 224,379,639` (`+0.0946%`), instructions median of 3
    `15,366,638,413 -> 15,395,948,375` (`+0.1907%`; base `15408523367,
    15366638413, 15364730680`, candidate `15397426068, 15395948375,
    15388606894`).
  - **Stage 2:** allocations `15,422,434 -> 15,422,434` (`+0`, `+0.0000%`),
    peak heap `224,167,476 -> 224,167,476` (`+0.0000%`), instructions median of
    3 `15,421,683,004 -> 15,435,090,765` (`+0.0869%`; base `15421683004,
    15418482440, 15442640313`, candidate `15435090765, 15430180697,
    15437958658`), emitted C byte-identical (`787a40fa1d7d09d1`).
- **Lines:** Commit 1 library production (`int32.brp`, `uint8.brp`) `+41 -11`
  (`+30` net, ceiling `+40`), Commit 1 tests `+131 -9` (`+122` net); Commit 2
  compiler production (`blorp/src/`) `+168 -89` (`+79` net, ceiling `+150`),
  Commit 2 tests `+596 -10` (`+586` net).
- **Mutations:** (1) emitting `"pow"` instead of `"powf"` failed
  `test_float32_values.brp`; (2) dropping the `isnan(sign)` guard in
  `blorp_float32_copy_sign` failed `float32_test copy_sign` on negative NaN
  sign; (3) dropping the `>= 0x1p63f` guard in `blorp_float32_to_int` failed
  `float32_test to_int` under `-fsanitize=undefined,float-cast-overflow`.
- **Review:** independent review returned 0 blockers, 2 should-fixes, 3 nits;
  all 5 folded (updated `blorp/standard_library/README.md`, added boundary
  `Int32` power assertions in `test_int32.brp` and `Int32` wording in
  `test_power.brp`, reworded the `emit.brp` requirement comment, and added this
  results record).
- **Gates:** branch CI run `47582655736` (7/7 jobs green across all 4 test
  targets and 3-platform Seed fixpoint proof on `90a55a81f`), plus local
  `make -C blorp test` re-run after rebasing onto `f836be6ef`.

### Standard library Float32 native builtins migration

Once `ce6291b31` pinned `blorp-seed-f77c1758cadd` (hosting all 12 `float32.*`
builtins from `1adf3c740`), `blorp/standard_library/float32.brp` switched off
its `.to_float()...to_float32()` / `.to_float().truncate/floor/ceiling/round()`
round-trips onto `float32.pow`, `float32.copy_sign`, `float32.sqrt`,
`float32.to_int`, `float32.floor`, `float32.ceil`, `float32.round`,
`float32.sin`, `float32.cos`, `float32.tan`, `float32.atan2`, and `float32.log`,
with `abs` implemented via `value.copysign(1.0)` (matching `float.brp`),
`floor`/`ceiling`/`round` delegating to private `floor_float32`/
`ceiling_float32`/`round_float32` + `truncate`, and the unused `float: Float
methods` import removed. `blorp/grammar.ebnf`, `blorp/README.md`, and
`blorp/standard_library/README.md` were updated in the same commit.

- **Host & toolchain:** `Darwin 25.6.0 arm64`, `Apple clang version 21.0.0
  (clang-2100.3.34.2)`, seed `blorp-seed-f77c1758cadd`, `-O2` (normal and
  `-DBLORP_MEMORY_DIAGNOSTICS=1` with `BLORP_LEAK_CHECK=strict`).
- **Cost,** `blorp/scripts/self-compile-cost ce6291b31 HEAD --rounds 3 --stage2
  --output blorp/build/float32-native-self-compile-cost` measured on
  `ce6291b31 -> 64cc1e6a5` (only this plan record changed after the run):
  - **Fixed input:** allocations `15,845,107 -> 15,845,107` (`+0`, `+0.0000%`),
    peak heap `229,089,257 -> 229,089,257` (`+0.0000%`), instructions median of
    3 `15,886,244,714 -> 15,885,248,666` (`-0.0063%`; base `15906691500,
    15885703334, 15886244714`, candidate `15913225082, 15885131514,
    15885248666`), emitted C byte-identical (`8b9a57c3ea65aabf`).
  - **Own source:** allocations `15,845,107 -> 15,844,884` (`-223`,
    `-0.0014%`), peak heap `229,089,256 -> 229,085,168` (`-4,088`, `-0.0018%`),
    instructions median of 3 `15,885,655,580 -> 15,890,219,657` (`+0.0287%`;
    base `15890491268, 15885655580, 15883087748`, candidate `15880980239,
    15890219657, 15897116016`).
  - **Stage 2:** allocations `15,845,107 -> 15,845,107` (`+0`, `+0.0000%`),
    peak heap `229,089,260 -> 229,089,260` (`+0.0000%`), instructions median of
    3 `15,864,281,765 -> 15,872,042,797` (`+0.0489%`; base `15902140348,
    15860485869, 15864281765`, candidate `15879138023, 15871944180,
    15872042797`), emitted C byte-identical (`8b9a57c3ea65aabf`).
- **Lines:** `blorp/src/` `+0 -0`; `blorp/standard_library/float32.brp` `+30 -49`
  (`-19` net); tests (`test_float32.brp`, `test_float32_constants.brp`)
  `+227 -5` (`+222` net); docs & grammar (`README.md`,
  `standard_library/README.md`, `grammar.ebnf`) `+12 -6` (`+6` net).
- **Mutations:** (1) reverting `square_root` to `.to_float().square_root().to_float32()`
  failed both `test_float32_stdlib_operations_stay_native` in `test_float32.brp`
  and `test_unhosted_float32_math_and_to_int_report_exact_labels` in
  `test_float32_constants.brp`; (2) changing `abs` to `if value < 0.0: -value
  else: value` failed both `test_float32_classification_copysign_and_abs` and
  `test_float32_copy_sign_is_hosted_and_treats_nan_sign_as_positive` on `-0.0`.
- **Review:** independent review returned 0 blockers, 0 should-fixes, 1 nit
  (comment noting the 1-ULP difference between `PI.to_float32()` and native
  `atan2f(0.0f, -1.0f)` on arm64/libm), folded before final gating.
- **Gates:** `make -C blorp format-check` exited 0; `make -C blorp test` exited
  0 (351 suites, 4,792 tests passed, 0 failures, 0 ceiling failures, 0 leaks
  across 29 strict leak checks; log `blorp/build/float32-native-test.log`).

## Landings

Each landing gets its own brief within `docs/HANDOFF_SPEC.md`. What follows
is the brief's core. Tests are Blorp TestSuites in the folder that mirrors
the source (`blorp/AGENTS.md`), and rejections check message, help and
span. Each mutation is an oracle: break the named behaviour, and the named
test fails. Each landing rebases onto main and re-measures its costs there.

### L0, the float format model

- **Problem:** Float has no format, so Float32 has nowhere to attach, and the
  compiler would not list the sites that need it.
- **Change:** `fixed union FloatFormat: Float64Format`, with one variant.
  `FloatType` becomes `FloatType(Float64Format)` in both TypeRefs.
  `FloatBuiltin`, the eight shared operations (`FloatAdd(format)` and the
  rest, `FloatEquals(format, boolean)`), `FloatValue` and `FloatDefinition`
  carry it. Each fact that depends on the format comes from one exhaustive
  function: primitive, role and spelling, fixed storage, C type, List
  suffix and rank, type hash and literal emission. `FloatType(_)` remains
  only where a fact holds for every format. The math functions,
  `copy_sign` and the conversions stay Float64-only, since G13 computes in
  Float.
- **Code:** `model.brp:109` and `specialize.brp:256`, now `FloatType`,
  become `FloatType(FloatFormat)`. Each format fact becomes a single-arm
  projection that L1b extends. At `emit.brp:893`, now

  ```blorp
  FloatType:
      Ok(output.concat("double"))
  ```

  the C type comes from the format:

  ```blorp
  FloatType(format):
      Ok(output.concat(float_c_type(format)))

  private pure func float_c_type(format: FloatFormat) -> String:
      match format:
          Float64Format: "double"
  ```
- **Tests:** migrate the 28 test sites in 9 files that name the changed
  constructors; one callback per new projection.
- **Mutations:** a projection returning `"float"` for Float64 changes the
  fixed-input C, which must stay identical.
- **Acceptance:** fixed-input C byte-identical; all e2e fixtures identical
  under the fixture comparison; `make -C blorp test` passes; within the L0
  ceilings.

### L1a, the compiler learns Int32

- **Problem:** `type Int32 = builtin` is "unknown builtin type".
- **Change:**
  - `Int32Format` and its arms, as in the spike, and the `Int32` word;
  - the ten Int32 labels;
  - UInt8's five bit labels, with `IntegerBitwiseBuiltin` carrying an
    `IntegerFormat`, its contract, `evaluate`'s arm and emit's C per format
    (Keith, 2026-12-01);
  - `INT32_ARITHMETIC_RUNTIME`, and `blorp_int32_wrap` for conversions into
    Int32;
  - `Int32Constant`, with its operations unhosted;
  - the grammar's `builtin_type` names and `BUILTIN_TYPE_HELP`;
  - Int32's Q5 wording, the range helps' "use an Int for values outside it",
    and README.md:427.

  The role stays optional until L3, so today's `_base` still compiles.
- **Code:** `emit.brp:1391`, now

  ```blorp
  -- C defines the conversion into each format named here: into Int64, which
  -- holds every source value, exactly, and into the unsigned UInt8, modulo 256.
  -- A signed format narrower than Int64 would need a helper instead.
  CallDefinition(RuntimeFunction(IntegerConvert(_, target)), [argument]):
      match target:
          Int64Format | UInt8Format:
              Ok(
                  output
                      .concat("(${integer_c_type(target)})")
                      .append_local_name(argument.argument_value())
              )
  ```

  gains the helper its comment foresaw:

  ```blorp
          Int32Format:
              Ok(
                  output
                      .concat("blorp_int32_wrap(")
                      .append_local_name(argument.argument_value())
                      .concat(")")
              )
  ```
- **Tests,** on fixtures with their own `_base`, as UInt8's L1 did:
  - an e2e program, run under the harness's `-fsanitize=address,undefined`
    (clang's `undefined` group includes `float-cast-overflow`, as W0's math
    landing relied on) and the strict leak check, covering:
    - wrapping at both ends, `INT32_MIN / -1` and `% -1`;
    - division and remainder by zero, and `-INT32_MIN`;
    - `-2147483648` accepted as an Int32 literal;
    - a `List[Int32]`, a literal pattern, and literals typed by context;
    - UInt8's bit operations on fixtures with their own `uint8.bit_*`
      declarations, with shift counts -1, 0, 7, 8 and 64;
  - rejections, with exact text:
    - `2147483648` and `-2147483649`;
    - mixing, with the Q5 help and the declaration hint;
    - a constant using `+`;
  - a C runtime test (`test_common/test_codegen/test_runtime/`, the direct C
    exception) gets the probe's edge table for every helper;
  - `test_check/test_integer_literals.brp` and `test_int_literal_patterns.brp`
    get Int32 cases.
- **Mutations:**
  - `blorp_int32_divide` without its `INT32_MIN` guard fails the e2e under
    UBSan;
  - an `Int32Format` limit of `INT_MAX` passes `2147483648`;
  - `IntegerDefinition(Int32Format, v)` emitted as `INT64_C(v)` fails a
    `test_codegen/test_emit` case that reads the definition's C;
  - `blorp_int32_wrap` replaced by a cast fails the same suite's conversion
    case;
  - `blorp_uint8_shift_left` or `blorp_uint8_shift_right` without its
    count guard fails the C runtime test, which runs under
    `-fsanitize=address,undefined` as its siblings do: a count of 64 or -1
    is undefined behaviour once promoted to `int`;
  - `uint8.bit_and` emitted as Int's helper fails a `test_emit` case that
    reads its C.
- **Acceptance:** tests above; fixtures and fixed-input C identical; within
  the L1a ceilings.

### L1b, the compiler learns Float32

- **Problem:** `type Float32 = builtin` is "unknown builtin type", and
  `x: Float32 = 0.1` would be a type error even then, because a Float
  literal is always Float.
- **Change:**
  - `Float32Format` and its arms; the labels; `FloatConversion` and
    `int.to_float32` (Q4);
  - `WrittenFloat`, `FloatLiteralValue`, and `float32_rounding.brp`
    (`nearest_float32`, `float32_literal`);
  - in check: literal kinds and `DeferredLiteral`; the range error with the
    spelling; the Float mixing help; the declaration hint, storing
    `DeclaredFloat(FloatLiteralValue)` (Soundness, 4);
  - `FLOAT32_RUNTIME`, `FLOAT32_STRING_RUNTIME` and `c_float32_literal`;
  - verify's own representability check, and `Float32Constant`;
  - `static_shape`'s Float32 arm: it matches `(FloatType(Float64Format),
    FloatConstant(number))` before a fallback, so a Float32 constant would
    reach the mismatch error rather than a compile error (L0's review);
  - the grammar.

  **A preparatory commit** generalizes the integer literal variable to
  `LiteralKind` with only `IntegerLiteralKind`. Fixtures must be identical
  across it, and it is measured against its own parent, as a data-model
  commit inside a landing must be.
- **Code:** `expressions.brp:961`, now

  ```blorp
  FloatExpression(value):
      Ok(PlannedLeaf(AcceptedFloat(value), FloatType, NoUses))
  ```

  becomes `value.plan_float_literal(expectation, slots, body.base_span)`,
  the twin of `plan_integer_literal` (`expressions.brp:974`). It is the one
  place that creates both the `DeferredLiteral` and its
  `UnboundLiteralVariable`'s kind, from the same value, so they cannot
  disagree. It returns
  `PlannedLiteral(DeferredFloat(value))` when the expectation is an unsolved
  variable. At freezing:

  ```blorp
  AcceptedFloat(literal):
      match value.base_type.publish_inference_type(slots, CompleteInference, value.base_span):
          Ok(FloatType(format)):
              selected = literal.nearest.in_format(format)

              if selected.is_finite():
                  Ok(LiteralFloat(selected))
              else:
                  Err(value_error(value.base_span, FloatLiteralOutOfRange(literal.spelling, format)))
          Ok(_):
              Err(checker_invariant(value.base_span, InvalidInferenceWorklist))
          Err(error):
              Err(error)
  ```
- **Tests:**
  - **Unit** (`test_common/test_syntax/test_float32_rounding.brp`):
    - `float32_literal` and `nearest_float32` on about 300 cases drawn from
      both corpora, every class represented, with expected values from the
      exact oracle written into the suite;
    - named cases for each review class: halfway points below and above a
      power of two; 2^-150 exactly (0) and just above (2^-149); the
      overflow edge (`...447.0` accepted, `...448.0` rejected); ties to even
      and subnormals; and the `E`, `e+`, `e-0N` and no-point spellings of
      one halfway point.

    The landing reruns both corpora in full as evidence, with their
    generators kept under `build/`. A Python oracle inside the test run
    would need approval (`blorp/AGENTS.md`).
  - **Check:**
    - literal kinds: `a32 * 0.5`, `Some(0.5)` against `Option[Float32]`,
      `[0.5]` against `List[Float32]`, and a Float literal meeting an
      integer literal;
    - `1 + 0.5`, and `count = 7` then `0.5 + count`, unchanged;
    - the range error;
    - both mixing helps, with no hint for `1.0000000596046447753906`, whose
      Float's shortest text is another Float32, and `3.4028235677973366e+38`
      offered for `3.4028235677973366e38`;
    - `count32 * 0.5`, rejected with "use an expression of type Int32
      here".
  - **e2e:** printing, conversions at the ends, NaN comparisons, `0.0`
    divisors, `16777216.0 + 1.0`, a fixed record of Float32s, and a
    `List[Float32]`; under ASan and UBSan with `float-cast-overflow`.
  - **C runtime:** the conversions' ends and NaN.
- **Mutations:**
  - no halfway resolution: the unit suite fails, and the full corpus
    fails 3,685 cases;
  - `nearest_float32` without the overflow check accepts `...448.0`;
  - a `Float32Format` definition emitted without its `f` suffix fails a
    `test_emit` case;
  - `literal_accepts` letting a Float kind take an integer format makes
    `count = 7` then `0.5 + count` compile, binding `0.5` to Int;
  - the hint offered without its same-Float32 check suggests
    `1.0000000596046448` for `1.0000000596046447753906`.
- **Acceptance:** tests above; all fixtures identical (the deferred literal
  changes no existing program); fixed-input C identical; within the L1b
  ceilings.

### L1c, the float-bit labels

- **Problem:** W6's float bits and B6's Float32 bits are natives in
  `float.brp` and `float32.brp`, which the seed reads, so the seed must host
  their labels before the library can declare them.
- **Change:** `FloatToBitsBuiltin(FloatFormat)` and
  `FloatFromBitsBuiltin(FloatFormat)`, with the labels `float.to_bits`,
  `float.from_bits`, `float32.to_bits` and `float32.from_bits`; their
  contracts and declaration helps; `evaluate`'s unhosted arms; and emit's
  `FLOAT_BITS_RUNTIME` and `FLOAT32_BITS_RUNTIME`, each selected only by a
  call of its format's operations, so no other program's C changes. The
  library is unchanged until L3.

### L2, the seed rotation

A plain rotation onto L1c (`scripts/README.md`, "Rotating the seed pin"),
with the three gates `blorp/AGENTS.md` lists for `bootstrap.env`. Landed as
`b13f4f0e5` pinning `blorp-seed-5f58c6a59213`.

### L3, the library

- **Change:**
  - `type Int32 = builtin` and `type Float32 = builtin` in `_base`, which
    makes both roles mandatory, with a test that a `_base` missing either is
    rejected;
  - each module's functions as the conversions table assigns them, with
    the traits, `INT32_MIN`, `INT32_MAX` and `parse_int32` in `int32.brp`,
    and `is_nan`, `is_finite`, `abs` and the math functions in
    `float32.brp`, each computing in Float and rounding once;
  - `uint8.brp`'s `wrapped_to_uint8`, `clamped_to_uint8`, and UInt8's Q5
    help;
  - W6's `to_bits` and `float_from_bits` in `float.brp`, and Float32's
    `to_bits` and `float32_from_bits` in `float32.brp`, on L1c's labels;
  - `uint8.brp`'s `implements Bitwise for UInt8` on the `uint8.bit_*`
    natives instead of a round trip through Int, with `bit_not` as `bit_xor`
    with 255 (Keith, 2026-12-01);
  - `Exponentiable` for Int32 and Float32 (`^`, `72f7edbe6`). Int32's goes
    through Int and `wrapped_to_int32`, as UInt8's goes through Int, and
    Float32's computes in Float and rounds once. There is no `exp` or
    `pow`;
  - the prelude (Q1);
  - the README's numeric types section, saying:
    - a literal bound to a name is a Float; annotate it to use another
      format;
    - `to_int32()` is an Option only on Int;
    - `parse_float()` then `to_float32()` rounds twice in rare halfway
      cases (Q4);
  - e2e examples of each user-facing example in this plan, the first-use
    program among them.
- **Code:**

  ```blorp
  -- float32.brp. Computes in Float and rounds again: binary64 carries more
  -- than twice binary32's precision plus two bits, so this is the correctly
  -- rounded binary32 square root, as are +, -, * and /.
  pure func square_root(value: Float32) -> Float32:
      value.to_float().square_root().to_float32()
  ```
- **Tests:** the e2e examples above under ASan and the strict leak check; a
  rejection for each mixing help; `parse_int32` strictness; the clash help
  for a prelude name (Q6).
- **Acceptance:** the e2e allocation ceilings that move are re-derived on
  main, each as old times new cost over old cost, as UInt8's L3 did.
  `self-compile-cost` needs `--fixed-input candidate`, since the candidate
  rejects a `_base` without the roles. The prelude clash reads "`log` is
  also a function in the prelude; rename the trait method", unless G1 has
  already made it so.
- **Depends on** G1 (`9a40adea0`), which edits `float.brp`, `int.brp` and
  the prelude first: L3 builds on its `float.brp` and uses `square_root`.
  Also on Q1.

### L4, constants (Q2)

After L2, and with L3 as its second commit (Q2):
- `blorp/AGENTS.md`'s bootstrap subset gains Int32 and Float32;
- `Int32Constant(Int32)` and `Float32Constant(Float32)` replace their
  stand-ins;
- `evaluate` delegates each operation to a `host_*` builtin;
- oracle fixtures for constants on both types follow `CTFE_PLAN.md`'s
  step 3.

Not spiked: its line ceiling is an estimate, and so a growth-audit trigger.

## Ceilings

Set from the spike's compiled code, plus a stated allowance for the review's
small additions, which were not compiled. Production lines exclude tests,
which are reported separately and allowed to grow as needed. Every figure is
re-measured on main at landing time before it binds.

| Landing | Production lines | Fixed input | Own source | Hello world |
| --- | --- | --- | --- | --- |
| L0 | at most 450 gross, +100 net | C identical; allocations +0; instructions at most +0.1% | reported | +0 |
| L1a | +263 net, landed (estimated +180, then +210; see below) | C identical; allocations at most +20; instructions at most +0.1% | reported | at most +15 |
| L1b | +842 net, landed (within the +847 corrected ceiling in "L1b results") | C identical; allocations +50 (at most +100); instructions +0.115% (at most +0.18%) | reported | at most +15 |
| L1c | +92 net, landed (no ceiling was set; measured) | C identical; allocations +0 | reported | +0 |
| L2 | `bootstrap.env` only (`+5 −5`, landed `b13f4f0e5`) | — | — | — |
| L3 | library `+518` net (corrected ceiling `520` from `380`, see "L3 results"); compiler `+2` net (at most `+10`) | `--fixed-input candidate`: C identical, allocs `+0`, insns `+0.020%` | allocs `+0.079%`, insns `+0.076%` | `+5,606` allocations (at most `+12,000`), insns `+11.4%`, C identical |
| L4 | compiler `+14` net (at most `+120`) | C identical, allocs `+0` (ceiling `+0`), insns `−0.007%` (stage 2: `+0.061%`) | allocs `+0.040%`, insns `+0.074%` | `+0` allocations (ceiling `+0`), insns `+0.18%`, C identical |

- The fixed-input row binds, as `blorp/AGENTS.md` says; the own-source row
  grows with the source and is reported. L0's instruction ceiling and the
  spike's +0.065% are within 0.05%, so L0 measures with `--rounds 5`.
- **The allowances,** not compiled:
  - L1a, over the spike's +134: Q5 and the range helps, and the grammar
    and help names. On 2026-12-01 the coordinator moved L1a's ceiling from
    +180 to +210 under the standing delegation, after Keith's two decisions
    that day. The two Float primitives (about 15 lines) are gone, and UInt8's
    bit operations (about 45, an estimate, so a growth-audit trigger) are
    in. It landed at +263 ("L1a results");
  - L1b, over +741: `int.to_float32`, `WrittenFloat`, `DeferredLiteral`,
    `FloatConversion`, the reworked hint and verify's own check;
  - L3, over the spike's 324 library lines: the table's added pairs.
- **e2e ceilings that move,** measured by the spike's e2e runs at
  `7618bcbaa`:
  - **L1:** no allocation ceiling. The `append_modules` pin goes from 1,405
    to 1,415, and L1a and L1b each seed one word.
  - **L3:** 79 allocation ceilings, which the L3 library's compile exceeds
    by 8,920 to 10,424 allocations each; that column of
    `build/games/w5/l3-moved-ceilings.txt` is the excess over each ceiling.
    Q6's fixture fails until G1's rename.
  - With `INSTRUCTION_CHECK=on`: about 650 of 698 instruction ceilings,
    against about 92M instructions per compile. The CI jobs do not hold
    instruction ceilings.

## Risks

- **The prelude's cost (Q1)** is the largest user-visible cost, and G1 adds
  to it.
- **No suite tests that Float32 rounds at every operation.** The e2e
  harness's `-std=c11 -O0` cannot fuse, so removing the contraction pragmas
  would pass every test. A future GCC build in gnu mode at `-O2` is the
  first place a regression could show. The probe in "Soundness", 3 is the
  evidence, and it reruns by hand.
- **`-ffp-contract=fast`** defeats Float's and Float32's rounding guarantee,
  and nothing can detect it. W2 lets programs pass C flags (G8); W2 must
  keep them off the generated C, or reject `-ffp-contract`.
- **The halfway comparison** is new arithmetic in the compiler. Both
  corpora and the 3,685-case mutation make a regression visible. The
  literal's exponent must fit Int; a literal whose exponent does not cannot
  be near a binary32, so that case keeps the binary64's rounding.
- **The optional roles in L1** are a temporary state until L3, as UInt8's
  was.
- **Pre-existing, found by the spike, not W5's to fix:**
  - The compiler segfaults (exit 139) on a function of about 4,000
    statements, at base `7618bcbaa` too: stack exhaustion on long bodies.
  - `evaluate`'s "The seed predates these" arm for bitwise, math and Int and
    Float conversions is stale: seed `1ecf1a4690c8` hosts them
    (`db6f29133` is its ancestor), so constants could delegate them now.

## Follow-ups

- Operator-specific mixing messages, such as "cannot multiply Float32 by
  Float", for every format ("Soundness", 4).
- Narrowing the trait-method clash rule, optional (Q6).
- `parse_float32` as a native `strtof`, when a consumer needs it (Q4).
- The declaration hint echoing a Float literal as written, as revision 2
  designed, once carrying the spelling costs no allocation per
  literal-declared local ("Soundness", 4; L1b).
- A dedicated constant-evaluation diagnostic for `to_bits`/`float_from_bits`/
  `float32_from_bits`, explaining that float bit inspection stays out of
  constants for cross-platform NaN determinism rather than reusing the
  seed-predates-operation message (L4 review).
