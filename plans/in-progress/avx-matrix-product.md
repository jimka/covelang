---
depends-on: [matrix-types]
---

# The Fastest Form of Each Matrix Product per Target — Implementation Plan

## Overview

A product with a matrix on the left, `a * b` or `m * v`, prints more than one form into the generated C, and the C preprocessor keeps the one measured fastest for the target. There are three forms:

- **The paired form.** One vector twice a column's width holds two columns: two result columns of `a * b`, or two of `m`'s columns for `m * v`. An optimized x86-64 build takes it for 16-byte pairs (2-row `float` matrices). With AVX it also takes it for 32-byte pairs (3- and 4-row `float`, 2-row `double`).
- **The halved form.** Where a sum over four columns is not paired on an optimized x86-64 build, it adds as two halves, `(t0 + t2) + (t1 + t3)`.
- **Today's columns form.** Every other case keeps it: `-O0`, AArch64 and RISC-V 64.

The summation order may therefore differ between targets, and between a constant and a run-time product, in the last bit, as the user decided on 2026-12-18. Measured on a Ryzen 9 7900 with clang 20, the `float<4,4>` product takes 1.28 ns with `-march=x86-64-v3`, against 2.09 today and 1.54 for cglm's AVX kernel. `float<2,2>` takes 0.50 ns at `-O2`, against 0.75. A chain of `double<4,4>` products, each waiting for the last, takes 3.16 ns per product with `-march=x86-64-v3`, against 4.48 ([Addendum: Measurements](#addendum-measurements)).

The work has four parts:

- **The paired form** is written by one rule in the printer, `paired_text`, called from `matrix_text` ([src/backend/c_printer.cpp:273](../src/backend/c_printer.cpp#L273)).
- **The halved form** is written by the same `matrix_text`, in its column loop.
- **The prelude** gains two macros, `cove_x86__` and `cove_avx__`, which choose a form by target ([src/sema/types.cpp:1401](../src/sema/types.cpp#L1401)).
- **The checker** marks the products that C computes at run time, `Expr::pairable` ([src/sema/check_expr.cpp:1154](../src/sema/check_expr.cpp#L1154), [src/parse/ast.h:894](../src/parse/ast.h#L894)).

The documents change with them: spec 7.17's Lowering, the matrix rationale page, `docs/build/compiling.md`, `ARCHITECTURE.md`, and the ssot matrix file with its index line. So do the run test and the project test of matrix types.

**Budget (hard): at most 86 added lines of code in `src/` and at most 145 added lines in all**, by the formulas in `## Verification`. The snippets below count 83 code lines and 138 in all:

| Part | Code lines |
| --- | --- |
| `paired_text` | 57 |
| the prelude text | 12 |
| the halved form in `matrix_text` | 6 |
| the checker | 4 |
| the call of `paired_text` | 3 |
| the flag | 1 |

If the implementation passes either limit, stop and report rather than trimming.

---

## Architecture Decisions

### The user's decisions of 2026-12-18

1. The matrix product belongs to the language, and the compiler closes the gap to cglm's AVX kernel for `float<4,4>`.
2. Every shape whose paired form measures faster is paired too, with no change on Arm, on RISC-V or at `-O0` where that is not faster.
3. "Pick the fastest option": speed decides each product's form and summation order per target, `m * v` and `a * b` alike. Results need not agree in the last bit between builds, between targets, or between a constant initializer and run time. The rule replaces the earlier guarantee that `a * b` keeps today's bits.

### Fastest means throughput first, then latency

A form is faster on a target when it computes more independent products per nanosecond: 1,024 operand pairs, each product written to its own slot. That is the measure of every earlier figure and of the cglm comparison. Where two forms tie on throughput, within 3%, the form with the shorter chain wins. The chain is measured as products that each take the last one's result. Where they tie on both, today's text stays, because it is the simplest.[^metric]

| Target | 4-column sums, unpaired | 2-, 3- and 4-column sums, paired | The rest |
| --- | --- | --- | --- |
| optimized x86-64 | halved: same throughput, chain 7–29% shorter | paired: 15–48% more throughput | today's columns |
| optimized x86-64 with AVX | as above | 32-byte pairs too | today's columns |
| `-O0` | today's: halved ties (7.59 against 7.71 ns, chain 13.5 against 13.3) | today's: paired 3 times slower | today's columns |
| AArch64, RISC-V 64 | today's: halved loses throughput on Cortex-A76 and SiFive X280 | today's: paired takes more instructions | today's columns |

The AArch64 and RISC-V row comes from `llvm-mca`'s model of the compiled code, since this machine cannot time those targets ([Addendum: Measurements](#addendum-measurements)). A 3-column sum has no shorter order, because `(t0 + t1) + t2` is today's order already.

### Two prelude macros choose the form

The printer writes both candidate forms into one of two prelude macros, and the C compiler's own macros decide:

```c
#if defined(__OPTIMIZE__) && defined(__SSE2__)
#define cove_x86__(fast, other) fast
#else
#define cove_x86__(fast, other) other
#endif
#if defined(__OPTIMIZE__) && defined(__AVX__)
#define cove_avx__(fast, other) fast
#else
#define cove_avx__(fast, other) other
#endif
```

std's target files already choose code by the C compiler's macros, for example `#if defined(__AVX2__)` in [lib/std/string/search.x86_64.cove:45](../lib/std/string/search.x86_64.cove#L45). The prelude already holds a conditional of its own, `#ifdef __SIZEOF_INT128__` ([src/sema/types.cpp:1403](../src/sema/types.cpp#L1403)). Every x86-64 processor has SSE2, so `cove_x86__` means "an optimized x86-64 build".[^general-rule]

The forms nest. With `float<4,4> m` and `float<4> v`, and `P`, `T` and `S` for the paired, halved and today's texts, `m * v` prints `cove_avx__((P), (cove_x86__((T), (S))))`. That is P with AVX, T on other optimized x86-64 builds, and S elsewhere.

### The paired form, by the bytes of a column pair

| Left matrix's column | Pair | Macro |
| --- | --- | --- |
| `float<2>` | 16 bytes | `cove_x86__` |
| `float<3>`, `float<4>`, `double<2>` | 32 bytes | `cove_avx__` |
| `double<3>`, `double<4>` | 64 bytes | none: no paired form |

The paired `a * b` puts result columns `2j` and `2j + 1` in pair `j`. Term `i` is `a`'s column `i` repeated in both halves, times lane `i` of `b`'s columns `2j` and `2j + 1`, each spread over its half. The terms are summed in the order `i = 0, 1, …`. With `float<4,4> a, b`, pair 0 lines up like this:

| Lanes | 0–3 | 4–7 |
| --- | --- | --- |
| `a`'s column `i`, repeated | `a.c[i]` | `a.c[i]` |
| `b`'s pair, lane `i` spread | `b.c[0][i]` ×4 | `b.c[1][i]` ×4 |
| term `i` | `a.c[i] * b.c[0][i]` | `a.c[i] * b.c[1][i]` |

`b`'s columns `2j` and `2j + 1` are adjacent in memory, so a union of `b`'s struct and an array of double-width vectors reads them as one vector. The result comes back through a union of an array of the pairs and the result's struct. With an odd number of result columns, the last pair is the other form's last column, repeated in both halves.[^union-read]

The paired `m * v` puts `m`'s columns `2j` and `2j + 1` in one vector and multiplies it by lanes `2j` and `2j + 1` of `v`. It sums over `j`, adds the two halves, and adds an odd last column's term after them. For four columns that is the halved order, `(a0 v0 + a2 v2) + (a1 v1 + a3 v3)`, where `ai vi` is `m.c[i] * v[i]`.[^pair-order]

### The halved form for four columns

Each sum over four columns, the sum of a column of `a * b` or the whole of `m * v`, prints `cove_x86__((T), (S))`. `S` is today's `t0 + t1 + t2 + t3`, and `T` is `(t0 + t2) + (t1 + t3)`, with `ti` the term of column `i`. `matrix_text` writes the macro into every product with four left columns, in constants too. A constant needs no exception, because both texts fold at compile time, and the plain rule needs the least code. Where a paired form is chosen, it replaces `T` and `S` both.

### Only run-time products are paired

C needs a constant at file scope and in the initializer of a `static`, `thread_local` or `constexpr` object. A product of `constexpr` operands is allowed there today, since clang folds the columns. A union read cannot be folded, so the paired form would fail to compile there, and only in optimized x86 builds.[^constant-probe]

`matrix_operator_type` therefore sets `Expr::pairable` on `*` with a matrix on the left and a matrix or vector on the right, except where C wants a constant. C wants a constant at file scope (`_statement` is null) and in a declaration statement whose storage holds `static`, `thread_local` or `constexpr`. The storage test follows [src/sema/check_defer.cpp:79](../src/sema/check_defer.cpp#L79). Inside a function, `sizeof` of a paired product is still an integer constant, so an array length that holds one needs no exception.

| Cove | Where | `pairable` |
| --- | --- | --- |
| `Mat4 pm = p * m;` | a function body | true |
| `double<2> dv = d * (double<2>){ 1, 1 };` | a function body | true |
| `double<4,4> e = f * g;` | a function body | true; `paired_text` keeps the other form, as the pair is 64 bytes |
| `Mat4 g = STEP * STEP;` | file scope | false; the columns, halved on optimized x86-64 |
| `static Mat4 s = STEP * STEP;` | a function body | false; the same |
| `float<2> z = x * r;`, `Mat2 s = r * 2;` | anywhere | false: no matrix by a matrix or vector |

### Operands, temporaries and line marks stay as they are

The paired and halved forms read each operand many times. This is safe because every operand of a product is already a variable that is not `volatile`, or a temporary (`hold_matrix_operand`). The checker's temporaries do not change, and each operand is still evaluated once.

A product written over several lines puts line marks inside its operands' texts, and so inside the macros' arguments. C leaves a `#line` among a macro's arguments undefined, and clang's `-pedantic-errors` rejects it. So both macro texts pass through `forward_marks`, as the printer does for a C macro's call ([src/backend/c_printer.cpp:617](../src/backend/c_printer.cpp#L617)). A mark inside the arguments then only adds newlines.

---

## Internal Structure

### The prelude text (`src/sema/types.cpp`)

A file-local constant before `c_prelude` ([line 1395](../src/sema/types.cpp#L1395)):

```cpp
/**
 * The prelude's choice of a matrix product's form by target (spec 7.17): the printer passes each macro the form
 * measured fastest on optimized x86-64, or there with AVX, then the other one. `cove_x86__` takes the first where the C
 * compiler optimizes for SSE2, which is every optimized x86-64 build, and `cove_avx__` where it optimizes for AVX.
 * Elsewhere both take the second, today's columns: at `-O0`, where the first forms' union copies and macros stay, and
 * on AArch64 and RISC-V, where the first forms take more instructions or as many.
 */
constexpr std::string_view PRODUCT_FORMS = R"(#if defined(__OPTIMIZE__) && defined(__SSE2__)
#define cove_x86__(fast, other) fast
#else
#define cove_x86__(fast, other) other
#endif
#if defined(__OPTIMIZE__) && defined(__AVX__)
#define cove_avx__(fast, other) fast
#else
#define cove_avx__(fast, other) other
#endif
)";
```

In `c_prelude`, after the three nested `for` loops and before `return out;` ([line 1417](../src/sema/types.cpp#L1417)):

```cpp
        out += PRODUCT_FORMS;
```

Each name ends in two underscores after a letter, so no Cove name can clash with it (spec 3.6, 7.4).

### The flag (`src/parse/ast.h`)

After `bool swizzle = false;` ([line 894](../src/parse/ast.h#L894)):

```cpp

    /**
     * Type checking: a product of a matrix by a matrix or a vector that C computes at run time, which the printer may
     * give a paired form beside its columns (spec 7.17); never one where C wants a constant.
     */
    bool pairable = false;
```

### The checker (`src/sema/check_expr.cpp`)

At the end of `matrix_operator_type`, after the two `hold_matrix_operand` calls ([line 1184](../src/sema/check_expr.cpp#L1184)) and before `return result;`:

```cpp

    // C wants a constant at file scope and in a static, thread_local or constexpr initializer, which a pairing union's
    // read is not.
    uint8_t constant_storage = STORAGE_STATIC | STORAGE_THREAD_LOCAL | STORAGE_CONSTEXPR;
    bool wants_constant = _statement == nullptr ||
                          (_statement->kind == StmtKind::Decl && (_statement->decl->storage & constant_storage) != 0);
    expr->pairable = op == "*" && (by_matrix || by_vector) && !wants_constant;
```

`by_matrix` and `by_vector` are the function's own locals. The last line of its doc comment ([line 1152](../src/sema/check_expr.cpp#L1152)), "Every operand read more than once is held.", becomes "Every operand read more than once is held, and a product C computes at run time is marked `Expr::pairable`."

### The halved form (`src/backend/c_printer.cpp`, `matrix_text`)

In the loop over `k` ([line 303](../src/backend/c_printer.cpp#L303)), the product's terms come from a lambda, and a 4-column sum gets its macro. After `std::string text;` and its blank line:

```cpp
        auto term = [&](size_t i) { return column(0, i) + " * " + column(1, k) + "[" + std::to_string(i) + "]"; };
```

The product loop's body becomes `text += (i == 0 ? "" : " + ") + term(i);`. After that loop:

```cpp

        // On optimized x86-64, four columns sum as two halves: as fast, and shorter in latency (spec 7.17).
        if (product && expr->lhs->sem->lanes == 4) {
            text = forward_marks("cove_x86__((((" + term(0) + " + " + term(2) + ") + (" + term(1) + " + " + term(3) +
                                 "))), (" + text + "))");
        }
```

### The paired form (`src/backend/c_printer.cpp`, `paired_text`)

`paired_text` goes inside the anonymous namespace, between `comma_list` and `matrix_text`'s doc comment ([line 266](../src/backend/c_printer.cpp#L266)), with a blank line on each side:

```cpp
/** The bytes of a pair of columns that the prelude's `cove_x86__` and `cove_avx__` take: SSE2's and AVX's widths. */
constexpr size_t SSE_PAIR_BYTES = 16;
constexpr size_t AVX_PAIR_BYTES = 32;

/**
 * The paired form of `expr`, a product with a matrix on the left (spec 7.17), from its operands' texts `texts`, the
 * columns form's columns `columns` and the columns form `value`: two columns of the result, or for a vector two of the
 * left matrix's, share one vector twice a column's width. It goes in the prelude's `cove_x86__` or `cove_avx__` by
 * that width, beside `value` for the other builds; a pair of 64 bytes, of `double<3>` or `double<4>` columns, keeps
 * `value` alone.
 */
std::string paired_text(const Expr *expr, const std::array<std::string, 2> &texts,
                        const std::vector<std::string> &columns, const std::string &value) {
    const SemType *column = expr->lhs->sem->base;
    BuiltinKind element = column->base->builtin;
    int rows = stored_lanes(column->lanes);
    int inner = expr->lhs->sem->lanes;
    bool by_matrix = is_matrix(expr->rhs);
    size_t bytes = 2 * static_cast<size_t>(rows) * lane_size(element);

    if (bytes != SSE_PAIR_BYTES && bytes != AVX_PAIR_BYTES) {
        return value;
    }

    // `rows` lanes from `low`, then, for two halves, `rows` from `high`, each `step` apart: `0, 1, 0, 1` repeats a
    // 2-lane column in both halves, `1, 1, 3, 3` spreads lane 1 of each column of a pair over its half.
    auto shuffle = [&](const std::string &x, const std::string &y, int low, int high, int step, int halves) {
        std::vector<std::string> lanes;

        for (int half = 0; half < halves; half++) {
            for (int lane = 0; lane < rows; lane++) {
                lanes.push_back(std::to_string((half == 0 ? low : high) + lane * step));
            }
        }

        return "__builtin_shufflevector(" + x + ", " + y + ", " + comma_list(lanes) + ")";
    };
    auto left = [&](int i) { return texts[0] + ".c[" + std::to_string(i) + "]"; };
    std::string lane_type(builtin_spelling(element));
    std::string paired;

    if (by_matrix) {
        // Pair j holds result columns 2j and 2j + 1: the left's column i in both halves times lane i of the right's
        // columns 2j and 2j + 1, which a union reads as one vector. An odd last column is `columns`' own, in both
        // halves of the last pair. A union of the pairs and the result's struct gives the result.
        int count = expr->rhs->sem->lanes;
        int across = stored_lanes(inner);
        std::string halves = "((union { " + matrix_spelling(element, count, inner) + " m; " +
                             vector_spelling(lane_type, 2 * across) + " h[" + std::to_string(count / 2) +
                             "]; }){ .m = " + texts[1] + " }).h[";
        std::vector<std::string> pairs;

        for (int j = 0; 2 * j < count; j++) {
            std::string half = halves + std::to_string(j) + "]";
            std::string pair;

            for (int i = 0; i < inner && 2 * j + 1 < count; i++) {
                pair += (i == 0 ? "(" : " + ") + shuffle(left(i), left(i), 0, 0, 1, 2) + " * " +
                        shuffle(half, half, i, i + across, 0, 2);
            }

            std::string last = "(" + columns.back() + ")";
            pairs.push_back(2 * j + 1 < count ? pair + ")" : shuffle(last, last, 0, 0, 1, 2));
        }

        paired = "((union { " + vector_spelling(lane_type, 2 * rows) + " h[" + std::to_string(pairs.size()) + "]; " +
                 active_instances().spelled_type(expr->sem) + " m; }){ .h = { " + comma_list(pairs) + " } }).m";
    } else {
        // The left's columns 2j and 2j + 1 in one vector times lanes 2j and 2j + 1 of the vector, summed; then the two
        // halves added, and an odd last column's term after them.
        std::string sum;

        for (int j = 0; j + 1 < inner; j += 2) {
            sum += (j == 0 ? "(" : " + ") + shuffle(left(j), left(j + 1), 0, rows, 1, 2) + " * " +
                   shuffle(texts[1], texts[1], j, j + 1, 0, 2);
        }

        std::string odd = " + " + left(inner - 1) + " * " + texts[1] + "[" + std::to_string(inner - 1) + "]";
        paired = shuffle(sum + ")", sum + ")", 0, 0, 1, 1) + " + " + shuffle(sum + ")", sum + ")", rows, 0, 1, 1) +
                 (inner % 2 == 0 ? "" : odd);
    }

    std::string gate = bytes == SSE_PAIR_BYTES ? "cove_x86__((" : "cove_avx__((";
    return forward_marks(gate + paired + "), (" + value + "))");
}
```

`paired_text` and the changed column loop were compiled against stand-ins for the helpers they call, with `-Wall -Wextra -Wconversion -Wshadow -Werror`. Those helpers are `stored_lanes`, `lane_size`, `builtin_spelling`, `vector_spelling`, `matrix_spelling`, `is_matrix`, `comma_list`, `forward_marks` and `active_instances().spelled_type`, each with its real signature. The code wrote the C of all 54 products and 18 matrix-times-vector shapes, which compiled with `tests/run.sh`'s strict flags at `-O0`, `-O2`, `-mavx`, `-march=x86-64-v3`, AArch64 and RISC-V 64 with vectors. `vector_spelling` stores 3 lanes as 4 itself. Twice a column's lanes is 4, 6 or 8, and 6 never occurs, because `rows` and `across` are already stored counts.

In `matrix_text`, just before its `return` ([line 325](../src/backend/c_printer.cpp#L325)):

```cpp

    if (expr->pairable) {
        value = paired_text(expr, texts, columns, value);
    }
```

The last line of `matrix_text`'s doc comment ([line 271](../src/backend/c_printer.cpp#L271)) becomes two:

```cpp
 * matrix result is a compound literal of its struct. A product marked `Expr::pairable` passes it, with its paired form,
 * to the prelude's `cove_x86__` or `cove_avx__` (`paired_text`).
```

The printed forms, with `M` for `cove_float_x4x4__`, `V8` for the 8-lane `float` vector's spelling, `S(…)` for `__builtin_shufflevector(…)`, and `B` for `((union { M m; V8 h[2]; }){ .m = b })`:

```text
float<4,4> p = a * b;   M p = (cove_avx__((((union { V8 h[2]; M m; }){ .h = {
                              (S(a.c[0], a.c[0], 0, 1, 2, 3, 0, 1, 2, 3) * S(B.h[0], B.h[0], 0, 0, 0, 0, 4, 4, 4, 4) + …
                               + S(a.c[3], a.c[3], 0, 1, 2, 3, 0, 1, 2, 3) * S(B.h[0], B.h[0], 3, 3, 3, 3, 7, 7, 7, 7)),
                              (… B.h[1] …) } }).m),
                              ((M){ { cove_x86__((((a.c[0] * b.c[0][0] + a.c[2] * b.c[0][2]) + (a.c[1] * b.c[0][1]
                              + a.c[3] * b.c[0][3]))), (a.c[0] * b.c[0][0] + a.c[1] * b.c[0][1] + a.c[2] * b.c[0][2]
                              + a.c[3] * b.c[0][3])), … } })));
float<2> y = r * x;     V y = (cove_x86__((S((S(r.c[0], r.c[1], 0, 1, 2, 3) * S(x, x, 0, 0, 1, 1)), (…), 0, 1)
                              + S((…), (…), 2, 3)), (r.c[0] * x[0] + r.c[1] * x[1])));
```

---

## Ordered Implementation Steps

1. **Prelude.** In `src/sema/types.cpp`, add `PRODUCT_FORMS` before `c_prelude` and append it in `c_prelude`, as `## Internal Structure` gives them. In `c_prelude`'s doc comment ([line 1397](../src/sema/types.cpp#L1397)), change "and the struct of each matrix shape and element type, an array `c` of its columns (spec 7.17)" to "the struct of each matrix shape and element type, an array `c` of its columns (spec 7.17), and the macros that choose a product's form by target, `PRODUCT_FORMS`". In `src/sema/types.h`'s doc comment of `c_prelude` ([line 273](../src/sema/types.h#L273)), change "and each matrix's struct (spec 7.10, 7.17)" to "each matrix's struct, and the macros that choose a product's form (spec 7.10, 7.17)". Check: `make`, then `cove emit` of any file writes `#define cove_avx__(fast, other) other` into its `cove_types.h`.
2. **Flag.** Add `Expr::pairable` in `src/parse/ast.h`. Check: `make`.
3. **Checker.** Set the flag in `matrix_operator_type` and change its doc comment. Check: `make`.
4. **Halved form.** Add `term` and the `cove_x86__` wrap in `matrix_text`'s column loop. Check: `make`. Then run `cove emit` on a file that defines `float<4,4> mul(float<4,4> a, float<4,4> b) { return a * b; }`. Its `return` must hold `cove_x86__((((a.c[0] * b.c[0][0] + a.c[2] * b.c[0][2]) + (a.c[1] * b.c[0][1] + a.c[3] * b.c[0][3]))), (a.c[0] * b.c[0][0] + a.c[1] * b.c[0][1] + `.
5. **Paired form.** Add `SSE_PAIR_BYTES`, `AVX_PAIR_BYTES` and `paired_text`, call it in `matrix_text`, and change its doc comment. Check: `make`. The same `cove emit` must now print `return (cove_avx__((((union { typeof(float __attribute__((vector_size(8 * sizeof(float))))) h[2]; cove_float_x4x4__ m; }){ .h = { (__builtin_shufflevector(a.c[0], a.c[0], 0, 1, 2, 3, 0, 1, 2, 3) * `. A file-scope `float<4,4> g = A * A;` with a `constexpr float<4,4> A` must show `cove_x86__` and no `cove_avx__`.
6. **Size.** Run the formulas of `## Verification`. Both must be within the budget before going on.
7. **Run test.** In `tests/run/matrix_types/main.cove`:
    - after `static int calls = 0;`, add

        ```cove
        constexpr Mat4 STEP = { { 2, 0, 0, 0 }, { 0, 2, 0, 0 }, { 0, 0, 2, 0 }, { 1, 2, 3, 1 } };
        Mat4 two_steps = STEP * STEP;            // at file scope, a constant the C compiler computes
        ```

    - before `return 0;`, add

        ```cove
            Mat4 p = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 }, { 13, 14, 15, 16 } };
            Mat4 pm = p * m;                     // two columns a vector, where the C compiler targets AVX
            Mat4 ppm = p *
                       (p * m);                  // the inner product held, the outer one split over two lines
            static Mat4 squared = STEP * STEP;   // a constant again
            io::printf("%g %g %g %g | %g %g %g %g | %g %g\n", pm[0].y, pm[1].z, pm[2].w, pm[3].x, ppm[0].x, ppm[1].y,
                       ppm[2].z, ppm[3].w, two_steps[3].y, squared[3].z);

            double<2,2> dd = d * d;              // two double<2> columns a vector, where the C compiler targets AVX
            float<4,2> g = { { 1, 2 }, { 3, 4 }, { 5, 6 }, { 7, 8 } };
            float<2> gv = g * (float<4>){ 1, 2, 3, 4 };    // columns 0 and 1, 2 and 3 a vector, then the halves added
            io::printf("%g %g %g %g | %g %g\n", dd[0].x, dd[0].y, dd[1].x, dd[1].y, gv.x, gv.y);
        ```

    - The header comment's list adds "products in each target's form and as constants".
    - `expected.txt` gains two last lines, `2 7 12 95 | 90 228 398 5320 | 6 9` and `7 10 15 22 | 50 60`. The lines before them do not change. Today's compiler prints exactly this file for the extended test under `-pedantic-errors -Werror -Wall -Wextra`.
8. **Project test.** In `tests/project/test_matrix_types.sh`, replace the last grep and add the lines that `## Verification` gives. Extend the header comment with "the prelude's choice of a product's form, the paired and halved forms, constant products without the paired form, and the same output from the forms optimized x86-64 builds choose, with SSE2 and with AVX2".
9. **Documents.** As `## Documentation Impact` gives them.
10. **Records.** `ARCHITECTURE.md` items 4 and 5, `.agents/ssot/matrix-types.md` and its index line in `.agents/ssot/README.md`, as `## Documentation Impact` gives them.
11. **Benchmark record.** Copy the probe of [Addendum: Measurements](#addendum-measurements) to a scratch directory. Time it with the main tree's `build/release/cove` (before) and with this branch's after `make PROFILE=release` (after). Use three flag sets: none, `--cflag -O2`, and `--cflag -O2 --cflag -march=x86-64-v3`. Then switch the probe's four shape lines to `double<4,4>`, `double<4>`, 4, 4 and time it again at `--cflag -O2 --cflag -march=x86-64-v3`. Put the per-operation numbers (ns per pass ÷ 1,024) in a table under `## Implementation Notes`. If the "after" numbers differ from this plan's by more than 15%, update the rationale's Cost and the ssot line to the measured ones.
12. `make lint`, `make PROFILE=release`, then `make test` through the guard, then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `tests/run/matrix_types/main.cove` |
| Modify | `tests/run/matrix_types/expected.txt` |
| Modify | `tests/project/test_matrix_types.sh` |
| Modify | `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/rationale/matrix-types.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/matrix-types.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Each product of the extended run test, as the debug build's `main.c` prints it (all unit-testable by grep). `P` is the paired form, `T` the halved one and `S` today's:

| Cove | Shape | Printed |
| --- | --- | --- |
| `y = r * x`, `v = counted(r) * counted_vector(x)` | `float<2,2>` times a vector | `cove_x86__((P), (S))` |
| `half = r * r`, `once = counted(r) * counted(r)` | `float<2,2>` by `float<2,2>` | `cove_x86__((P), (S))` |
| `gv = g * (float<4>){ 1, 2, 3, 4 }` | `float<4,2>` times a vector | `cove_x86__((P), (cove_x86__((T), (S))))` |
| `ak = a * (float<3>){ 1, 1, 1 }`, `ab = a * b`, `dd = d * d`, `dv = d * (double<2>){ 1, 1 }` | 32-byte pairs, 2 or 3 left columns | `cove_avx__((P), (S))` |
| `moved = m * (float<4>){ 1, 1, 1, 1 }`, `ba = b * a`, `pm`, both products of `ppm` | 32-byte pairs, 4 left columns | `cove_avx__((P), (…))`, each 4-column sum in the second argument `cove_x86__((T), (S))` |
| `two_steps = STEP * STEP` at file scope, `static Mat4 squared = STEP * STEP` | constants | no `P`; each column `cove_x86__((T), (S))` |
| `z = x * r`, `ka`, `kb`, `scaled = counted(r) * 3` | no matrix by a matrix or vector | as today |

That gives 9 `cove_avx__((` in `main.c`.

Run-time results (`tests/run`, project test):

- The debug build, at `-O0` under `STRICT_C`, prints `expected.txt` with its two new last lines. Both macros take `S`, today's code. Every earlier line is unchanged.
- On x86-64, `cove run --release` with `-pedantic-errors -Werror -Wall -Wextra` prints the same file. That build takes the 16-byte pairs and `T`.
- On an x86-64 host whose `/proc/cpuinfo` lists `avx2` and `fma`, `cove run --release --cflag -march=x86-64-v3` with the same flags prints the same file again. That build takes every `P`. The test's values are small integers, so every summation order gives the same results.
- A product split over lines compiles under `-pedantic-errors`. Without `forward_marks`, the `#line` that the printer writes for `p` on the earlier line would land inside the macros' arguments and fail with `-Wembedded-directive`.

Manual (not in `make test`): the benchmark of step 11.

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` finds nothing.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 86 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 145 (all lines).
- The project test. Its last grep, of `once`, becomes

    ```bash
    grep -qE '\(cove_n[0-9]+_[0-9]+_0__ = main__counted\(r\), cove_n[0-9]+_[0-9]+_1__ = main__counted\(r\), cove_x86__\(\(\(\(union \{ ' $main
    ```

    and these lines follow it:

    ```bash
    grep -qF '#if defined(__OPTIMIZE__) && defined(__AVX__)' $types
    grep -qF '#define cove_x86__(fast, other) other' $types
    grep -qF 'main__Mat4 pm = (cove_avx__((((union { typeof(float __attribute__((vector_size(8 * sizeof(float))))) h[2]; cove_float_x4x4__ m; }){ .h = { (__builtin_shufflevector(p.c[0], p.c[0], 0, 1, 2, 3, 0, 1, 2, 3) * ' $main
    grep -qF '}).m), ((cove_float_x4x4__){ { cove_x86__((((p.c[0] * m.c[0][0] + p.c[2] * m.c[0][2]) + (p.c[1] * m.c[0][1] + p.c[3] * m.c[0][3]))), (p.c[0] * m.c[0][0] + p.c[1] * m.c[0][1] + ' $main
    grep -qF 'cove_double_x2x2__ dd = (cove_avx__((((union { typeof(double __attribute__((vector_size(4 * sizeof(double))))) h[1]; cove_double_x2x2__ m; }){ .h = { ' $main
    grep -qF '(cove_x86__((__builtin_shufflevector((__builtin_shufflevector(r.c[0], r.c[1], 0, 1, 2, 3) * __builtin_shufflevector(x, x, 0, 0, 1, 1)), ' $main
    grep -qE 'dv = \(cove_n[0-9]+_[0-9]+_1__ = .*, cove_avx__\(\(__builtin_shufflevector\(' $main
    grep -qF 'main__Mat4 main__two_steps = ((cove_float_x4x4__){ { cove_x86__((((main__STEP.c[0] * main__STEP.c[0][0] + main__STEP.c[2] * main__STEP.c[0][2]) + (' $main
    grep -qF 'static main__Mat4 squared = ((cove_float_x4x4__){ { cove_x86__((((' $main
    [ "$(grep -o 'cove_avx__((' $main | wc -l)" = 9 ]

    # Optimized x86-64 builds take the paired and halved forms, the first only 16-byte pairs, the second with AVX also
    # 32-byte ones; each must print the same numbers as the columns. An Arm host keeps the columns, as the debug run does.
    if [ "$(uname -m)" = x86_64 ]; then
        prints "$(cat "$run/expected.txt")" "$COVE" run --release --cflag -pedantic-errors --cflag -Werror \
            --cflag -Wall --cflag -Wextra
        if grep -qw avx2 /proc/cpuinfo && grep -qw fma /proc/cpuinfo; then
            prints "$(cat "$run/expected.txt")" "$COVE" run --release --cflag -march=x86-64-v3 \
                --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra
        fi
    fi
    ```

- `make test` through the guard (`guarded-test.sh`), never directly: everything passes, including `docs/rationale/matrix-types.md`'s whole-file `matrices.cove` block.
- `make docs` builds with `--strict`.
- By hand: `cove emit` of the rationale page's example shows the C its page prints for `combine` and `apply`, up to the `…`.

---

## Documentation Impact

**`docs/spec/7-17-matrix-types.md`, the Lowering bullet ([line 67](../docs/spec/7-17-matrix-types.md#L67)).**

- The first sentence ends "…each spelled as 7.11 spells a vector, and two macros that choose a product's form (below)."
- In the example block, the rows of `y`, `p` and `q` become:

    ```text
    float<2> y = r * x;             V y = (cove_x86__((…), (r.c[0] * x[0] + r.c[1] * x[1])));
    M p = r * n;                    M p = (cove_x86__((…), ((M){ { r.c[0] * n.c[0][0] + r.c[1] * n.c[0][1], r.c[0] * n.c[1][0] + r.c[1] * n.c[1][1] } })));
    M q = f() * n;                  T t0; M q = (t0 = main__f(), cove_x86__((…), ((M){ { t0.c[0] * n.c[0][0] + t0.c[1] * n.c[0][1], … } })));
    ```

- After the paragraph that starts "`w * a` sums" ([line 84](../docs/spec/7-17-matrix-types.md#L84)), new paragraphs:

    > A matrix times a matrix or a vector prints the forms measured fastest for each target, and the prelude's macros choose among them. `cove_x86__(F, O)` is `F` where `__OPTIMIZE__` and `__SSE2__` are both defined, that is in an optimized x86-64 build, and `O` otherwise. `cove_avx__(F, O)` is `F` where `__OPTIMIZE__` and `__AVX__` are both defined, and `O` otherwise.
    >
    > A sum over four columns, a column of `a * b` or the whole of `m * v`, prints `cove_x86__(((t0 + t2) + (t1 + t3)), (t0 + t1 + t2 + t3))`, where `ti` is the term of column `i` above. A product that C computes at run time also prints a paired form `P`, in which one vector twice a column's width holds two columns. That covers every product in a function body, except in the initializer of a `static`, `thread_local` or `constexpr` object. With `X` the form above, it prints `cove_x86__((P), (X))` where two of the left matrix's stored columns take 16 bytes (`float<2>` columns), and `cove_avx__((P), (X))` where they take 32 (`float<3>`, `float<4>` and `double<2>` columns). With 64 bytes (`double<3>` and `double<4>` columns), it prints `X` alone.
    >
    > In `P` for `a * b`, pair `j` holds result columns `2j` and `2j + 1`. It sums over `i`, in order, `a`'s column `i` repeated in both halves times lane `i` of `b`'s column `2j` spread over the low half and of `b`'s column `2j + 1` over the high half. `b`'s columns are read as such pairs through a union of `b`'s struct and an array of double-width vectors, and the result through a union of an array of the pairs and the result's struct. An odd last result column is `X`'s, repeated in both halves of the last pair. In `P` for `m * v`, `m`'s columns `2j` and `2j + 1` share a vector, multiplied by lanes `2j` and `2j + 1` of `v`. These products are summed over `j`, the two halves are added, and an odd last column's term is added last.
    >
    > Cove does not fix the order in which a product adds its terms: each target takes the order that computes it fastest. A product's result can therefore differ in the last bit between targets, between optimization levels, and between a constant initializer and the same product at run time. It can also differ between `(a * b)[k]` and `a * b[k]` in one build. The C compiler may also contract a multiply and an add (C23 7.12.2), as for any C expression.

- The "Why each form is C23-equivalent" paragraph ([line 86](../docs/spec/7-17-matrix-types.md#L86)) adds: "The paired and halved forms read each operand more than once; each is a variable or a temporary, as above. A union written as one member and read as another reinterprets the bytes (C23 6.5.3.4). Two adjacent columns are adjacent elements of `c`, so they fill one double-width vector."

**`docs/rationale/matrix-types.md`.**

- In the C block ([line 32](../docs/rationale/matrix-types.md#L32)), the first comment line becomes `// in cove_types.h, one per shape, with the macros cove_x86__ and cove_avx__`. `combine` and `apply` become:

    ```c
    matrices__Mat4 matrices__combine(matrices__Mat4 a, matrices__Mat4 b) {
        return (cove_avx__((…), ((cove_float_x4x4__){ { cove_x86__((((a.c[0] * b.c[0][0] + a.c[2] * b.c[0][2]) + (a.c[1] * b.c[0][1] + a.c[3] * b.c[0][3]))),
                                                                      (a.c[0] * b.c[0][0] + a.c[1] * b.c[0][1] + a.c[2] * b.c[0][2] + a.c[3] * b.c[0][3])),
                                                           … } })));
    }
    V4 matrices__apply(matrices__Mat4 m, V4 p) {
        return (cove_avx__((…), (cove_x86__((((m.c[0] * p[0] + m.c[2] * p[2]) + (m.c[1] * p[1] + m.c[3] * p[3]))),
                                            (m.c[0] * p[0] + m.c[1] * p[1] + m.c[2] * p[2] + m.c[3] * p[3])))));
    }
    ```

- After the paragraph that starts "`v * m` gathers" ([line 59](../docs/rationale/matrix-types.md#L59)), a paragraph: "A product with a matrix on the left prints the form measured fastest for each target, and macros of the prelude choose it. With AVX, a paired form fills each 256-bit register with two columns, as cglm's AVX kernel does; without AVX, an optimized x86-64 build pairs 2-row `float` matrices in 128-bit registers. Where a sum over four columns is not paired on x86-64, it adds as two halves, which shortens the chain of dependent adds. Elsewhere the columns above stay. Speed decides the order of the additions, so a product can differ in its last bit between targets (spec 7.17)."
- The Cost bullets on the product and the vector ([lines 63–64](../docs/rationale/matrix-types.md#L63)) become:
    - "A 4×4 product is 16 vector multiply-adds: about 2.8 ns at `-O2`. With AVX it is 8, two columns to a 256-bit register: 1.3 ns with `-march=x86-64-v3`, against 2.1 unpaired and 1.5 for cglm's AVX kernel. A 3×3 takes 1.0 ns there, against 1.3, and a 2×2 0.5 ns already with SSE2, against 0.75 (clang 20, Ryzen 9 7900, 2026-12-18)."
    - "A matrix times a vector is 4 of them, about 0.7 ns. With AVX it is 2 and an add of halves, 0.6 ns against 0.8."
    - "Where a product's result feeds the next, adding four columns as two halves shortens the chain: a `double<4,4>` product takes 3.2 ns instead of 4.5 with `-march=x86-64-v3`."
- The bullet "The prelude's 18 struct typedefs are in every generated file." becomes "The prelude's 18 struct typedefs and the two macros that choose a product's form are in every generated file. A product prints each of its forms, about 3.4 KB of C for a 4×4 against 0.4, and 100 such products compile in 0.14 s at `-O2` against 0.12."
- Not chosen adds:
    - "One summation order on every target: each order is slower somewhere. The halved order costs Cortex-A76 and SiFive X280 a fifth of their throughput, and the columns' order makes a chain of `double<4,4>` products take 4.5 ns against 3.2 on x86-64."
    - "The paired form at `-O0`: clang keeps its union copies, 22.9 ns for a 4×4 product against 7.6."
    - "Pairs on AArch64 and RISC-V: Neon's 128-bit registers hold one `float<4>` column, and a 2×2 product took 13 instructions on AArch64 against 6."
    - "The halved order inside the paired form: it makes a 4×4 product 1.8 ns against 1.3 with `-march=x86-64-v3`."
    - "cglm's own kernel, which pairs column `i` with column `i + 1` in swapped halves: it needs a lane swap per pair, which repeating the column avoids."
    - "A vector times a matrix in pairs of rows: with AVX2 a 4×4 took 1.86 ns against 1.20; only 2×2 gained."

**`docs/build/compiling.md`.** Before the paragraph that starts "No `-march=x86-64-vN` level" ([line 28](../docs/build/compiling.md#L28)), a paragraph: "The language's own matrix products follow the flags too ([spec 7.17](../spec/7-17-matrix-types.md)). An optimized x86-64 build computes a product of 2-row `float` matrices two columns to a 128-bit register. With AVX (`-mavx`, or `-march=x86-64-v3`), it does the same for 3- and 4-row `float` and 2-row `double` matrices in 256-bit registers. A `float<4,4>` product then takes 1.3 ns, against 2.1 without AVX."

**`ARCHITECTURE.md`.**

- Item 4 (checker), after "`hold_matrix_operand` holds each operand read more than once, a scalar always with the element type;": "it marks a matrix times a matrix or vector `Expr::pairable` unless C wants a constant there, at file scope (`_statement` null) or in a `static`, `thread_local` or `constexpr` declaration;".
- Item 5 (backend), after "a matrix result as a compound literal of its prelude struct;": "a sum over four columns in the prelude's `cove_x86__` beside the same sum as two halves, and a product marked `Expr::pairable` whose two columns take 16 or 32 bytes in `cove_x86__` or `cove_avx__` beside its paired form, two columns to a vector twice their width (`paired_text`), both through `forward_marks`;". In the same item, "it also declares each matrix shape's struct of column vectors, `matrix_spelling`" gains ", and `PRODUCT_FORMS`, those two macros, each its first argument in an optimized build with SSE2 or AVX and its second otherwise".

**`.agents/ssot/matrix-types.md`.** The opening line adds "; each product in the form measured fastest per target". The Decisions section gains, after the decision of 2026-12-18 on `m++`:

> User decisions of 2026-12-18, on the product's lowering: the product belongs to the language, and the compiler closes the gap to cglm's AVX kernel for `float<4,4>`. Every shape whose paired form measures faster is paired too, with no change on Arm, on RISC-V or at `-O0` where that is not faster. "Pick the fastest option": speed decides each product's form and summation order per target, `m * v` and `a * b` alike. Results need not agree in the last bit between builds, between targets, or between a constant initializer and run time.

A new paragraph after the Plan choices paragraph:

> Plan choices of `plans/implemented/avx-matrix-product.md`, not the user's and open to change:
>
> - **Measure.** "Fastest" is the throughput of independent products, and, where that ties within 3%, the latency of a chain of dependent ones; where both tie, today's text stays. AArch64 and RISC-V are judged by `llvm-mca`'s models (Neoverse N1, Cortex-A76, SiFive U74 and X280).
> - **Mechanism.** One rule in the printer, `paired_text`, over a macro per shape. The prelude's `cove_x86__` (`__OPTIMIZE__` with `__SSE2__`) and `cove_avx__` (`__OPTIMIZE__` with `__AVX__`) pick the first argument there and the second elsewhere.
> - **Paired forms.** 16-byte column pairs under `cove_x86__` and 32-byte ones under `cove_avx__`, a matrix times a vector included. With AVX but not AVX2, `float<2,3>` and `float<2,4>` times `float<2,2>` tie at 0.63 against 0.64 ns. There are no pairs of 64 bytes.
> - **Halved sums.** Every sum over four columns prints `(t0 + t2) + (t1 + t3)` beside `t0 + t1 + t2 + t3` under `cove_x86__`. It is as fast in throughput on x86-64, with a 7–29% shorter chain, and it ties at `-O0`. It loses throughput on Cortex-A76 and SiFive X280 and latency on SiFive U74.
> - **`w * a`.** Unpaired: with AVX2 it is slower paired, except for 2×2.
> - **Constants.** The checker's `Expr::pairable` excludes file scope and `static`, `thread_local` and `constexpr` initializers, where a union read is no constant.
> - **Measured** 2026-12-18 on a Ryzen 9 7900 with clang 20, `-march=x86-64-v3`: `float<4,4>` 2.09 → 1.28 ns (cglm 1.54), `float<3,3>` 1.32 → 0.97, `float<2,2>` 0.63 → 0.39, and at `-O2` `float<2,2>` 0.75 → 0.50; `float<4,4> * float<4>` 0.82 → 0.59; a chain of `double<4,4>` products 4.48 → 3.16.

**`.agents/ssot/README.md`.** The matrix line ([line 71](../.agents/ssot/README.md#L71)) adds "; each product in the form measured fastest per target".

No other page changes. The tour, `docs/from-c.md` and the README describe what `*` means, not how it is compiled.

---

## Potential Challenges

- **Noise in the benchmark.** Runs here varied by up to 20% on single lines when other work ran, even between identical code. Take the best of three runs of each flag set, as the Addendum's numbers are.
- **A changed prelude invalidates caches.** libclang's questions put the prelude in their precompiled preamble ([src/sema/c_headers.cpp:3955](../src/sema/c_headers.cpp#L3955)). The cache keys come from the text, so the first build after the change asks again, which is expected.
- **Matching the greps to the printer.** If `cove emit` prints a grepped line with other spacing than `## Verification` has, fix the grep to the emitted text and note it under `## Implementation Notes`. The call's shape must still be `cove_x86__((…), (…))` or `cove_avx__((…), (…))`.
- **Long lines of generated C.** A paired 4×4 product is one line of about 3.4 KB. Nothing in the build limits line length, and `#line` marks still give each product its Cove line.

---

## Critical Files

- [src/backend/c_printer.cpp:266](../src/backend/c_printer.cpp#L266) — `matrix_text`: its `column` lambda, its column loop, `columns`, `value` and `texts`.
- [src/backend/c_printer.cpp:617](../src/backend/c_printer.cpp#L617) — the precedent for `forward_marks` around a macro call.
- [src/backend/c_statements.cpp:452](../src/backend/c_statements.cpp#L452) — `line_mark`, `forward_marks`, and how `CWriter::write` turns marks into newlines or `#line`.
- [src/sema/check_expr.cpp:1148](../src/sema/check_expr.cpp#L1148) — `matrix_operator_type`, its `by_matrix` and `by_vector`, and `hold_matrix_operand`.
- [src/sema/check_defer.cpp:79](../src/sema/check_defer.cpp#L79) — the precedent for testing a declaration statement's storage.
- [src/sema/types.cpp:1395](../src/sema/types.cpp#L1395) — `c_prelude`, and its `#ifdef __SIZEOF_INT128__`, the prelude's existing conditional.
- [src/sema/types.cpp:1119](../src/sema/types.cpp#L1119) — `stored_lanes` and `vector_spelling`, which `paired_text` calls.
- [lib/std/string/search.x86_64.cove:45](../lib/std/string/search.x86_64.cove#L45) — std's precedent for choosing code by the C compiler's macros.
- [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md) — the Lowering bullet this plan extends.
- [plans/implemented/matrix-types.md](implemented/matrix-types.md) — the lowering this builds on.

---

## Non-Goals

- **`w * a`, a vector times a matrix.** Paired rows lose with AVX2 for every shape but `float<2,2>`, so `w * a` keeps its gathered rows.[^row-vector]
- **A target class per Arm or RISC-V core.** The halved order would shorten the chain on Neoverse N1, but it loses throughput on Cortex-A76 and SiFive X280, and C's macros do not name the core. Both architectures keep today's order.
- **Pairs of 64 bytes and AVX-512's 16 lanes.** On x86-64, a `double<3>` or `double<4>` matrix's 4-column sums take the halved form, and a paired 64-byte form measured the same as that. With `-march=x86-64-v4`, the 8-lane form already takes 1.30 ns for `float<4,4>`, against cglm's 1.53, and Zen 4 runs 512-bit operations as two 256-bit halves.
- **The checker's temporaries.** The paired form could read each operand once, but the temporaries stay, so the checker's rules and spec 7.17's evaluation-once text do not change.
- **GCC.** `__builtin_shufflevector` is clang's, and Cove compiles with clang only.

---

## Addendum: Measurements

All runs were on an AMD Ryzen 9 7900 under WSL2 with the repo's clang 20 (`llvm-config-20 --bindir`), on 2026-12-18.

The throughput harness held 1,024 independent operand pairs of each shape in static arrays and ran `r[k] = f(a[k], b[k])` over them repeatedly. An empty `asm volatile` with a memory clobber ended each pass. The latency harness ran `x = f(a[i & 1023], x)` a million times, so each product waits for the last. Each figure is the best of 7 to 9 passes, in ns per operation. A repeat run moved single figures by up to 0.3 ns, even between identical code, and the repeats of the outliers agreed with the rows below.

The printed C came from `paired_text` and the changed column loop themselves, compiled against stand-ins for the helpers they call, inside the prelude's macros.

**The orders, throughput / latency** (`S` today's columns, `T` halved, `P` paired; `P` forced on where its macro would not choose it):

| Operation | Flags | `S` | `T` | `P` | Chosen |
| --- | --- | --- | --- | --- | --- |
| `float<4,4> * float<4,4>` | `-O2` | 2.74 / 2.97 | 2.71 / 2.75 | 3.37 / 3.49 | `T` |
| | `-O2 -mavx` | 2.15 / 2.62 | 2.17 / 2.21 | 1.88 / 2.74 | `P` |
| | `-O2 -march=x86-64-v3` | 2.09 / 3.24 | 2.16 / 2.36 | 1.29 / 3.45 | `P` |
| | `-O0` | 7.59 / 13.52 | 7.71 / 13.33 | 22.87 / 31.92 | `S` |
| `double<4,4> * double<4,4>` | `-O2` | 4.89 / 3.49 | 4.64 / 2.56 | 4.45 / 3.78 | `T` |
| | `-O2 -mavx` | 3.74 / 3.10 | 2.65 / 2.80 | 2.61 / 3.44 | `T` |
| | `-O2 -march=x86-64-v3` | 2.42 / 4.48 | 2.42 / 3.16 | 2.41 / 4.25 | `T` |
| | `-O0` | 11.32 / 13.14 | 11.14 / 13.22 | 36.45 / 39.04 | `S` |
| `float<4,4> * float<4>` | `-O2` | 0.70 / 2.59 | 0.69 / 2.20 | 0.69 / 2.38 | `T` |
| | `-O2 -mavx` | 0.82 / 2.70 | 0.82 / 2.24 | 0.69 / 3.50 | `P` |
| | `-O2 -march=x86-64-v3` | 0.82 / 3.27 | 0.82 / 2.39 | 0.61 / 3.57 | `P` |
| | `-O0` | 2.38 / 7.98 | 2.40 / 7.69 | — | `S` |
| `double<4,4> * double<4>` | `-O2` | 1.28 / 2.97 | 1.32 / 2.56 | 1.27 / 2.62 | `T` |
| | `-O2 -mavx` | 1.18 / 3.16 | 1.18 / 2.86 | 1.18 / 2.90 | `T` |
| | `-O2 -march=x86-64-v3` | 1.18 / 4.06 | 1.18 / 3.17 | 1.18 / 3.18 | `T` |

The 64-byte `P` for `double<4,4>` matches `T` at best, so `paired_text` leaves it out. `P` with each column halved inside took 1.81 ns for `float<4,4>` with `-march=x86-64-v3`, against 1.34, so `P` keeps the columns' order.

**AArch64 and RISC-V 64, by `llvm-mca`** (block reciprocal throughput in cycles / cycles for one run, at `-O2` with `-mcpu`):

| Core | `m * v`, `float<4,4>`: `S` | `T` | `a * b`, `float<4,4>`: `S` | `T` |
| --- | --- | --- | --- | --- |
| Neoverse N1 | 3.5 / 25 | 3.5 / 21 | 10 / 28 | 12 / 26 |
| Cortex-A76 | 5.0 / 30 | 6.0 / 29 | 16 / 39 | 20 / 46 |
| SiFive U74 (rv64gc) | 24 / 54 | 24 / 59 | 72 / 187 | 86 / 228 |
| SiFive X280 (rv64gcv) | 9 / 43 | 10 / 45 | 32 / 95 | 40 / 122 |

The `double` and other `float` shapes follow the same pattern. `T` loses throughput on three of the four cores for `a * b`, and on two for `m * v`, so both architectures keep `S`.

**Every shape, throughput before → after**, the forms each build chooses:

| `a * b` | `-O2` (SSE2) | `-O2 -mavx` | `-O2 -march=x86-64-v3` |
| --- | --- | --- | --- |
| `float<2,2> * float<2,2>` | 0.75 → 0.50 | 0.72 → 0.41 | 0.63 → 0.39 |
| `float<2,2> * float<4,2>` | 1.39 → 0.80 | 1.41 → 0.63 | 1.18 → 0.61 |
| `float<2,3> * float<2,2>` | 0.71 → 0.70 | 0.62 → 0.64 | 0.58 → 0.49 |
| `float<2,4> * float<4,2>` | 1.21 → 1.20 | 1.19 → 1.04 | 1.02 → 0.78 |
| `float<3,2> * float<3,3>` | 1.60 → 1.29 | 1.33 → 0.96 | 1.30 → 0.93 |
| `float<3,3> * float<3,3>` | 1.48 → 1.48 | 1.35 → 1.03 | 1.32 → 0.97 |
| `float<3,4> * float<4,3>` | 1.99 → 1.98 | 1.70 → 1.11 | 1.69 → 1.09 |
| `float<4,2> * float<4,4>` | 3.03 → 1.65 | 2.38 → 1.39 | 2.10 → 1.19 |
| `float<4,3> * float<3,4>` | 2.15 → 2.18 | 1.75 → 1.26 | 1.67 → 1.17 |
| `float<4,4> * float<2,4>` | 1.43 → 1.42 | 1.26 → 0.80 | 1.21 → 0.79 |
| `float<4,4> * float<4,4>` | 2.75 → 2.85 | 2.17 → 1.39 | 2.09 → 1.28 |
| `double<2,2> * double<2,2>` | 0.70 → 0.71 | 0.70 → 0.59 | 0.84 → 0.60 |
| `double<4,2> * double<4,4>` | 2.87 → 2.83 | 2.22 → 1.78 | 2.13 → 1.81 |
| `double<4,4> * double<4,4>` | 4.60 → 4.69 | 2.55 → 2.49 | 2.42 → 2.41 |

The other shapes follow their rows. With `-march=x86-64-v3`, every `float` product is 15–48% faster, and every `double<2>`-column product 6–15%. The SSE2 column's 4-column rows are `T`: as fast in throughput, with the shorter chains above. In repeat runs, `float<4,4>` read 2.76 → 2.73, 2.85 → 2.84 and 2.87 → 2.86. The `-mavx` column's `float<2,3>` and `float<2,4>` times `float<2,2>` read 0.63 → 0.64 to 0.65 in three runs, a tie.

| `m * v` | `-O2` (SSE2) | `-O2 -mavx` | `-O2 -march=x86-64-v3` |
| --- | --- | --- | --- |
| `float<2,2> * float<2>` | 0.40 → 0.40 | 0.40 → 0.28 | 0.30 → 0.23 |
| `float<2,4> * float<2>` | 0.40 → 0.40 | 0.40 → 0.41 | 0.35 → 0.35 |
| `float<3,2> * float<3>` | 0.63 → 0.57 | 0.61 → 0.45 | 0.61 → 0.43 |
| `float<3,4> * float<3>` | 0.52 → 0.52 | 0.63 → 0.56 | 0.62 → 0.51 |
| `float<4,2> * float<4>` | 0.78 → 0.48 | 0.82 → 0.47 | 0.80 → 0.36 |
| `float<4,4> * float<4>` | 0.68 → 0.68 | 0.82 → 0.64 | 0.82 → 0.59 |
| `double<2,2> * double<2>` | 0.40 → 0.41 | 0.42 → 0.39 | 0.40 → 0.40 |
| `double<4,2> * double<4>` | 0.71 → 0.71 | 0.82 → 0.69 | 0.81 → 0.69 |
| `double<4,4> * double<4>` | 1.23 → 1.23 | 1.45 → 1.45 | 1.18 → 1.18 |

**Other forms tried:**

| Form | Measured | Kept |
| --- | --- | --- |
| `w * a` in pairs of rows, `-march=x86-64-v3` | `float<4,4>` 1.20 → 1.86, `float<3,3>` 0.76 → 1.15, `float<2,2>` 0.44 → 0.31; SSE2 `float<4,4>` 1.48 → 1.64 | the gathered rows |
| `b`'s pair as `__builtin_shufflevector(b.c[k], b.c[k + 1], …)` | `float<4,4>` 2.06 with `-march=x86-64-v3` | the union read |
| the paired result as shuffled halves, not a union | 12 KB of C per 4×4 product; 100 of them compile in 0.32 s at `-O2` | the union |
| a `static inline` helper per product | 10.1 ns at `-O0` against 8.2 | the printed forms |

**Instructions** in each function when it is not inlined, before → after if the paired form were compiled there:

| Target | `float<2,2>` product | `float<4,2> * float<4,4>` | `float<4,4>` product | `float<2,2> * float<2>` |
| --- | --- | --- | --- | --- |
| x86-64 `-O2` (SSE2) | 14 → 13 | 70 → 44 | 70 → 70 | 7 → 7 |
| x86-64 `-march=x86-64-v3` | 10 → 8 | 42 → 28 | 42 → 27 | 5 → 6 |
| AArch64 `-O2` | 6 → 13 | 21 → 31 | 21 → 21 | 4 → 6 |
| RISC-V 64 `-O2` (rv64gc) | 33 → 33 | 73 → 73 | 139 → 139 | 20 → 22 |
| RISC-V 64 `-O2 -march=rv64gcv` | 20 → 26 | 67 → 58 | 48 → 57 | 12 → 19 |

**Compile time and size**, for 100 `float<4,4>` products in one file: 40 KB of C before and 337 KB after. Both compile in 0.08 s at `-O0`. At `-O2 -march=x86-64-v3`, the file takes 0.12 s before and 0.14 s after.

**The probe through Cove**, for step 11: `bench::Bench` over 1,024 operand pairs. Today's compiler gives 8,354 ns per pass for `a * b` with no flags (8.2 ns per product), 3,008 at `-O2` (2.94) and 2,329 with `-march=x86-64-v3` (2.27). For `m * v` it gives 2,501, 741 and 896 (2.44, 0.72 and 0.87).

```cove
// product.cove — a matrix product and a matrix times a vector over 1,024 independent operands a pass, timed by
// std::bench; change `Mat`, `Vec`, `COLUMNS` and `ROWS` together for another shape.
import std::bench;
import std::libc::stdlib;

typedef float<4,4> Mat;
typedef float<4> Vec;
constexpr int COLUMNS = 4;
constexpr int ROWS = 4;

static Mat left[1024];
static Mat right[1024];
static Mat products[1024];
static Vec vectors[1024];
static Vec images[1024];

float random(void) {
    return (float)stdlib::rand() / (float)stdlib::RAND_MAX;
}

int main(void) {
    for (int k = 0; k < 1024; k++) {
        for (int c = 0; c < COLUMNS; c++) {
            vectors[k][c] = random();

            for (int r = 0; r < ROWS; r++) {
                left[k][c][r] = random();
                right[k][c][r] = random();
            }
        }
    }

    bench::Bench run = bench::start("a * b, 1,024 pairs");

    for (size_t n = run.next(); n > 0; n = run.next()) {
        for (size_t i = 0; i < n; i++) {
            for (int k = 0; k < 1024; k++) {
                products[k] = left[k] * right[k];
            }

            bench::keep(products);
        }
    }

    bench::Bench mv = bench::start("m * v, 1,024 pairs");

    for (size_t n = mv.next(); n > 0; n = mv.next()) {
        for (size_t i = 0; i < n; i++) {
            for (int k = 0; k < 1024; k++) {
                images[k] = left[k] * vectors[k];
            }

            bench::keep(images);
        }
    }

    return 0;
}
```

Run it as a single file, with the flags before the file: `cove run --cflag -O2 --cflag -march=x86-64-v3 product.cove`. A single file has no `--release`.

---

## Notes

[^metric]: Batches of independent products, such as many model matrices or many vertices, are the common case and the case cglm's kernel is built for. A chain of dependent products, such as a transform hierarchy, is the second case. On x86-64, the halved order matches today's order in throughput and shortens the chain by 7 to 29%, so it wins without a trade-off. The paired form trades the other way: with AVX it computes `float<4,4>` products 38% faster in a batch, but a chain of them takes 3.45 ns against 2.36 halved, because the paired form adds every product's terms in a row. The throughput-first rule keeps the paired form there.

[^general-rule]: The other mechanism was a prelude macro per shape. The 27 `float` products, the 9 `double<2>`-column products and the matrix-times-vector shapes would each need their own text: about 45 macros of 5 to 15 lines, so 300 or more lines of fixed C. The printer would still need a call per shape. `paired_text` writes every shape from one loop in 57 lines, so it is the smaller mechanism. A third macro for AVX2 alone would keep two `float` products off the paired form with AVX but not AVX2, where they tie (0.63 against 0.64 ns), so it was dropped. Every x86-64 processor has SSE2.

[^union-read]: Written as `__builtin_shufflevector(b.c[k], b.c[k + 1], i, i, i, i, i + 4, …)`, clang built each spread lane from two `vbroadcastss` and a `vinsertf128`, and the 4×4 product took 2.06 ns, no gain. A pointer cast to a 32-byte vector type would also load 256 bits. But a pointer cast needs the operand's address, which a `register` variable does not have, and it raises an aliasing question that the union avoids. The result is written through a union rather than as a compound literal of shuffled halves, because the halves' text was 12 KB per 4×4 product, and 100 such products took 0.32 s to compile at `-O2` against 0.14 with the union.

[^pair-order]: cglm's kernel pairs column `i` with column `i + 1` in swapped halves (`_mm256_permute2f128_ps`), which costs a lane swap per pair. Repeating `a`'s column in both halves costs a `vbroadcastf128` from memory, which is a load. Inside the paired `a * b`, each column keeps the order `i = 0, 1, …`. A paired form with each column halved took 1.81 ns for `float<4,4>` against 1.34 with `-march=x86-64-v3`. The paired `m * v` keeps two of `m`'s columns in one register for the whole sum, so it needs half the multiplies and one add of halves at the end.

[^constant-probe]: Probed with today's `cove build` and the paired text patched in. `constexpr Mat4 a = …; Mat4 g = a * a;` at file scope and `static int s = sizeof(a * a);` both compile and run today, and so does `static M s = a * a;` inside a function. With the paired form, each fails with "initializer element is not a compile-time constant". `int n[sizeof(a * a) / 4];` inside a function compiles with both forms. The halved form is plain arithmetic, so clang folds it like today's columns.

[^row-vector]: `w * a` gathers row `i` from lane `i` of each column. Paired, two rows share a vector and one multiply, but the gathers then cost more shuffles. With `-march=x86-64-v3`, `float<4,4>` went from 1.20 to 1.86 ns, `float<3,3>` from 0.76 to 1.15, `float<4,2>` from 0.76 to 1.18 and `float<3,4>` from 1.02 to 1.50. Only `float<2,2>` gained: 0.44 to 0.31, and with SSE2 0.56 to 0.42. With SSE2, `float<4,4>` lost, 1.48 to 1.64. One shape's gain does not pay for a third branch in `paired_text`.

---

## Implementation Notes

- **As planned.** Every snippet went in as `## Internal Structure` gives it. The one addition is a blank line before `paired_text`'s `return`, which the code conventions ask for. Size against `f9b60984`: 83 added code lines in `src/` (budget 86) and 143 added lines in all (budget 145); 8 lines removed. The round-1 fixes below added 3 of those lines and 2 of the removed ones, all comment. The greps of `## Verification` matched the emitted C as written, with no change.
- **Beyond the plan's checks.** A probe of all 54 products and 18 matrix-times-vector shapes, with small integer operands, printed the same output as the old compiler, under `-pedantic-errors -Werror -Wall -Wextra`, with no flags, `-O2`, `-O2 -mavx`, `-O2 -march=x86-64-v3` and `-O2 -march=x86-64-v4`. Its C, without std, compiled with the same flags for AArch64 and RISC-V 64 (`rv64gc` and `rv64gcv`) at `-O0` and `-O2`.
- **Benchmark (step 11).** The Addendum's probe through Cove, best of three runs each, in ns per product (ns per pass ÷ 1,024), on the Ryzen 9 7900 under WSL2 with clang 20, 2026-12-18. Before is the main tree's `build/release/cove` (`main` at the start point's sources), after this branch's `make PROFILE=release`. The runs held the shared heavy lock, so no other build or test ran; the 1-minute load average read 6.6 at the start, falling to 5.0, after the release build that ran just before them under the same lock.

    | Probe | Flags | Before | After | Plan's after |
    | --- | --- | --- | --- | --- |
    | `float<4,4> * float<4,4>` | none | 7.63 | 7.85 | — |
    | | `-O2` | 2.96 | 2.86 | 2.85 |
    | | `-O2 -march=x86-64-v3` | 2.19 | 1.37 | 1.28 |
    | `float<4,4> * float<4>` | none | 2.21 | 2.25 | — |
    | | `-O2` | 0.72 | 0.72 | 0.68 |
    | | `-O2 -march=x86-64-v3` | 0.86 | 0.63 | 0.59 |
    | `double<4,4> * double<4,4>` | `-O2 -march=x86-64-v3` | 2.50 | 2.51 | 2.41 |
    | `double<4,4> * double<4>` | `-O2 -march=x86-64-v3` | 1.19 | 1.23 | 1.18 |

    Every "after" figure is within 15% of the plan's (the largest gap is 7%, for `float<4,4>` with `-march=x86-64-v3`), so the rationale's Cost and the ssot line keep the plan's numbers. The `-O0` rows take today's columns in both builds; their 3% gap is run-to-run noise. `double<4,4> * double<4>` repeats read 1,263, 1,259 and 1,265 ns per pass after against 1,264, 1,262 and 1,219 before: the halved form against today's columns, which the plan measured as a tie in throughput, with one fast "before" run.
- **Audit round 1.** Its one BLOCKING finding: the run test printed only `ab[3]` and `ba[0]`, so the high half of a 3-row pair (lanes from `i + across`, read back through the result union with a padding lane) and the odd last column of `b * a` (`shuffle(last, last, …)`) had no lane the expected output pinned. Fix: the run test prints every lane of `ab` and `ba` on a new last line of `expected.txt`, its values worked out by hand from the operands (column `k` of `ab` is `a`'s column `k`, and of `ab[3]` their sum; column `k` of `ba` is lanes 0 to 2 of `a`'s column `k` plus its lane 3). The invariant: every path of `paired_text` has a lane in `expected.txt`, which the debug run, the `--release` run and the `-march=x86-64-v3` run of the project test all compare. Readers of `expected.txt` are `tests/run.sh` and `test_matrix_types.sh`, which compare whole files, so a line added last changes no earlier comparison. The code was already right, so the test passed at once; it fails if either path reads a wrong lane. With it, three advisories that were slips of the text, not of the code: `c_prelude`'s doc comment rewrapped to 120 columns, the comma after "typedefs" in its declaration's comment in `types.h`, and `ARCHITECTURE.md` naming `cove_x86__` and `cove_avx__` where it names `PRODUCT_FORMS`, since the macros' names came only later in the item.
- **Audit advisories not acted on**, left as the plan has them, since each is the plan's text or design and none makes an answer wrong: the checker's `Expr::pairable` and the printer's `Instances::in_static_initializer` encode "C wants a constant" twice (the checker's also covers file scope outside an initializer, such as `sizeof` in an array length, which the printer's flag does not); the paired `m * v` prints its sum four times, which clang merges at `-O2` and `-O0` never compiles; the docs' "measured fastest" also covers shapes the plan measured as ties in throughput with no chain measured, `float<2,2>` and `float<2,4>` times a vector at `-O2` and with `-mavx`, and `float<2,3> * float<2,2>` with `-mavx`; and a 4-column halved sum stays inside the `cove_x86__` second argument of a 16-byte pair, where it is never taken. Audit round 2 closed round 1's finding with no new one.
- **Audit round 3 (final).** Its one BLOCKING finding, origin original: nothing tested that a block-scope `constexpr` initializer is not paired, so dropping `STORAGE_CONSTEXPR` from the checker's mask would pass every test while such a product failed to compile in any build with AVX. put to the user (answered below): the audit skill sends a final round's original finding to the user, and its cap of three rounds was reached — chose to add the test anyway, without a fourth round, because it adds no code, only a declaration, a printed lane and a grep, and a missing test is what the run's rules would have me fix. The run test declares `constexpr Mat4 folded = STEP * STEP;` and prints `folded[3].x` (3, worked out by hand: `STEP`'s columns 0, 1 and 2 times 1, 2 and 3, plus column 3) at the end of the line that prints the other constants, and the project test greps its columns form. The invariant: each storage bit of the mask has a declaration in the run test whose C would not compile if the bit were dropped (`thread_local` needs none, since at block scope it comes with `static`, and at file scope `_statement` is null). The `cove_avx__((` count stays 9. Advisories left: the project test's `-march=x86-64-v3` run checks only `avx2` and `fma` in `/proc/cpuinfo`, as the plan gives it, where `tests/run.sh` checks the level's whole flag list; `STORAGE_THREAD_LOCAL` in the mask is redundant, as above, and kept as `check_defer.cpp`'s precedent has it; and the two union texts resemble `slice_union_text`, which takes semantic types and has no array member.
- **User answer, 2026-12-19.** The constexpr test added after the audit's third round is accepted without a fourth round.
