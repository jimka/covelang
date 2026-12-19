---
depends-on: [std-math]
---

# Pointer Conversions of Matrix Types — Implementation Plan

## Overview

A pointer to a matrix now converts, as if by assignment, only to a pointer to its own type or to `void *`, and the same rule holds in the other direction. Anything else is a Cove error, as a pointer conversion between vectors of two lane counts already is. Today, with `float<3,4> a`, `float<4,3> *p = &a;` and `float *f = &a;` pass Cove's checker. Only clang warns, and its warning names the prelude's structs (`incompatible pointer types initializing 'cove_float_x4x3__ *' … with 'cove_float_x3x4__ *'`). The program still builds. After this change Cove reports each one at the value, for example `cannot convert 'float<3,4> *' to 'float *': a matrix converts only to and from its own type (spec 7.17)`. Explicit casts are not affected.

The change is one rule in `Checker::check_conversion` ([src/sema/check_expr.cpp:364](../src/sema/check_expr.cpp#L364)). Its existing matrix rule for values ([src/sema/check_expr.cpp:371](../src/sema/check_expr.cpp#L371)) now also looks through as many pointers as both types have. `check_conversion` judges every conversion as if by assignment: an initializer or brace list item, an argument, `return`, `=`, a value of `return a, b;` and a destructured element. So every one of those gets the rule. The same change rewrites spec 7.17's layout table to give a matrix's alignment per target, a docs-only change. The diagnostics test `tests/diagnostics/matrix_types` gets the new cases. The ssot files and `ARCHITECTURE.md` record the rule.

**Budget:** at most 12 lines of code added to `src/`, and at most 22 added lines counting comments and blank lines (the Verification formula). The first version of this plan, which judged only pointers between two matrix types, came to 10 and 20. The user's decision to cover non-matrix pointers too adds a pointer-depth counter and the `void *` exemption, two lines over the 10–20 the user accepted.[^budget]

---

## Architecture Decisions

### The user's decisions (2026-12-19)

1. A pointer conversion between two matrix shapes is a Cove error, as the vector one already is.
2. A pointer conversion between a matrix and any type that is neither a matrix nor `void` is a Cove error too, in both directions: `float *f = &m;`, `float<4> *col = &m;`, `void **` from `float<4,4> **`, and `float<4,4> *` from a `float *`. `void *` takes a pointer to a matrix and gives one back, one pointer level deep only. Explicit casts are not affected.
3. Spec 7.17's layout table states alignment per target. This is docs only.

### One rule: the matrix value rule, looked through pointers

`check_conversion` already rejects a matrix value converting to any other type (`a matrix converts only to and from its own type (spec 7.17)`). That rule now strips the pointer levels both types share, as the vector rule ([src/sema/check_expr.cpp:325](../src/sema/check_expr.cpp#L325)) and `other_instance_pointers` ([src/sema/check_expr.cpp:340](../src/sema/check_expr.cpp#L340)) do. It strips the qualifiers at each level, so `const float<3,4> *` from `float<3,4> *` still passes. It also counts the levels it strips. What is left is judged as a value is today: when either side is a matrix and the two differ, it is an error. The exemptions are `void` one level deep and a type parameter, as described below. There is one `error` call and one message for values and pointers.[^precedent]

| Conversion (`float<3,4> *a`, `float *fp`, `void *v`) | Levels stripped | Left after stripping | Result |
| --- | --- | --- | --- |
| `float<4,3> *p = a;` | 1 | `float<4,3>`, `float<3,4>` | error |
| `float *f = a;` | 1 | `float`, `float<3,4>` | error |
| `float<3,4> *q = fp;` | 1 | `float<3,4>`, `float` | error |
| `void *w = a;`, `float<3,4> *b = v;` | 1 | `void` on one side | allowed |
| `void **vv = &a;` | 2 | `void`, `float<3,4>` | error: `void` is exempt only one level deep |
| `const float<3,4> *k = a;` | 1 | `float<3,4>` both, qualifiers stripped | allowed |

### The element type counts too

A pointer to `double<3,4>` from a pointer to `float<3,4>` is an error as well, not only a different shape. "Its own type" in the value rule already includes the element type, and decision 2 makes any non-matrix pointer an error, so the rule could not sensibly let a pointer to another matrix element type through.

### The message is the value rule's

Every pointer case reuses `a matrix converts only to and from its own type (spec 7.17)` unchanged. The types before the colon show the pointers, as in these examples:

- `cannot convert 'float<3,4> *' to 'float<4,3> *': …`
- `cannot convert 'float<3,4> *' to 'float *': …`
- `cannot convert 'float<3,4> * *' to 'void * *': …`

This mirrors the vector rule, whose one message also serves values and pointers. The existing expected lines of `tests/diagnostics/matrix_types` stay as they are.[^message]

### Alignment per target in spec 7.17, docs only

Spec 7.17's layout rule says a matrix is aligned as its column vector, and that the target decides that vector's alignment. A 32-byte column (`double<3>` or `double<4>`) is aligned to 32 on x86-64 and RISC-V 64 and to 16 on AArch64. Every other column has the same alignment on all three. The compiler and the prelude already behave this way, since they use clang's vector types. `tests/std/source/types_test.cove` already expects `alignof(double<N>)` for each `double` matrix ([tests/std/source/types_test.cove:213](../tests/std/source/types_test.cove#L213)).[^alignment]

---

## Implementation

The matrix rule in `check_conversion` replaces [src/sema/check_expr.cpp:371-372](../src/sema/check_expr.cpp#L371) and the condition of the `if` at line 374. The `error` call and `return true;` inside the `if` stay as they are.

```cpp
    // A matrix converts only to and from its own type, also behind as many pointers as both types have, qualifiers
    // aside; one level of pointer converts to and from `void *`, and spec 8.4 judges a type parameter (spec 7.17).
    const SemType *to_matrix = to;
    const SemType *from_matrix = from;
    int depth = 0;

    while (to_matrix->kind == SemKind::Pointer && from_matrix->kind == SemKind::Pointer) {
        to_matrix = _types.without_quals(to_matrix->base);
        from_matrix = _types.without_quals(from_matrix->base);
        depth++;
    }

    bool exempt = (is_void(to_matrix) && depth <= 1) || (is_void(from_matrix) && depth == 1) ||
                  to_matrix->kind == SemKind::Param || from_matrix->kind == SemKind::Param;
    bool matrix = (to_matrix->kind == SemKind::Matrix || from_matrix->kind == SemKind::Matrix) && !exempt;

    if (matrix && to_matrix != from_matrix && !is_unknown(to_matrix) && !is_unknown(from_matrix)) {
```

How the pieces fit:

- `to` and `from` are already unqualified (`_types.without_quals`, lines 367–368), and `from` has decayed, so `&a`, an array and a pointer variable all arrive as pointers.
- **No pointers (`depth` 0):** `to_matrix` is `to` and `from_matrix` is `from`. `exempt` is then `is_void(to)` or a type parameter on either side, which is today's `!param && !is_void(to)`. So the value rule behaves exactly as now, a `void` source value included, which stays an error.
- **One level:** `void` on either side is exempt, so `void *` and `const void *` take a pointer to a matrix and give one back.
- **Two or more levels:** `void` is not exempt, so `void **` from `float<3,4> **` is an error, and so is the reverse.
- **Unequal pointer depths:** the loop stops where one side is no longer a pointer, so `float<4,4> *` from a `float<4,4> **` leaves `float<4,4>` beside `float<4,4> *`. That is an error, as C also requires.
- **Pointer equality:** matrix types are interned (`TypeTable::matrix`, [src/sema/types.cpp:595](../src/sema/types.cpp#L595)) and typedefs resolve to them, so `!=` on the unqualified types compares the element type and both counts.
- **Generic bodies:** a type parameter behind the pointers (`T *` to `float<4,4> *`) is exempt. That conversion stays with `check_type_parameter_conversion` (spec 8.4).
- **Values that are not pointers:** a pointer beside an integer or `nullptr` strips nothing, and neither side is a matrix, so the rule does not apply. Casts do not go through `check_conversion`, so `(float *)&a` stays allowed.

---

## Ordered Implementation Steps

1. **`src/sema/check_expr.cpp`, `Checker::check_conversion`.** Replace the comment and the `bool matrix` line at lines 371–372, and the `if` condition at line 374, with the snippet in Implementation. Do not change anything else in the function.
   Check: `grep -c 'int depth = 0;' src/sema/check_expr.cpp` prints 1, and `grep -c 'a matrix converts only to and from its own type' src/sema/check_expr.cpp` prints 1.

2. **`src/sema/check_expr.cpp`, `check_conversion`'s doc comment (lines 357–363).** After `spec 8.4's and 7.11's rules,` insert `a matrix only to and from its own type, also behind pointers, where one level converts to and from `void *` (spec 7.17),`. Then rewrap the comment to 120 columns. Change no other words.
   Check: `make PROFILE=release` builds (under the guard of the user's heavy-build lock), then `make lint` finds nothing.

3. **`tests/diagnostics/matrix_types/main.cove`.** Append these lines after line 63, the closing `}` of `main`. Line 64 is a blank line, so `typedef` is line 65 and `return a;` is line 90. Do not change lines 1–63, so the 29 existing expected lines keep their numbers.

    ```cove

    typedef float<3,4> Mat3x4;

    /** Takes a 'float<4,3>' through a pointer. */
    void takes(float<4,3> *p) { }

    /** Pointers between a matrix and another type: an error but for 'void *' one level deep and an explicit cast. */
    float<4,3> *pointers(float<3,4> *a, void *v) {
        float<4,3> *p = a;
        p = a;
        takes(a);
        double<3,4> *d = a;
        float<4,3> **pp = &a;
        float *f = a;
        float<4> *col = a;
        void **vv = &a;
        float<3,4> *from_floats = f;
        float<3,4> **from_void = vv;
        const float<3,4> *k = a;
        Mat3x4 *t = a;
        float<3,4> *back = v;
        void *w = a;
        const void *cw = a;
        float *cast = (float *)a;
        float<3,4> *none = nullptr;

        return a;
    }
    ```

4. **`tests/diagnostics/matrix_types/expected.txt`.** Append these eleven lines after line 29, in this order. `describe_type` spells a pointer to a pointer as `'float<3,4> * *'`, as the vector message does today.

    ```text
    main.cove:72:21: error: cannot convert 'float<3,4> *' to 'float<4,3> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:73:7: error: cannot convert 'float<3,4> *' to 'float<4,3> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:74:11: error: cannot convert 'float<3,4> *' to 'float<4,3> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:75:22: error: cannot convert 'float<3,4> *' to 'double<3,4> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:76:23: error: cannot convert 'float<3,4> * *' to 'float<4,3> * *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:77:16: error: cannot convert 'float<3,4> *' to 'float *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:78:21: error: cannot convert 'float<3,4> *' to 'float<4> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:79:17: error: cannot convert 'float<3,4> * *' to 'void * *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:80:31: error: cannot convert 'float *' to 'float<3,4> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:81:30: error: cannot convert 'void * *' to 'float<3,4> * *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:90:12: error: cannot convert 'float<3,4> *' to 'float<4,3> *': a matrix converts only to and from its own type (spec 7.17)
    ```

    Check: `cd tests/diagnostics/matrix_types && ../../../build/release/cove emit main.cove 2>&1 | grep -E 'error|warning' | diff - expected.txt` prints nothing. If a column differs, the test file's indentation is wrong: fix the file, not the expected line.

5. **`docs/spec/7-17-matrix-types.md`, Layout (lines 25–33).** Replace the bullet's text at line 25 with:

    > - **Layout.** A matrix is column-major: its columns in order, each a vector. A 3-row column is stored as 4 lanes, as a 3-lane vector is (7.11), so a `float<3>` column takes 16 bytes and a `double<3>` column 32. A matrix is aligned as its column vector, and the target decides a vector's alignment. A 32-byte column, `double<3>` or `double<4>`, is aligned to 32 on x86-64 and RISC-V 64 and to 16 on AArch64. The other columns have the same alignment on all three targets.

    In the table, add a `double<2,2>` row (size 32, alignment 16) before `double<4,4>`, and give `double<4,4>` the alignment `32 on x86-64 and RISC-V 64, 16 on AArch64`. Leave the other rows and the paragraph at line 35 as they are.

6. **`docs/spec/7-17-matrix-types.md`, Conversions (line 56).** After the sentence ending ``with a `float<3,3> n`.``, insert:

    > The rule holds through pointers too, qualifiers aside, as for vectors (7.11). With a `float<3,4> a`, `float<4,3> *p = &a;`, `double<3,4> *d = &a;`, `float *f = &a;` and `float<4> *col = &a;` are errors, and so are the reverse directions, such as `float<3,4> *q = f;`. A pointer to a matrix converts to and from `void *`, one pointer level deep only, so `void **vv = &pa;` with a `float<3,4> *pa` is an error. `const float<3,4> *k = &a;` adds a qualifier and is allowed. A cast, such as `(float *)&a`, converts a pointer to a matrix to any pointer type, as in C.

   Check: `make docs` builds with `--strict`.

7. **`ARCHITECTURE.md`, item 4 (line 8), the matrix types passage.** Change `` `check_conversion` any conversion but to the same type`` to `` `check_conversion` any conversion but to the same type, also behind as many pointers as both types have, qualifiers aside, a pointer to a matrix to and from `void *` apart``.
   Check: `grep -c 'a pointer to a matrix to and from `void \*` apart' ARCHITECTURE.md` prints 1.

8. **`.agents/ssot/matrix-types.md`.**
    - After line 20, add a paragraph: ``User decisions of 2026-12-19: a pointer to a matrix converts, as if by assignment, only to and from a pointer to its own type, through as many pointers as both have, qualifiers aside, and to and from `void *` one pointer level deep; every other pointer conversion with a matrix on either side, to another matrix type or to any other type (`float *f = &m;`, `float<4> *col = &m;`, `void **` from `float<4,4> **`, and back), is Cove's error at the value, as between vectors of two lane counts (spec 7.17), where clang only warned, naming the prelude's structs (`cove_float_x3x4__`). Explicit casts are not affected. Spec 7.17's layout gives a matrix the alignment of its column vector per target: a `double<3>` or `double<4>` column 32 on x86-64 and RISC-V 64 and 16 on AArch64.``
    - After line 34, add: ``Plan choices of `plans/implemented/matrix-pointer-shapes.md`, not the user's and open to change: the element type counts with the shape; the value rule of `check_conversion` looked through pointers, with its message.``
    - In Known gaps, add a bullet: ``A pointer that drops a qualifier, and a pointer to an array of matrices converted to one to an array of another matrix type (`float<3,3> (*)[2]` from `float<4,4> (*)[2]`), are left to the C compiler, whose warning names the prelude's struct, `cove_float_x4x4__`.``
    - In the summary at line 3, after `` `*` the product;`` insert ``a pointer only to and from a pointer to its own type or `void *`;``.

9. **`.agents/ssot/conversions.md`.**
    - Line 3: after `a pointer to an instance of a generic struct only to one to that instance, reported by Cove;` insert ``a pointer to a matrix only to and from one to its own type or `void *`, reported by Cove (spec 7.17);``.
    - After line 11, add: ``Pointers to matrices (user decision, 2026-12-19, plan `matrix-pointer-shapes`): a pointer to a matrix converting, as if by assignment, to or from a pointer to any other type but `void` one level deep, another matrix type included, through as many pointers as both have, is Cove's error at the value; casts stay allowed; the rest in [matrix-types.md](matrix-types.md).``
    - Line 19: change `Every scalar and pointer conversion but one between pointers to two instances of one generic is` to ``Every scalar and pointer conversion but one between pointers to two instances of one generic, or one with a pointer to a matrix on either side other than to or from `void *`, is``.

10. **`.agents/ssot/README.md`.** On the Conversions line (line 20), after `a pointer to an instance of a generic struct only to one to that instance (2026-12-18);` insert ``a pointer to a matrix only to and from one to its own type or `void *` (2026-12-19);``. On the Matrix types line (line 72), after `` `*` the product;`` insert ``a pointer only to and from a pointer to its own type or `void *`;``.
    Check: `grep -c '2026-12-19' .agents/ssot/README.md .agents/ssot/conversions.md .agents/ssot/matrix-types.md` prints at least 1 for each file.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `tests/diagnostics/matrix_types/main.cove` |
| Modify | `tests/diagnostics/matrix_types/expected.txt` |
| Modify | `docs/spec/7-17-matrix-types.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/matrix-types.md` |
| Modify | `.agents/ssot/conversions.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

These cases use step 3's function: `float<3,4> *a`, `void *v`, `typedef float<3,4> Mat3x4;` and `void takes(float<4,3> *p)`. "Matrix error" means `cannot convert '<value>' to '<target>': a matrix converts only to and from its own type (spec 7.17)`, at the value, or at the `=` of an assignment.

| # | Cove | Result | Test |
| --- | --- | --- | --- |
| 1 | `float<4,3> *p = a;` | matrix error, `'float<3,4> *'` to `'float<4,3> *'` | diagnostics |
| 2 | `p = a;` | the same error, at the `=` | diagnostics |
| 3 | `takes(a);` | the same error, at the argument | diagnostics |
| 4 | `return a;` in a function returning `float<4,3> *` | the same error, at the value | diagnostics |
| 5 | `double<3,4> *d = a;` | matrix error, `'float<3,4> *'` to `'double<3,4> *'` | diagnostics |
| 6 | `float<4,3> **pp = &a;` | matrix error, `'float<3,4> * *'` to `'float<4,3> * *'` | diagnostics |
| 7 | `float *f = a;` | matrix error, `'float<3,4> *'` to `'float *'` | diagnostics |
| 8 | `float<4> *col = a;` | matrix error, `'float<3,4> *'` to `'float<4> *'` | diagnostics |
| 9 | `void **vv = &a;` | matrix error, `'float<3,4> * *'` to `'void * *'` | diagnostics |
| 10 | `float<3,4> *from_floats = f;` | matrix error, `'float *'` to `'float<3,4> *'` | diagnostics |
| 11 | `float<3,4> **from_void = vv;` | matrix error, `'void * *'` to `'float<3,4> * *'` | diagnostics |
| 12 | `const float<3,4> *k = a;` | no diagnostic: a qualifier added | diagnostics |
| 13 | `Mat3x4 *t = a;` | no diagnostic: a typedef is the same type | diagnostics |
| 14 | `float<3,4> *back = v;`, `void *w = a;`, `const void *cw = a;` | no diagnostic: `void *` one level deep, either way | diagnostics |
| 15 | `float *cast = (float *)a;` | no diagnostic: an explicit cast | diagnostics |
| 16 | `float<3,4> *none = nullptr;` | no diagnostic | diagnostics |
| 17 | `float<2,2> h = m;` with `float<4,4> m` | unchanged: matrix error, `'float<4,4>'` to `'float<2,2>'` | existing diagnostics line 45 |
| 18 | `float<4,3> *q = 1 ? a : p;` | unchanged: `the branches of this '?:' point to the incompatible types 'float<3,4>' and 'float<4,3>' (C23 6.5.16)`, and no matrix error | by hand |
| 19 | `float<3,4> *drop = c;` with `const float<3,4> *c` | unchanged: no Cove diagnostic; clang's "discards qualifiers" warning, as today | by hand (Non-Goals) |
| 20 | In `T f<T>(T *t) { float<4,4> *m = t; … }` | unchanged: spec 8.4's rules, no matrix error | by hand |

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` finds nothing.
- **Size:** `git diff feature/std-math -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 12 (code), and `git diff feature/std-math -- src | grep '^+' | grep -v '^+++' | wc -l` at most 22 (all lines). `git diff --stat feature/std-math -- src` names only `src/sema/check_expr.cpp`.
- `make test` (through the user's guard) passes: `diagnostics/matrix_types` with the eleven new lines (cases 1–16), `diagnostics/vector_types` unchanged, every `tests/run` program, the documents' whole-file blocks and std's runs. No `tests/run` program converts a pointer to a matrix to another pointer type, since clang's warning fails their strict C flags. If std's tests or a document's block fail with the new error, the code was relying on clang's warning: add the cast it means, and record that in the plan's Implementation Notes.
- Cases 18–20 by hand with `build/release/cove emit` on a scratch file: the `?:` keeps its one C23 6.5.16 error, dropping `const` gets no Cove error, and the generic body reports nothing new.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- `docs/spec/7-17-matrix-types.md`: the Layout bullet and table (step 5), and one passage in Conversions (step 6). No open question of section 9 is touched.
- No other user document covers matrix conversions or alignment. `docs/rationale/matrix-types.md`, the tour's matrix paragraph, the C-patterns table of `docs/from-c.md`, the README's feature list, `docs/conventions.md` and `docs/std/types.md` (whose matrix table gives sizes only) stay as they are.
- `ARCHITECTURE.md` and the three ssot files record the rule (steps 7–10). Nothing under `lib/` changes, so `make api-docs` is not needed.

---

## Potential Challenges

- **Two errors for one `?:`.** Putting the rule in `check_type_parameter_conversion`, beside the vector rule, would report `1 ? a : p` twice. Keep the rule in `check_conversion`, which `?:` does not call.
- **`&&` beside `||`.** Keep the parentheses around each `is_void(…) && depth …` term in `exempt`. clang's `-Wparentheses` and clang-tidy flag them otherwise.
- **Columns in the expected lines.** They count from the indentation of step 3's lines (four spaces). If the built compiler disagrees, check the test file's spaces before changing an expected line.
- **The branch moves.** `feature/std-math`, at `fcd0f614` when this plan was revised, was rebased while it was drafted. Before step 1, check that lines 364–378 of `src/sema/check_expr.cpp` still hold `check_conversion`'s matrix rule. If they moved, adjust the line numbers, not the code.

---

## Critical Files

- [src/sema/check_expr.cpp:364](../src/sema/check_expr.cpp#L364): `check_conversion`, with its matrix rule at line 371 and `other_instance_pointers` at line 340, the precedent for stripping pointers.
- [src/sema/check_expr.cpp:305](../src/sema/check_expr.cpp#L305): `check_type_parameter_conversion`, with the vector rule through pointers at lines 325–334.
- [src/sema/check_expr.cpp:1361](../src/sema/check_expr.cpp#L1361): `branches_type`, which calls `check_type_parameter_conversion` for `?:`.
- [tests/diagnostics/vector_types/main.cove:50](../tests/diagnostics/vector_types/main.cove#L50) and its expected line 26: the vector case this rule mirrors.
- [tests/diagnostics/matrix_types/main.cove](../tests/diagnostics/matrix_types/main.cove) and `expected.txt`.
- [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md), [.agents/ssot/matrix-types.md](../.agents/ssot/matrix-types.md), [.agents/ssot/conversions.md](../.agents/ssot/conversions.md).

---

## Non-Goals

- **A pointer that drops a qualifier.** `float<3,4> *drop = c;` with `const float<3,4> *c` keeps clang's "discards qualifiers" warning, as for vectors and every other type. The user's decisions cover the types pointed to, not their qualifiers.
- **Arrays of matrices behind pointers.** `float<3,3> (*)[2]` from `float<4,4> (*)[2]` stays the C compiler's. The loop strips pointers only, as the vector rule's does, so two arrays are what is left, and neither is a matrix.
- **A hint in the message.** The error names no cast. One message serves every case, and the spec's Conversions passage says a cast converts.[^message]
- **A change to the compiler for alignment.** Clang already aligns each column vector per target, and decision 3 is docs only.

---

## Notes

[^budget]: The snippet in Implementation adds 16 lines to `check_conversion` and removes 3. Step 2 rewraps about 5 lines of the doc comment, for about 21 added lines in all. Of the 16, two are comment lines and two are blank, leaving 12 code lines: the three declarations, the five lines of the `while` with its closing brace, the two lines of `exempt`, `matrix` and the `if`. The earlier version, which judged only two matrix types, needed neither `depth` (one declaration and one increment) nor the `void` and type-parameter terms of `exempt`. It had 9 code lines and 17 in all.

[^precedent]: Searched for the rules that already judge a conversion through pointers. Two do: the vector lane-count rule in `check_type_parameter_conversion` ([src/sema/check_expr.cpp:325-334](../src/sema/check_expr.cpp#L325)) and the rule for two instances of one generic, `other_instance_pointers` ([src/sema/check_expr.cpp:340](../src/sema/check_expr.cpp#L340)), called from `check_conversion` at line 386. Both strip the pointer levels the two types share, then compare what is left. The matrix rule follows that shape inside `check_conversion`, beside its own value rule, rather than inside `check_type_parameter_conversion`. There are two reasons. First, `branches_type` calls `check_type_parameter_conversion` for `?:` (line 1364), and `pointer_branches_type` already reports two matrix pointers there (`the branches of this '?:' point to the incompatible types 'float<3,4>' and 'float<4,3>' (C23 6.5.16)`, checked with the current compiler), so a rule there would report `?:` twice. Second, at depth 0 the value rule in `check_conversion` already reports, and counting depth from 0 lets the one condition be the value rule as well.

[^message]: A message per case was considered, such as one naming `void *` or a cast for a pointer target. It would need a second `error` call and a test of the depth, and the types before the colon already say which pointers met. Before this change, clang reported every one of these cases with the prelude's struct names (`-Wincompatible-pointer-types`, checked with the current compiler for `float *`, `float<4> *`, `void **` and other-shape targets).

[^alignment]: Checked with clang 20's `_Alignof` per target on GNU vectors. A 32-byte `double` vector is aligned to 32 on `x86_64-linux-gnu`, with or without `-mavx2`, to 32 on `riscv64-linux-gnu` and to 16 on `aarch64-linux-gnu`. An 8-byte vector (`float<2>`) is aligned to 8, and a 16-byte one (`float<4>`, `double<2>`) to 16, on all three. The prelude's struct holds an array of the column vectors, so it takes the column's alignment.

---

## Implementation Notes

- **A matrix behind more pointers on one side (audit round 1, BLOCKING 1).** The plan's snippet judged only what the shared pointer levels leave, so when the depths differ and the shallower side ends on a type that is not a matrix, neither leftover is a matrix: `int *ip = &pm;` and `float *fp = ppm;` with a `float<4,4> **ppm`, `void **` and `float **` from a `float<4,4> ***`, and `float<4,4> **` from a `float *` got no Cove error, only clang's warning in the prelude's struct names, against the user's decision 2 and spec 7.17. The fix follows the deeper side's remaining pointers (`deeper`), only past at least one shared level, and treats a matrix found there as a matrix leftover. Invariant: past the shared pointer levels, a conversion with a matrix at the bottom of either side is the matrix rule's, unless `exempt`; `exempt`, `depth` and the `!=` test are unchanged, so `void *` from a `float<4,4> **` stays allowed, and at depth 0, where `deeper` is not followed, the value rule and a pointer beside `nullptr`, `0` or a `bool` target are untouched. Only `check_conversion` reads the rule. `!exempt` moved from `matrix` into the `if`, which is the same condition. The test gained the five cases, `void *` to and from `float<4,4> **`, a `bool` from a pointer to a matrix, and the spec's Conversions passage the `int *ip = &pa;` example.
- **Plan cases 18–20 in the diagnostics test (audit round 1, BLOCKING 2).** The plan checked the `?:` case, the dropped `const` and the generic body by hand; `cove emit` runs no C compiler, so they went into `tests/diagnostics/matrix_types` instead: the `?:` keeps its one C23 6.5.16 error, and the other two report nothing.
- **Put to the user (answered below): the src/ budget, 12 code lines and 22 in all, is passed by the fix for a matrix behind more pointers on one side, at 17 and 26 — chose to fix it rather than record a known gap, because user decision 2 makes every such conversion Cove's error and a gap would keep clang's warning with the prelude's struct names (cornerstone 1); the fix is one declaration, a three-line loop and one more term of `matrix`.**
- **User answers, 2026-12-19.**

    1. The overrun to 17 code lines and 26 in all is accepted.
    2. The pointer-to-an-array-of-matrices gap is closed on this branch, against the plan's Non-Goal "Arrays of matrices behind pointers": the shared loop strips arrays on both sides as it strips pointers, so `float<3,3> (*)[2]` from `float<4,4> (*)[2]` leaves two matrices, while one of another length, `float<4,4> (*)[3]`, leaves two equal ones and stays the C compiler's, as for every element type; past the shared levels, the lambda `held` follows each side's own pointers and arrays, replacing `deeper`, so `int *ip = pa;` and `int **ipp = pa;` with a `float<4,4> (*pa)[2]` get the 7.17 error too. Invariant: depth 0 is the value rule as before, since `held` follows nothing there and `from` has decayed. The test gained those cases, an array-of-matrices source (`float *fa = arr;`) and a qualifier deep in the chain (`int *ic = cpp;` with a `const float<4,4> **cpp`). The src/ size is now 19 code lines and 29 in all, against the 19 and 28 the user expected.
    3. The known-gap line of `.agents/ssot/matrix-types.md` names a `T *` whose T is a matrix converted to `float *` in a generic copy, since spec 8.4's copy check judges qualifiers only, and an argument of a function-like C macro; a later plan checks the rule in generic copies (user decision). The array case left the line, and spec 7.17's `int *ip = &pa;` example moved beside the `float *f = &a;` examples.
    4. Advisory 5, a row of `docs/from-c.md` for passing a matrix to a `const float *` C API, stays out of scope.
    5. Answering the follow-up's questions: the src/ size of 19 code lines and 29 in all, one line past the 28 expected, is accepted.
    6. The follow-up audit's FOUND LATER item, fixed on this branch as its own code commit: `describe_type` spelled an array of arrays with its lengths reversed, its element's spelling first and its own length after, so `float<4,4> (*)[2][3]` read `'float<4,4>[3][2] *'` and `int grid[2][3]` `'int[3][2]'`, which the array reach made visible in the 7.17 message. It now walks the arrays from the outermost and writes their lengths in declared order after the innermost element's spelling, as `'float<4,4>[2][3] *'`; one array, an array of pointers to arrays and every other kind are spelled as before. Invariant: an array's spelling is its innermost non-array element's, then one `[n]` or `[]` per array level, outermost first; `describe_type` is display text only (messages, the index's types, instance names in notes), and no test or reader spelled an array of arrays. `tests/diagnostics/matrix_types` and `slice_conversions` gained a case each, failing before the fix, and the stale gap line of `.agents/ssot/diagnostics.md`, which said messages omit array lengths, now says only an array whose length Cove does not compute reads `[]`. The fix adds 11 lines to `src/` and removes 2, 8 of them code, so `src/` is now 27 code lines and 40 in all against the base.
