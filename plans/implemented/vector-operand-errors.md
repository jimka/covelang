# Errors for a scalar beside a vector, and three messages — Implementation Plan

## Overview

A number beside a vector that clang does not convert to the vector's lanes, such as a `double` variable beside a `float<3>`, becomes Cove's own error, in `cove check` and the editor. Three other messages get what a beginner needs to go on: a string type passed where C wants a `const char *`, a C function whose library is not linked, and `--release` on a single file. The user asked for the four (2026-12-29); wording and design are this plan's. Budget: `src/` grows by at most 90 lines of code, 130 with comments and blank lines.

---

## Architecture Decisions

### One place judges a scalar beside a vector

`Checker::vector_operator_type` already converts the scalar operand of every binary operator and compound assignment. It calls one function there that answers clang's question: does this value convert to the lane type? The rule is clang's own (`tryGCCVectorConvertAndSplat`): by the rank of the two types, or by its value for a constant. Where the types alone say yes, or the scalar is a constant whose value Cove knows, Cove answers; for any other scalar libclang is asked, about the scalar as the program writes it.[^ask]

A number that meets a vector as if by assignment is refused where every other conversion is, in `check_conversion`.

### A matrix keeps its rule

A matrix's scalar converts to the element type by spec 7.17, whatever its type. `matrix_operator_type` is not changed.

### A string type for a `const char *`

`check_conversion` reports the error already. It adds a note where the value is std's `String` or `Str` and the target takes a `const char *`.

### An unlinked library

The C compiler's output is read already. Where the linker names a missing function that an `import c` line of the program declares, a note says at that import that the library must be named, with `pkg` or `link`.

---

## Ordered Implementation Steps

1. `tests/diagnostics/vector_scalars`, then the rule; the grid of lane type, scalar type, constant or variable and operator against clang, on x86-64 and for AArch64.
2. `tests/diagnostics/string_for_c`, then the note.
3. `tests/project/`, then the linker's note.
4. `tests/project/test_options.sh`, then `--release`.
5. The spec, `docs/from-c/`, `docs/build/`, the architecture pages and the area files of `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_internal.h`, `src/backend/cc.cpp`, `src/main.cpp` |
| Create | directories of `tests/diagnostics/` |
| Modify | `tests/project/`, `tests/gaps/`, `docs/spec/`, `docs/from-c/`, `docs/build/`, `architecture/`, `.agents/ssot/` |

---

## Expected Behaviour

| Input | Result |
|---|---|
| `day * share` with a `double share`, `day + n` with an `int n`, in either order and as `*=` | an error that shows `(float)share` |
| `day * 0.5`, `day * 2`, `day * f` with a `float f` | no error |
| `day * 0.1`, `day + 16777217` | an error: a `float` does not hold the constant |
| `day = 5;`, a number as an initializer, argument or returned value for a vector, and a vector for a number | an error |
| `bool b = day > 5;` | an error that names the lane mask |
| `fnmatch("*.txt", name, 0)` with a `String name` | a note that shows `.data()` |
| the same with a `Str name` | a note that shows a copy with `String::from` |
| `compressBound(1)` with `import c "zlib.h"` alone | the linker's error, then a note at the import |
| `cove run --release file.cove` | the error, which also shows `--cflag -O2` |

---

## Verification

The grid; `make test ONLY='run/* errors/* diagnostics/* gaps/* project/* std* docs/spec* docs/from-c*'` on release; errors, diagnostics and gaps sanitized; `make lint`.

---

## Non-Goals

- What a matrix's scalar means (spec 7.17).
- Guessing which library declares a missing function.

---

## Notes

[^ask]: clang folds more than C's constant expressions, such as a `const` variable's initializer or a `strlen("abc")`, so
    a rule of Cove's own for what is a constant would refuse programs that clang compiles. The question is only asked
    where the types alone lose values, which is rare in valid code.

---

## Implementation Notes

- **Stricter than clang in one case.** The plan called for clang's verdict, no more and no less. With clang's default lax vector conversions, a number as wide as the whole vector, a `double` or `0.1` beside a `float<2>` or a `long` beside an `int<2>`, compiles without a warning, and clang reads its bytes as lanes: `(float<2>){ 1, 2 } * 0.1` prints garbage. Cove refuses it, as spec 7.11 converts a number without loss and the user's decision of 2026-12-26 reads bits as another type only through a cast. One term, `|| question.folds` in `as_c_reads`, decides it. The grid's reference is therefore clang's errors with those conversions off.
- **The question got a file's and a function's `const` objects.** clang folds their initializers, so a question that only declared them would have refused `v * half` with `const double half = 0.5;`. Only a `const` number, or an array of them, is written so. The first review found that any other object's C differs from its source (a `Str`, a slice, a pointer to a `static`, a matrix), which made errors of valid programs; these are left to the C compiler and are known gaps. The second found the same for a part of an initializer whose type Cove cannot tell, `__builtin_inf()`, which now blocks the question too.
- **Only GNU ld's words** give the note of a library that is not linked; the size budget left out lld's.
