# 128-bit Integers — Implementation Plan

## Overview

Cove gains two built-in integer types, `int128_t` and `uint128_t`, and the frontend accepts C's `__int128` (`__int128`, `signed __int128`, `unsigned __int128`, the GCC and Clang extension) as the same types. Std's coming `std::hash` and `std::fmt` need them for a 64×64→128-bit multiply (`research/tier1-performance.md` section 7.2). Today `(uint128_t)a * b` is a parse error, and a C header's `__int128` has unknown type.

The change follows the path every other built-in type already takes: three lexer keywords, three type-specifier weights and five valid combinations in [src/parse/parse_decl.cpp:70](src/parse/parse_decl.cpp#L70), two `BuiltinKind` values in [src/parse/ast.h:117](src/parse/ast.h#L117) with their spelling in [src/parse/ast.cpp:42](src/parse/ast.cpp#L42), an integer rank in [src/sema/types.cpp:15](src/sema/types.cpp#L15), and the libclang mapping in [src/sema/c_headers.cpp:41](src/sema/c_headers.cpp#L41). Both types print as `int128_t` and `uint128_t` in the generated C, which the prelude of `cove_types.h` ([src/backend/emit_c.cpp:45](src/backend/emit_c.cpp#L45)) declares once with `__extension__`. Impls on built-in types, generic type arguments, mangled names and the operator traits need no change: they already handle every arithmetic built-in.

**Size budget (hard).** About 32 lines of net growth in `src/`, comments and blank lines included (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat main -- src/`: **at most 55 insertions and at most 40 lines of net growth.**

---

## Architecture Decisions

### Add the types the way `_Decimal128` and `_BitInt` were added

A built-in type is a lexer keyword, a weight in `SpecifierWeight`, rows in `BUILTIN_COMBINATIONS`, a `BuiltinKind` and a case in `builtin_spelling`. `__int128`, `int128_t` and `uint128_t` each get a weight of their own, as `bool` and `_Bool` share one, and the sum of the weights written resolves to `BuiltinKind::Int128` or `BuiltinKind::UnsignedInt128` at the end, as for every other built-in. Precedent: `_BitInt` at [src/parse/parse_decl.cpp:40](src/parse/parse_decl.cpp#L40) and [src/parse/parse_decl.cpp:108](src/parse/parse_decl.cpp#L108), and `_Decimal128` at [src/parse/ast.cpp:86](src/parse/ast.cpp#L86).

| Written | Type |
|---|---|
| `int128_t`, `__int128`, `signed __int128`, `__int128 signed` | `BuiltinKind::Int128` |
| `uint128_t`, `unsigned __int128`, `__int128 unsigned` | `BuiltinKind::UnsignedInt128` |
| `unsigned int128_t`, `signed uint128_t`, `int128_t __int128`, `long __int128`, `__int128 int` | error: invalid combination of type specifiers |

### `int128_t` and `uint128_t` are keywords

Both names are keywords, like `int`, so they need no import and no lookup, and no C header visibility rule applies to them.[^keyword] A declaration that uses either name as its declared name is an error. That includes a typedef pasted from C, `typedef unsigned __int128 uint128_t;`, which the invalid-combination error reports with a hint naming the rule (spec 7.10).[^hint]

### Print both types as `int128_t` and `uint128_t`, declared in the prelude

`builtin_spelling` returns `"int128_t"` and `"uint128_t"`, however the type was written. That one spelling serves diagnostics, mangled names (`main__uint128_t__high`, `main__larger__uint128_t`) and every place the backend prints a built-in type: declarations ([src/backend/c_printer.cpp:499](src/backend/c_printer.cpp#L499)), generic copies and receiver copies (`spelled` in [src/sema/types.cpp:706](src/sema/types.cpp#L706), reached through `c_type_spelling` and `Instances::spelled_type`), and the C name of an impl's type symbol ([src/sema/collect_impls.cpp:52](src/sema/collect_impls.cpp#L52)).[^print-name]

The prelude of `cove_types.h` declares the two names, so every generated file sees them through its module header:

```c
#ifdef __SIZEOF_INT128__
__extension__ typedef __int128 int128_t;
__extension__ typedef unsigned __int128 uint128_t;
#endif
```

`__extension__` is needed because gcc 13's `-pedantic-errors` rejects a bare `__int128` ("ISO C does not support '__int128' types"); clang accepts it either way.[^extension] The `#ifdef` keeps programs that do not use the types compiling on a target without a 128-bit integer.[^guard] The prelude is the precedent: it already holds the compatibility definitions every generated file shares (`static_assert`, `nullptr`).

### Rank above `long long`

`IntegerRank` gets `Int128` between `LongLong` and `NotInteger`, and `is_unsigned_builtin` counts `UnsignedInt128`. With that, `is_integer`, `is_arithmetic`, `promoted` and `common_arithmetic` treat the types as C does `__int128`, and so do `allowed_type` (impls, spec 3.8) and `satisfies_intrinsically` (operator traits, spec 8.8), which are built on `is_arithmetic`.[^rank]

| Operands | Common type |
|---|---|
| `uint64_t * uint128_t` | `uint128_t` |
| `int128_t + unsigned long` | `int128_t` |
| `uint128_t + int128_t` | `uint128_t` |
| `int128_t + double` | `double` |

### Map libclang's 128-bit kinds

`BUILTIN_KINDS` in [src/sema/c_headers.cpp:41](src/sema/c_headers.cpp#L41) gets `{CXType_Int128, BuiltinKind::Int128}` and `{CXType_UInt128, BuiltinKind::UnsignedInt128}`. `HeaderReader::convert` resolves typedefs first, so a header's `__int128`, a typedef of it and GCC's predefined `__int128_t` and `__uint128_t` all get the types.[^typedefs]

### Widen the specifier sum to 64 bits

The sixteen two-bit fields of the current `uint32_t` sum are all taken (`BITINT` is `1U << 30`), so `SpecifierWeight` and every variable, parameter and table entry that holds a sum or a weight become `uint64_t`. The new weights are `INT128 = 1ULL << 32`, `INT128_T = 1ULL << 34` and `UINT128_T = 1ULL << 36`.

### No 128-bit literals

Integer literals keep C's types, at most `unsigned long long`; a wider constant is written with a cast and a shift, `(uint128_t)1 << 100`. C has no 128-bit literal, and gcc 13 has no suffix for one.

---

## Internal Structure

The parser changes in [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp). `MAX_COUNT` moves out of `add_specifier` to namespace scope, unchanged, so the hint can use it:

```cpp
enum SpecifierWeight : uint64_t {
    // … VOID through BITINT unchanged …
    INT128 = 1ULL << 32,     // GCC's `__int128`
    INT128_T = 1ULL << 34,   // Cove's built-in names (spec 7.10)
    UINT128_T = 1ULL << 36,
};

/** The largest count a weight's two-bit field holds. */
constexpr uint64_t MAX_COUNT = 3;
```

`SPECIFIER_WEIGHTS` (now 20 entries) adds `{"__int128", INT128}, {"int128_t", INT128_T}, {"uint128_t", UINT128_T}`. `BUILTIN_COMBINATIONS` (now 45) adds, after the `long long` rows:

```cpp
    {INT128, BuiltinKind::Int128},
    {SIGNED + INT128, BuiltinKind::Int128},
    {UNSIGNED + INT128, BuiltinKind::UnsignedInt128},
    {INT128_T, BuiltinKind::Int128},
    {UINT128_T, BuiltinKind::UnsignedInt128},
```

The invalid-combination error in `Parser::parse_decl_specifiers` ([src/parse/parse_decl.cpp:732](src/parse/parse_decl.cpp#L732)) becomes:

```cpp
if (!kind) {
    // A typedef pasted from C, `typedef unsigned __int128 uint128_t;`, lands here (spec 7.10).
    bool names_128 = (specifiers & (INT128_T + UINT128_T) * MAX_COUNT) != 0;
    fatal(spec.loc, std::string("invalid combination of type specifiers") +
                        (names_128 ? "; 'int128_t' and 'uint128_t' are built-in type names (spec 7.10)" : ""));
}
```

---

## Ordered Implementation Steps

1. **Keywords.** In [src/lex/lexer.cpp:17](src/lex/lexer.cpp#L17) add `"__int128"`, `"int128_t"` and `"uint128_t"` to `KEYWORDS`, and change its comment to "C23 keywords (6.4.1), GCC's `__int128`, and the Cove keywords of spec 7.1." In [src/parse/parser.cpp:16](src/parse/parser.cpp#L16) add the same three to `TYPE_START_KEYWORDS`, so casts, `sizeof`, type arguments and impl heads read them as types. Check: `grep -c '"uint128_t"' src/lex/lexer.cpp src/parse/parser.cpp` gives 1 each.

2. **Builtin kinds.** In [src/parse/ast.h:130](src/parse/ast.h#L130) add `Int128,` and `UnsignedInt128,` after `UnsignedLongLong`. In `builtin_spelling` ([src/parse/ast.cpp:42](src/parse/ast.cpp#L42)) add the two cases returning `"int128_t"` and `"uint128_t"`, after `UnsignedLongLong`. Extend the declaration's doc comment in ast.h ([src/parse/ast.h:144](src/parse/ast.h#L144)): "the 128-bit integers spell as the typedef names `cove_types.h` declares (spec 7.10)". Check: `make` builds (clang-tidy reports a switch that misses an enumerator).

3. **Parser.** In [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), as [Internal Structure](#internal-structure) shows: `SpecifierWeight : uint64_t` with the three new weights; `MAX_COUNT` at namespace scope; `SPECIFIER_WEIGHTS`, `specifier_weight`, `add_specifier`, `BUILTIN_COMBINATIONS`, `builtin_kind` and the local `specifiers` in `parse_decl_specifiers` ([line 690](src/parse/parse_decl.cpp#L690)) in `uint64_t`; the five combinations; the hint. Update the `BUILTIN_COMBINATIONS` comment ([line 69](src/parse/parse_decl.cpp#L69)) to "(C23 6.7.3.1, without `_Imaginary`, plus GCC's `__int128` and Cove's `int128_t` and `uint128_t`)". Check: `grep -n 'uint32_t' src/parse/parse_decl.cpp` shows no specifier sum or weight left in `uint32_t`.

4. **Rank.** In [src/sema/types.cpp:15](src/sema/types.cpp#L15) add `Int128` to `IntegerRank` after `LongLong`; in `integer_rank` add the branch for `Int128` and `UnsignedInt128` after the `long long` one; in `is_unsigned_builtin` ([line 63](src/sema/types.cpp#L63)) add `UnsignedInt128`.

5. **C headers.** In [src/sema/c_headers.cpp:41](src/sema/c_headers.cpp#L41) add `{CXType_Int128, BuiltinKind::Int128}` and `{CXType_UInt128, BuiltinKind::UnsignedInt128}` to `BUILTIN_KINDS`.

6. **Prelude.** In [src/backend/emit_c.cpp:45](src/backend/emit_c.cpp#L45) append the four lines of the `#ifdef __SIZEOF_INT128__` block to the end of `PRELUDE`, after its last `#endif`. Change the doc comment's first line ([line 39](src/backend/emit_c.cpp#L39)) to "Definitions every generated file shares, through `cove_types.h`: compatibility definitions for C compilers without C23 keywords, so the output also builds with e.g. gcc 11, and the 128-bit integer types." and add a closing paragraph: "`int128_t` and `uint128_t` are the names builtin_spelling prints for the 128-bit integers (spec 7.10). `__extension__` keeps gcc's `-pedantic-errors` from rejecting `__int128`, and the guard keeps a program that does not use them compiling on a target without them." Check: `build/debug_checked/cove emit tests/run/hello/main.cove -d "$tmp"` and `grep -c '__extension__' "$tmp/cove_types.h"` gives 2.

7. **Run test.** Create `tests/run/int128/` with `main.cove`, `wide.h` and `expected.txt` as [Expected Behaviour](#expected-behaviour) gives them. Check: `make test` passes, and the case also passes with `CC=clang` (see [Verification](#verification)).

8. **Error test.** Create `tests/errors/int128_typedef/main.cove` holding `typedef unsigned __int128 uint128_t;` and `expect` holding `'int128_t' and 'uint128_t' are built-in type names`. Check: `make test`.

9. **Spec.** In [docs/spec.md](docs/spec.md):
    - Section 7.1's first row ([line 566](docs/spec.md#L566)) becomes "New keywords `import`, `impl`, `trait`, `compose`, `self`, `Self`, `int128_t`, `uint128_t` (7.10)", with the same effect.
    - Section 3.8's allowed types ([line 311](docs/spec.md#L311)): "the integer types" becomes "the integer types, `int128_t` and `uint128_t` included (7.10)".
    - A new section **7.10 128-bit integers**, after 7.9 and before `## 8. Generics`, with the rules of [Addendum: Spec 7.10](#addendum-spec-710).

10. **Rationale.** In [docs/rationale.md](docs/rationale.md), a section `## 128-bit integers` after `## String literals as Str` and before `## Generics`, with the content of [Addendum: Rationale section](#addendum-rationale-section). Its `// mulhi.cove` block is a whole file that `make test` compiles.

11. **From C.** In [docs/from-c.md](docs/from-c.md):
    - "C that Cove rejects" ([line 115](docs/from-c.md#L115)), a row after the `__` row: `| typedef unsigned __int128 uint128_t;, or an identifier named int128_t or uint128_t | Delete the typedef, since both names are built in; rename the identifier | [spec 7.10](spec.md#710-128-bit-integers) |` (each name in backticks).
    - "C patterns and their Cove form", a row after the `String literals as Str` row: `| unsigned __int128, GCC's __uint128_t, or a helper header around them | uint128_t, built in | [128-bit integers](rationale.md#128-bit-integers) |` (each name in backticks).

12. **README.** In the feature list ([README.md:68](README.md#L68)), after the `String literals as Str` bullet: "- 128-bit integers: `int128_t` and `uint128_t` are built in, and C's `__int128` works, so a 64×64→128-bit multiply is one instruction ([why](docs/rationale.md#128-bit-integers))."

13. **CLAUDE.md and ROADMAP.md.** As [Documentation Impact](#documentation-impact) lists.

14. **Docs build.** `make docs`. Check: `mkdocs build --strict` passes, so the new anchors `#710-128-bit-integers` and `#128-bit-integers` resolve.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/int128/main.cove` |
| Create | `tests/run/int128/wide.h` |
| Create | `tests/run/int128/expected.txt` |
| Create | `tests/errors/int128_typedef/main.cove` |
| Create | `tests/errors/int128_typedef/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

`tests/run/int128` and `tests/errors/int128_typedef` cover the cases below, except those marked manual or untested.

**The run test.** `tests/run/int128/wide.h` (a fixture: no license header):

```c
// A C header for the int128 test: a struct member and a function whose types are a typedef of unsigned __int128.
#ifndef WIDE_H
#define WIDE_H

// __extension__ because gcc's -pedantic-errors rejects __int128 in a header that is not a system header.
__extension__ typedef unsigned __int128 wide_t;

typedef struct Acc {
    wide_t sum;
} Acc;

static inline wide_t wide_square(unsigned long long x) {
    return (wide_t)x * x;
}

#endif
```

`tests/run/int128/main.cove`:

```cove
// 128-bit integers (spec 7.10): the built-in names, C's __int128 spelling the same types, and a header's __int128.
import std::ops;
import c "stdint.h";
import c "stdio.h";
import c "wide.h";

static_assert(sizeof(int128_t) == 16);

impl uint128_t {
    uint64_t high() const { return (uint64_t)(*self >> 64); }
}

/** The 128-bit product of a and b as its low and high halves: the multiply rapidhash and Dragonbox need. */
(uint64_t, uint64_t) multiply(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;

    return (uint64_t)product, product.high();
}

/** The larger of a and b; a 128-bit type satisfies ops::Ord as C defines its operators (spec 8.8). */
T larger<T: ops::Ord>(T a, T b) {
    return a > b ? a : b;
}

int main() {
    uint64_t low, uint64_t high = multiply(UINT64_MAX, UINT64_MAX);
    printf("%016llx %016llx\n", (unsigned long long)high, (unsigned long long)low);

    signed __int128 negative = -((int128_t)1 << 100);
    printf("%d\n", negative < 0);

    unsigned __int128 c_style = (unsigned __int128)7 << 64;
    printf("%llx\n", (unsigned long long)c_style.high());

    uint128_t big = larger<uint128_t>((uint128_t)1 << 64, 5);
    printf("%llx\n", (unsigned long long)big.high());

    Acc acc = { wide_square(UINT64_MAX) };
    printf("%llx\n", (unsigned long long)acc.sum.high());
    printf("%llx\n", (unsigned long long)wide_square(1ULL << 32).high());

    return 0;
}
```

`tests/run/int128/expected.txt`:

```text
fffffffffffffffe 0000000000000001
1
7
1
fffffffffffffffe
1
```

What each line pins:

| Line | Shows |
|---|---|
| 1 | The research report's multiply compiles in Cove; `(2^64 − 1)^2` has high half `2^64 − 2` and low half 1 |
| 2 | `signed __int128` and a cast to `int128_t` parse; signed arithmetic |
| 3 | `unsigned __int128` is the same type as `uint128_t`: it finds `impl uint128_t`'s method |
| 4 | A generic copy with `uint128_t` as its argument (`main__larger__uint128_t`) and an operator-trait bound met by a built-in |
| 5 | A header struct member whose type is a typedef of `unsigned __int128` has type `uint128_t`, so `.high()` resolves; before the change it was emitted as written and failed in C |
| 6 | A header function's `unsigned __int128` result, a receiver that is not an lvalue: `main__uint128_t__high((uint128_t[1]){ wide_square(…) })` |

**Generated C.** In the C that `cove emit tests/run/int128/main.cove` writes, `__int128` appears only in `cove_types.h`'s two prelude lines; every 128-bit type prints as `int128_t` or `uint128_t`:

| Cove | C |
|---|---|
| `unsigned __int128 c_style = (unsigned __int128)7 << 64;` | `uint128_t c_style = (uint128_t)7 << 64;` |
| `signed __int128 negative` | `int128_t negative` |
| `larger<uint128_t>(…)` | `main__larger__uint128_t(…)` |
| `c_style.high()` | `main__uint128_t__high(&c_style)` |

The generated C compiles with `tests/run.sh`'s `STRICT_C` flags under gcc 13 (`make test`) and clang 18 (manual, `CC=clang`).

**The error test.** `typedef unsigned __int128 uint128_t;` fails with "invalid combination of type specifiers; 'int128_t' and 'uint128_t' are built-in type names (spec 7.10)". `long __int128 x;` fails with the plain "invalid combination of type specifiers", since it names neither built-in name (untested: the message is the existing one).

**Diagnostics (untested).** A type error on a 128-bit value names it `int128_t` or `uint128_t`, also when the source wrote `__int128`.

**Optimization (manual).** At `-O2`, gcc compiles `multiply` to one `mul` instruction (`cove emit`, then `gcc -O2 -S` on the module's `.c`).

---

## Verification

- `make` (clang-tidy and the sanitizers) builds with no diagnostic.
- `make test` passes, including `run/int128` and `errors/int128_typedef`.
- With clang: `CC=clang build/debug_checked/cove run tests/run/int128/main.cove --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2` prints `expected.txt`.
- `build/debug_checked/cove emit tests/run/int128/main.cove -d "$tmp"` and `grep -l '__int128' "$tmp"/*` lists only `cove_types.h`.
- `make docs` passes with `--strict`.
- `git diff --shortstat main -- src/` stays within 55 insertions and 40 lines of net growth.

---

## Documentation Impact

- **`docs/spec.md`:** 7.1's keyword row, 3.8's allowed types, new section 7.10 (steps 9, [Addendum: Spec 7.10](#addendum-spec-710)).
- **`docs/rationale.md`:** new section `## 128-bit integers` (step 10).
- **`docs/from-c.md`:** one row in each table (step 11).
- **`README.md`:** one feature bullet (step 12).
- **Not changed:** `docs/tour.md`, which covers no built-in types; `docs/std/`, since std does not change here; `research/`, which is kept as written.
- **`CLAUDE.md`:**
    - Architecture item 2, after "such a head takes no `for` (`Parser::parse_impl_type`, spec 3.8).": "`int128_t`, `uint128_t` and GCC's `__int128` are keywords and type specifiers of `BuiltinKind::Int128` and `UnsignedInt128` (spec 7.10)."
    - Item 5, after "sorted by by-value dependency, so cycles work.": "Its prelude declares `int128_t` and `uint128_t` with `__extension__`, under `#ifdef __SIZEOF_INT128__`, and `builtin_spelling` prints every 128-bit type as one of them (spec 7.10)."
    - Item 6, after "or of an `anonymous_c_tag`, once for the program.": "libclang's `CXType_Int128` and `CXType_UInt128` map to the 128-bit built-in types (`BUILTIN_KINDS`)."
    - Known gaps: drop `__int128` from "C types it does not model (`_Complex`, `__int128`, `_BitInt`)", and add after that sentence: "A C header or C code that declares `int128_t` or `uint128_t` as a type other than the 128-bit integer conflicts with the typedef in `cove_types.h`, which the C compiler reports; GCC's predefined `__int128_t` and `__uint128_t` are unknown C names in Cove source (a cast to one does not parse; write `int128_t` and `uint128_t`), while a header's uses of them are typed."
    - Decisions already made, a bullet after the Generics bullets: "128-bit integers (spec 7.10, user decisions, 2026-11-26): Cove and std target 64-bit platforms only for now; `int128_t` and `uint128_t` are built-in names that need no import (not `i128` and `u128`, which would decide NOTES.md item 11's deferred names, and not `unsigned _BitInt(128)`, which gcc 13 lacks); the frontend also accepts C's `__int128`; std writes its 64×64→128-bit multiply in Cove with these types, with no C helper header and no portable four-multiply form. Plan choices, not the user's and open to change: the names are keywords, so a declaration of either, a C typedef included, is an error; both types print as `int128_t` and `uint128_t`, declared with `__extension__` under `#ifdef __SIZEOF_INT128__` in `cove_types.h`'s prelude; no 128-bit literals, no `Show` impl."
- **`ROADMAP.md` line 41:** replace "which Cove cannot write yet (the frontend does not model `__int128`). Decided on 2026-11-26: the frontend learns `__int128` for C compatibility and the built-in names `int128_t` and `uint128_t`, which std writes, before `std::hash` and `std::fmt`." with "which Cove writes with the built-in `uint128_t` (decided 2026-11-26, spec 7.10, `plans/implemented/int128-types.md`); the frontend also accepts C's `__int128`."

---

## Potential Challenges

- **A `uint32_t` sum left behind truncates the new weights.** Every `uint32_t` in `specifier_weight`, `add_specifier`, `builtin_kind`, the two tables and `parse_decl_specifiers` changes together; step 3's grep checks it.
- **The test header itself must use `__extension__`.** `wide.h` is found through `-I`, so gcc's `-pedantic-errors` applies inside it; a bare `__int128` there fails before Cove's own C is reached.
- **Inserting enumerators renumbers `BuiltinKind`.** The C header cache stores the number ([src/sema/c_headers.cpp:933](src/sema/c_headers.cpp#L933)), but its key holds a digest of the cove executable, so a rebuilt cove never reads an old cache.
- **The new anchors must match MkDocs' slugs.** `### 7.10 128-bit integers` slugs to `710-128-bit-integers` and `## 128-bit integers` to `128-bit-integers`; `make docs --strict` fails on a mismatch.
- **The rationale's whole-file block is compiled.** `// mulhi.cove` must compile with `cove emit -Werror` and need no other file; it imports `stdint.h` for `uint64_t`, since strict C visibility does not let it see that name otherwise.

---

## Critical Files

- [src/parse/parse_decl.cpp:24](src/parse/parse_decl.cpp#L24) — `SpecifierWeight`, `SPECIFIER_WEIGHTS`, `add_specifier`, `BUILTIN_COMBINATIONS`, `builtin_kind`; `parse_decl_specifiers` at line 688. The precedent: `_BitInt` and `_Decimal128`.
- [src/parse/ast.cpp:42](src/parse/ast.cpp#L42) — `builtin_spelling`, the one spelling of a built-in for diagnostics, mangling and C.
- [src/sema/types.cpp:15](src/sema/types.cpp#L15) — `IntegerRank`, `integer_rank`, `is_unsigned_builtin`, `common_arithmetic` (line 499), `spelled` and `mangled_type` (lines 706 and 740).
- [src/sema/c_headers.cpp:41](src/sema/c_headers.cpp#L41) — `BUILTIN_KINDS` and `HeaderReader::convert` (line 383).
- [src/backend/emit_c.cpp:39](src/backend/emit_c.cpp#L39) — `PRELUDE`, written by `emit_types_header` (line 478) before every `import c` header.
- [tests/run/c_headers/](tests/run/c_headers/) and [tests/run/builtin_impls/main.cove](tests/run/builtin_impls/main.cove) — the run tests the new case mirrors: a header beside `main.cove`, and impls on built-in types.
- [docs/spec.md:562](docs/spec.md#L562) (7.1), [docs/spec.md:295](docs/spec.md#L295) (3.8), [docs/rationale.md:431](docs/rationale.md#L431) (the section the new one follows).

---

## Non-Goals

- **Names a declaration can shadow.** Rejected in favour of keywords.[^keyword]
- **GCC's `__int128_t` and `__uint128_t` in Cove source.** They stay unknown C names (a declaration with one passes through untyped; a cast to one does not parse); Cove code writes `int128_t` and `uint128_t`. In headers they are typed.
- **A hint for `typedef __uint128_t uint128_t;`.** It fails on a different path, at the declared name, with an error that names the token.
- **128-bit literals or a suffix**, and **printf formats**: C has neither; print halves with casts.
- **`std::test`'s `Show` for the 128-bit types**, so `test::equal<uint128_t>` does not compile yet; it waits for `std::fmt`, like other formatting.
- **`std::hash` and `std::fmt` themselves**, which get plans of their own.
- **Fallbacks for targets without a 128-bit integer**: Cove and std target 64-bit platforms (user decision, 2026-11-26).
- **`_BitInt(128)`**, which gcc 13 lacks, and **the fixed-width names of NOTES.md item 11**, deferred by the user.

---

## Addendum: Spec 7.10

Section 7.10 states these rules, in this order. Code fences: the first is a `cove` fragment (no `// path` line), the second `c`.

`int128_t` and `uint128_t` are built-in types: signed and unsigned integers of 128 bits, for products and sums that overflow 64 bits.

```cove
uint128_t product = (uint128_t)a * b;    // a and b are uint64_t
uint64_t low = (uint64_t)product;
uint64_t high = (uint64_t)(product >> 64);
```

- **Names.** `int128_t` and `uint128_t` are keywords (7.1) and need no import. Declaring either name is an error, also as a typedef pasted from C, `typedef unsigned __int128 uint128_t;`: delete such a typedef.
- **C's spelling.** `__int128`, the GCC and Clang extension, is accepted: `__int128` and `signed __int128` are `int128_t`, and `unsigned __int128` is `uint128_t`. They combine with no other type keyword: `long __int128` and `unsigned int128_t` are errors. Diagnostics, mangled names and the generated C name the types `int128_t` and `uint128_t`, however they were written.
- **Conversions.** They are integer types of rank above `long long`, so the usual arithmetic conversions treat them as C treats `__int128`: `uint64_t * uint128_t` is `uint128_t`, `int128_t + unsigned long` is `int128_t`.
- **Literals.** No literal has a 128-bit type. A literal keeps its C type, at most `unsigned long long`; a wider constant is a cast and a shift, `(uint128_t)1 << 100`.
- **C headers.** A header's `__int128` and `unsigned __int128`, also through a typedef or GCC's `__int128_t` and `__uint128_t`, have these types (2.4).
- **Elsewhere.** They are arithmetic built-in types like the others: an impl may attach to them (3.8, `impl uint128_t` with symbols `<module>__uint128_t__m`), they may be type arguments (8.3, copies `…__uint128_t`), and they satisfy the operator traits as C defines their operators (8.8).
- **Lowering.** The shared types header declares both names before any `import c` header:

    ```c
    #ifdef __SIZEOF_INT128__
    __extension__ typedef __int128 int128_t;
    __extension__ typedef unsigned __int128 uint128_t;
    #endif
    ```

    and every 128-bit type prints as one of them. `__extension__` keeps gcc's `-pedantic-errors` from rejecting `__int128`. A C header may declare the same typedef with the same type, which C allows; one that declares either name as another type is reported by the C compiler. On a target without a 128-bit integer, a program that uses the types fails in the C compiler, and one that does not compiles; Cove targets 64-bit platforms.

## Addendum: Rationale section

`## 128-bit integers`, in the shape of the other sections:

> `int128_t` and `uint128_t` are built-in 128-bit integers, and C's `__int128` spells the same types. Rules: [spec 7.10](spec.md#710-128-bit-integers).

```cove
// mulhi.cove
import c "stdint.h";

uint64_t multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;

    return (uint64_t)(product >> 64);
}
```
```c
// generated C, abridged
__extension__ typedef unsigned __int128 uint128_t;    // in the shared types header
uint64_t mulhi__multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;
    return (uint64_t)(product >> 64);
}
```

```markdown
**Why.** Fast hashing (rapidhash, foldhash) and number formatting (Dragonbox, Schubfach, fast_float) are built on the full 128-bit product of two 64-bit values. C reaches it only through `__int128`, an extension, and gcc and clang compile `(uint128_t)a * b` to one multiply instruction. The names follow `<stdint.h>`'s pattern, which C23 reserves for such types; as keywords they need no import and no header. `__int128` is accepted so pasted C and C headers keep their types.

**Cost.** None at run time: the type is the C compiler's own. Every types header carries two `__extension__` typedefs.

**Not chosen.**

- `i128` and `u128`: they would decide the naming of fixed-width types, which is deferred.
- `unsigned _BitInt(128)`: gcc 13 has no `_BitInt`.
- The product from four 32-bit multiplies: portable, but gcc and clang leave it at four multiplies and 24 to 30 instructions, against one multiply and 4 to 5.
- A helper header in C: std would hold C code beside Cove.
- Names a declaration can shadow, as a typedef can be: pasted `typedef unsigned __int128 uint128_t;` would keep compiling, at the cost of a second way to look up a type name.
```

## Addendum: Size estimate

| File | Insertions | Deletions | Content |
|---|---|---|---|
| `src/parse/parse_decl.cpp` | 23 | 11 | `uint64_t` in eight places, three weights, `MAX_COUNT` moved, three table entries, five combinations, comment, hint |
| `src/sema/types.cpp` | 7 | 2 | rank, branch, unsigned |
| `src/backend/emit_c.cpp` | 7 | 1 | four prelude lines, doc comment |
| `src/parse/ast.cpp` | 4 | 0 | two cases |
| `src/lex/lexer.cpp` | 3 | 2 | keywords, comment |
| `src/parse/ast.h` | 3 | 1 | two enumerators, doc comment |
| `src/parse/parser.cpp` | 2 | 1 | keywords |
| `src/sema/c_headers.cpp` | 2 | 1 | two mappings |
| **Total** | **51** | **19** | **32 net** |

---

## Implementation Notes

- **Doc comments condensed to fit the budget.** Steps 2, 3 and 6 give the wording of three doc comments: `builtin_spelling`'s in ast.h, `BUILTIN_COMBINATIONS`' and `PRELUDE`'s closing paragraph. Written as given, wrapped at 120 columns, they took 60 insertions and 41 lines of net growth in `src/`, past the hard limits of 55 and 40, because each ran one or two lines longer than the size estimate assumed. They were shortened to one line, one line and two lines, saying the same: `builtin_spelling` names the 128-bit integers as `cove_types.h` does; the combinations are C23 6.7.3.1's without `_Imaginary`, and spec 7.10's; the prelude's names are `builtin_spelling`'s, `__extension__` satisfies `-pedantic-errors`, and the guard keeps other programs compiling. The result is 53 insertions and 34 lines of net growth.
- **Audit round 1: the conversion rule's unsigned half gets a test.** The run test made no 128-bit common type observable, so dropping `UnsignedInt128` from `is_unsigned_builtin` would have passed. The invariant it pins: `is_unsigned_builtin` counts `UnsignedInt128` and `IntegerRank::Int128` ranks above `LongLong`, so `common_arithmetic` gives `uint128_t` for `int128_t + uint128_t` and `uint64_t * uint128_t`, and `int128_t` for `int128_t + unsigned long`. `main.cove` adds `impl int128_t { int is_negative() const }` and a seventh output line, `(s + u).high()`, `(factor * u).high()` and `(s + one).is_negative()`, each method found only on the right type. The signed operand comes first in `s + u`, since `common_arithmetic` returns the left operand when both look alike; with `UnsignedInt128` dropped from `is_unsigned_builtin` the test fails with "'int128_t' has no method named 'high'". Test-only: no reader of the rule changes.
- **Final audit round: two C spellings get tests, and the review's small points.** The run test wrote neither a bare `__int128` nor a header's signed one, so deleting the `{INT128, BuiltinKind::Int128}` combination or the `{CXType_Int128, BuiltinKind::Int128}` mapping passed. The invariant it pins: `__int128` alone is `int128_t`, and a header's `__int128`, through a typedef too, has that type. `wide.h` adds `signed_wide_t` and `wide_negate`, and `main.cove` an eighth output line, `bare.is_negative()` for `__int128 bare` and `wide_negate(2).is_negative()`; deleting the combination fails with "invalid combination of type specifiers", deleting the mapping fails in C at `is_negative`. `tests/errors/int128_spelling` pins that a diagnostic names `uint128_t` where the source wrote `unsigned __int128`, which Expected Behaviour left untested. The rest changes no behaviour: the hint's comment names what it fires on, either built-in name with another type keyword; the mask is parenthesized; `builtin_spelling`'s comment says "canonical" again, and the prelude's says "on a target without one". Still 53 insertions and 34 lines of net growth.
- **The `__int128` grep in Verification.** `grep -l '__int128'` on the C that `cove emit tests/run/int128/main.cove` writes also lists `main.c` and `main.cove.h`, since the mangled name `main__int128_t__is_negative` holds the text. The check that holds is a word match, `grep -lw '__int128'`, which lists only `cove_types.h`: no `__int128` type is printed outside the prelude.
- **A separate fix on this branch: `long long + unsigned long`.** `common_arithmetic` gave `long long`, assuming a signed type of higher rank holds every value of the unsigned one; on LP64 both are 64 bits, and C23 6.3.1.8 converts both to `unsigned long long`. The commit "Give long long plus unsigned long the type unsigned long long" fixes it with `tests/run/usual_conversions`; it is outside this plan's budget.

---

## Notes

[^keyword]: The brief proposed names "shadowable by a declaration as a typedef would be", the form NOTES.md item 11 sketches for fixed-width names. That needs a second lookup path: both type oracles (`TypeOracle`, `ModuleTypeOracle`) must report the names as types, the resolver must fall back to a built-in when no module, local or visible header declares the name, `lower_named` and the impl-head lookup (`named_head_type` in `src/sema/lookup.cpp`) must do the same, and a header's typedef of the name must be ordered against the built-in under strict visibility. The keyword form reuses the built-in path in full. Its only cost is that pasted C with its own `typedef … uint128_t;` must delete that line, as C23's keyword `bool` made `typedef int bool;` an error. C23 (7.33.14) reserves names that start with `int` or `uint` and end with `_t` for `<stdint.h>`, so such a typedef already uses a reserved name. No header on the development machine (glibc, gcc 13, clang 18) declares `int128_t` or `uint128_t`.

[^hint]: The pasted typedef is the one porting break this feature adds, and without the hint it is reported as "invalid combination of type specifiers" at the `typedef` keyword, which does not say why. Two lines cover it; `typedef __uint128_t uint128_t;` takes another path and is left as a non-goal.

[^print-name]: Printing the source names keeps one spelling for diagnostics, mangling and C, so no second spelling function is needed, and keeps the generated C readable for the C code that includes Cove's headers. A private name such as `cove_uint128__` would avoid a clash with a C program's own `uint128_t` of another type, but would need a C-only spelling at the two print sites (`base_type_text` and `spelled`) and make exported signatures read `cove_uint128__ f(…)`. Printing `__int128` directly cannot work: a cast or `sizeof` inside an expression has no place for `__extension__` short of wrapping the whole expression. A clash with a header that typedefs either name as another type is a documented gap.

[^extension]: Probed on 2026-11-26 with `-std=c2x` and `tests/run.sh`'s `STRICT_C` flags. gcc 13.3: a bare `__int128` fails ("ISO C does not support '__int128' types"); `__extension__ typedef …` passes; uses of the typedef in casts, arithmetic, `typeof_unqual` and `sizeof` pass; a second identical `__extension__ typedef __int128 int128_t;` after `<stdint.h>` passes, also under `-Wredundant-decls`; GCC's `__uint128_t` passes without `__extension__`. clang 18.1: all of the above pass. Both printed the right product.

[^guard]: Without the guard, a target with no 128-bit integer (32-bit x86 and Arm) would fail every program, since the prelude is in every types header, not only the programs that use the types. The user's decision (64-bit only, 32-bit issues dealt with if ever wanted) does not call for fallbacks, and the guard is not one: it adds no other path, only keeps the declaration from breaking unrelated programs. It costs two lines of the prelude string.

[^rank]: `common_arithmetic`'s mixed-sign rule ([src/sema/types.cpp:537](src/sema/types.cpp#L537)), "a signed type of higher rank represents every value of the unsigned one", holds for `int128_t` against every narrower unsigned type, so no new case is needed. `_BitInt` stays outside the ranks, as it is today.

[^typedefs]: Typedefs: `HeaderReader::convert` ([src/sema/c_headers.cpp:383](src/sema/c_headers.cpp#L383)) works on `clang_getCanonicalType`, so `wide_t` and `__uint128_t` arrive as `CXType_UInt128`.
