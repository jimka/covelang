# std::types — Implementation Plan

## Overview

A new standard-library module family, `std::types`, gives Cove programs and std one place for the basic type names and their limits (user decisions, 2026-11-27). It has three submodules:

- `std::types::integer` passes on the integer type names of `stdint.h` and `stddef.h`, with `max_align_t` and `nullptr_t`, and the limits of `stdint.h` and `limits.h`.
- `std::types::floating` passes on `float.h`'s limits.
- `std::types::vector` declares Cove typedefs for the common vector types (spec 7.11): `Vec2f` to `Vec4u` for geometry and graphics, and `Vec16u8` to `Vec4f64` for 16- and 32-byte SIMD.

`std::types` itself re-exports all three whole, so `import std::types;` brings every name. The C names come from std's libc topics ([lib/std/libc/stdint.cove](../lib/std/libc/stdint.cove), [stddef.cove](../lib/std/libc/stddef.cove), [limits.cove](../lib/std/libc/limits.cove)) through `export import … { list }` (spec 2.2). The change touches only `lib/`, one test file and the documentation: no compiler change.

**Budget: at most 60 lines of code in `lib/std/types.cove` and `lib/std/types/*.cove`**, not counting blank lines and comments (about 100 lines in total), **and none in `src/`**. A prototype of all four files came to 56 lines of code and 96 in total, and it passed every check of `## Verification` that does not need the documentation.[^prototype]

---

## Architecture Decisions

### Four modules: `std::types` re-exports three submodules whole

`lib/std/types.cove` holds three whole re-exports and nothing else. `lib/std/types/integer.cove`, `floating.cove` and `vector.cove` each import only what they use. A module file beside a directory of the same name follows `std::mem` and `std::mem::arena` ([lib/std/mem.cove](../lib/std/mem.cove), [lib/std/mem/arena.cove](../lib/std/mem/arena.cove), spec 2.6). Passing on a libc topic's names by list follows `std::io` ([lib/std/io.cove:10](../lib/std/io.cove#L10)) and `std::mem` ([lib/std/mem.cove:8](../lib/std/mem.cove#L8)).

The whole re-export of a submodule is new in std. No std module re-exports another module whole yet, but spec 2.2 defines it, and it is the only way to make one import bring three modules' names.[^whole-reexport]

| Importer writes | Then it uses | Why |
|---|---|---|
| `import std::types;` | `int32_t`, `INT32_MAX`, `FLT_EPSILON` unqualified, also `types::INT32_MAX`; `types::Vec4f` | C names pass on unqualified and as `m::name`; a Cove typedef is `m::name`, found at depth 1 (spec 2.5) |
| `import std::types { Vec4f };` | `Vec4f` unqualified, the rest as above | a list names whatever `types::Vec4f` names, here a declaration of the re-exported `vector` |
| `import std::types::vector;` | `vector::Vec4f`; no `int32_t` | `vector` imports `std::libc::stdint` plainly, which passes nothing on |
| `import std::types::integer;` | `int32_t`, `SIZE_MAX`, `CHAR_BIT` | the submodule alone |

### `integer` passes on these names

From `std::libc::stdint`: `int8_t`, `int16_t`, `int32_t`, `int64_t`, `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `intptr_t`, `uintptr_t`, `intmax_t`, `uintmax_t`, and the limits `INT8_MIN` … `INT64_MIN`, `INT8_MAX` … `INT64_MAX`, `UINT8_MAX` … `UINT64_MAX`, `INTPTR_MIN`, `INTPTR_MAX`, `UINTPTR_MAX`, `INTMAX_MIN`, `INTMAX_MAX`, `UINTMAX_MAX`, `PTRDIFF_MIN`, `PTRDIFF_MAX`, `SIZE_MAX`.

From `std::libc::stddef`: `size_t`, `ptrdiff_t`, `max_align_t`, `nullptr_t`.

From `std::libc::limits` (`limits.h`'s half): `CHAR_BIT`, `CHAR_MIN`, `CHAR_MAX`, `SCHAR_MIN`, `SCHAR_MAX`, `UCHAR_MAX`, `SHRT_MIN`, `SHRT_MAX`, `USHRT_MAX`, `INT_MIN`, `INT_MAX`, `UINT_MAX`, `LONG_MIN`, `LONG_MAX`, `ULONG_MAX`, `LLONG_MIN`, `LLONG_MAX`, `ULLONG_MAX`.

Nothing else: no `int_least*_t` or `int_fast*_t`, no `*_WIDTH` macros, no `INT64_C` and friends, and none of `inttypes.h`'s functions or `PRI`/`SCN` macros.[^integer-list] `int128_t` and `uint128_t` are keywords and need no import (spec 7.10).

### `floating` passes on `float.h`'s limits for all three floating types

`FLT_RADIX`, then for each prefix `FLT_`, `DBL_` and `LDBL_`: `MANT_DIG`, `DIG`, `DECIMAL_DIG`, `EPSILON`, `MIN`, `TRUE_MIN`, `MAX`, `MIN_EXP`, `MAX_EXP`, `MIN_10_EXP`, `MAX_10_EXP`. Thirty-four names, all from `std::libc::limits`.[^ldbl] `INFINITY` and `NAN` are not included: clang 18's `float.h`, which libclang reads, does not define them, and `math.h` links `libm`.[^infinity]

### `vector` declares 32 typedefs with `stdint.h` lane types

`vector` writes its lane types as `int32_t`, `uint8_t` and so on, so it imports `std::libc::stdint` with a plain import.[^lane-types] The names follow the CamelCase rule for types:

| Family | Names | Lane type, count | Size |
|---|---|---|---|
| geometry, `float` | `Vec2f`, `Vec3f`, `Vec4f` | `float` × 2, 3, 4 | 8, 16, 16 |
| geometry, `double` | `Vec2d`, `Vec3d`, `Vec4d` | `double` × 2, 3, 4 | 16, 32, 32 |
| geometry, `int32_t` | `Vec2i`, `Vec3i`, `Vec4i` | `int32_t` × 2, 3, 4 | 8, 16, 16 |
| geometry, `uint32_t` | `Vec2u`, `Vec3u`, `Vec4u` | `uint32_t` × 2, 3, 4 | 8, 16, 16 |
| 16-byte SIMD | `Vec16u8`, `Vec16i8`, `Vec8u16`, `Vec8i16`, `Vec4u32`, `Vec4i32`, `Vec2u64`, `Vec2i64`, `Vec4f32`, `Vec2f64` | `uint8_t` × 16 … `double` × 2 | 16 |
| 32-byte SIMD | `Vec32u8`, `Vec32i8`, `Vec16u16`, `Vec16i16`, `Vec8u32`, `Vec8i32`, `Vec4u64`, `Vec4i64`, `Vec8f32`, `Vec4f64` | `uint8_t` × 32 … `double` × 4 | 32 |

The SIMD names follow the geometry names' scheme (user decision, 2026-11-27, chosen over `U8x16` and Neon's `Uint8x16`): `Vec`, the lane count, then `u`, `i` or `f` and the lane width in bits, so `Vec16u8` is 16 lanes of `uint8_t` and `Vec4f32` 4 of `float`. The geometry names are the short form for 2 to 4 lanes of `float`, `double`, `int32_t` and `uint32_t`.

Typedefs are transparent (spec 7.11, Types), so names of one lane type and count are one type. The documentation states these identities, and the test checks them:

| Same type | Why |
|---|---|
| `Vec4f`, `Vec4f32`, `__m128`, a user's `typedef float V4 [[vector(4)]];` | `float` × 4 |
| `Vec4i`, `Vec4i32`, and the type of `a < b` for two `Vec4f` | `int32_t` × 4; the lane mask of 4-byte lanes is `int` (spec 7.11, Operators) |
| `Vec2d` and `Vec2f64`; `Vec4d` and `Vec4f64`; `Vec4u` and `Vec4u32` | same lane type and count |
| `Vec3f` and `Vec4f` | not the same: 3 lanes against 4 |

Each signed SIMD name is the lane mask of its lane width and count, as Cove types masks: `Vec2i64 m = d < 2;` for a `Vec2f64 d`, `Vec16i8 m = u < 1;` for a `Vec16u8 u`. With clang a mask of 8-byte or 1-byte lanes is C's `long long` or `char` vector, which converts to `Vec2i64` or `Vec16i8` by value but not by pointer; the documentation says so.[^masks] 3-lane types take the space of 4 lanes (spec 7.11, Three lanes): `Vec3f` 16 bytes, `Vec3d` 32.

### Existing std modules keep their libc imports

`std::mem`, `std::string`, `std::test` and the others keep `export import std::libc::stddef { size_t };` and their other topic imports. This plan adds modules and changes no existing one.[^no-switch] A program that imports both `std::mem` and `std::types` sees `size_t` from both. It is one C declaration, so the two do not clash (checked in the prototype).

### Documentation and test file names avoid a module named `types`

The page's whole-file example is `// vectors.cove`, not `// types.cove`. A module named `types` gets the header guard `COVE_TYPES_H`, which is also `cove_types.h`'s guard, so its generated C does not compile.[^guard] This plan does not fix that compiler bug (see `## Non-Goals`). The test file is `types_test.cove`, whose guard `COVE_TYPES_TEST_H` is distinct.

---

## Public API

The C names keep C's types and values. Importers see them unqualified and as `types::NAME`, `integer::NAME` or `floating::NAME` (spec 2.2, 2.5).

### `std::types` (`lib/std/types.cove`)

```cove
export import std::types::integer;
export import std::types::floating;
export import std::types::vector;
```

### `std::types::integer` (`lib/std/types/integer.cove`)

```cove
export import std::libc::stdint {
    int8_t, int16_t, int32_t, int64_t, uint8_t, uint16_t, uint32_t, uint64_t, intptr_t, uintptr_t, intmax_t, uintmax_t,
    INT8_MIN, INT16_MIN, INT32_MIN, INT64_MIN, INT8_MAX, INT16_MAX, INT32_MAX, INT64_MAX,
    UINT8_MAX, UINT16_MAX, UINT32_MAX, UINT64_MAX,
    INTPTR_MIN, INTPTR_MAX, UINTPTR_MAX, INTMAX_MIN, INTMAX_MAX, UINTMAX_MAX, PTRDIFF_MIN, PTRDIFF_MAX, SIZE_MAX
};
export import std::libc::stddef { size_t, ptrdiff_t, max_align_t, nullptr_t };
export import std::libc::limits {
    CHAR_BIT, CHAR_MIN, CHAR_MAX, SCHAR_MIN, SCHAR_MAX, UCHAR_MAX, SHRT_MIN, SHRT_MAX, USHRT_MAX,
    INT_MIN, INT_MAX, UINT_MAX, LONG_MIN, LONG_MAX, ULONG_MAX, LLONG_MIN, LLONG_MAX, ULLONG_MAX
};
```

### `std::types::floating` (`lib/std/types/floating.cove`)

```cove
export import std::libc::limits {
    FLT_RADIX,
    FLT_MANT_DIG, FLT_DIG, FLT_DECIMAL_DIG, FLT_EPSILON, FLT_MIN, FLT_TRUE_MIN, FLT_MAX,
    FLT_MIN_EXP, FLT_MAX_EXP, FLT_MIN_10_EXP, FLT_MAX_10_EXP,
    DBL_MANT_DIG, DBL_DIG, DBL_DECIMAL_DIG, DBL_EPSILON, DBL_MIN, DBL_TRUE_MIN, DBL_MAX,
    DBL_MIN_EXP, DBL_MAX_EXP, DBL_MIN_10_EXP, DBL_MAX_10_EXP,
    LDBL_MANT_DIG, LDBL_DIG, LDBL_DECIMAL_DIG, LDBL_EPSILON, LDBL_MIN, LDBL_TRUE_MIN, LDBL_MAX,
    LDBL_MIN_EXP, LDBL_MAX_EXP, LDBL_MIN_10_EXP, LDBL_MAX_10_EXP
};
```

### `std::types::vector` (`lib/std/types/vector.cove`)

```cove
import std::libc::stdint;

typedef float Vec2f [[vector(2)]];
typedef float Vec3f [[vector(3)]];
typedef float Vec4f [[vector(4)]];
typedef double Vec2d [[vector(2)]];
typedef double Vec3d [[vector(3)]];
typedef double Vec4d [[vector(4)]];
typedef int32_t Vec2i [[vector(2)]];
typedef int32_t Vec3i [[vector(3)]];
typedef int32_t Vec4i [[vector(4)]];
typedef uint32_t Vec2u [[vector(2)]];
typedef uint32_t Vec3u [[vector(3)]];
typedef uint32_t Vec4u [[vector(4)]];

typedef uint8_t Vec16u8 [[vector(16)]];
typedef int8_t Vec16i8 [[vector(16)]];
typedef uint16_t Vec8u16 [[vector(8)]];
typedef int16_t Vec8i16 [[vector(8)]];
typedef uint32_t Vec4u32 [[vector(4)]];
typedef int32_t Vec4i32 [[vector(4)]];
typedef uint64_t Vec2u64 [[vector(2)]];
typedef int64_t Vec2i64 [[vector(2)]];
typedef float Vec4f32 [[vector(4)]];
typedef double Vec2f64 [[vector(2)]];

typedef uint8_t Vec32u8 [[vector(32)]];
typedef int8_t Vec32i8 [[vector(32)]];
typedef uint16_t Vec16u16 [[vector(16)]];
typedef int16_t Vec16i16 [[vector(16)]];
typedef uint32_t Vec8u32 [[vector(8)]];
typedef int32_t Vec8i32 [[vector(8)]];
typedef uint64_t Vec4u64 [[vector(4)]];
typedef int64_t Vec4i64 [[vector(4)]];
typedef float Vec8f32 [[vector(8)]];
typedef double Vec4f64 [[vector(4)]];
```

---

## Ordered Implementation Steps

Every new `lib/` file starts with the three-line license header of [lib/std/mem.cove:1-3](../lib/std/mem.cove#L1), then a blank line, then a `//` header comment naming the module and pointing to `docs/std/types.md`, as [lib/std/libc/stdint.cove:5-6](../lib/std/libc/stdint.cove#L5) does. Lines stay within 120 columns.

1. **`std::types::integer`.** Create `lib/std/types/integer.cove` with the header comment `// std::types::integer: the integer types of stdint.h and stddef.h, with max_align_t and nullptr_t, and the limits of stdint.h and limits.h, passed on from std's libc topics; see the standard library reference, docs/std/types.md in the Cove repository.` (wrapped), then the three `export import` lines of `## Public API`. Check: `grep -c 'export import' lib/std/types/integer.cove` prints 3.
2. **`std::types::floating`.** Create `lib/std/types/floating.cove` with the header comment `// std::types::floating: float.h's limits of float, double and long double, passed on from std::libc::limits; see the standard library reference, docs/std/types.md in the Cove repository.` (wrapped), then its `export import` of `## Public API`. Check: `grep -oE '\b(FLT|DBL|LDBL)_[A-Z0-9_]+' lib/std/types/floating.cove | sort -u | wc -l` prints 34.
3. **`std::types::vector`.** Create `lib/std/types/vector.cove` with a header comment of four lines: the module's purpose and the docs pointer; that typedefs are transparent, so a name here is the same type as any vector of its lane type and count (`Vec4f` is `Vec4f32`, a user's own typedef or a header's `__m128`); and that the lane types are `stdint.h`'s, so `int64_t` lanes match a user's `int64_t` typedef on every target. Then `import std::libc::stdint;` and the 32 typedefs of `## Public API` in three groups, one doc comment per group, as the capacity types share one at [lib/std/vec.cove:20-27](../lib/std/vec.cove#L20):
    - geometry: "2 to 4 lanes of `float` (f), `double` (d), `int32_t` (i) and `uint32_t` (u); a 3-lane vector is stored as 4 lanes, so `Vec3f` takes 16 bytes and `Vec3d` 32; `Vec2i`, `Vec3i` and `Vec4i` are the lane masks of the float vectors' ordering comparisons";
    - 16-byte SIMD: "an SSE2 or Neon register, named Vec, the lane count, then u unsigned, i signed or f floating and the lane width in bits; each signed one is the lane mask of the comparisons of its lane width and count";
    - 32-byte SIMD: "an AVX2 register, named as the 16-byte ones; without AVX the C compiler uses two registers".

    Check: `grep -c '^typedef' lib/std/types/vector.cove` prints 32.
4. **`std::types`.** Create `lib/std/types.cove` with the header comment `// std::types: the basic type names and their limits in one import, which re-exports its three submodules whole; see the standard library reference, docs/std/types.md in the Cove repository.` (wrapped), then its three lines of `## Public API`. Check: `make && cat lib/std/types.cove lib/std/types/*.cove | grep -cvE '^\s*($|//|/\*|\*)'` prints at most 60.
5. **Test.** Create `tests/std/source/types_test.cove` with the cases of `## Expected Behaviour` (no license header: test programs carry none). Start it like [tests/std/source/error_test.cove:5-12](../tests/std/source/error_test.cove#L5): a `//` line naming what it tests, then exactly two imports, `import std::types { Vec4f, Vec4i };` and `import std::test;`. No other import, so the test shows that `std::types` alone brings the names.[^test-imports] Check: `cd tests/std && ../../build/debug_checked/cove test --filter types_test` reports 3 passed.
6. **Reference page.** Create `docs/std/types.md` as `## Documentation Impact` describes. Check: `bash tests/run.sh` (or `make test`) passes the `docs/std/types.md` document case.
7. **Index and site.** In [docs/std/README.md:10](../docs/std/README.md#L10), add after the `std::libc` line: `` - [`std::types`](types.md), the type names of `stdint.h` and `stddef.h` with the integer and floating limits, and names for the common vector types. `` (wrapped at 120 columns, continuation indented two spaces). In [mkdocs.yml:65](../mkdocs.yml#L65), add `      - std/types.md` after `      - std/libc.md`. Check: `make docs` succeeds.
8. **Other documents.** Make the edits listed under `## Documentation Impact` in `docs/std/libc.md`, `README.md`, `ROADMAP.md`, `docs/rationale.md`, `docs/tour.md` and `docs/from-c.md`. Check: `grep -c 'std::types' README.md ROADMAP.md docs/rationale.md docs/tour.md docs/from-c.md docs/std/libc.md` prints at least 1 per file.
9. **CLAUDE.md.** Add the decisions bullet of `## Documentation Impact` after [CLAUDE.md:52](../CLAUDE.md#L52) (the C standard library bullet). Check: `grep -c 'std::types' CLAUDE.md` prints at least 1.
10. **Full run.** `make test`. Check: no failure, and the three `std` runs (debug, `--release`, `--release --cflag -UNDEBUG`) each run 3 more tests than before.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/types.cove` |
| Create | `lib/std/types/integer.cove` |
| Create | `lib/std/types/floating.cove` |
| Create | `lib/std/types/vector.cove` |
| Create | `tests/std/source/types_test.cove` |
| Create | `docs/std/types.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `docs/std/libc.md` |
| Modify | `README.md` |
| Modify | `ROADMAP.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All cases in `tests/std/source/types_test.cove` are unit tests that `cove test` runs. The test file's only imports are `import std::types { Vec4f, Vec4i };` and `import std::test;`. `std::test` passes on `size_t`, so the cases prove `std::types` through the other names.

### `vector_types_have_their_sizes_and_lanes`

A file-scope `struct Shape { const char *name; size_t size; size_t lane_size; size_t expected_size; size_t expected_lanes; }`, and inside the test function an array of it with one row per vector name, all 32. The array is local because pass 1 cannot read `sizeof(types::Vec2f)` at file scope. A row reads `{ "Vec2f", sizeof(types::Vec2f), sizeof(((types::Vec2f){})[0]), 8, 2 }`. A loop calls `test::checkf(s.size == s.expected_size && s.size / s.lane_size == s.expected_lanes, "%s: %zu bytes, %zu lanes", …)`. Storage lanes, which the check divides out, are 4 for the 3-lane types.

| Name | `sizeof` | lanes in storage |
|---|---|---|
| `Vec2f` | 8 | 2 |
| `Vec3f` | 16 | 4 |
| `Vec4f` (listed, unqualified) | 16 | 4 |
| `Vec3d` | 32 | 4 |
| `Vec2i`, `Vec2u` | 8 | 2 |
| `Vec16u8` | 16 | 16 |
| `Vec8i16` | 16 | 8 |
| `Vec2f64` | 16 | 2 |
| `Vec32u8` | 32 | 32 |
| `Vec16u16` | 32 | 16 |
| `Vec4f64` | 32 | 4 |

The other names follow the table in `## Architecture Decisions`.

### `one_shape_is_one_type`

These are compile-time checks: each pointer initialization compiles only when the two types are one. Each pointer is then read once in a check, so `-Wunused-variable` stays quiet.

- `Vec4f v = { 1, 2, 3, 4 }; types::Vec4f32 *same = &v;`
- `typeof(v < v) mask = v < *same; Vec4i *mask_type = &mask;`, then `test::equal<int32_t>((*mask_type)[0], 0);`
- `types::Vec4i32 *` from `&` a `Vec4i`; `types::Vec4u32 *` from `&` a `types::Vec4u`; `types::Vec2f64 *` from `&` a `types::Vec2d`; `types::Vec4f64 *` from `&` a `types::Vec4d`.
- A file-scope typedef of the test's own, `typedef uint8_t Bytes [[vector(16)]];`, and `Bytes *own = &u;` for a `types::Vec16u8 u = {};`. Then `*own -= 1;` and `test::equal<uint8_t>(u[15], UINT8_MAX);`, which also shows the lanes are unsigned.
- By value: `types::Vec2i64 m = d < 2;` for `types::Vec2f64 d = { 1, 2 };`, then `test::equal<int64_t>(m[0], -1);` and `test::equal<int64_t>(m[1], 0);`. No pointer is used here, since clang's 8-byte mask is a `long long` vector.

### `limits_are_visible_and_right`

Each name is used unqualified unless the row says otherwise. Values assume a 64-bit LP64 target, which is all Cove targets.

| Check | Expected |
|---|---|
| `test::equal<int32_t>(INT32_MAX, 2147483647)` | pass |
| `test::equal<int64_t>(types::INT64_MIN, -INT64_MAX - 1)` | pass; the qualified form reaches a C name |
| `test::equal<uint8_t>(UINT8_MAX, 255)` | pass |
| `test::equal<size_t>(SIZE_MAX, (size_t)-1)` | pass |
| `test::equal<ptrdiff_t>(PTRDIFF_MAX, INTPTR_MAX)` | pass |
| `test::equal<int>(CHAR_BIT, 8)` | pass |
| `test::equal<int>(INT_MAX, INT32_MAX)` | pass |
| `test::equal<long>(LONG_MAX, INT64_MAX)` | pass |
| `test::equal<float>(FLT_EPSILON, 0x1p-23f)` | pass |
| `test::equal<double>(DBL_EPSILON, 0x1p-52)` | pass |
| `test::equal<int>(DBL_MANT_DIG, 53)` | pass |
| `test::check(LDBL_MANT_DIG >= DBL_MANT_DIG)` | pass |
| `nullptr_t none = nullptr;` then `test::check(none == nullptr && alignof(max_align_t) >= alignof(double))` | pass |

### Cases checked by hand, not in the test

These were checked with the prototype. Each needs a second file, or an error, which a `cove test` run cannot hold.

| Program | Result |
|---|---|
| `import std::types { Vec4f };` and `typedef float Vec4f [[vector(4)]];` in one file | error: `imported name 'Vec4f' clashes with typedef 'Vec4f' declared in this module` (spec 2.5) |
| `import std::types;` and the file's own `typedef float Vec4f [[vector(4)]];` | compiles; `types::Vec4f` and `Vec4f` are one type, and an `impl Vec4f` in the file gives `types::Vec4f32` values its methods |
| a project module with `export import std::types::integer { int32_t, INT32_MAX };`, imported by `main.cove` | `main.cove` sees `int32_t` and `INT32_MAX` unqualified and `mine::INT32_MAX`: a list may name what the listed module only re-exports |
| `import std::types::vector;` alone | `vector::Vec4f` works; no `int32_t` is visible |
| `import std::types; import std::mem;` using `size_t` | compiles: one C declaration through two modules |

---

## Verification

- `make` and `make test` pass. `make test` compiles the new page's whole-file block with the strict flags, builds the site with `mkdocs build --strict` and runs `tests/std` three times.
- Budget: `cat lib/std/types.cove lib/std/types/*.cove | grep -cvE '^\s*($|//|/\*|\*)'` prints at most 60, and `git diff main --stat -- src/` prints nothing.
- `grep -rn 'std::types' docs/std/README.md mkdocs.yml` finds the index line and `grep -n 'std/types.md' mkdocs.yml` the nav entry.
- With clang: `cd tests/std && ../../build/debug_checked/cove test --filter types_test --cc clang -Werror` passes, which shows that no test relies on gcc's mask types.
- By hand, the table "Cases checked by hand" above, each as a single file run with `build/debug_checked/cove run`.

---

## Documentation Impact

### `docs/std/types.md` (new)

Follow the shape of [docs/std/mem.md](../docs/std/mem.md) and [docs/std/text.md](../docs/std/text.md): a title `# std::types`, the back-link `[The standard library](README.md)`, an introduction, a whole-file example with its output, then one section per submodule. Wrap prose at 120 columns. Put a blank line before every list, and indent anything inside a list item by four spaces.

1. Introduction, in four or five sentences:
    - `std::types` is the basic type names and their limits.
    - `std::types::integer` passes on the integer types of `stdint.h` and `stddef.h` with their limits and `limits.h`'s, `std::types::floating` `float.h`'s limits, and `std::types::vector` declares names for the common vector types (spec 7.11).
    - `import std::types;` brings all three. Each submodule may be imported alone.
    - The C names are visible unqualified and as `types::INT32_MAX`. The vector names are `types::Vec4f`, or unqualified through a list, `import std::types { Vec4f };`.
    - `int128_t` and `uint128_t` need no import ([spec 7.10](../spec.md#710-128-bit-integers)). For `inttypes.h`'s `PRId64` and functions, import `std::libc::stdint`.
    - When the importing file already binds a module named `types`, import this one under another name: `import std::types as basic;`.
2. The example, a whole file that `make test` builds and runs. The prototype compiled it with the strict flags and gcc 13 and clang 18:

    ```cove
    // vectors.cove
    import std::io;
    import std::types;

    int main() {
        types::Vec4f a = { 1, 2, 3, 4 };
        types::Vec4f b = a * 2 - 1;
        types::Vec4i below = b < 4;

        io::printf("b is %g %g %g %g, and %d of its lanes are below 4\n", (double)b.x, (double)b.y, (double)b.z,
                   (double)b.w, -(below.x + below.y + below.z + below.w));
        io::printf("a Vec3f takes %zu bytes, a Vec32u8 %zu\n", sizeof(types::Vec3f), sizeof(types::Vec32u8));
        io::printf("int32_t reaches %d, size_t %zu, and floats near 1 are %g apart\n", INT32_MAX, SIZE_MAX,
                   (double)FLT_EPSILON);

        return 0;
    }
    ```

    followed by "It prints:" and a `console` block:

    ```console
    b is 1 3 5 7, and 2 of its lanes are below 4
    a Vec3f takes 16 bytes, a Vec32u8 32
    int32_t reaches 2147483647, size_t 18446744073709551615, and floats near 1 are 1.19209e-07 apart
    ```

3. `## std::types::integer`: a table `| Names | From |` with three rows, the type names (`stdint.h`, `stddef.h`), the `stdint.h` limits and the `limits.h` limits, each listing its names as in `## Public API`. Then one sentence: the least and fast types, the `*_WIDTH` and `INT64_C` macros and `inttypes.h` stay in `std::libc::stdint`.
4. `## std::types::floating`: one paragraph with `FLT_RADIX` and the eleven suffixes, shared by `FLT_`, `DBL_` and `LDBL_`. Add that `long double` differs between targets (80-bit x87 on x86-64, 128-bit on aarch64 Linux), so the `LDBL_` values do too. Close with: `INFINITY` and `NAN` come with `std::libc::math`.
5. `## std::types::vector`:
    - The family table of `## Architecture Decisions` (Family, Names, Lane type and count, Size).
    - A paragraph on identity. Typedefs are transparent, so a name is the same type as every vector of its lane type and count: `Vec4f` is `Vec4f32`, `immintrin.h`'s `__m128` and a user's own `typedef float V4 [[vector(4)]];`. They share impls and generic copies. Link [spec 7.11](../spec.md#711-vector-types).
    - A paragraph on masks. `Vec2i`, `Vec3i` and `Vec4i` are the masks of `Vec2f`, `Vec3f` and `Vec4f` comparisons, and each signed SIMD name the mask of its lane width and count. With clang, a mask of 8-byte or 1-byte lanes is a `long long` or `char` vector: it converts to `Vec2i64` or `Vec16i8` by value, but a pointer to one is not a pointer to the other.
    - A paragraph on 3 lanes: they are stored as 4 (`Vec3f` 16 bytes, `Vec3d` 32), so keep packed points in `float[3]` or a struct (spec 7.11, Three lanes).
    - A paragraph on 32-byte vectors: without AVX in the C flags, the C compiler splits them into two 16-byte registers.
    - A closing sentence: the names have no methods. Operators, swizzles and comparisons are the language's, and functions such as `dot` belong to a later `std::math`.
6. `- Cost:` bullet, after the vector section. The modules hold no code and add no C file. `integer` and `floating` have no header of their own. When the header cache misses, libclang reads the topics they import (`std::libc::stdint`, `stddef` and `limits`) once each, as [docs/std/libc.md](../docs/std/libc.md) describes.

### Other pages

- [docs/std/README.md:10](../docs/std/README.md#L10): the index line of step 7.
- [mkdocs.yml:65](../mkdocs.yml#L65): the nav entry of step 7.
- [docs/std/libc.md:11](../docs/std/libc.md#L11): after `- Other C headers: …`, add `` - The type names and their limits alone, with names for vector types: [`std::types`](types.md). ``
- [README.md:75](../README.md#L75): add `` `std::types` `` to the list of std modules, after `` `std::libc` ``.
- [ROADMAP.md:5](../ROADMAP.md#L5): add `` `std::types` (the type names, their limits and names for vector types) `` after the `std::libc` item.
- [docs/rationale.md:848](../docs/rationale.md#L848): add `` `std::types`, the type names and their limits with names for vector types, `` after `std::libc`'s item. In the **Why** paragraph that follows the example, add one sentence: "`std::types` gathers the type names, their limits and the common vector types in one import; typedefs are transparent, so its `Vec4f` is the same type as a user's own or a header's `__m128`." In **Not chosen**, after the bullet at [docs/rationale.md:896](../docs/rationale.md#L896), add two bullets:
    - "Short names such as `i32` and `u8`: they change no semantics and differ between targets (`i64` is `long` on Linux and `long long` on macOS), so they stay deferred (NOTES.md item 11)."
    - "The vector names in `std::simd` or `std::vector`: the module also holds the scalar types and limits, and `std::types` says what it holds."
- [docs/tour.md:468](../docs/tour.md#L468): after "…and methods through `impl Vec3` as for `int`.", add "`std::types` names the common ones, `types::Vec3f` and `types::Vec16u8` among them."
- [docs/from-c.md:179](../docs/from-c.md#L179): in the "In Cove" cell, add ", or `types::Vec3f` from `import std::types;`". After [docs/from-c.md:140](../docs/from-c.md#L140), add the row `` | `#include <stdint.h>` and `<limits.h>` for `int32_t` and `INT32_MAX` | `import std::types;` | [The standard library](rationale.md#the-standard-library) | ``.
- `docs/spec.md`: no change. std is not part of the language.

### CLAUDE.md

After [CLAUDE.md:52](../CLAUDE.md#L52), add:

"- Type names (user decisions, 2026-11-27): `std::types` (`lib/std/types.cove`) holds the basic type names and their limits, in std rather than `std::simd` or `std::vector`; it re-exports `std::types::integer`, `std::types::floating` and `std::types::vector` whole, so `import std::types;` brings every name; `integer` passes on the integer types of `stdint.h` and `stddef.h` (with `max_align_t` and `nullptr_t`) and the limits of `stdint.h` and `limits.h` by list from `std::libc::stdint`, `stddef` and `limits`, `floating` passes on `float.h`'s limits, and `vector` declares vector typedefs, the SIMD ones named `Vec<lanes><u|i|f><bits>` (`Vec16u8`, `Vec4f32`), in the scheme of the game names `Vec3f`, rather than `U8x16` or Neon's `Uint8x16`; no short aliases such as `i32` (NOTES.md item 11 stays deferred). Plan choices, not the user's and open to change (`plans/implemented/std-types.md`): the module layout; no least or fast types, `*_WIDTH` or `INT64_C` macros; `LDBL_` limits included, `INFINITY` and `NAN` left to `math.h`; the 32 vector names, `Vec2f`…`Vec4u` (`float`, `double`, `int32_t`, `uint32_t`, 2 to 4 lanes) and the 16- and 32-byte SIMD sets `Vec16u8`…`Vec2f64` and `Vec32u8`…`Vec4f64`, with `stdint.h` lane types through a plain import of `std::libc::stdint`; existing std modules keep their libc topic imports."

---

## Potential Challenges

- **A module named `types` does not compile.** Its header guard is `cove_types.h`'s. Mitigation: name the page's example `vectors.cove`, and never name a test or document file `types.cove`.[^guard]
- **Multi-line import lists.** The import pre-pass reads each list across lines. Mitigation: the prototype used the layout of `## Public API`, which works; keep each list one statement.
- **`-Wconversion` in test files.** Test code compiles with `-Wconversion` errors (spec 7.8). Mitigation: give `test::equal` the limit's own type (`<int64_t>` for `INT64_MIN`, `<uint8_t>` for `UINT8_MAX`), as the prototype did.
- **Masks under clang.** A pointer from a `Vec2f64` or `Vec16u8` comparison's mask to `Vec2i64 *` or `Vec16i8 *` fails with clang. Mitigation: the test checks only the 4-byte mask by pointer, and the 8-byte one by value.

---

## Critical Files

- [lib/std/io.cove](../lib/std/io.cove): a std module that passes on a libc topic's names by list.
- [lib/std/mem.cove](../lib/std/mem.cove) and [lib/std/mem/arena.cove](../lib/std/mem/arena.cove): a module beside a directory of submodules.
- [lib/std/libc/stdint.cove](../lib/std/libc/stdint.cove), [stddef.cove](../lib/std/libc/stddef.cove), [limits.cove](../lib/std/libc/limits.cove): the topics the names come from.
- [lib/std/vec.cove:20-27](../lib/std/vec.cove#L20): one doc comment for a group of declarations.
- [tests/std/source/error_test.cove](../tests/std/source/error_test.cove): the shape of a std test file.
- [lib/std/test.cove:117](../lib/std/test.cove#L117) (`checkf`) and [:182](../lib/std/test.cove#L182) (`equal`).
- [docs/std/mem.md](../docs/std/mem.md): the shape of a std page with submodules.
- [docs/spec.md:47](../docs/spec.md#L47) (2.2, re-exports with lists) and [docs/spec.md:883](../docs/spec.md#L883) (7.11, vector types).

---

## Non-Goals

- **Short aliases** (`i32`, `u8`, `f32`): deferred by the user (NOTES.md item 11).
- **Vector functions** (`dot`, `cross`, `length`, conversions over `__builtin_convertvector`): a later `std::math`.
- **64-byte vectors** (AVX-512, `Vec16f32`): no std module needs them yet, and a user's typedef gives the same type.
- **Switching existing std modules to `std::types`**: no gain today.[^no-switch]
- **Fixing the header-guard clash of a module named `types`**: a compiler bug in `src/`, found while prototyping, for its own small fix.[^guard]
- **Matrix types**: a later plan (`research/vector-types.md`).

---

## Notes

[^prototype]: The prototype was written in the plan's worktree, at `main` `f5bf3e9`: the four `lib/` files exactly as `## Public API` gives them, with header and doc comments, and a `types_test.cove` holding a subset of `## Expected Behaviour`. It was built with `make` and run with `build/debug_checked/cove`. `tests/std` passed `cove test` with `-Werror` and the strict flags of `tests/run.sh` in debug (101 passed), `--release` (97 passed, 4 skipped, as before) and `--release --cflag -UNDEBUG`; the new tests passed with `--cc clang` too. The page's example built and ran with the strict flags under gcc 13.3 and clang 18.1.3, and so did each case of "Cases checked by hand". The prototype files were not kept.

[^whole-reexport]: Spec 2.2: "Re-exports chain: a module `a::b` re-exports is passed on too", and `Module::c_exported` folds what re-exported modules pass on. The prototype confirmed that `import std::types;` makes `int32_t`, `INT32_MAX` and `FLT_EPSILON` visible unqualified, `types::INT32_MAX` work, and `types::Vec4f` resolve at depth 1. Re-exporting the submodules by list instead would repeat every name a second time in `types.cove`.

[^integer-list]: On the 64-bit targets Cove supports, the least types equal the exact ones, and glibc makes `int_fast16_t` a `long`, which surprises more than it helps; both stay in `std::libc::stdint` for the rare user. The `*_WIDTH` macros are C23's and are covered by `CHAR_BIT` and `sizeof`. `INT64_C` is a function-like macro, not a limit. `inttypes.h`'s `PRId64` and `strtoimax` are formatting and parsing, which `std::fmt` will cover. `nullptr_t` comes from C23's `stddef.h`; the prototype checked that libclang and both C compilers see it.

[^ldbl]: `long double` is a basic C type that std already handles (`impl Show for long double` in `lib/std/test.cove`), so leaving its limits out would make the module's "every floating type" incomplete for one list line. Its values differ by target, which the page states. `DECIMAL_DIG`, `FLT_EVAL_METHOD`, `FLT_ROUNDS` and `FLT_HAS_SUBNORM` are left out: the first and last are obsolescent in C23, `FLT_ROUNDS` reads the run-time rounding mode, and `FLT_EVAL_METHOD` belongs with `math.h`'s `float_t`.

[^infinity]: C23 moved `INFINITY` and `NAN` into `float.h`. gcc 13's `float.h` defines them, but `/usr/lib/llvm-18/lib/clang/18/include/float.h`, which libclang reads, does not, so a list naming them would be an error at the list (spec 2.2). Taking them from `std::libc::math` would link `libm` into every program that imports `std::types`.

[^lane-types]: The lane type decides the vector type's identity. `int64_t` is `long` on Linux and `long long` on macOS, so `typedef long Vec2i64 …` would differ from a user's `typedef int64_t … [[vector(2)]]` on macOS. Writing `int64_t` keeps the identity on every target. The plain import passes nothing on, so `import std::types::vector;` alone does not make `int32_t` visible, and `import std::types;` brings it through `integer`. The brief proposed that `vector` import nothing; `std::libc::stdint` adds no C file and one cached header context, so a module that needs only vectors stays light.

[^masks]: Cove gives a mask of 8-byte lanes `long` lanes and of 1-byte lanes `signed char` lanes (spec 7.11, Operators), the types `int64_t` and `int8_t` have on Linux. clang's own masks are `long long` and `char` vectors (a known gap in CLAUDE.md). The prototype showed `Vec2i64 m = d < 2;` and `Vec16i8 m = u < 1;` compiling with both compilers under `-Werror`, and a pointer from `typeof(d < d)` to `Vec4i64 *` failing with clang under `-Wincompatible-pointer-types`.

[^test-imports]: `std::test` passes on `size_t`, `Error` and `Str`, and nothing else the test uses. A third import such as `std::libc::stdint` would make `int32_t` visible on its own and hide whether `std::types` brings it.

[^no-switch]: Each std module already passes on exactly the libc names its API returns (`export import std::libc::stddef { size_t };`). Switching to `std::types::integer` gives the same C declarations, so the generated C does not change, while each module would read up to three topic contexts instead of one when the header cache misses. A later plan can switch them if one place for these imports becomes worth it.

[^guard]: `header_guard` ([src/backend/emit_c.cpp:109](../src/backend/emit_c.cpp#L109)) makes `COVE_` plus the module's C prefix in upper case plus `_H`, so a module `types` gets `COVE_TYPES_H`. `cove_types.h` uses the same guard ([src/backend/emit_c.cpp:498](../src/backend/emit_c.cpp#L498)). The module's header then skips `cove_types.h`, and every other header's types go missing. The prototype hit it with a file `types.cove` that imported `std::io`: gcc reported `unknown type name 'std__io__File'`. Renaming the file to `basic.cove` fixed it. `std::types`' own prefix is `std__types`, so std is not affected.

---

## Implementation Notes

- **License header on the test file.** Step 5 says `tests/std/source/types_test.cove` carries no license header, as test programs carry none. CLAUDE.md lists `tests/std/source/` among the source files that start with the header, and every file there has it, including the precedent `error_test.cove`, whose lines 5 to 12 step 5 cites as the start after the header. The test file has the header.
- **Lane kinds in the test (audit round 1).** The plan's first test case checks each vector name's size and storage lanes only, so a typedef with the wrong lane type but the same width (`Vec16i8` as `uint8_t`, `Vec8f32` as `int32_t`) passed. The rule restored: each of the 32 names has the lane kind, unsigned, signed or floating, that the Public API and the page's table give it. `Shape` now also holds two lane-0 tests per row, `0 - 1 > 0` (only unsigned lanes wrap) and `(0 + 1) / 2 > 0` (only floating lanes keep the half), and the expected kind, and the loop's check compares them. Only the test reads these fields, and the existing size and lane checks are unchanged. A copy of `lib/` with those two names and `Vec16i16` mutated fails the test on exactly those three rows.
- **3-lane counts in the test (audit round 3, fixed in round 4 at the user's request).** A 3-lane vector takes the storage of 4 lanes, so the size and storage-lane checks could not tell `Vec3f`, `Vec3d`, `Vec3i` or `Vec3u` from a 4-lane typedef, and the plan's identity row "`Vec3f` and `Vec4f` are not the same" went unchecked. The rule restored: each 3-lane name has 3 lanes. `one_shape_is_one_type` points a pointer to a 3-lane typedef of the test's own at each of the four, which Cove rejects between 3 and 4 lanes (spec 7.11), and reads each once. Only the test changes; `Vec3d` mutated to 4 lanes in a copy of `lib/` fails to compile at its check. The same round names NOTES.md's deferred-names item by its title in `docs/rationale.md` and CLAUDE.md, says in the page's Cost bullet that none of the three submodules has a header of its own, and adds the blank line before the test's two-line `checkf`.
- **4-lane counts of `Vec4i64` and `Vec4u64` (the round-4 follow-up ruled the 3-lane finding partial).** These two names have no other name of their lane type and count to pair with, and 3 lanes of 8 bytes take the same 32 bytes, so either could become 3 lanes with every test passing. The test now points a 4-lane typedef of its own at each, as for the 3-lane names; each mutated to 3 lanes in a copy of `lib/` fails to compile at its check. Applied after the audit cap, without a further round; the CLAUDE.md bullet on 128-bit integers now cites NOTES.md's item by its title too.
