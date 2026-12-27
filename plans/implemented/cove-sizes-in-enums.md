---
depends-on: [told-enumerator-values]
---

# Cove Sizes in Enums — Implementation Plan

## Overview

Cove asks libclang for a value such as `sizeof(struct Pair)`, but it cannot trust the answer: the question writes a Cove struct without its alignment, packing and bit-fields. This plan makes the question write each Cove struct with the layout the generated C gives it, so the answer is the program's.

The change is in `Checker::add_cove_tags` ([src/sema/check_macros.cpp](../../src/sema/check_macros.cpp)) and `Checker::written_type` ([src/sema/check_constant.cpp](../../src/sema/check_constant.cpp)). Enumerators, macro calls and macro types all use them.

**Size budget (hard), `src/`:** at most **120** added lines, comments and blank lines included.

---

## Architecture Decisions

### The changed rule

The rule "a question with a Cove tag is inexact" (`MacroQuestion::told_exactly` reads `tags.empty()`) goes away. The new rule: `MacroQuestion::exact` is cleared where a tag, type or name is written otherwise than the program has it. One flag answers for all of them.

Four places read the old rule: `told_exactly`, `Checker::macro_type`, `HeaderReader::register_tag` and `Checker::initializer_answer` (its `flat` test).

### A struct is written from its declaration

`add_cove_tags` walks the members of the definition, not the list of fields, which has lost bit widths, alignment, attributes, unnamed bit-fields and anonymous members.[^printer] Each member is written with:

- the attributes of the tag, of the declaration and of the name;
- `alignas`;
- its type, with the type arguments of a generic struct put in;
- each array length, as a number or as `written_constant` writes it;
- its bit width.

| Cove | In the question today | After |
|---|---|---|
| `struct [[gnu::packed]] P { char a; int b; }` | `struct main__P { char a; int b; }` | with `[[gnu::packed]]` |
| `struct B { unsigned f : 3; unsigned g : 7; }` | two `unsigned` | `unsigned f : 3; unsigned g : 7;` |
| `struct L { char b[sizeof(struct P)]; }` | `char b[1];` | `char b[sizeof(struct main__P)];` |

### A type keeps its typedef's alignment, or is inexact

A checked type (`SemType`) has its typedefs resolved, so it loses the alignment a typedef gives. `CName::aligned`, read with the header's typedef, says that a typedef has an alignment its type lacks. One function, `keeps_alignment`, then tells whether a type may be written as checked.

### A variable is an `extern` declaration

A question writes a variable as `(*(T *)0)` today. C can evaluate its address: `&x == 0` is true for the stand-in and false in the program. A variable becomes `extern T __cove_value_<n>;`, whose address and size are the program's. A form Cove does not write keeps the old stand-in, exact only under `sizeof`, where only its size counts.

### An error in what the question declares makes it inexact

clang goes on after an error in a struct, with another layout. `told_exactly` takes the answer and refuses one with an error before the probes (`MacroAnswer::errors`).

### Macro types

A question that writes a tag inexactly says so in its text, in a comment the header reader looks for. Only then are the lengths of the arrays in its answer untold. The comment is in the text, so the answer caches tell the two questions apart.

---

## Ordered Implementation Steps

1. Tests: `tests/run/cove_layouts`, which compares each enumerator with what the program computes, and rows in `tests/diagnostics/enum_values` and `tests/project/test_index.sh`.
2. `src/sema/c_headers.{h,cpp}`: `CName::aligned`, read and cached.
3. `src/sema/check_constant.cpp`: `written_declarator`, `written_count`, `keeps_alignment`; `written_type`, `written_object` and `written_name` use them.
4. `src/sema/check_macros.cpp`: members by `written_members`; `declare_expansion_local`; the special cases of `macro_type` and `initializer_answer` go.
5. `src/sema/c_headers.cpp`: untold lengths by the question's comment.
6. Documents.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_constant.cpp`, `check_macros.cpp`, `check_internal.h`, `c_headers.h`, `c_headers.cpp` |
| Create | `tests/run/cove_layouts/` |
| Modify | `tests/diagnostics/enum_values/`, `tests/project/test_index.sh` |
| Modify | `docs/spec/7-13-exact-parameters.md`, `docs/build/editor-index.md`, `docs/std/test.md` |
| Modify | `architecture/4-type-checker-constants-and-c-names.md`, `.agents/ssot/exact-parameters.md`, `enum-types.md`, `macro-calls.md` |

---

## Expected Behaviour

`tests/run/cove_layouts` has one enumerator per layout and compares it with the `sizeof` or `alignof` the program computes. Rows: plain, packed, aligned (attribute and `alignas`), aligned and packed members, bit-fields with an unnamed and a zero-width one, unions, anonymous members, composed structs, generic instances, vectors, matrices, enums with and without a fixed type, lengths of `sizeof`, block structs, header typedefs with an alignment, and structs without a name.

Uses, each with `sizeof(struct Pair)`: an index value, `[[exact]]`, a lane, a slice bound, a default, an array length, a fixed enum type.

| Still cannot tell | Why |
|---|---|
| a member of type `typeof(x)` | the variable's typedef, and its alignment, is lost |
| `alignas` or an attribute on a variable that a macro reads | the question does not write it |
| an attribute with a macro argument, in another module | the macro may be another one there |
| a struct in a function of a module with `#pragma pack` | the pragma's reach is not modelled |

---

## Verification

1. `make test ONLY='run/cove_layouts diagnostics/enum* diagnostics/exact* run/macro* project/test_index* project/test_vscode'`, `std debug`, `make lint`.
2. Generated C, diagnostics and index against the release build of 0c27eb4c over `tests/run`, `tests/diagnostics` and `tests/errors`: each changed line is explained.
3. CPU time and peak memory of `cove check --index --tests` in `tests/std`, before and after.

---

## Non-Goals

- Declaring Cove's functions and file-scope variables to a macro's expansion that names them by their C names.

---

## Notes

[^printer]: Printing with the backend's `members_text` was considered. It names Cove's constants and enumerators by their C names, which the question does not declare, and it needs the backend's state for generic copies. The question already has its own writer of expressions, `written_constant`, which this plan uses for lengths and widths.

---

## Implementation Notes

- **Size.** The change adds 254 lines in `src/` and deletes 107, so it is over the budget of 120 added lines. A first version added 257, and was rewritten. About 40 of the added lines replace the writers of types that they delete. What is left has no part that can go without a wrong or missing value: the members of a struct, the source form of a type, a length or width that is an expression, and variables in macros. For review by the user.
- **No `CName::aligned`.** The plan had a flag on a header's typedef. A typedef is written by its name instead, also in another module's question, as a C file that holds a struct holds the headers its types need. An unknown name there is an error before the probes, which makes the answer inexact.
- **Bit-fields.** A struct with its bit-fields makes `FLAG(s)`, whose value is one, an error in `__typeof__`. `value_snippet` therefore first asks for the type of `(0, (FLAG(s)))`.
- **Member accesses.** `COUNT(s.name)` and `sizeof(s.name)` are written as C writes them. A stand-in is left where a type parameter decides the type of `s`.
- **`offsetof` in a call.** `same<int>(i, offsetof(Point, x))` now passes, as the constant 0 fits, as it did for a header's struct.
- **First audit round.** Two wrong values were found and fixed. A block struct with a member of its generic function's `T` was told with one size; it makes the question inexact now. A variable named twice was two `extern` objects, so `&table[0] == &table[0]` was 0; each is declared once now. An `extern` one also has no initializer, so `__builtin_constant_p(LIMIT)` was 0; the resolver notes that an expansion asks it, beside the `#` it notes already, and such a question with a stand-in has no value.
- **Second audit round.** The lengths of a macro type over an `alignas` local were told without its alignment, as only a struct written after the question became inexact was marked. The question is marked as a whole now, by the test `told_exactly` uses.
- **Third audit round.** An untold length read back from the header cache was a plain `[]`, so an array of a macro type with `= {}` had length 0 from the second build on. The rule this change removed from `macro_type` had hidden that, as it ran after the cache. The cache keeps `untold_length` now, and `project/test_c_header_cache` reads one back.
