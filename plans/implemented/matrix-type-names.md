---
depends-on: [matrix-types]
---

# Matrix Type Names in std::types — Implementation Plan

## Overview

std gains a name for each of the 18 built-in matrix shapes of spec 7.17, in the style of its vector names: `Mat2f`, `Mat3f` and `Mat4f` for square matrices of `float`, `Mat2x3f` to `Mat4x3f` for the other shapes, and the same names ending in `d` for `double`. `Mat3x4f` is `float<3,4>`, 3 columns of `float<4>`, as GLSL's `mat3x4` is. The names live in a new module, `std::types::matrix` (`lib/std/types/matrix.cove`), which `std::types` passes on whole, as it passes on `std::types::vector` ([lib/std/types.cove:21](lib/std/types.cove#L21)). The vector names (`Vec4f`, `Vec16u8`, …) do not change.

The plan builds on the matrix types, merged to `main` on 2026-12-18 (cb5be545), and starts its own branch `feature/matrix-type-names` from `main`. Besides the new module it touches `lib/std/types.cove`, the std test `tests/std/source/types_test.cove`, the guide page `docs/std/types.md`, the std index, the tour, the porting guide, the type-names rationale, the generated API reference and the decisions file `.agents/ssot/type-names.md`.

Budget: **0 lines in `src/`**, and **20 lines of code in `lib/`**: 18 typedefs in `matrix.cove` and one import line and one export line in `types.cove`. With the license header, the module doc comment, group comments and blank lines, `matrix.cove` is 47 lines and `types.cove` grows by 2 or 3.[^budget]

---

## Architecture Decisions

### A typedef module beside `std::types::vector`

`lib/std/types/matrix.cove` copies the shape of [lib/std/types/vector.cove](lib/std/types/vector.cove): the license header, a module doc comment with `Example:` and `See:`, a `//` comment heading each group followed by a blank line, and one typedef per line, each with its doc comment at the end of the line, as [docs/conventions.md](docs/conventions.md) (Doc comments) prescribes for a one-line declaration in a group. `std::types` passes the module on as it passes on `vector`: an `import` line and an `export` line ([lib/std/types.cove:21-27](lib/std/types.cove#L21)).[^why-types]

### The names (user decisions, 2026-12-18)

- The names are short, `Mat` beside the vector names' `Vec`, which stay as they are. Cove took GLSL's notation for matrices, and GLSL, glm and cglm say `vec`, `mat` and `quat`.
- Every name carries its element suffix, `f` for `float` and `d` for `double`, even where only one element type would be meant: `Mat4f`, never `Mat4`.
- Columns come first, as in GLSL and as `float<C,R>` (user decision of 2026-12-17): `Mat<C>x<R>f` is `float<C,R>`, C columns of `float<R>`. A square shape is `Mat<N>f` alone.

| Shape | Name | GLSL |
| --- | --- | --- |
| `float<4,4>` | `Mat4f` | `mat4` |
| `float<3,4>` | `Mat3x4f` (3 columns of `float<4>`) | `mat3x4` |
| `double<4,3>` | `Mat4x3d` (4 columns of `double<3>`) | `dmat4x3` |
| `float<2,2>` | `Mat2f` only, no `Mat2x2f` | `mat2`, `mat2x2` |

One name per shape: GLSL's `mat2x2` synonym gets no second name.[^one-name]

### Doc comments give the layout and the size

Each typedef's end-of-line comment says what `vector.cove`'s do: the columns and their vector type, then the size in bytes, with "each stored as 4 lanes" for a 3-row shape. The sizes are spec 7.17's layout: a `float` column takes 8 bytes with 2 rows and 16 with 3 or 4; a `double` column twice that.

| Typedef | Comment |
| --- | --- |
| `typedef float<4,4> Mat4f;` | ``// 4 columns of `float<4>`, 64 bytes`` |
| `typedef float<4,3> Mat4x3f;` | ``// 4 columns of `float<3>`, each stored as 4 lanes: 64 bytes`` |
| `typedef double<3,2> Mat3x2d;` | ``// 3 columns of `double<2>`, 48 bytes`` |

### Order in the file

The `float` group, then the `double` group. Within each: the square shapes 2, 3, 4, then the others by columns, then rows: `2x3`, `2x4`, `3x2`, `3x4`, `4x2`, `4x3`. The guide's table uses the same order.

### The test checks shape and layout exactly

`types_test.cove` gets one test. For each name it initializes a pointer of the written shape, `float<3,4> *mat3x4f = &(types::Mat3x4f){};`, which compiles only when the name is that shape: the std tests build with `-Werror`, and clang reports incompatible pointer types. A table then compares each name's `sizeof` and `alignof` with spec 7.17's layout. This follows the vector test's two halves ([tests/std/source/types_test.cove:38](tests/std/source/types_test.cove#L38) and [:117](tests/std/source/types_test.cove#L117)), in one function since the pointers feed the table. Expected alignments: a `float` matrix with 2 rows 8, otherwise 16; a `double` matrix with 2 rows 16, otherwise 32.

---

## Public API

`lib/std/types/matrix.cove`, module `std::types::matrix`, passed on whole by `std::types`:

```cove
typedef float<2,2> Mat2f;      typedef double<2,2> Mat2d;
typedef float<3,3> Mat3f;      typedef double<3,3> Mat3d;
typedef float<4,4> Mat4f;      typedef double<4,4> Mat4d;
typedef float<2,3> Mat2x3f;    typedef double<2,3> Mat2x3d;
typedef float<2,4> Mat2x4f;    typedef double<2,4> Mat2x4d;
typedef float<3,2> Mat3x2f;    typedef double<3,2> Mat3x2d;
typedef float<3,4> Mat3x4f;    typedef double<3,4> Mat3x4d;
typedef float<4,2> Mat4x2f;    typedef double<4,2> Mat4x2d;
typedef float<4,3> Mat4x3f;    typedef double<4,3> Mat4x3d;
```

Typedefs are transparent (spec 7.17, Types): `types::Mat4f` is the same type as a user's `float<4,4>` or own `typedef float<4,4> Mat4;`, with the same impls and generic copies. The names bring no methods.

---

## Ordered Implementation Steps

1. **Build once.** `make PROFILE=release` in the worktree, so the later steps' `cove`, `make api-docs` and the doc checks run on the matrix branch's compiler. Run it alone: other work may share the machine.

2. **Create `lib/std/types/matrix.cove`** with exactly this content (its end-of-line comments are aligned per group, four spaces after the longest declaration):

```cove
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

/**
 * Names for the matrix types (spec 7.17): `Mat2f`, `Mat3f` and `Mat4f` for square matrices of `float`, `Mat2x3f` to
 * `Mat4x3f` for the other shapes, and the same names ending in `d` for `double`. A name gives the columns, then the
 * rows, as GLSL's do: `Mat3x4f` is `float<3,4>`, 3 columns of `float<4>`. Typedefs are transparent, so `Mat4f` is
 * every `float<4,4>`.
 *
 * Example:
 * ```cove
 * import std::types::matrix { Mat4f };
 *
 * float<4> place(Mat4f model, float<3> point) {
 *     return model * (float<4>){ point, 1 };
 * }
 * ```
 *
 * See: [the std::types guide](https://covelang.org/std/types/),
 * [std::types::matrix](https://covelang.org/api/std/types/matrix/).
 */

// float: Mat<C>x<R>f is C columns of R rows, Mat<N>f when the matrix is square. A column is a float<R> vector, and
// a 3-row column is stored as 4 lanes, 16 bytes, so Mat3f takes 48 bytes (spec 7.17, Layout).

typedef float<2,2> Mat2f;      // 2 columns of `float<2>`, 16 bytes
typedef float<3,3> Mat3f;      // 3 columns of `float<3>`, each stored as 4 lanes: 48 bytes
typedef float<4,4> Mat4f;      // 4 columns of `float<4>`, 64 bytes
typedef float<2,3> Mat2x3f;    // 2 columns of `float<3>`, each stored as 4 lanes: 32 bytes
typedef float<2,4> Mat2x4f;    // 2 columns of `float<4>`, 32 bytes
typedef float<3,2> Mat3x2f;    // 3 columns of `float<2>`, 24 bytes
typedef float<3,4> Mat3x4f;    // 3 columns of `float<4>`, 48 bytes
typedef float<4,2> Mat4x2f;    // 4 columns of `float<2>`, 32 bytes
typedef float<4,3> Mat4x3f;    // 4 columns of `float<3>`, each stored as 4 lanes: 64 bytes

// double: named as the float ones, with d. A 3-row column is stored as 4 lanes, 32 bytes, so Mat3d takes 96 bytes.

typedef double<2,2> Mat2d;      // 2 columns of `double<2>`, 32 bytes
typedef double<3,3> Mat3d;      // 3 columns of `double<3>`, each stored as 4 lanes: 96 bytes
typedef double<4,4> Mat4d;      // 4 columns of `double<4>`, 128 bytes
typedef double<2,3> Mat2x3d;    // 2 columns of `double<3>`, each stored as 4 lanes: 64 bytes
typedef double<2,4> Mat2x4d;    // 2 columns of `double<4>`, 64 bytes
typedef double<3,2> Mat3x2d;    // 3 columns of `double<2>`, 48 bytes
typedef double<3,4> Mat3x4d;    // 3 columns of `double<4>`, 96 bytes
typedef double<4,2> Mat4x2d;    // 4 columns of `double<2>`, 64 bytes
typedef double<4,3> Mat4x3d;    // 4 columns of `double<3>`, each stored as 4 lanes: 128 bytes
```

   Check: `python3 tools/style_check.py lib/std/types/matrix.cove` prints nothing.

3. **Pass the module on in `lib/std/types.cove`.**
    - Module doc comment, lines 6-7: the sentence becomes "The basic type names and their limits in one import: it passes on `std::types::integer`, `std::types::floating`, `std::types::vector` and `std::types::matrix` whole." Wrap at 120 columns.
    - After `import std::types::vector;` add `import std::types::matrix;`. After `export std::types::vector;` add `export std::types::matrix;`.

   Check: `grep -c 'std::types::matrix' lib/std/types.cove` prints 3.

4. **Test in `tests/std/source/types_test.cove`.**
    - Lines 5-6, the file's comment: "std::types' API (docs/std/types.md): the vector and matrix names, their identities, and the integer and floating limits, all through one import of std::types." Wrap at 120.
    - After the `Shape` struct (ending at line 23), add:

```cove
/** A matrix name with its size and alignment as compiled, and the size and alignment spec 7.17 gives its shape. */
struct Layout {
    const char *name;
    size_t size;
    size_t alignment;
    size_t expected_size;
    size_t expected_alignment;
}
```

    - After `one_shape_is_one_type` (ending at line 170), before the comment of `limits_are_visible_and_right`, add, with a blank line on each side:

```cove
// Each pointer initialization compiles only when the name is its shape, columns first; the table checks the layout of
// spec 7.17.
[[test]] void matrix_names_have_their_shapes_and_sizes() {
    float<2,2> *mat2f = &(types::Mat2f){};
    float<3,3> *mat3f = &(types::Mat3f){};
    float<4,4> *mat4f = &(types::Mat4f){};
    float<2,3> *mat2x3f = &(types::Mat2x3f){};
    float<2,4> *mat2x4f = &(types::Mat2x4f){};
    float<3,2> *mat3x2f = &(types::Mat3x2f){};
    float<3,4> *mat3x4f = &(types::Mat3x4f){};
    float<4,2> *mat4x2f = &(types::Mat4x2f){};
    float<4,3> *mat4x3f = &(types::Mat4x3f){};
    double<2,2> *mat2d = &(types::Mat2d){};
    double<3,3> *mat3d = &(types::Mat3d){};
    double<4,4> *mat4d = &(types::Mat4d){};
    double<2,3> *mat2x3d = &(types::Mat2x3d){};
    double<2,4> *mat2x4d = &(types::Mat2x4d){};
    double<3,2> *mat3x2d = &(types::Mat3x2d){};
    double<3,4> *mat3x4d = &(types::Mat3x4d){};
    double<4,2> *mat4x2d = &(types::Mat4x2d){};
    double<4,3> *mat4x3d = &(types::Mat4x3d){};

    Layout layouts[] = {
        { "Mat2f", sizeof(*mat2f), alignof(typeof(*mat2f)), 16, 8 },
        { "Mat3f", sizeof(*mat3f), alignof(typeof(*mat3f)), 48, 16 },
        { "Mat4f", sizeof(*mat4f), alignof(typeof(*mat4f)), 64, 16 },
        { "Mat2x3f", sizeof(*mat2x3f), alignof(typeof(*mat2x3f)), 32, 16 },
        { "Mat2x4f", sizeof(*mat2x4f), alignof(typeof(*mat2x4f)), 32, 16 },
        { "Mat3x2f", sizeof(*mat3x2f), alignof(typeof(*mat3x2f)), 24, 8 },
        { "Mat3x4f", sizeof(*mat3x4f), alignof(typeof(*mat3x4f)), 48, 16 },
        { "Mat4x2f", sizeof(*mat4x2f), alignof(typeof(*mat4x2f)), 32, 8 },
        { "Mat4x3f", sizeof(*mat4x3f), alignof(typeof(*mat4x3f)), 64, 16 },
        { "Mat2d", sizeof(*mat2d), alignof(typeof(*mat2d)), 32, 16 },
        { "Mat3d", sizeof(*mat3d), alignof(typeof(*mat3d)), 96, 32 },
        { "Mat4d", sizeof(*mat4d), alignof(typeof(*mat4d)), 128, 32 },
        { "Mat2x3d", sizeof(*mat2x3d), alignof(typeof(*mat2x3d)), 64, 32 },
        { "Mat2x4d", sizeof(*mat2x4d), alignof(typeof(*mat2x4d)), 64, 32 },
        { "Mat3x2d", sizeof(*mat3x2d), alignof(typeof(*mat3x2d)), 48, 16 },
        { "Mat3x4d", sizeof(*mat3x4d), alignof(typeof(*mat3x4d)), 96, 32 },
        { "Mat4x2d", sizeof(*mat4x2d), alignof(typeof(*mat4x2d)), 64, 16 },
        { "Mat4x3d", sizeof(*mat4x3d), alignof(typeof(*mat4x3d)), 128, 32 },
    };

    for (size_t i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        Layout l = layouts[i];

        test::checkf(l.size == l.expected_size && l.alignment == l.expected_alignment, "%s: %zu bytes, aligned to %zu",
                     l.name, l.size, l.alignment);
    }
}
```

   Check: `(cd tests/std && ../../build/release/cove test --filter matrix_names -Werror --cflag -Werror)` passes.

5. **Guide page `docs/std/types.md`.**
    - Lines 5-10: `std::types::vector` "declares names for the common vector types ([spec 7.11](../spec/7-11-vector-types.md)), and `std::types::matrix` one for each matrix shape ([spec 7.17](../spec/7-17-matrix-types.md))". "`import std::types;` brings all four". "the vector and matrix names are `types::Vec4f` and `types::Mat4f`, or unqualified through a list, `import std::types { Vec4f, Mat4f };`".
    - The example, line 28, becomes (wrapped as shown):

```cove
    io::printf("a Vec3f takes %zu bytes, a Vec32u8 %zu and a Mat3f %zu\n", sizeof(types::Vec3f),
               sizeof(types::Vec32u8), sizeof(types::Mat3f));
```

      and its output line 41 becomes `a Vec3f takes 16 bytes, a Vec32u8 32 and a Mat3f 48`.
    - After the `## std::types::vector` section (it ends at line 94, before the `- Cost:` bullet), add a `## std::types::matrix` section:

```text
## std::types::matrix

| Columns × rows | `float` | Size | `double` | Size |
| --- | --- | --- | --- | --- |
| 2 × 2 | `Mat2f` | 16 | `Mat2d` | 32 |
| 3 × 3 | `Mat3f` | 48 | `Mat3d` | 96 |
| 4 × 4 | `Mat4f` | 64 | `Mat4d` | 128 |
| 2 × 3 | `Mat2x3f` | 32 | `Mat2x3d` | 64 |
| 2 × 4 | `Mat2x4f` | 32 | `Mat2x4d` | 64 |
| 3 × 2 | `Mat3x2f` | 24 | `Mat3x2d` | 48 |
| 3 × 4 | `Mat3x4f` | 48 | `Mat3x4d` | 96 |
| 4 × 2 | `Mat4x2f` | 32 | `Mat4x2d` | 64 |
| 4 × 3 | `Mat4x3f` | 64 | `Mat4x3d` | 128 |

A name is `Mat`, the columns, then `x` and the rows when they differ, then `f` for `float` or `d` for `double`, so
`Mat3x4f` is `float<3,4>`: 3 columns of `float<4>`, as GLSL's `mat3x4`. A square matrix has the short form only,
`Mat2f`, not `Mat2x2f`.

Typedefs are transparent ([spec 7.17](../spec/7-17-matrix-types.md)), so a name is the same type as every matrix of its
shape: `Mat4f` is a user's own `float<4,4>`. They share impls and generic copies.

A 3-row column is stored as 4 lanes, so `Mat3f` takes 48 bytes where glm's and cglm's `mat3` take 36; keep packed
matrices in `float[3][3]` ([spec 7.17](../spec/7-17-matrix-types.md), Layout).

The names have no methods. Products, columns and elements are the language's, and functions such as the identity and
`transpose` belong to a later `std::math`.
```

    - The `- Cost:` bullet: "The three submodules" becomes "The four submodules".

   Check: `grep -c 'Mat' docs/std/types.md` is at least 15.

6. **Std index `docs/std/README.md`, lines 11-12:** "names for the common vector types" becomes "names for the common vector types and every matrix shape".

7. **Tour `docs/tour.md`, the Matrix types bullet (line 680):** after "…an element;" and before "the rules are in", add "`std::types` names every shape, `types::Mat4f` and `types::Mat3x4f` among them;". The fragment below it keeps its own `typedef float<4,4> Mat4;`.

8. **Porting guide `docs/from-c.md`, line 286** (the cglm `mat4` row): the Cove column becomes "`float<4,4>` with `a * b` and `m * v`; `v * m`; or `types::Mat4f` from `import std::types;`", as row 283 names `types::Vec3f`.

9. **Rationale `docs/rationale/type-names-and-the-c-library.md`.**
    - Line 11: "the common vector types" becomes "the common vector types and the matrix shapes"; append "and its `Mat4f` the same type as a user's `float<4,4>`" to the sentence about `Vec4f`.
    - Under **Not chosen**, add three bullets:
        - "Spelled-out names, `Vector4f` and `Matrix4f`: Cove's vector and matrix notation is GLSL's, and GLSL, glm and cglm say `vec` and `mat`; the short names also keep std's SIMD lines short."
        - "The matrix names in `std::math`: they are type names, as the vector names are, and `std::math` imports them."
        - "`Mat4` without the element suffix for `float`: every name says its element type, as `Vec4f` does."

10. **Decisions `.agents/ssot/type-names.md`.**
    - Under `## Decisions`, add: "Matrix names (user decisions, 2026-12-18): `std::types::matrix` names the 18 shapes of spec 7.17 in the style of the vector names: `Mat<C>x<R>f` and `Mat<C>x<R>d`, columns first as GLSL and `float<C,R>` (matrix-types, 2026-12-17), `Mat<N>f` for a square shape, the element suffix on every name (`Mat4f`, `Mat3x4f`, `Mat4d`). The vector names keep their short spelling (`Vec4f`, `Vec16u8`); spelled-out `Vector4f` and `Matrix4f` were considered and not taken, since Cove follows GLSL, glm and cglm, whose words are `vec`, `mat` and `quat`, and the short names keep SIMD-heavy std lines short."
    - Under `## Plan choices`, add: "Plan choices of `plans/implemented/matrix-type-names.md`, not the user's: the names in `std::types::matrix`, passed on by `std::types`, not in `std::math`; one name per shape, no `Mat2x2f`; `float` names before `double`, square shapes first."
    - Line 3, the summary, and its line in `.agents/ssot/README.md` (line 34): "`std::types` re-exports `integer`, `floating`, `vector` and `matrix`; SIMD typedefs named `Vec16u8`, `Vec4f32`, matrices `Mat4f`, `Mat3x4f`; no short aliases such as `i32`." Also in the Decisions paragraph of 2026-11-27, nothing changes: it records that date's decision.

11. **API reference.** `make PROFILE=release api-docs`. It writes `docs/api/std/types/matrix.md`, adds `std::types::matrix` to `docs/api/README.md`, and updates `docs/api/std/types.md`. Check: `git status --short docs/api` shows those three files and no other.

12. **Checks.** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::types std::types::matrix` reports nothing; `python3 tools/style_check.py lib` prints nothing; `make docs` passes (strict); then `make test`, run through the guard as the user's setup requires.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/types/matrix.cove` |
| Modify | `lib/std/types.cove` |
| Modify | `tests/std/source/types_test.cove` |
| Modify | `docs/std/types.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale/type-names-and-the-c-library.md` |
| Modify | `.agents/ssot/type-names.md` |
| Modify | `.agents/ssot/README.md` |
| Create (generated) | `docs/api/std/types/matrix.md` |
| Modify (generated) | `docs/api/README.md`, `docs/api/std/types.md` |

---

## Expected Behaviour

All are checked by `make test`: the std test of step 4, the module's `Example:` block, and the guide's whole-file example.

| Code | Result |
| --- | --- |
| `float<3,4> *p = &(types::Mat3x4f){};` | compiles: `Mat3x4f` is 3 columns of `float<4>` |
| `float<4,3> *p = &(types::Mat3x4f){};` | a C compiler warning, an error under `-Werror`: the shapes differ |
| `sizeof(types::Mat3f)`, `alignof(types::Mat3f)` | 48, 16 |
| `sizeof(types::Mat4x3d)`, `alignof(types::Mat4x3d)` | 128, 32 |
| `sizeof(types::Mat2f)`, `alignof(types::Mat2f)` | 16, 8 |
| `import std::types::matrix { Mat4f };` then `model * (float<4>){ point, 1 }` | a `float<4>` (the module's `Example:`) |
| `import std::types;` then `types::Mat4f m = {};` | compiles: `std::types` passes the module on |
| `types::Mat2x2f` | an error: no such name |

---

## Verification

- `python3 tools/style_check.py lib` prints nothing.
- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::types std::types::matrix` reports no fault.
- `(cd tests/std && ../../build/release/cove test --filter types_test -Werror --cflag -Werror)` passes all four tests.
- `make docs` builds with `--strict`.
- `make test` (through the guard) passes, which runs `tests/project/test_vscode.sh`'s check that every `lib/std` declaration has a doc comment, compiles every `Example:` block and whole-file `cove` block, and checks that `docs/api/` is current.
- Size: `git diff --stat main -- src/` is empty; `grep -cE '^typedef' lib/std/types/matrix.cove` is 18.

---

## Documentation Impact

- Guide: `docs/std/types.md` gets the `## std::types::matrix` section (step 5); no new page, so no `nav` change in `mkdocs.yml`. The std index line changes (step 6).
- API reference: `docs/api/std/types/matrix.md` is generated, never edited by hand; the module doc comment's `See:` link `https://covelang.org/api/std/types/matrix/` points at it.
- Tour, porting guide and the type-names rationale mention the names (steps 7-9). The spec states no std names, so it does not change; nor do `README.md` (its feature list names no std type names), `docs/conventions.md` (no rule changes) or `docs/rationale/matrix-types.md` (the language feature is unchanged).
- `editors/` and `tools/vscode/` name no std vector or matrix typedef and do not change: the debugger shows a matrix as the prelude's struct whatever its typedef.

---

## Potential Challenges

- **The module's `Example:` must compile without warnings.** It was checked with the matrix branch's release `cove` and `-Werror` plus the strict C flags; keep it as written.
- **End-of-line comment alignment.** The two groups align separately, as `vector.cove`'s groups do; `style_check.py` checks the four-space gap.
- **Line numbers in step 5** refer to the file before the step's own edits; edit from the bottom up, or find the lines by their text.

---

## Critical Files

- [lib/std/types/vector.cove](lib/std/types/vector.cove): the precedent for layout, group comments and end-of-line doc comments.
- [lib/std/types.cove](lib/std/types.cove): how `std::types` passes on its submodules.
- [tests/std/source/types_test.cove](tests/std/source/types_test.cove): the vector tests the matrix test follows.
- [docs/spec/7-17-matrix-types.md](docs/spec/7-17-matrix-types.md): the shapes, the layout table and the size rules the names and the test state.
- [docs/conventions.md](docs/conventions.md): Doc comments and Modules, types and traits (module doc comment of at most 60 words, `Example:` of at most 12 lines).
- [.agents/ssot/type-names.md](.agents/ssot/type-names.md) and [.agents/ssot/matrix-types.md](.agents/ssot/matrix-types.md).

---

## Non-Goals

- **Renaming the vector names.** The user kept `Vec4f`, `Vec16u8` and the rest (2026-12-18).
- **Functions on matrices** (identity, transpose, inverse, conversions to and from `float[3][3]`): the planned `std::math`, which imports these names (`.agents/ssot/matrix-types.md`, decisions 5 and 7).
- **Quaternion names:** a `std::math` struct, not a typedef (`.agents/ssot/matrix-types.md`, decision 6).
- **Matrices of other element types:** spec 7.17 allows `float` and `double` only.

---

## Notes

[^budget]: The 20 lines are the 18 `typedef` lines of `matrix.cove` and the two lines `import std::types::matrix;` and `export std::types::matrix;`. The rest of `matrix.cove` is the 3-line license header, the 18-line module doc comment, two group comments of 2 and 1 lines, and blank lines; `types.cove`'s module doc comment may grow by one wrapped line. The names need no compiler change: a typedef of a matrix shape already works in a library module, its doc comment reaches `cove check --index`, and the API reference prints a typedef's source line, as a probe with the matrix branch's `cove` showed.

[^why-types]: The names are types, as the vector names are, so they belong with them in `std::types`, and `import std::types;` keeps bringing every basic type name. `std::math`, planned separately, imports `std::types::matrix` for its functions; holding the names there instead would make a program that only declares matrices import the functions too. The brief offered this placement as a proposal, not a user decision.

[^one-name]: GLSL accepts `mat2x2` as a synonym of `mat2`. A second typedef would be the same type under two names in completion and the API reference, for no gain; `vector.cove` does keep pairs such as `Vec4f` and `Vec4f32`, but those belong to two naming schemes with different readers, geometry and SIMD registers, while `Mat2x2f` would only repeat `Mat2f` in the same scheme.

---

## Implementation Notes

- **The test's expected alignment is the column's (audit round 1).** Step 4 gave each name a literal alignment from spec 7.17's Layout table: 32 for a `double` matrix of 3 or 4 rows. On AArch64 clang aligns a 32-byte vector to 16, so `make test`'s three `std-aarch64-linux-gnu` runs failed with "Mat4d: 128 bytes, aligned to 16" and the like; x86-64 and RISC-V 64 give 32. The table's last column is now `alignof` of the column vector, `alignof(double<4>)` for `Mat4d`, the rule the spec's Layout states ("its columns in order, each a vector"); the sizes stay the spec's numbers, which hold on every target. Invariant: the test checks the layout rule on every target `make test` runs, not one target's numbers; only this test reads the expectations. The Expected Behaviour row "`alignof(types::Mat4x3d)` 32" holds on x86-64 and RISC-V 64 only.
- **Put to the user (answered below): spec 7.17's Layout table gives `double<4,4>` an alignment of 32 without naming the target.** On AArch64 it is 16, as for any 32-byte vector there. Chose to leave the spec unchanged on this branch, because it is the matrix-types area's text, outside this plan's files, and other branches of the run edit the matrix pages. Recommended follow-up: state the alignment as the column vector's, "32; 16 on AArch64" in the table, with the same note in spec 7.11 for 32-byte vectors.
- **Put to the user (answered below): Cove's checker accepts a pointer between two matrix shapes** (found by the audit, base, matrix-types area). `float<3,4> m; float<4,3> *q = &m;` passes `cove check`; only clang rejects it at `cove build`, naming the C structs `cove_float_x4x3__` and `cove_float_x3x4__`, where spec 7.17 says messages write `float<3,4>`. For vectors Cove's own checker rejects it. The editor is therefore silent where it should report, and this branch's test relies on clang for the shape check. Chose to leave it to a matrix-types follow-up, since it is a checker change (`src/`) and this plan's budget is 0 lines there. Recommended: the checker compares matrix shapes in pointer conversions as it compares vector types.
- **User answers, 2026-12-19, to the two questions above.** Spec 7.17's table gives each target's alignment (a matrix is aligned as its column vector), and a pointer between two matrix types, or between a matrix and a non-matrix type other than `void`, becomes a Cove error. Both are done by plan `matrix-pointer-shapes`, later in this chain.
