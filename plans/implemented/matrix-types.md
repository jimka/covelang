# Matrix Types — Implementation Plan

## Overview

Cove gains built-in matrix types beside its vector types (spec 7.11): `float<C,R>` and `double<C,R>`, C columns of R rows, each column the vector `float<R>`. This is GLSL's notation, so GLSL's `mat3x4` is `float<3,4>`. `*` between two matrices, or a matrix and a vector on either side, is the linear-algebra product, `v * m` being GLSL's row-vector product; `m[c]` is column `c` as a vector, which takes swizzles; `m[c][r]` is one element.

```cove
typedef float<4,4> Mat4;

Mat4 model = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };   // columns, in order
model[3].xyz = (float<3>){ 4, 5, 6 };       // the translation column
float<4> p = model * (float<4>){ 1, 1, 1, 1 };   // matrix × vector: (5, 6, 7, 1)
float<4> q = (float<4>){ 0, 0, 0, 1 } * model;   // vector × matrix, lane c the vector dotted with model[c]: (0, 0, 0, 1)
Mat4 both = model * model;                       // matrix × matrix
Mat4 half = model * 0.5f;                        // a scalar scales every element
```

A matrix lowers to a C struct of column vectors, `typedef struct cove_float_x4x4__ { <float<4>> c[4]; } cove_float_x4x4__;`, one per shape and element type, all 18 declared in the prelude every generated file includes. `m[c]` prints as `m.c[c]`, and each operator prints its columns written out as vector arithmetic, `v * m` the matrix's rows gathered from its columns, which clang compiles to SSE, AVX or NEON. The work adds one semantic type kind, `SemKind::Matrix` ([src/sema/types.h:27](../src/sema/types.h#L27)), a second count in the type syntax ([src/parse/parse_decl.cpp:868](../src/parse/parse_decl.cpp#L868)), the operators and subscripts in the checker ([src/sema/check_expr.cpp:1033](../src/sema/check_expr.cpp#L1033), [src/sema/check_expr.cpp:1767](../src/sema/check_expr.cpp#L1767)), brace lists ([src/sema/check_compose.cpp:283](../src/sema/check_compose.cpp#L283)), and the printer ([src/backend/c_printer.cpp:574](../src/backend/c_printer.cpp#L574)). Values the lowering reads more than once go into statement temporaries, as vector operations' do. The documents a feature change updates follow: a new spec section 7.17, a rationale page, the tour, from-c, the README, ROADMAP, ARCHITECTURE and a decisions file.

**Budget (hard): at most 275 added lines of code in `src/` and at most 420 added lines in all**, by the formulas in `## Verification`. The estimate is about 271 code lines and about 402 in all ([Addendum: Size estimate](#addendum-size-estimate)). If the implementation passes either limit, stop and report rather than trimming by special cases.[^budget]

---

## Decisions Made by the User

Made on 2026-12-17, answering [research/vector-types.md](../research/vector-types.md) section 4.2; not open.

1. `*` is the linear-algebra product: matrix × matrix and matrix × vector, as GLSL, Odin and glam have it, and vector × matrix by decision 8. `float<N> * float<N>` stays lane by lane, as today.
2. The notation is GLSL's: `float<C,R>` is C columns by R rows, C column vectors of type `float<R>`; GLSL's `mat3x4` is Cove's `float<3,4>`. Indexing is `m[c][r]`, and `m[c]` is column `c` as a `float<R>` vector, so it takes swizzles (`m[3].xyz = pos`). Reason: storage is column-major in every option, and this notation gives the same names and bytes as GLSL std140 and std430, glm and cglm, which the roadmap's `ext::gl`, `ext::vulkan` and shaders use, so code ports with no conversion and no renaming.[^same-bytes]
3. Storage is column-major, each column a `float<R>` vector, 3 lanes stored as 4 as vectors already are, so a 3-row column takes 16 bytes as in std140 and std430.
4. Sizes are 2 to 4 in each dimension, square and not (2×2 to 4×4, 3×4 and 4×3 included). A product whose dimensions do not match is a type error.
5. Identity and similar constructors are `std::math` functions, not a language rule. The literal form is a brace list of columns, `float<2,2> r = { { c, s }, { -s, c } };`. A scalar operand keeps the vector meaning: `m * 2.0f` scales every element. A scalar initializer has no diagonal meaning.
6. Quaternions are not a built-in type: they are a `std::math` struct over `float<4>` whose `*` comes from `std::ops::Mul`.
7. Padded 3-row columns stay, knowing that glm's and cglm's packed 36-byte `mat3` and std140's 16-byte 2-row columns differ (decision 2's footnote). Packing measured 40–65% slower for a 3×3 product (1.6 against 2.6 ns at `-O2`, 1.35 against 1.9 with `-march=x86-64-v3`) and would only move the copy to GPU uploads. The `std::math` follow-up gets conversions between `float<3,3>` and `float[3][3]`, a 9-float copy paid only at a packed library's boundary, as packed points convert under the vector decision. (User decision, 2026-12-17.)
8. `v * m` is GLSL's row-vector product: a `float<R>` on the left of a `float<C,R>` gives a `float<C>`, lane `c` being `dot(v, m[c])`, the same numbers as `transpose(m) * v`. Reason: GLSL and HLSL allow it, and it is the implicit transpose of mathematics' vᵀM. (User decision, 2026-12-17.)

Everything else in this plan is a plan choice, open to change.

---

## Architecture Decisions

### A matrix is a semantic type kind of its own, built on its column vector

`SemKind::Matrix` joins `SemKind::Vector`. A matrix's `SemType::base` is its column vector, `float<R>`, and `SemType::lanes` is its column count C; its element type is `base->base`. `TypeTable::matrix(column, columns)` interns one as `TypeTable::vector` does ([src/sema/types.cpp:585](../src/sema/types.cpp#L585)). This follows the vector kind of [plans/implemented/vector-types.md](implemented/vector-types.md): a kind of its own keeps every `kind == SemKind::Vector` test from catching matrices, so only the places this plan names learn about them.[^own-kind]

| Written | `kind` | `base` | `lanes` | Described as |
|---|---|---|---|---|
| `float<4,4>` | `Matrix` | `float<4>` | 4 | `float<4,4>` |
| `float<3,4>` (GLSL `mat3x4`) | `Matrix` | `float<4>` | 3 | `float<3,4>` |
| `const double<2,3>` | `Matrix`, `QUAL_CONST` | `double<3>` | 2 | `const double<2,3>` |

### The struct of column vectors, with the operators written out

A matrix prints as a struct whose one member `c` is the array of its columns, declared once per shape in the prelude. An operator prints as vector arithmetic on the columns. This is the lowering `research/vector-types.md` section 2.3 measured, and it beat clang's `matrix_type` extension, newly possible since the backend became clang-only, on fit and on 3-row speed:

| clang 20.1.2, ns per operation | struct of columns | clang `matrix_type` | `float[4][4]` |
|---|---|---|---|
| 4×4 × 4×4, `-O2` | 2.9 | 2.9 | 6.0 |
| 4×4 × 4×4, `-O2 -march=x86-64-v3` | 2.3 | 2.4 | 3.3 |
| 3×3 × 3×3, `-O2` | 1.6 | 2.9 | — |
| 4×4 × vector, `-O2` | 0.72 | 0.70 | — |

`matrix_type` stores a 3×3 packed in 36 bytes aligned to 4, against decision 3's padded columns, and indexes `m[r][c]` with no column subscript, no element address and no matrix × vector operator, all of which decisions 2 and 3 need.[^probe]

### The prelude declares every matrix struct

`C_PRELUDE` becomes `c_prelude()`, which returns the int128 lines followed by one typedef per element type (`float`, `double`) and shape (2 to 4 columns, 2 to 4 rows), 18 in all:

```c
typedef struct cove_float_x3x4__ { typeof(float __attribute__((vector_size(4 * sizeof(float))))) c[3]; } cove_float_x3x4__;
typedef struct cove_double_x3x3__ { typeof(double __attribute__((vector_size(4 * sizeof(double))))) c[3]; } cove_double_x3x3__;
```

The name is `cove_`, the element type, `_x`, the column count, `x`, the row count and `__`, so no Cove name can clash with it, as Cove names have no `__`. Every generated file, `cove check`'s probes and libclang's questions read the prelude already ([src/backend/emit_c.cpp:913](../src/backend/emit_c.cpp#L913), [src/backend/c_probe.cpp:119](../src/backend/c_probe.cpp#L119), [src/sema/c_headers.cpp:3955](../src/sema/c_headers.cpp#L3955)), so a matrix needs no generated typedef and no record of which shapes a program uses.[^prelude]

### The element type is the keyword `float` or `double`

A matrix's element type is written as the keyword: `float<4,4>`, `const double<3,3>`. A typedef name before two counts is a parse error that shows the typedef to write instead (`typedef float<4,4> Mat4;`). The printer spells a written matrix type from the AST, and only the keyword tells it the struct's name.[^keyword-element]

| Written | Result |
|---|---|
| `float<4,4>`, `double<2,3>`, `float const<4,4>` | a matrix |
| `typedef float Real;` then `Real<4,4>` | parse error: a matrix's elements are written `float` or `double` |
| `int<4,4>`, `long double<2,2>`, `_BitInt(8)<2,2>` | checker error: the elements are `float` or `double`, not `int` |
| `float<5,4>`, `float<4,1>` | checker error: 2 to 4 columns and 2 to 4 rows |
| `float<4,4u>`, `float<4, N>` | error: the counts are decimal integer literals |
| `float<4, 4, 4>` | parse error, as today: `expected '>' to close the type argument list, found ','` |

### The second count rides on the base `Type` node

`Type` gets `Ident columns`. For `float<3,4>`, `columns` is `3` and `lanes` is `4`: `lanes` stays the lane count of the vector the type names, here the column vector, and `columns` turns it into a matrix of that many of them. `Checker::lower_vector` ([src/sema/check_type.cpp:42](../src/sema/check_type.cpp#L42)) and `head_type` ([src/sema/lookup.cpp:123](../src/sema/lookup.cpp#L123)) call the new `matrix_type` when `columns` is set and `vector_type` otherwise; `check_base_exprs`'s call of `lower_vector` for `sizeof(float<5,4>)` ([src/sema/check.cpp:376](../src/sema/check.cpp#L376)) needs no change. This follows `vector-type-syntax.md`'s `Type::lanes`.

### The operators

A matrix takes these operators and no others. With `float<C,R> a`, `float<K,C> b`, `float<C> v`, `float<R> w`, a scalar `s` of an arithmetic type other than complex, and `Mat2` for `float<2,2>`:

| Operands | Result | Meaning |
|---|---|---|
| `a * b` | `float<K,R>` | the product; `b`'s rows must equal `a`'s columns |
| `a * v` | `float<R>` | the product; `v`'s lanes must equal `a`'s columns |
| `w * a` | `float<C>` | GLSL's row-vector product, lane `c` being `dot(w, a[c])`, `transpose(a) * w`; `w`'s lanes must equal `a`'s rows |
| `a + a2`, `a - a2`, both `float<C,R>` | `float<C,R>` | element by element |
| `a * s`, `s * a`, `a / s`, `s / a`, `a + s`, `s + a`, `a - s`, `s - a` | `float<C,R>` | each element with `s`, which converts to the element type as by assignment |
| `-a`, `+a` | `float<C,R>` | element by element |
| `&a` | `float<C,R> *` | as for any object |
| `Mat2 * float<3,2>`, `float<3> * float<2,2>`, `a / a`, `a == a`, `a < a`, `a % s`, `a & a`, `a && s`, a `float` and a `double` matrix together | — | an error naming what a matrix takes |
| `!a`, `~a`, `++a`, `--a`, `*a` | — | an error naming the unary operators a matrix takes |
| `a *= b`, `a += b`, any compound assignment with a matrix | — | an error showing `m = m * n` |

The two element types must agree in a product, in `+` and `-`, and between a matrix and a vector. `matrix_operator_type` decides the binary cases in one function, called from `binary_type` before the vector case, so `w * a` reaches it too.[^operators]

### Vector × matrix gathers the matrix's rows

`w * a` prints as `a * w` does, a sum of vectors each times one lane of the other operand, with row `i` of `a`, gathered from lane `i` of each column into a `float<C>`, in place of column `i`: `(V){ a.c[0][i], …, a.c[C-1][i] } * w[i]`, summed over the R rows. It reads only the R real lanes of each column, never a 3-row column's padding. The alternative was each lane as its dot product, `w[0] * a.c[c][0] + … + w[R-1] * a.c[c][R-1]`, which clang compiles to horizontal sums. Measured as the probe of [The struct of column vectors](#the-struct-of-column-vectors-with-the-operators-written-out), with `a * v` for comparison:

| clang 20.1.2, ns per operation | `a * v` | `w * a`, rows gathered | `w * a`, dot products |
|---|---|---|---|
| 4×4, a new matrix each time, `-O2` | 0.75 | 1.5 | 1.7 |
| 3×3, a new matrix each time, `-O2` | 0.57 | 1.2 | 1.5 |
| 4×4, a new matrix each time, `-march=x86-64-v3` | 0.92 | 1.24 | 1.22 |
| 3×3, a new matrix each time, `-march=x86-64-v3` | 0.65 | 0.79 | 1.03 |
| 4×4, one matrix for 1,024 vectors, `-O2` | 0.70 | 0.70 | 0.72 |
| 3×3, one matrix for 1,024 vectors, `-O2` | — | 0.52 | 1.20 |
| 4×4, a new matrix each time, `-O0` | 2.3 | 5.6 | 4.6 |

The gathered rows are as fast or faster at every optimized setting, and simpler: the same loop as `a * v` with a row in place of a column. `w * a` stays the slower direction when the matrix changes with each vector, about twice `a * v`, since the rows cost shuffles that columns do not; when one matrix transforms many vectors, clang gathers its rows once and the two cost the same.[^row-probe]

### Operands read more than once go into statement temporaries

Each matrix and vector operand is read once per column, or per row in `w * a`, so it goes into a temporary unless it names a variable that is not `volatile`; a scalar operand always does, declared with the element type, which also converts it. The left operand, and a unary operator's only one, use level `VALUE_TEMPORARY`, the right `ADDRESS_TEMPORARY`, through the existing `hold_temporary` ([src/sema/check_expr.cpp:1395](../src/sema/check_expr.cpp#L1395)), as Ord's `compare` uses both levels for its two operands. So, as for vectors, an operation that needs a temporary is an error outside a function body, where C would reject the initializer anyway.[^temporaries]

### Columns and elements

`m[c]` has the column vector type and is an lvalue, so `m[c] = v`, `m[3].xyz = pos`, `&m[c]` and a method on a column work. `m[c][r]` is a lane of that vector, with a lane's rules: no address, and a method on it gets a copy. A constant column index at or past the column count is an error, as a constant lane index past the lane count already is; a run-time index is not checked. `index_type` handles both in the vector branch ([src/sema/check_expr.cpp:1780](../src/sema/check_expr.cpp#L1780)). `[]` keeps C's meaning on a pointer, so a method reads a column of its matrix as `(*self)[c]`.

### Brace lists treat a matrix as an array of its columns

`frame_for` gives a matrix the frame of an array of `lanes` elements of type `base` ([src/sema/check_compose.cpp:283](../src/sema/check_compose.cpp#L283)), and `designated_type` walks `[c]` into a matrix as into an array ([src/sema/check_compose.cpp:639](../src/sema/check_compose.cpp#L639)). So the existing rules apply with no new code: each column has its own braces or is a column vector value, `[c] =` designates a column, missing columns are zero, and a scalar item where a column goes is the brace-elision error. `is_aggregate` counts a matrix, so a matrix member of an enclosing list needs its own braces too. The checker marks the list `Initializer::columns`, and the printer adds the one pair of braces the struct's array member needs:

| Cove | C |
|---|---|
| `float<2,2> r = { { 0, 1 }, { -1, 0 } };` | `cove_float_x2x2__ r = {{{0, 1}, {-1, 0}}};` |
| `float<4,4> t = { [3] = { 5, 6, 7, 1 } };` | `cove_float_x4x4__ t = {{[3] = {5, 6, 7, 1}}};` |
| `float<2,2> z = {};` | `cove_float_x2x2__ z = {{}};` |
| `float<2,2> e = { 1, 0, 0, 1 };` | error: `'[0]' needs braces of its own, as Cove rejects C's brace elision (C23 6.7.11): write '{ 1, … }' for it (spec 5.5)` |

### Conversions, casts and conditions

A matrix converts only to and from its own type, qualifiers aside, so `float<4,4> m = 1;` and `float<4,4> m = n3x3;` are errors in Cove's words, checked in `check_conversion` before C23 6.5.17.2's struct rule ([src/sema/check_expr.cpp:338](../src/sema/check_expr.cpp#L338)). A cast to or from a matrix is an error, as for a struct (`check_record_cast`, [src/sema/check_expr.cpp:2331](../src/sema/check_expr.cpp#L2331)), and so is a matrix as a condition (`reject_record_operand`, [src/sema/check_expr.cpp:285](../src/sema/check_expr.cpp#L285)), with "matrix" in place of "structure or union" in that message.

### Impls and type arguments, but no operator traits

A matrix takes impls as a vector does (spec 3.8): `impl float<4,4>`, mangled `float_x4x4`, so `trace` in `impl float<2,2>` in module `main` is `main__float_x2x2__trace`. A matrix is a valid type argument with the same mangled form (`main__Pair__float_x2x2`). It meets no operator trait, so `twice<float<4,4>>` with `T: ops::Add` is the existing bound error.[^no-traits] `impl_type_symbol` ([src/sema/impls.cpp:95](../src/sema/impls.cpp#L95)), `allowed_type` ([src/sema/collect_impls.cpp:142](../src/sema/collect_impls.cpp#L142)), member lookup's built-in branch ([src/sema/check_expr.cpp:1918](../src/sema/check_expr.cpp#L1918)) and the index's `has_impls` ([src/sema/index.cpp:602](../src/sema/index.cpp#L602)) each add `SemKind::Matrix` beside `SemKind::Vector`; `satisfies_intrinsically` needs no change.

### Messages spell a matrix `float<C,R>`

`describe_type` prints the element type, then `<C,R>` with no space: `float<3,4>`, `const double<2,2>`. That is also Cove syntax, so `cove check --extract`'s parameter lines, which use it, stay valid code. Hover and the index show it the same way; neither the VS Code extension nor its debugger scripts need a change.[^editor]

---

## Public API

Internal C++ only; the language's rules are spec 7.17 ([Addendum: Spec 7.17](#addendum-spec-717)).

`src/parse/ast.h`: `LANE_COUNT_RULE` ([src/parse/ast.h:296](../src/parse/ast.h#L296)) becomes

```cpp
/** The rule a vector's or a matrix's counts break: the parser reports it for no number, the checker for another (7.11, 7.17). */
inline constexpr std::string_view LANE_COUNT_RULE =
    "a vector's lane count and a matrix's counts are decimal integer literals, as in 'float<4>' and 'float<3,4>' "
    "(spec 7.11, 7.17)";
```

In `struct Type`, after `Ident lanes;` (whose comment adds "or the row count `4` of `float<3,4>`, the lanes of its columns"):

```cpp
    /** A base kind: the column count `3` of `float<3,4>`, a matrix of 3 columns of `float<4>`; empty for none (7.17). */
    Ident columns;
```

In `struct Initializer`, after `spread_type`:

```cpp
    /** Type checking: a brace list of a matrix, whose columns C holds in its struct's array member `c` (7.17). */
    bool columns = false;
```

`VectorTemporary`'s comments ([src/parse/ast.h:689](../src/parse/ast.h#L689)) add "a matrix operation's left or only operand" to `VALUE_TEMPORARY` and "a matrix operation's right operand" to `ADDRESS_TEMPORARY`.

`src/sema/types.h`:

```cpp
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results, Param, Vector, Matrix };
// the comment above it adds: `Matrix` is `lanes` columns of the vector `base` (spec 7.17).
// SemType::lanes's comment adds: Matrix: the column count, `base` the column vector.

/** The fewest and the most columns, and rows, a matrix has: GLSL's mat2 to mat4 (spec 7.17). */
constexpr long long MIN_MATRIX_COUNT = 2;
constexpr long long MAX_MATRIX_COUNT = 4;

// in class TypeTable, after vector():
    /** A matrix of `columns` columns of the vector `column`, whose lanes are a `float` or `double` (spec 7.17). */
    const SemType *matrix(const SemType *column, uint8_t columns);

/** The C name of the prelude's struct for a matrix: `cove_float_x3x4__` for `float<3,4>` (spec 7.17). */
std::string matrix_spelling(BuiltinKind element, long long columns, long long rows);

/**
 * The matrix of `columns` columns of `rows` lanes of `element`, the counts as written (spec 7.17), qualified as
 * `element` is; null, with `problem` set to the message, when the element type or a count is not allowed.
 */
const SemType *matrix_type(TypeTable &types, const SemType *element, const std::string &columns,
                           const std::string &rows, std::string &problem);

/** Definitions every generated file shares: the 128-bit integer typedefs and each matrix's struct (spec 7.10, 7.17). */
const std::string &c_prelude();    // replaces `extern const std::string_view C_PRELUDE;`
```

`src/sema/check_internal.h`, after `vector_operator_type`:

```cpp
    const SemType *matrix_operator_type(Expr *expr, const SemType *left, const SemType *right);
    void hold_matrix_operand(Expr *expr, const Expr *operand, VectorTemporary level, const SemType *element);
```

---

## Internal Structure

### Parser

`parse_decl_specifiers`'s lane-count block ([src/parse/parse_decl.cpp:868](../src/parse/parse_decl.cpp#L868)) reads a second count after `,`:

```cpp
    // `float<4>`, `unsigned char<16>`, `Real<2>`: a vector of the built-in or named type (spec 7.11); `float<3,4>`: a
    // matrix of 3 columns of `float<4>`, whose element type is a keyword (7.17).
    if (at("<") && (explicit_type->kind == TypeKind::Builtin || explicit_type->kind == TypeKind::Named)) {
        auto count = [this] {
            if (peek().kind != TokenKind::Number) {
                fail_here(std::string(LANE_COUNT_RULE));
            }

            return Ident{std::string(peek().text), advance().loc};
        };

        advance();
        explicit_type->lanes = count();

        if (accept(",")) {
            if (explicit_type->kind != TypeKind::Builtin) {
                fatal(explicit_type->loc, "a matrix's elements are written 'float' or 'double', as in 'float<4,4>'; "
                                          "a typedef names the whole matrix: 'typedef float<4,4> Mat4;' (spec 7.17)");
            }

            explicit_type->columns = explicit_type->lanes;
            explicit_type->lanes = count();
        }

        close_angle();
    }
```

`parse_impl_type`'s `at_lane_count(head)` and `angle_list_end` already take `impl float<4,4>` and `impl Mat4`, and a type argument list closes `Pair<float<2,2>>` with `close_angle`, so neither changes.

### Semantic types (`src/sema/types.cpp`)

- `trait_types_match` ([line 153](../src/sema/types.cpp#L153)): `case SemKind::Matrix:` joins `case SemKind::Vector:`.
- `describe_type` ([line 883](../src/sema/types.cpp#L883)): `case SemKind::Matrix: return qualifiers_text(type->quals) + describe_type(type->base->base) + "<" + std::to_string(type->lanes) + "," + std::to_string(type->base->lanes) + ">";`. Both switches must name the new kind, as `-Werror=switch-enum` requires.
- `compatible_as` ([line 1047](../src/sema/types.cpp#L1047)): `SemKind::Matrix` joins the kinds that compare their `base`, beside `SemKind::Vector`.
- `spelled` ([line 1232](../src/sema/types.cpp#L1232)): a matrix's base text is `matrix_spelling(type->base->base->builtin, type->lanes, type->base->lanes)`.
- `mangled_type` ([line 1279](../src/sema/types.cpp#L1279)): after the vector's line, `if (type->kind == SemKind::Matrix) { form = part_form(type->base->base) + "_x" + std::to_string(type->lanes) + "x" + std::to_string(type->base->lanes); }`, so `float<3,4>` is `float_x3x4`.
- `c_type_spelling` ([line 1325](../src/sema/types.cpp#L1325)): a matrix is `plain`, as a vector is.
- `TypeTable::matrix`: `TypeTable::vector`'s body with `SemKind::Matrix`, `base = column`, `lanes = columns`.
- `matrix_spelling`: `"cove_" + std::string(builtin_spelling(element)) + "_x" + std::to_string(columns) + "x" + std::to_string(rows) + "__"`.

```cpp
const SemType *matrix_type(TypeTable &types, const SemType *element, const std::string &columns,
                           const std::string &rows, std::string &problem) {
    const SemType *plain = types.without_quals(element);
    long long column_count = decimal_count(columns);
    long long row_count = decimal_count(rows);
    bool real = plain->kind == SemKind::Builtin &&
                (plain->builtin == BuiltinKind::Float || plain->builtin == BuiltinKind::Double);
    auto fits = [](long long count) { return count >= MIN_MATRIX_COUNT && count <= MAX_MATRIX_COUNT; };

    if (column_count < 0 || row_count < 0) {
        problem = std::string(LANE_COUNT_RULE);
    } else if (!real) {
        problem = "a matrix's elements are 'float' or 'double', not '" + describe_type(element) + "' (spec 7.17)";
    } else if (!fits(column_count) || !fits(row_count)) {
        problem = "a matrix has 2 to 4 columns and 2 to 4 rows, so '" + describe_type(plain) + "<" + columns + "," +
                  rows + ">' does not fit (spec 7.17)";
    }

    if (!problem.empty()) {
        return nullptr;
    }

    // A qualified element type qualifies the matrix, as for a vector.
    const SemType *column = types.vector(plain, static_cast<uint8_t>(row_count));

    return types.with_quals(types.matrix(column, static_cast<uint8_t>(column_count)), element->quals);
}

const std::string &c_prelude() {
    static const std::string text = [] {
        // `__extension__` keeps -pedantic-errors from rejecting `__int128`, and the guard keeps other programs compiling
        // on a target without one (spec 7.10).
        std::string out = "#ifdef __SIZEOF_INT128__\n__extension__ typedef __int128 int128_t;\n"
                          "__extension__ typedef unsigned __int128 uint128_t;\n#endif\n";

        for (BuiltinKind element : {BuiltinKind::Float, BuiltinKind::Double}) {
            for (long long columns = MIN_MATRIX_COUNT; columns <= MAX_MATRIX_COUNT; columns++) {
                for (long long rows = MIN_MATRIX_COUNT; rows <= MAX_MATRIX_COUNT; rows++) {
                    std::string name = matrix_spelling(element, columns, rows);
                    out += "typedef struct " + name + " { " +
                           vector_spelling(std::string(builtin_spelling(element)), rows) + " c[" +
                           std::to_string(columns) + "]; } " + name + ";\n";
                }
            }
        }

        return out;
    }();

    return text;
}
```

`c_prelude` replaces `C_PRELUDE` ([line 1346](../src/sema/types.cpp#L1346)), keeping its doc comment's int128 text and adding the matrices. Its three readers change `std::string(C_PRELUDE)` to `c_prelude()`: [src/backend/emit_c.cpp:913](../src/backend/emit_c.cpp#L913), [src/backend/c_probe.cpp:119](../src/backend/c_probe.cpp#L119) and [src/sema/c_headers.cpp:3955](../src/sema/c_headers.cpp#L3955). A function-local static, not a global, so nothing depends on the order in which globals are initialized.

### Type lowering

`lower_vector` ([src/sema/check_type.cpp:42](../src/sema/check_type.cpp#L42)) and `head_type`'s count branch ([src/sema/lookup.cpp:143](../src/sema/lookup.cpp#L143)) pick by `columns`, and report a matrix's problem at its first count:

```cpp
    const Ident &count = type->columns.name.empty() ? type->lanes : type->columns;
    const SemType *made = type->columns.name.empty()
                              ? vector_type(_types, lane, type->lanes.name, problem)
                              : matrix_type(_types, lane, type->columns.name, type->lanes.name, problem);
    // error(count.loc, problem) when made is null, as today
```

`lower_vector` keeps its name, and its doc comment adds "or `float<3,4>`, a matrix of such column vectors (7.17)".

### Checker (`src/sema/check_expr.cpp`)

`binary_type`, after its `reject_type_parameter` test and before the vector test:

```cpp
    if (left->kind == SemKind::Matrix || right->kind == SemKind::Matrix) {
        return matrix_operator_type(expr, left, right);
    }
```

```cpp
/**
 * The type of a binary operator with a matrix operand, `left` and `right` without qualifiers (spec 7.17): `*` of a
 * matrix by a matrix or vector is the product, of a vector by a matrix GLSL's row-vector product, `+` and `-` between
 * two matrices of one type and the four arithmetic operators between a matrix and a scalar work element by element.
 * Every operand read more than once is held.
 */
const SemType *Checker::matrix_operator_type(Expr *expr, const SemType *left, const SemType *right) {
    const std::string &op = expr->op;
    const SemType *matrix = left->kind == SemKind::Matrix ? left : right;
    const SemType *other = matrix == left ? right : left;
    const SemType *element = matrix->base->base;
    bool scalar = (is_arithmetic(other) && !is_complex(other)) || is_unknown(other);
    bool arithmetic = op == "+" || op == "-" || op == "*" || op == "/";
    bool by_matrix = matrix == left && right->kind == SemKind::Matrix && right->base->base == element &&
                     right->base->lanes == left->lanes;
    bool by_vector = matrix == left && right->kind == SemKind::Vector && right->base == element &&
                     right->lanes == left->lanes;
    bool by_row = matrix == right && left->kind == SemKind::Vector && left->base == element &&
                  left->lanes == right->base->lanes;
    const SemType *result = op == "*" && by_matrix                 ? _types.matrix(left->base, right->lanes)
                            : op == "*" && by_vector               ? left->base
                            : op == "*" && by_row                  ? _types.vector(element, right->lanes)
                            : (op == "+" || op == "-") && left == right ? left
                            : arithmetic && scalar                 ? matrix
                                                                   : nullptr;

    if (result == nullptr) {
        error(expr->loc, "'" + op + "' does not take '" + describe_type(left) + "' and '" + describe_type(right) +
                             "': a matrix takes '*' by a matrix with as many rows, or a vector with as many lanes, " +
                             "as it has columns, '*' after a vector with as many lanes as it has rows, '+' and '-' " +
                             "with a matrix of its type, and '+', '-', '*' and '/' with a scalar (spec 7.17)");

        return _types.unknown();
    }

    hold_matrix_operand(expr, expr->lhs, VALUE_TEMPORARY, element);
    hold_matrix_operand(expr, expr->rhs, ADDRESS_TEMPORARY, element);

    return result;
}

/**
 * Hold `operand` of the matrix operation `expr` in its temporary at `level` (spec 7.17): a scalar always, as `element`,
 * which converts it; a matrix or vector unless it names a variable that is not volatile, which is read directly.
 */
void Checker::hold_matrix_operand(Expr *expr, const Expr *operand, VectorTemporary level, const SemType *element) {
    const SemType *type = _types.without_quals(operand->sem);
    bool scalar = type->kind != SemKind::Matrix && type->kind != SemKind::Vector;
    bool direct = !scalar && names_variable(operand) && (operand->sem->quals & QUAL_VOLATILE) == 0;

    if (!direct) {
        hold_temporary(expr, level, scalar ? element : type);
    }
}
```

The worked cases of `matrix_operator_type`, with `Mat4` for `float<4,4>`:

| Expression | `by_matrix` / `by_vector` / `by_row` / `scalar` | Result |
|---|---|---|
| `float<3,4> * float<2,3>` | `by_matrix` (3 columns, 3 rows) | `float<2,4>` |
| `float<3,4> * float<3>` | `by_vector` | `float<4>` |
| `float<3,4> * float<4>` | none | error |
| `float<4> * float<3,4>` | `by_row` (4 lanes, 4 rows) | `float<3>` |
| `float<3> * float<3,4>` | none | error |
| `double<4> * Mat4` | none (elements differ) | error |
| `2 * Mat4` | `scalar` | `Mat4` |
| `Mat4 / Mat4` | none (`/` is no `+` or `-`) | error |
| `Mat4 == Mat4` | none | error |
| `Mat4 * double<4,4>` | none (elements differ) | error |

`unary_type` ([src/sema/check_expr.cpp:936](../src/sema/check_expr.cpp#L936)), after `if (op == "&") { return _types.pointer_to(operand); }`:

```cpp
    // A matrix takes `-` and `+`, element by element, and `&` (spec 7.17).
    if (operand->kind == SemKind::Matrix) {
        if (op != "-" && op != "+") {
            error(expr->loc, "'" + op + "' does not take the matrix '" + describe_type(operand) +
                                 "'; a matrix takes the unary operators '-', '+' and '&' (spec 7.17)");

            return _types.unknown();
        }

        hold_matrix_operand(expr, expr->lhs, VALUE_TEMPORARY, nullptr);

        return _types.without_quals(operand);
    }
```

`assign_type` ([src/sema/check_expr.cpp:633](../src/sema/check_expr.cpp#L633)), right after `bool stepped = …`, before the vector compound check that `v *= m` would otherwise reach:

```cpp
    // A compound assignment is no matrix operator; the operator written out is (spec 7.17).
    if (expr->op != "=" && (target->kind == SemKind::Matrix || value->kind == SemKind::Matrix)) {
        error(expr->loc, "'" + expr->op + "' does not take a matrix; write the operator out, as in 'm = m * n' (spec "
                                          "7.17)");

        return _types.unknown();
    }
```

`check_conversion` ([src/sema/check_expr.cpp:338](../src/sema/check_expr.cpp#L338)), after `param` and before `judged`:

```cpp
    // A matrix converts only to and from its own type (spec 7.17).
    bool matrix = (to->kind == SemKind::Matrix || from->kind == SemKind::Matrix) && !param && !is_void(to);

    if (matrix && to != from && !is_unknown(to) && !is_unknown(from)) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) +
                       "': a matrix converts only to and from its own type (spec 7.17)");

        return true;
    }
```

`to` and `from` are unqualified and interned, so `!=` compares the types.

`index_type`'s vector branch ([src/sema/check_expr.cpp:1780](../src/sema/check_expr.cpp#L1780)) takes a matrix too, naming the part it counts; the vector's message stays as it is:

```cpp
    // A vector's lane or a matrix's column; a constant past the last would read a 3-lane vector's hidden fourth lane, or
    // past the matrix (spec 7.11, 7.17).
    if (lhs->kind == SemKind::Vector || lhs->kind == SemKind::Matrix) {
        bool matrix = lhs->kind == SemKind::Matrix;
        std::string part = matrix ? "column" : "lane";
        // …the existing test, its message built as:
        //   part + " " + <index> + " is past the last " + part + " of '" + describe_type(lhs) + "', which has " +
        //   <lanes> + (matrix ? " (spec 7.17)" : " (spec 7.11)")
        return lhs->base;
    }
```

`reject_record_operand` ([line 285](../src/sema/check_expr.cpp#L285)) reports a matrix too: `is_record(type) || type->kind == SemKind::Matrix`, with `"matrix"` in place of `"structure or union"` for one. `check_record_cast` ([line 2331](../src/sema/check_expr.cpp#L2331)) treats a matrix as a struct, which C makes it: two locals `to_struct = is_record(to) || to->kind == SemKind::Matrix` and `from_struct` likewise replace `is_record(to)` and `is_record(from)` in its first test, and `takes` is `Compatibility::No` when `to_struct`. `hold_temporary`'s message ([line 1395](../src/sema/check_expr.cpp#L1395)) becomes "this vector or matrix operation stores a value in a temporary, so it is allowed only in a function body (spec 7.11, 7.17)". The built-in branch of member lookup ([line 1918](../src/sema/check_expr.cpp#L1918)) adds `|| target->kind == SemKind::Matrix`.

### Brace lists (`src/sema/check_compose.cpp`)

- `is_aggregate` ([line 44](../src/sema/check_compose.cpp#L44)) adds `|| type->kind == SemKind::Matrix`.
- `frame_for` ([line 283](../src/sema/check_compose.cpp#L283)), after the array case: `else if (type->kind == SemKind::Matrix) { frame.element = type->base; frame.count = type->lanes; }`, with the comment "a matrix's columns, as an array of them (spec 7.17)".
- `designated_type` ([lines 639 and 643](../src/sema/check_compose.cpp#L639)): both `current->kind == SemKind::Array` tests become `(current->kind == SemKind::Array || current->kind == SemKind::Matrix)`.
- `check_initializer_list` ([line 512](../src/sema/check_compose.cpp#L512)) starts with `list.columns = target != nullptr && target->kind == SemKind::Matrix;`.

`braced_fix`'s `countable` is already true for a matrix, so a fix it writes for an enclosing list counts the columns.

### Enum questions (`src/sema/check_constant.cpp`)

`cove_operator` ([line 1171](../src/sema/check_constant.cpp#L1171)) gives a reason for a binary operator with a matrix operand, `"'" + op + "' on a matrix"`, beside its vector `==` case: a `bool matrix` like its `bool vector`, tested only for `ExprKind::Binary`, since a plain `=` or `?:` of matrices is C's. Its caller's comment ([line 955](../src/sema/check_constant.cpp#L955)) adds "a matrix's operator".

### Printer (`src/backend/c_printer.cpp`)

```cpp
/** True if `expr` has a matrix type (spec 7.17). */
bool is_matrix(const Expr *expr) {
    return expr != nullptr && expr->sem != nullptr && expr->sem->kind == SemKind::Matrix;
}

/**
 * A matrix operation (spec 7.17): the assignments to its operands' temporaries, then its value read from the operands'
 * columns. A product's column `k` sums each column `i` of the left matrix times element `i` of the right operand's
 * column `k`, or of the vector; a vector times a matrix sums each row `i` of the matrix times lane `i` of the vector;
 * any other operation joins the operands' column `k` by the operator, a scalar operand standing for every column. A
 * matrix result is a compound literal of its struct.
 */
std::string matrix_text(const Expr *expr) {
    const std::array<const Expr *, 2> operands{expr->lhs, expr->rhs};
    std::array<std::string, 2> texts;
    std::string prefix;

    for (size_t level = 0; level < operands.size() && operands[level] != nullptr; level++) {
        bool held = level < expr->temporary_types.size() && expr->temporary_types[level] != nullptr;
        texts[level] = held ? temporary_name(expr, static_cast<int>(level)) : expr_text(operands[level]);
        prefix += held ? texts[level] + " = " + expr_text(operands[level]) + ", " : "";
    }

    auto column = [&](size_t operand, size_t k) {
        return is_matrix(operands[operand]) ? texts[operand] + ".c[" + std::to_string(k) + "]" : texts[operand];
    };
    // GLSL's row vector, `v * m`: row `i` of the matrix, lane `i` of each column, in a vector of the result's type.
    auto row = [&](size_t i) {
        std::vector<std::string> lanes;

        for (size_t k = 0; k < expr->rhs->sem->lanes; k++) {
            lanes.push_back(column(1, k) + "[" + std::to_string(i) + "]");
        }

        return "(" + active_instances().spelled_type(expr->sem) + "){ " + comma_list(lanes) + " }";
    };
    bool product = expr->op == "*" && is_matrix(expr->lhs) && expr->rhs != nullptr &&
                   (is_matrix(expr->rhs) || expr->rhs->sem->kind == SemKind::Vector);
    bool by_row = expr->op == "*" && is_matrix(expr->rhs) && expr->lhs->sem->kind == SemKind::Vector;
    size_t count = is_matrix(expr) ? expr->sem->lanes : 1;
    std::vector<std::string> columns;

    for (size_t k = 0; k < count; k++) {
        std::string text;

        for (size_t i = 0; product && i < expr->lhs->sem->lanes; i++) {
            text += (i == 0 ? "" : " + ") + column(0, i) + " * " + column(1, k) + "[" + std::to_string(i) + "]";
        }

        for (size_t i = 0; by_row && i < expr->lhs->sem->lanes; i++) {
            text += (i == 0 ? "" : " + ") + row(i) + " * " + texts[0] + "[" + std::to_string(i) + "]";
        }

        if (!product && !by_row) {
            text = expr->rhs == nullptr ? expr->op + column(0, k) : column(0, k) + " " + expr->op + " " + column(1, k);
        }

        columns.push_back(text);
    }

    std::string value = is_matrix(expr) ? "(" + active_instances().spelled_type(expr->sem) + "){ { " +
                                              comma_list(columns) + " } }"
                                        : columns.front();

    return line_mark(expr->loc) + "(" + prefix + value + ")";
}
```

`binary_text` ([line 574](../src/backend/c_printer.cpp#L574)) starts with `if (is_matrix(expr->lhs) || is_matrix(expr->rhs)) { return matrix_text(expr); }`, before its `vector_equality_text` test, which a matrix operation's temporaries would otherwise reach. `unary_text` ([line 179](../src/backend/c_printer.cpp#L179)) starts with the same for `-` and `+` on a matrix operand. `unconverted_text`'s `Index` case ([line 1021](../src/backend/c_printer.cpp#L1021)) prints `.c` after a matrix: `expr_text(expr->lhs) + (is_matrix(expr->lhs) ? ".c" : "") + mark + "[" + expr_text(expr->rhs) + "]"`. `base_type_text` ([line 804](../src/backend/c_printer.cpp#L804)) returns `quals + matrix_spelling(base->builtin, decimal_count(base->columns.name), decimal_count(base->lanes.name))` when `columns` is set. `initializer_text` ([line 1083](../src/backend/c_printer.cpp#L1083)) opens with `init->columns ? "{{" : "{"` and its first return closes with `init->columns ? "}}" : "}"`; the second return, a spread vector list's, never has `columns`.

The C each form prints, in module `main`, with `float<2,2> r, n`, `float<2> x`, `float<2,2> f()`, `T` for each temporary's declaration, `M` for `cove_float_x2x2__` and `V` for `float<2>`'s `typeof(float __attribute__((vector_size(2 * sizeof(float)))))`:

| Cove | C |
|---|---|
| `float<2> y = r * x;` | `V y = (r.c[0] * x[0] + r.c[1] * x[1]);` |
| `float<2> z = x * r;` | `V z = ((V){ r.c[0][0], r.c[1][0] } * x[0] + (V){ r.c[0][1], r.c[1][1] } * x[1]);` |
| `M p = r * n;` | `M p = ((M){ { r.c[0] * n.c[0][0] + r.c[1] * n.c[0][1], r.c[0] * n.c[1][0] + r.c[1] * n.c[1][1] } });` |
| `M q = f() * n;` | `T t0; M q = (t0 = main__f(), (M){ { t0.c[0] * n.c[0][0] + t0.c[1] * n.c[0][1], … } });` |
| `M s = r * 2;` | `[[maybe_unused]] float t1; M s = (t1 = 2, (M){ { r.c[0] * t1, r.c[1] * t1 } });` |
| `M d = r - n;` | `M d = ((M){ { r.c[0] - n.c[0], r.c[1] - n.c[1] } });` |
| `M g = -r;` | `M g = ((M){ { -r.c[0], -r.c[1] } });` |
| `float e = r[1][0];` | `float e = r.c[1][0];` |
| `r[1].y = 5;` | `r.c[1][1] = 5;` |

---

## Ordered Implementation Steps

1. **Semantic kind and prelude.** In `src/sema/types.h` and `types.cpp`: `SemKind::Matrix` and its comments, `MIN_MATRIX_COUNT` and `MAX_MATRIX_COUNT`, `TypeTable::matrix`, `matrix_spelling`, `matrix_type`, the two switch cases, `compatible_as`, `spelled`, `mangled_type`, `c_type_spelling`, and `c_prelude` in place of `C_PRELUDE`, with its three readers in `emit_c.cpp`, `c_probe.cpp` and `c_headers.cpp`. Check: `grep -rn 'C_PRELUDE' src/` prints nothing, and `make` builds.
2. **AST and parser.** `LANE_COUNT_RULE`'s new text, `Type::columns`, `Initializer::columns` and the `VectorTemporary` comments in `src/parse/ast.h`; the count block in `parse_decl_specifiers`. Check: `make`, then `build/debug_checked/cove emit` of a file declaring `typedef float Real; typedef Real<4,4> M;` fails with the typedef message, and one declaring `typedef float<4, N> M;` with `LANE_COUNT_RULE`.
3. **Type lowering.** `lower_vector` in `check_type.cpp` and `head_type` in `lookup.cpp`. Check: `float<4,4> m;` in a function emits `cove_float_x4x4__ m;`, and `float<5,4> m;` reports the count error at the `5`.
4. **Impls.** `SemKind::Matrix` in `impl_type_symbol` (`impls.cpp`), `allowed_type` (`collect_impls.cpp`), `has_impls` (`index.cpp`) and the built-in branch of member lookup (`check_expr.cpp:1918`).
5. **Checker.** In `check_expr.cpp`: `reject_record_operand`, `check_conversion`, `unary_type`, the routing in `binary_type`, `matrix_operator_type`, `hold_matrix_operand`, `assign_type`, `index_type`, `check_record_cast` and `hold_temporary`'s message; their declarations in `check_internal.h`. In `check_compose.cpp`: `is_aggregate`, `frame_for`, `designated_type` and `check_initializer_list`. In `check_constant.cpp`: `cove_operator` and its caller's comment.
6. **Printer.** In `c_printer.cpp`: `is_matrix`, `matrix_text`, `binary_text`, `unary_text`, the `Index` case, `base_type_text` and `initializer_text`. Check: `make`, then the nine rows of the printer's table above come out as shown from `cove emit`.
7. **Hover text.** In `src/lex/words.h` ([line 129](../src/lex/words.h#L129)), `float`'s entry reads "`float<4>` is a vector of four `float` lanes, `float<4,4>` a matrix of four such columns, and `float _Complex` a complex type."
8. **Size.** Run the formulas of `## Verification`; both must be within the budget before going on.
9. **Existing tests.** `LANE_COUNT_RULE`'s new text replaces the old in `tests/errors/vector_lane_count/expect` (write `counts are decimal integer literals`) and in the lines of `tests/diagnostics/vector_types/expected.txt` and `tests/diagnostics/builtin_impls/expected.txt` that hold it; `hold_temporary`'s new message replaces line 17's in `tests/diagnostics/vector_types/expected.txt`. `tests/errors/vector_lane_list/main.cove` becomes `typedef float<4, 4, 4> Mat4;`, its `expect` unchanged.
10. **New tests.** `tests/run/matrix_types/`, `tests/diagnostics/matrix_types/`, `tests/errors/matrix_element_typedef/`, `tests/errors/matrix_row_count/` and `tests/project/test_matrix_types.sh`, as `## Expected Behaviour` gives them.
11. **Documents.** As `## Documentation Impact` lists. Check: `grep -rn 'matrix-types' mkdocs.yml docs/spec.md docs/rationale.md` finds the two new pages.
12. **Records.** `.agents/ssot/matrix-types.md`, its index line, and the line of `.agents/ssot/vector-types.md` that says matrices are a later plan; `ARCHITECTURE.md`.
13. `make lint`, `make PROFILE=release`, then `make test` through the guard, then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/lex/words.h` |
| Modify | `tests/errors/vector_lane_count/expect` |
| Modify | `tests/errors/vector_lane_list/main.cove` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `tests/diagnostics/builtin_impls/expected.txt` |
| Create | `tests/run/matrix_types/main.cove` |
| Create | `tests/run/matrix_types/expected.txt` |
| Create | `tests/diagnostics/matrix_types/main.cove` |
| Create | `tests/diagnostics/matrix_types/expected.txt` |
| Create | `tests/errors/matrix_element_typedef/main.cove` |
| Create | `tests/errors/matrix_element_typedef/expect` |
| Create | `tests/errors/matrix_row_count/main.cove` |
| Create | `tests/errors/matrix_row_count/expect` |
| Create | `tests/project/test_matrix_types.sh` |
| Create | `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/spec/7-1-supported-c.md` |
| Modify | `docs/spec/7-4-lowering.md` |
| Modify | `docs/spec/7-11-vector-types.md` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/5-composition.md` |
| Modify | `docs/spec/8-generics.md` |
| Create | `docs/rationale/matrix-types.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `ROADMAP.md` |
| Modify | `mkdocs.yml` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/matrix-types.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/vector-types.md` |

---

## Expected Behaviour

All of these are automated by `make test`.

### Run test: `tests/run/matrix_types/`

`main.cove`, which `tests/run.sh` builds with the strict C flags:

```cove
// Matrix types (spec 7.17): products of matrices and vectors, a vector on either side, square and not, the element-wise operators, columns and
// elements, a designated brace list, an impl, a type argument, operands evaluated once, and the layouts.
import std::io;

typedef float<2,2> Mat2;
typedef float<4,4> Mat4;

struct Pair<T> {
    T first;
    T second;
}

impl float<2,2> {
    float trace() const {
        return (*self)[0].x + (*self)[1].y;
    }
}

static int calls = 0;

Mat2 counted(Mat2 m) {
    calls++;

    return m;
}

float<2> counted_vector(float<2> v) {
    calls++;

    return v;
}

int main(void) {
    Mat2 r = { { 0, 1 }, { -1, 0 } };    // a quarter turn
    float<2> x = { 1, 0 };
    float<2> y = r * x;
    Mat2 half = r * r;
    float<2> z = x * r;                  // a row vector turns the other way
    io::printf("%g %g | %g %g %g %g | %g %g\n", y.x, y.y, half[0].x, half[0].y, half[1].x, half[1].y, z.x, z.y);

    float<3,4> a = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 } };
    float<4,3> b = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 1 } };
    float<4> ak = a * (float<3>){ 1, 1, 1 };
    float<4,4> ab = a * b;
    float<3,3> ba = b * a;
    io::printf("%g %g %g %g | %g %g %g %g | %g %g %g\n", ak.x, ak.y, ak.z, ak.w, ab[3].x, ab[3].y, ab[3].z, ab[3].w,
               ba[0].x, ba[0].y, ba[0].z);
    float<3> ka = (float<4>){ 1, 1, 1, 1 } * a;
    float<4> kb = (float<3>){ 1, 2, 3 } * b;
    io::printf("%g %g %g | %g %g %g %g\n", ka.x, ka.y, ka.z, kb.x, kb.y, kb.z, kb.w);

    Mat2 s = r * 2;
    Mat2 t = r + s / 2;
    Mat2 n = -r;
    Mat2 u = 1 - r;
    io::printf("%g %g %g %g\n", s[1].x, t[0].y, n[1].x, u[1].x);

    Mat4 m = { [3] = { 5, 6, 7, 1 } };
    m[0].x = 1;
    m[1][1] = 1;
    m[2].z = 1;
    m[3].xyz = m[3].zyx;
    float<4> moved = m * (float<4>){ 1, 1, 1, 1 };
    io::printf("%g %g %g %g %g\n", m[3][0], moved.x, moved.y, moved.z, moved.w);

    Pair<Mat2> pair = { r, half };
    io::printf("%g %g\n", r.trace(), pair.second.trace());

    Mat2 once = counted(r) * counted(r);
    float<2> v = counted(r) * counted_vector(x);
    Mat2 scaled = counted(r) * 3;
    Mat2 negated = -counted(r);
    float<2> w = counted_vector(x) * counted(r);
    io::printf("%d %g %g %g %g\n", calls, once[0].x, v.y, w.y, scaled[1].x + negated[1].x);

    double<2,2> d = { { 1, 2 }, { 3, 4 } };
    double<2> dv = d * (double<2>){ 1, 1 };
    io::printf("%g %g | %zu %zu %zu %zu %zu %zu\n", dv.x, dv.y, sizeof(float<2,2>), sizeof(float<3,3>),
               alignof(float<3,3>), sizeof(float<4,3>), sizeof(float<4,4>), sizeof(double<4,4>));

    return 0;
}
```

`expected.txt`, worked out from the rules, line by line:

| Line | Printed | Why |
|---|---|---|
| 1 | `0 1 \| -1 0 0 -1 \| 0 -1` | `r * x` is `r`'s column 0; `r * r` turns each column a quarter more; `x * r` is `(dot(x, r[0]), dot(x, r[1]))`, `(0, -1)` |
| 2 | `15 18 21 24 \| 15 18 21 24 \| 5 6 7` | `a`'s columns summed; `ab[3]` is `a * b[3]`, the same; `ba[0]` is `b * (1, 2, 3, 4)`, `(1+4, 2+4, 3+4)` |
| 3 | `10 26 42 \| 1 2 3 6` | each of `a`'s columns summed, `1+2+3+4` and so on; `kb`'s lanes are `(1, 2, 3)` dotted with `b`'s columns |
| 4 | `-2 2 1 2` | `s[1]` is `(-2, 0)`; `t` is `r + r`, `t[0]` is `(0, 2)`; `n[1]` is `(1, 0)`; `u[1]` is `(1+1, 1-0)` |
| 5 | `7 8 7 6 1` | `m[3]` becomes `(7, 6, 5, 1)`; `moved` sums the four columns `(1,0,0,0)`, `(0,1,0,0)`, `(0,0,1,0)` and `(7,6,5,1)` |
| 6 | `0 -2` | the traces of `r` and `half` |
| 7 | `8 -1 1 -1 -2` | each `counted` and `counted_vector` call once, 2 + 2 + 1 + 1 + 2; `once` is `half`; `v` is `y`; `w` is `z`; `-3 + 1` |
| 8 | `4 6 \| 16 48 16 64 64 128` | `(1+3, 2+4)`; 2 columns of 8 bytes, 3 of 16 aligned to 16, 4 of 16, 4 of 16, 4 of 32 |

### Diagnostics test: `tests/diagnostics/matrix_types/`

`main.cove` declares `typedef float<4,4> Mat4;`, `typedef float<2,2> Mat2;` and a file-scope `static Mat4 I` with a brace list of the identity, and in `main` `Mat4 m = I;`, `Mat2 n`, `float<3> p`, `float<4> v` and `double<4,4> d`, each with a brace list, then one line per row; `expected.txt` holds `cove emit`'s lines, each checked against this table before it is committed.

| Line | Message |
|---|---|
| `typedef float<5,4> Five;` | `a matrix has 2 to 4 columns and 2 to 4 rows, so 'float<5,4>' does not fit (spec 7.17)`, at the `5` |
| `typedef float<4,1> Thin;` | the same for `'float<4,1>'` |
| `typedef int<4,4> Ints;` | `a matrix's elements are 'float' or 'double', not 'int' (spec 7.17)` |
| `typedef long double<2,2> Wide;` | the same, `not 'long double'` |
| `typedef float<4,4u> Suffix;` | `LANE_COUNT_RULE` |
| `static Mat4 TWICE = I * 2;` at file scope | `this vector or matrix operation stores a value in a temporary, so it is allowed only in a function body (spec 7.11, 7.17)` |
| `Mat4 a = m * n;` with `Mat2 n` | `'*' does not take 'float<4,4>' and 'float<2,2>': a matrix takes '*' by a matrix …` |
| `float<3> q = m * p;` with `float<3> p` | the same for `'float<4,4>' and 'float<3>'` |
| `float<4> w = p * m;` with `float<3> p` | the same for `'float<3>' and 'float<4,4>'`: a row vector needs as many lanes as the matrix has rows |
| `Mat4 b = m / m;` | the same for `'/'` |
| `bool e = m == m;` | the same for `'=='` |
| `Mat4 c = m * d;` with `double<4,4> d` | the same for `'float<4,4>' and 'double<4,4>'` |
| `Mat4 f = ~m;` | `'~' does not take the matrix 'float<4,4>'; a matrix takes the unary operators '-', '+' and '&' (spec 7.17)` |
| `Mat4 g = 1;` | `cannot convert 'int' to 'float<4,4>': a matrix converts only to and from its own type (spec 7.17)` |
| `Mat2 h = m;` | `cannot convert 'float<4,4>' to 'float<2,2>': a matrix converts only to and from its own type (spec 7.17)` |
| `float<4> k = m[4];` | `column 4 is past the last column of 'float<4,4>', which has 4 (spec 7.17)` |
| `float<3> c3 = { 1, 2, 3 }; float<4,3> t3 = { c3, c3, c3, c3 }; float z3 = t3[0][3];` | `lane 3 is past the last lane of 'float<3>', which has 3 (spec 7.11)` |
| `m *= m;` | `'*=' does not take a matrix; write the operator out, as in 'm = m * n' (spec 7.17)` |
| `if (m) { }` | `a condition cannot have the matrix type 'float<4,4>' (C23 6.8.5, 6.8.6)` |
| `int z = (int)m;` | `cannot cast 'float<4,4>' to 'int': a cast converts a scalar to a scalar type, …` |
| `Mat4 j = { 1, 0, 0, 0 };` | `'[0]' needs braces of its own, as Cove rejects C's brace elision (C23 6.7.11): write '{ 1, … }' for it (spec 5.5)` |

### Error tests

- `tests/errors/matrix_element_typedef/`: `typedef float Real;`, `typedef Real<4,4> Mat4;` and an empty `main`; `expect` holds `a matrix's elements are written 'float' or 'double'`.
- `tests/errors/matrix_row_count/`: `enum { N = 4 };`, `typedef float<4, N> Mat4;` and an empty `main`; `expect` holds `counts are decimal integer literals`.

### Project test: `tests/project/test_matrix_types.sh`

Shaped as `tests/project/test_vector_types.sh`: it copies the run test's `main.cove` into the fixture, checks with `prints` that `cove run --cflag -pedantic-errors --cflag -Werror` prints its `expected.txt`, then checks the C with `grep -qF`, each pattern first checked against the emitted C:

- `build/debug/c/cove_types.h` holds `typedef struct cove_float_x3x4__ { typeof(float __attribute__((vector_size(4 * sizeof(float))))) c[3]; } cove_float_x3x4__;` and `typedef struct cove_double_x2x2__ {`.
- `main.c` holds `(r.c[0] * x[0] + r.c[1] * x[1])`, `){ r.c[0][0], r.c[1][0] } * x[0] + (` (the row of `x * r`), `main__float_x2x2__trace(&r)`, `cove_float_x4x4__ m = {{[3] = {5, 6, 7, 1}}};` and `m.c[1][1] = 1`.
- The generated C names the instance `main__Pair__float_x2x2`.
- `counted(r) * counted(r)` assigns both temporaries before the literal: `grep -qE '\(cove_n[0-9]+_[0-9]+_0__ = main__counted\(r\), cove_n[0-9]+_[0-9]+_1__ = main__counted\(r\), \(cove_float_x2x2__\)\{ \{ '`.

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` finds nothing.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 275 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 420 (all lines).
- The tests of `## Expected Behaviour` pass, and no other test's output changes but the lines step 9 rewrites.
- `make test` through the guard (`guarded-test.sh`), never directly: everything passes, the documents' whole-file `cove` blocks included, `docs/rationale/matrix-types.md`'s among them.
- `make docs` builds with `--strict`, the two new pages in `nav`.
- By hand: `cove emit` of the rationale page's example shows the C its page prints, and `cove check --index` of the run test shows `float<2,2>` as `r`'s type.

---

## Documentation Impact

Spec 7.17 states the rules, the rationale page explains them, and the others link to it.

- **`docs/spec/7-17-matrix-types.md`** (new): the text of [Addendum: Spec 7.17](#addendum-spec-717). `docs/spec.md` lists it after 7.16, and `mkdocs.yml`'s nav adds `spec/7-17-matrix-types.md` after `spec/7-16-named-arguments.md`.
- **Other spec pages**, each one clause:
    - 7.1 ([docs/spec/7-1-supported-c.md](../docs/spec/7-1-supported-c.md)): "matrix types (7.17);" after "vector types (7.11);" in **Types**, and under **Changed meanings** after **Vectors**: "**Matrices.** `*` between two matrices, or a matrix and a vector on either side, is the product (7.17)."
    - 7.4: "Vector operations store values" becomes "Vector and matrix operations store values", citing 7.11 and 7.17.
    - 7.11: one sentence at the end of **Declaring**: "Two counts, `float<3,4>`, make a matrix (7.17)." Its **Lowering** sentence on the temporaries' error follows the new message.
    - 3.4 step 1 ("struct or vector type") and 3.8's **Allowed types** add matrix types (7.17); 3.8's **Symbol names** example gains `main__float_x4x4__…`.
    - 5.5: "struct, union, array or vector" becomes "struct, union, array, vector or matrix".
    - 8.3's accepted row adds "a matrix type such as `float<4,4>` (7.17)"; 8.5's **Names** adds "a matrix its element type's form, `_x`, its column count, `x` and its row count, `float_x3x4` (7.17)" and the table a row `max<Mat4>` → `box__max__float_x4x4`; 8.8's **Built-in types** adds "Matrix types satisfy none of them (7.17)."
- **`docs/rationale/matrix-types.md`** (new): what, Cove beside its generated C, why, cost, not chosen, as `docs/rationale/vector-types.md` is, outlined in [Addendum: Rationale page](#addendum-rationale-page). `docs/rationale.md` lists it after Vector types, and `mkdocs.yml`'s nav adds it after `rationale/vector-types.md`.
- **`docs/tour.md`**: after the vector types bullet's code block ([docs/tour.md:678](../docs/tour.md#L678)), a bullet "**Matrix types:** `float<4,4>` is four columns of `float<4>`, as GLSL's `mat4`; `*` multiplies matrices and a matrix by a vector, `v * m` being GLSL's row-vector product, `m[3]` is a column with its swizzles, and `m[3][0]` an element; the rules are in [spec 7.17](spec/7-17-matrix-types.md)." and a fragment (no path line) of five lines: a `Mat4` typedef, a brace list of columns, `model[3].xyz = …`, `float<4> p = model * v;` and `float<4> q = v * model;    // lane c is dot(v, model[c])`.
- **`docs/from-c.md`**: two rows after the vector rows ([docs/from-c.md:283](../docs/from-c.md#L283)): cglm's `mat4` with `glm_mat4_mul(a, b, dest)` and `glm_mat4_mulv(m, v, dest)` → `float<4,4>` with `a * b` and `m * v`, and `glm_mat4_transp(m, t)` then `glm_mat4_mulv(t, v, dest)` → `v * m`; a `float m[4][4]` multiplied by a triple loop → `float<4,4>` and `a * b`, twice as fast at `-O2`. Both link to [Matrix types](../docs/rationale/matrix-types.md).
- **`README.md`**: after the vector types line ([README.md:88](../README.md#L88)), "- Matrix types: `float<4,4>` is four columns of `float<4>` with GLSL's layout and indexing, `*` the matrix product, a vector on either side, lowered to a struct of column vectors ([why](docs/rationale/matrix-types.md))."
- **`ROADMAP.md`**: line 184's cglm sentence adds "and matrices to a struct of column vectors (spec 7.17)"; step 12 ([ROADMAP.md:264](../ROADMAP.md#L264)) reads "with built-in vector and matrix types (spec 7.11, 7.17), then `std::math` over them".
- **`docs/conventions.md`**: no change; matrices change no convention. **`docs/std/`** and `docs/api/`: no change, as `lib/` does not change.
- **`ARCHITECTURE.md`**: item 2 (the parser): `<c,r>` sets `Type::columns`, a typedef element a parse error. Item 4 (the checker): `SemKind::Matrix`, `TypeTable::matrix`, `matrix_type`, `matrix_operator_type` and `hold_matrix_operand`, the matrix branches of `unary_type`, `assign_type`, `index_type`, `check_conversion`, `check_record_cast` and `reject_record_operand`, `frame_for`'s matrix frame and `Initializer::columns`. Item 5 (the backend): `c_prelude()`'s matrix structs, `matrix_text` with `v * m`'s gathered rows, the `.c` of a matrix subscript and the double braces of a matrix list. Every `C_PRELUDE` there becomes `c_prelude()`.
- **`.agents/ssot/matrix-types.md`** (new), from [Addendum: Decisions file](#addendum-decisions-file), and its index line in `.agents/ssot/README.md` after Vector types: "[Matrix types](matrix-types.md): `float<C,R>`, GLSL's notation and column-major layout, 3 rows stored as 4; `*` the product; `m[c]` a column; a struct of column vectors per shape in the prelude; impls and type arguments, no `std::ops`." In `.agents/ssot/vector-types.md`, "matrices are a later plan" becomes "matrices: [matrix-types.md](matrix-types.md)".

---

## Potential Challenges

- **`-Werror=switch-enum`**: `trait_types_match` and `describe_type` switch over `SemKind`, so the build fails until both name `SemKind::Matrix`; step 1 adds both.
- **`binary_text`'s order**: a matrix operation with temporaries would be printed as a vector `==` if the matrix test came second; it goes first.
- **`v * m`'s row type**: each gathered row is a literal of the result's type, `float<C>`, not of the operand's `float<R>`; the run test's `float<4> * float<3,4>` and `float<3> * float<4,3>` fail to compile if the two are swapped.
- **`assign_type`'s order**: `v *= m` would reach `vector_operator_type`, which compares the vector's lanes with the matrix's columns; the compound assignment error comes first.
- **A scalar operand typed `int`**: clang rejects `float`-vector × non-constant `int`, so the scalar's temporary has the element type, not the scalar's; the run test's `r * 2` and `counted(r) * 3` would fail to compile otherwise.
- **Line marks inside repeated operand texts**: `expr_text` of a variable may carry a line mark, repeated in each column as in a vector's lanes; the project test's greps are checked against the emitted C before they are committed.
- **Generated C read by users**: 18 typedef lines now head `cove_types.h`; `tests/project/test_vector_types.sh`'s `int128_t` grep still matches, as the int128 lines keep their text.

---

## Critical Files

- [plans/implemented/vector-types.md](implemented/vector-types.md) and [plans/implemented/vector-type-syntax.md](implemented/vector-type-syntax.md): the precedent for the kind, the temporaries, the type syntax and the tests.
- [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md): the vector rules matrices build on, and the shape of spec 7.17.
- [src/sema/check_expr.cpp:1088](../src/sema/check_expr.cpp#L1088) (`vector_operator_type`) and [src/sema/check_expr.cpp:1395](../src/sema/check_expr.cpp#L1395) (`hold_temporary`).
- [src/backend/c_printer.cpp:557](../src/backend/c_printer.cpp#L557) (`vector_equality_text`) and [src/backend/c_printer.cpp:197](../src/backend/c_printer.cpp#L197) (`temporary_name`).
- [src/sema/check_compose.cpp:283](../src/sema/check_compose.cpp#L283) (`frame_for`) and [src/sema/check_compose.cpp:512](../src/sema/check_compose.cpp#L512) (`check_initializer_list`).
- [src/sema/types.cpp:1140](../src/sema/types.cpp#L1140) (`vector_type`), the model for `matrix_type`.
- [tests/project/test_vector_types.sh](../tests/project/test_vector_types.sh) and [tests/diagnostics/vector_types/](../tests/diagnostics/vector_types/): the models for the new tests.
- [.agents/ssot/vector-types.md](../.agents/ssot/vector-types.md): the vector decisions and gaps, many of which matrices share.

---

## Non-Goals

- **`std::math`**: identity, transpose, inverse, `look_at`, `perspective`, `project` and `unproject`, the quaternion struct over `float<4>` with `ops::Mul`, conversions between `float<3,3>` and packed `float[3][3]` (decision 7), and names such as `Mat4f` in `std::types`, are a follow-up plan. It needs nothing more of the language: brace lists build every constant matrix, `(*self)[c]` and swizzles reach every element, and `impl float<4,4>` takes its methods.
- **`==` and `!=` on matrices**: compare the columns, `a[0] == b[0] && …`; a one-`bool` comparison would need a reduction per column.
- **Compound assignment**: an error that shows `m = m * n`; `m *= n` would need the target's address held while the product reads it.
- **Operator traits** for matrices, so generic arithmetic over `T` does not take a matrix.[^no-traits]
- **Integer, `long double`, `_Float16` and complex elements**, and **typedef names as element types**.
- **std140's 16-byte columns for 2 rows**: `float<C,2>` has 8-byte columns, std430's and glm's layout; a std140 block declares such a matrix with 4 rows.
- **Packed storage** of 3-row matrices (glm's and cglm's 36-byte `mat3`): decision 7; until the `std::math` follow-up adds its conversions, build the matrix from a `float[3][3]` with a brace list, as for packed points.
- **clang's `matrix_type` extension**.[^probe]
- **A debugger view of columns**: gdb and LLDB show the struct's `c` array of vectors, which reads as the columns already.

---

## Addendum: Spec 7.17

The page `docs/spec/7-17-matrix-types.md`, in the voice of 7.11:

> # 7.17 Matrix types
>
> A matrix type holds 2 to 4 columns, each a vector (7.11) of 2 to 4 `float` or `double` lanes, in GLSL's notation and layout; `*` is the linear-algebra product.
>
> (a `cove` fragment: `typedef float<4,4> Mat4;`, `typedef float<3,4> Mat3x4;    // 3 columns of float<4>, GLSL's mat3x4`, and `rotation` returning `(float<2,2>){ { c, s }, { -s, c } }`)
>
> - **Declaring.** `float<C,R>` is a matrix of C columns of `float<R>`. The element type is the keyword `float` or `double`, qualifiers and other specifiers in any order before `<` (`const double<3,3>`); a typedef name before two counts is an error, and a typedef of the matrix names it instead. Each count is a decimal integer literal from 2 to 4. It works wherever a vector type does (7.11). The table of [The element type is the keyword](#the-element-type-is-the-keyword-float-or-double), with the messages' wording.
> - **Layout.** Column-major: the columns in order, each a vector, so a 3-row column takes 16 bytes and is aligned to 16 (7.11). A table: `float<2,2>` 16 bytes aligned to 8, `float<3,3>` 48 and 16, `float<4,4>` 64 and 16, `float<4,3>` 64 and 16, `double<4,4>` 128 and 32. This is GLSL's std430 layout for every shape, and std140's for 3 and 4 rows, where std140 gives a 2-row column 16 bytes; glm's and cglm's `mat2` and `mat4` have it, while their `mat3` packs 36 bytes.
> - **Types.** Two matrix types are the same when their element types and both counts agree; typedefs are transparent. Messages write `float<3,4>`.
> - **Columns and elements.** The rules of [Columns and elements](#columns-and-elements), with `m[3].xyz = pos` as the example, and `(*self)[c]` in a method.
> - **Operators.** The table of [The operators](#the-operators), stated with `float<C,R> a`, `float<K,C> b` and `float<C> v`: `a * b` is `float<K,R>`, whose column `k` is `a * b[k]`; `a * v` is the sum of `a[i] * v[i]`; with `float<R> w`, `w * a` is GLSL's row-vector product, a `float<C>` whose lane `c` is `dot(w, a[c])`, the same numbers as `transpose(a) * w`. A scalar converts to the element type as by assignment. Any other operator with a matrix operand is an error, compound assignment included; conditions too.
> - **Conversions.** A matrix converts only to and from its own type: `float<4,4> m = 1;` is an error, since a scalar has no diagonal meaning. A cast to or from a matrix is an error (7.1, C23 6.5.5).
> - **Brace lists.** The columns in order, each a brace list (a vector's, so it spreads, 7.11) or a column vector; `[c] =` designates a column; missing columns are zero; a matrix member or element of an enclosing list has its own braces (5.5). The table of [Brace lists](#brace-lists-treat-a-matrix-as-an-array-of-its-columns), Cove side only.
> - **Impls, generics, bounds.** Impls as on a vector (3.8), the mangled form `float_x4x4` (8.5), any type argument (8.3), no operator trait (8.8).
> - **Lowering.** The prelude's 18 structs, `cove_<element>_x<C>x<R>__` with the member `c`, and the printer's table of [Printer](#printer-srcbackendc_printercpp); `w * a` sums, over the rows `i`, a vector literal of lane `i` of each column times `w[i]`, reading no column's padding lane. Each operand read more than once is held in a temporary declared before the statement, as in 7.11, level 0 for the left or only operand and 1 for the right, a scalar always, with the element type; a variable that is not `volatile` is read directly. Why each form is C23-equivalent to its Cove meaning: the assignments run before the reads, sequenced by the comma operator; each temporary has its operand's type, or the element type to which the scalar converts as by assignment; a compound literal of the struct holds the result's columns in order. An operation that needs a temporary is allowed only in a function body.

---

## Addendum: Rationale page

`docs/rationale/matrix-types.md`, in the shape of `docs/rationale/vector-types.md`:

- **Opening line**: `float<4,4>` is four columns of `float<4>`, with `*` the product; rules: spec 7.17.
- **Example**: a whole file `// matrices.cove` (it must compile without warnings: `make test` builds it) with `typedef float<4,4> Mat4;`, a `translation(float<3> by)` returning a brace list with `[3] = { by, 1 }`, `Mat4 combine(Mat4 a, Mat4 b) { return a * b; }`, `float<4> apply(Mat4 m, float<4> p) { return m * p; }` and `float<4> apply_row(float<4> p, Mat4 m) { return p * m; }`; then the generated C, abridged, copied from `cove emit` of it.
- **Why.** GLSL's notation and layout, so shader-facing code ports with no conversion; the struct of column vectors, the measured lowering (the table of [The struct of column vectors](#the-struct-of-column-vectors-with-the-operators-written-out)); `*` as the product because that is what game math means by it; `v * m` because GLSL and HLSL take it, the implicit transpose of vᵀM (decision 8); a scalar keeps the vector meaning.
- **Cost.** A 4×4 product is 16 vector multiply-adds, about 3 ns at `-O2`, 2.3 ns with AVX2 and FMA; matrix × vector 4, about 0.7 ns; vector × matrix is the slower direction, about 1.5 ns, twice matrix × vector, when the matrix changes with each vector, as its rows are gathered from the columns by shuffles, and the same 0.7 ns when one matrix transforms many vectors, whose rows clang gathers once (the table of [Vector × matrix](#vector--matrix-gathers-the-matrixs-rows)); a value read more than once costs a local, which clang keeps in registers; the prelude's 18 typedefs in every file.
- **Not chosen.** clang's `matrix_type` (packed 3-row matrices, row-first indexing, no column, no matrix × vector); `float[4][4]` (half the speed at `-O2`); a scalar's diagonal meaning (decision 5); row-major `m[r][c]` (decision 2); a built-in quaternion (decision 6); a helper function per product (slower at `-O0`, 11 ns against 8, and no simpler); `v * m` as a dot product per lane, horizontal sums (slower at `-O2`: 1.7 ns against 1.5 for 4×4, 1.5 against 1.2 for 3×3).

---

## Addendum: Decisions file

`.agents/ssot/matrix-types.md`:

- **Title and summary line**: `float<C,R>`, GLSL's notation; column-major, 3 rows as 4; `*` the product; a struct of column vectors per shape in the prelude.
- **Decisions**: the eight user decisions of 2026-12-17, each with its reason, as listed under `## Decisions Made by the User`.
- **Plan choices** (not the user's, open to change): the struct of column vectors over clang's `matrix_type`, with the measurements; the 18 structs in the prelude, named `cove_<element>_x<C>x<R>__`, member `c`; `v * m` lowered by gathering the matrix's rows, with its measurements; `float` and `double` only, written as keywords; `+`, `-`, unary `-` and `+`, and scalars on either side of `+`, `-`, `*` and `/`; no `==`, no compound assignment; a scalar converted to the element type as by assignment; operands held as vectors' are, a scalar always; brace lists as an array of columns; impls and type arguments, no operator traits; conversions only to and from the same type; casts and conditions errors.
- **Known gaps**: postfix `m++` and `m--` (Cove errors since 2026-12-18, see Implementation Notes), and `0[m]`, are left to the C compiler, which names the struct `cove_float_x4x4__`; a run-time column index is not checked, and `m[c][3]` of a 3-row matrix reads a hidden lane, as for vectors; an operation that needs a temporary is an error outside a function body, and inside `sizeof` or `typeof` assigns in an operand that is not evaluated, as for vectors; a write through a `const` matrix's column or element is reported by the C compiler, as for vectors; an enum value that writes `-m`, `+m` or `m[c]` inside `sizeof`, `typeof` or `alignof` is asked of libclang with C's operator, which a struct does not take.

---

## Addendum: Size estimate

Code lines added, by the code formula of `## Verification`, counting a changed line as added:

| File | Code | All | Content |
|---|---|---|---|
| `src/parse/ast.h` | 4 | 10 | rule text, `Type::columns`, `Initializer::columns`, temporaries' comments |
| `src/parse/parse_decl.cpp` | 16 | 20 | `count`, the matrix branch |
| `src/sema/types.h` | 7 | 24 | kind, constants, three declarations, `c_prelude` |
| `src/sema/types.cpp` | 64 | 90 | `TypeTable::matrix`, `matrix_spelling`, `matrix_type`, `c_prelude`, switches, spelling, mangling |
| `src/sema/check_internal.h` | 2 | 2 | two declarations |
| `src/sema/check_type.cpp`, `lookup.cpp` | 10 | 12 | the matrix branch of each |
| `src/sema/check_expr.cpp` | 85 | 127 | `matrix_operator_type` with `by_row`, `hold_matrix_operand`, unary, compound, conversion, index, record operand and cast, routing, member lookup |
| `src/sema/check_compose.cpp` | 8 | 10 | aggregate, frame, designators, list flag |
| `src/sema/check_constant.cpp` | 5 | 6 | `cove_operator` |
| `src/sema/impls.cpp`, `collect_impls.cpp`, `index.cpp` | 3 | 3 | `SemKind::Matrix` beside `SemKind::Vector` |
| `src/backend/c_printer.cpp` | 62 | 93 | `is_matrix`, `matrix_text` with `row` and its loop, routing, index, type text, braces |
| `src/backend/emit_c.cpp`, `c_probe.cpp`, `src/sema/c_headers.cpp`, `src/lex/words.h` | 5 | 5 | `c_prelude()`, hover text |
| **Total** | **~271** | **~402** | |

The hard limits, 275 and 420, leave little room on purpose (decision 8's vector × matrix added about 17 code lines and 28 in all, changed lines counted, `by_row` in the checker and `row` in the printer, raising them from 260 and 400): the vector plan's estimate of 300 came out at about 450, but over swizzles, spreads and header vector types, which this plan does not have, and this estimate is per function from the snippets above.[^budget]

---

## Notes

[^budget]: The vector plan ([plans/implemented/vector-types.md](implemented/vector-types.md), Implementation Notes) estimated about 300 code lines and measured about 450, 732 insertions in all, the overrun spread over its own functions and messages rather than added features; the user raised its budget to the measured size. The type-syntax plan's prototype measured +35 code lines against its estimate. This plan's snippets are written out function by function, so the estimate counts the lines the implementer will type; the limits are set just above it, as the user's standing rule asks for a hard budget at the simplest design.

[^own-kind]: Reusing `SemKind::Vector` with a vector `base` (a vector of vectors) would make every vector rule apply to matrices unless excluded: swizzles, spreads, the lane mask of `<`, `==`'s reduction, the vector conversion rule, `[[gnu::vector_size]]`. Each would need a test to keep matrices out, which is more code than the places a new kind must be added to, and a missed one would be silent.

[^probe]: Measured 2026-12-17 with the repo's clang 20.1.2 (`llvm-config-20 --bindir`) on an AMD Ryzen 9 7900 under WSL2, with the benchmark of `research/vector-types.md` section 2.3: 1,024 independent products 20,000 times, three runs agreeing within 10%. The struct form was measured both as a `static inline` function taking the structs by value and as the expression this plan prints, with the same speed at `-O2` (2.9 ns) and the expression faster at `-O0` (8.0 against 11.2 ns). `matrix_type` was faster at `-O0` (3.7 ns), where clang lowers it as one operation, but debug builds do not decide the design. Its fit, checked with `-fenable-matrix`: `sizeof` a 3×3 is 36 and its alignment 4 (the struct's is 48 and 16); `&m[0][0]` is "address of matrix element requested"; `m[0]` is "single subscript expressions are not allowed for matrix values"; a matrix times a 4-lane vector is "cannot convert between vector and non-scalar values"; `==` is "invalid operands"; and every build would need `-fenable-matrix`. Making it fit would mean converting at every column access and every matrix × vector product, and a 4-row type for every 3-row matrix, against decisions 2 and 3.

[^prelude]: The alternatives were a typedef printed per shape a program uses, which needs a record of the shapes, filled while printing, as `Instances::printed_assert` is, and makes `cove_types.h` change, and every file rebuild, when a program first uses a shape; or a tagged struct written where each type is spelled, which C23's tag compatibility (N3037) would allow only within one scope. 18 one-line typedefs cost nothing measurable to parse, and a fixed prelude keeps incremental builds and libclang's cached questions as they are.

[^keyword-element]: The printer writes a declared type from its AST, where a typedef element is only a name (`main__Real`), while the struct's name needs the element's built-in type. Resolving typedefs in the printer, or storing the lowered type on the `Type` node for it, would add a path the printer does not have for any other type; a typedef element is also no common need, since `typedef float<4,4> Mat4;` names the matrix and switching precision means changing one typedef either way.

[^operators]: The column-wise rule (`a op b` per column, a scalar standing for every column) is one formula that covers `+`, `-`, `*` and `/` with a scalar, `+` and `-` between matrices, and unary `-` and `+`, so they cost the allowed-operator test only. `/` between two matrices would be element by element in GLSL, but beside `*` as the product it would mislead, so it is an error. `w * a` (GLSL's row vector, decision 8) is its own case, as its result has the matrix's column count in lanes, and its own printer loop, a row gathered in place of a column.

[^row-probe]: Measured 2026-12-17 with the repo's clang 20.1.2 on the same machine, three runs agreeing within 10%: 1,024 vector and matrix pairs 20,000 times, and one matrix times 1,024 vectors; at `-O0` and `-march=x86-64-v3` too. Both forms printed the same numbers for a 4×4 and a padded 3×3, and the form this plan prints, with `typeof` vector literals, temporaries and a non-square `float<3,4>`, compiled with no diagnostic under `-std=c23 -pedantic-errors -Werror -Wall -Wextra -Wstrict-prototypes` and printed `10 26 42` for `(1, 1, 1, 1) * a` and `2 -1` for `(1, 2) * r`. At `-O0` the dot products were faster for a new matrix each time (4.6 against 5.6 ns) and the gathered rows for a fixed 4×4 (3.7 against 4.3), but debug builds do not decide the design.

[^temporaries]: The precedent is `vector_operator_type`'s `==` and `swizzle_write`, which hold values in `Expr::temporary_types` by `VectorTemporary` level and print `(t = value, …)` (spec 7.11's lowering). A `static inline` function per product would evaluate each operand once without temporaries, but needs a definition per pair of shapes (54 products, 18 matrix × vector and 18 vector × matrix per element type) in the prelude or printed on demand, and measured slower in debug builds. The scalar's temporary has the element type because clang rejects a `float` vector times an `int` variable ("implicit conversion would cause truncation"), which a literal held in an `int` temporary would be.

[^no-traits]: A bound's operator in a copy prints C's operator for a built-in or vector argument (`binary_text`'s `bound_callee` path), while a matrix's operator is a lowering with temporaries the checker records only where it sees the matrix type, not in a generic body checked once for every `T`. Letting matrices meet `Add`, `Sub` and `Mul` would need the copy's printer to hold operands without the checker; until a generic over matrices is asked for, the existing bound error says plainly that they do not meet the trait.

[^same-bytes]: True of every shape for GLSL std430, and of 3 and 4 rows for std140, which gives a 2-row column 16 bytes where Cove's `float<2>` has 8. glm's and cglm's `mat2` and `mat4` match too, but their `mat3` is packed, 36 bytes (glm's `vec3` and cglm's `float[3]` columns), where decision 3 gives `float<3,3>` 48. Spec 7.17's **Layout** says so, and the user's report lists it.

[^editor]: `describe_type` feeds the editor index's types, hover and `cove check --extract`'s parameter lines; the debugger scripts (`editors/vscode/debugger/`) format only std's `Str`, `String`, `List`, `SmallList` and `Error`, by their C names.

---

## Implementation Notes

- **`-0` in the run test's first line.** `## Expected Behaviour` gives `half[1].x` as `0`; the product prints `-0`, since column 1 of `r * r` is `(0, 1) * -1 + (-1, 0) * 0`, whose first lane is `-0 + -0`, which IEEE 754 makes `-0`, and `%g` prints the sign. The lowering computes the plan's formula exactly, so `expected.txt` holds `-0`; the table's `0` was the mathematical value.
- **The project test's brace-list grep.** The plan greps `cove_float_x4x4__ m = {{[3] = {5, 6, 7, 1}}};`, but the run test declares `Mat4 m`, whose C type is the typedef `main__Mat4`, so the grep is `main__Mat4 m = {{[3] = {5, 6, 7, 1}}};`, checked against the emitted C as the plan asks. The struct's own name appears in the other greps.
- **Designators into a nested matrix.** The plan has brace lists need no new code beyond `Initializer::columns`, but a designator that indexes a matrix inside an enclosing list, `{ .m[1] = … }` or `Mat2 a[2] = { [1][0] = … }`, must print `.m.c[1]` and `[1].c[0]`, since C sees the struct's array member; clang rejected `.m[1]`. `designated_type` knows the type each index steps into, so it sets `Designator::composed_path` to `c` there, the field the printer already prints a designator's composed path from, and `designator_text` prints it before `[`. The run test covers both forms. To stay in the budget, `matrix_operator_type` compares interned types (`right == across`, `left == right->base`) in place of comparing element types and counts field by field, which is the same test in fewer lines.
- **Review round 1.** `index_type` returned a matrix's column unqualified, so a `const` matrix's column took a method that is not `const` and a write through `&m[c]` with only a clang warning; the plan's known gap ("reported by the C compiler, as for vectors") held for a lane, which has no address, but not for a column. The column of a qualified matrix value now has the matrix's qualifiers, C's type for it (round 2 below covers a matrix a `const` struct holds), and the diagnostics test calls a method that is not `const` on one. The operator error now names the element type in each rule, so a `float` and a `double` operand are told why they do not combine, and spec 7.17 no longer lists casts among the places a matrix type works. `lower_vector` and `head_type` read the reported count's place inline in place of a local, which keeps the code budget.
- **Review round 2.** A matrix a `const` struct holds, `held->m[1].clear()`, still took a method that is not `const`, since Cove gives a member no qualifiers of its struct and finds a receiver's by walking the expression (`object_quals`). `object_quals` now walks a matrix's column as it walks an array's element, the precedent for this question, and the diagnostics test calls such a method through a `const struct Holder *`. `index_type`'s qualified column stays, as it gives a qualified matrix value's column C's type. To keep the budget, `hold_matrix_operand` tests in one condition and `check_record_cast` reads `from`'s kinds inline.
- **After the implementation (user, 2026-12-18).** Tests were added for unary `+`, a scalar on the left of `/`, `v *= m` and a cast to a matrix. Postfix `m++` and `m--` became Cove errors through `reject_matrix_unary`, which `unary_type` and `operand_type` share, and `_Atomic` written on a matrix became one in `lower_type`, reported where `_Atomic` is written; `_Atomic T` in a generic with a matrix argument stays with the C compiler (`.agents/ssot/matrix-types.md`). The user accepted the code past the 275-line limit for these.
