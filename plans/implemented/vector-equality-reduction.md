# Vector Equality Reduction — Implementation Plan

## Overview

`==` and `!=` on vectors give one `bool` (spec 7.11). The backend lowers them to C's lane mask in a temporary, then ANDs or ORs every lane Cove reads ([src/backend/c_printer.cpp:398](src/backend/c_printer.cpp#L398)). gcc 13 compiles that lane test badly: for a 16-lane mask at `-O2` it stores the mask to the stack once per lane and does 16 byte-wide ANDs, 37 instructions. clang 18 turns the same text into `pmovmskb` and a test.

This plan adds a second test for masks of at least 4 lanes and at most 16 bytes. The second test reads the mask as one integer of its size (`int`, `long` or `int128_t`). A macro in the shared types header's prelude, `COVE_VECTOR_TEST(lanes, whole)`, gives gcc that whole test and every other compiler the lane test. gcc's 16-lane `==` drops from 37 instructions to 9. clang gets the same C as today after preprocessing, so its code cannot change. Every other mask (1, 2 or 3 lanes, or over 16 bytes) keeps today's text exactly. The full measurements are in [Addendum: Measurements](#addendum-measurements).

The change touches the backend's printer, the prelude in [src/backend/emit_c.cpp:49](src/backend/emit_c.cpp#L49), and one function that moves from file scope into `sema/types.h`. The checker, the temporaries and every rule of spec 7.11 stay as they are. **Budget: 25 code lines in `src/`** (about 45 with doc comments and blank lines): 5 prelude lines, 1 declaration, 2 constants, an 8-line helper and about 6 changed lines in `vector_equality_text`. Tests: 3 `printf` lines and 4 typedefs added to `tests/run/vector_types`.

---

## Architecture Decisions

### Two tests in one macro, picked by the C compiler

For a mask that qualifies, the backend prints both tests as the two arguments of `COVE_VECTOR_TEST`. The prelude defines the macro to its second argument (the whole test) under gcc and to its first (the lane test) everywhere else. The preprocessor drops the other argument, so it is never evaluated or compiled.[^why-macro]

This follows two precedents. The lane test is today's `vector_equality_text` unchanged ([src/backend/c_printer.cpp:402](src/backend/c_printer.cpp#L402)). The prelude already chooses by compiler: `COVE_PRE_C23` tests `__clang__` and `__GNUC__` ([src/backend/emit_c.cpp:49](src/backend/emit_c.cpp#L49)).

The macro, added to `PRELUDE` after the `int128_t` typedefs:

```c
#if defined(__GNUC__) && !defined(__clang__) && defined(__SIZEOF_INT128__)
#define COVE_VECTOR_TEST(lanes, whole) (whole)
#else
#define COVE_VECTOR_TEST(lanes, whole) (lanes)
#endif
```

clang also defines `__GNUC__`, which is why `!defined(__clang__)` is needed. The `__SIZEOF_INT128__` test keeps a 16-byte mask compiling on a target without `int128_t`. Cove targets 64-bit platforms only, and all of them have one.

### Which masks get the whole test: at least 4 lanes, at most 16 bytes

The mask is the temporary's type, `expr->temporary_types[VALUE_TEMPORARY]` (spec 7.11: `signed char`, `short`, `int` or `long` lanes). Its size is its lane count times its lane size. A mask gets the whole test when it has at least 4 lanes and at most 16 bytes. The rule admits 7 vector shapes:

| Vector | Mask bytes | Whole test reads it as |
|---|---|---|
| 4 × 1-byte lanes | 4 | `int` |
| 8 × 1-byte, 4 × 2-byte | 8 | `long` |
| 16 × 1-byte, 8 × 2-byte, 4 × `int`, 4 × `float` | 16 | `int128_t` |
| 3 lanes of anything, 2 × `double`, 2 × `float`, 1 lane | — | lane test only |
| 8 × `float`, 32 × 1-byte, any 32- or 64-byte vector | — | lane test only |

Three-lane vectors keep the lane test, so their hidden fourth lane is never read. The 4-lane minimum excludes them along with 1 and 2 lanes.[^thresholds]

### The whole test: `~(S)t == 0` for `==`, `(S)t != 0` for `!=`

Each lane of a mask is -1 (all bits set) or 0. With `S` the integer type from the table above and `t` the mask's temporary:

| Cove | Whole test | True when |
|---|---|---|
| `v == x` | `~(S)t == 0` | every bit of the mask is set, so every lane is -1 |
| `v != x` | `(S)t != 0` | some bit is set, so some lane is -1 |

A cast from a vector to an integer of the same size keeps the bytes, as GNU C defines it. An all-ones or all-zero pattern reads the same in either byte order, so the test does not depend on endianness. The `~ … == 0` form is used rather than `== -1` because it is the form clang compiles as well as the lane test. clang never sees it, but the measurements show it costs gcc nothing.[^eq-form]

### The checker and the temporaries stay as they are

The whole test reads the mask once, so it would not need the temporary. The plan keeps the temporary anyway. As a result the error "a vector operation that needs a temporary is allowed only in a function body", the statement braces and the spec's temporary rules all stay unchanged. gcc and clang compile both forms to the same code.[^keep-temporary]

### `lane_size` moves out of the anonymous namespace

`lane_size` in [src/sema/types.cpp:93](src/sema/types.cpp#L93) gives a lane's bytes. It moves below the anonymous namespace's end ([src/sema/types.cpp:205](src/sema/types.cpp#L205)), and `sema/types.h` declares it beside `stored_lanes`, so the printer can size the mask. Its callers in types.cpp are all after line 205, so none of them moves.

---

## Implementation

The helper and the constants, in the anonymous namespace of `c_printer.cpp`, just above `vector_equality_text`:

```cpp
/** The fewest lanes a mask has for vector_equality_text to also print its whole test: 1 to 3 lanes gain little, and
 *  gcc 13 compiles 2 lanes of 8 bytes worse whole (plans/implemented/vector-equality-reduction.md). */
constexpr size_t WHOLE_TEST_MIN_LANES = 4;

/** The most bytes such a mask has: one SSE or NEON register. gcc 13 without AVX compares a wider vector one lane at
 *  a time once its mask is read whole, which is worse than the lane test. */
constexpr size_t WHOLE_TEST_MAX_BYTES = 16;

/**
 * The integer type that holds the lane mask `mask` whole, `int`, `long` or `int128_t` by its bytes (LP64 sizes, as
 * lane_size's), or empty when the mask has fewer than WHOLE_TEST_MIN_LANES lanes, 3 included, or more than
 * WHOLE_TEST_MAX_BYTES bytes (spec 7.11).
 */
std::string whole_mask_type(const SemType *mask) {
    size_t bytes = static_cast<size_t>(mask->lanes) * lane_size(mask->base->builtin);

    if (mask->lanes < WHOLE_TEST_MIN_LANES || bytes > WHOLE_TEST_MAX_BYTES) {
        return "";
    }

    BuiltinKind kind = bytes == 4 ? BuiltinKind::Int : bytes == 8 ? BuiltinKind::Long : BuiltinKind::Int128;

    return std::string(builtin_spelling(kind));
}
```

`bytes` is 4, 8 or 16 here: 4 lanes of the 1-byte mask are the smallest, and every size is a power of two. `builtin_spelling(BuiltinKind::Int128)` is `int128_t`, the prelude's typedef.

`vector_equality_text` after the change. Only the test at the end is new. The lane string is built as now, with its loop bound read from `mask`:

```cpp
std::string vector_equality_text(const Expr *expr) {
    const SemType *mask = expr->temporary_types[VALUE_TEMPORARY];
    std::string temporary = temporary_name(expr, VALUE_TEMPORARY);
    std::string lanes;

    for (size_t lane = 0; lane < mask->lanes; lane++) {
        lanes += (lane == 0 ? "" : expr->op == "==" ? " & " : " | ") + lane_text(temporary, 0, lane);
    }

    std::string test = "((" + lanes + ") != 0)";
    std::string whole = whole_mask_type(mask);

    if (!whole.empty()) {
        std::string read = "(" + whole + ")" + temporary;
        test = "COVE_VECTOR_TEST((" + lanes + ") != 0, " + (expr->op == "==" ? "~" + read + " == 0" : read + " != 0") +
               ")";
    }

    return "((" + temporary + " = (" + expr_text(expr->lhs) + " " + expr->op + " " + expr_text(expr->rhs) +
           ")), (bool)" + test + ")";
}
```

For a mask without a whole test this prints exactly today's text, `((t = (a == c)), (bool)((t[0] & t[1] & t[2]) != 0))`. Neither argument of the macro has a comma outside parentheses, so each stays one macro argument.

---

## Ordered Implementation Steps

1. **`src/sema/types.cpp`, `src/sema/types.h`: export `lane_size`.** Cut `lane_size` and its doc comment (lines 89–104) and paste them just after `} // namespace` at line 205, before `TypeTable::make`. In `types.h`, after `int stored_lanes(int lanes);` (line 195), add the declaration with a one-line doc comment: `/** The bytes of one lane of builtin \`kind\` (LP64), or 0 if it is no lane type (spec 7.11). */` and `size_t lane_size(BuiltinKind kind);`. Check: `make` builds, and `grep -n "size_t lane_size" src/sema/types.h` matches once.

2. **`src/backend/emit_c.cpp`: add the macro.** Append the five macro lines from the first decision to `PRELUDE`, after the `#endif` that closes `#ifdef __SIZEOF_INT128__` (line 74), so the raw string still ends with `)";`. Add a paragraph to `PRELUDE`'s doc comment (lines 37–47): "`COVE_VECTOR_TEST(lanes, whole)` picks the test of a vector `==` or `!=` (spec 7.11): gcc gets `whole`, the lane mask read as one integer, because for `lanes` it stores the mask to memory once per lane; other compilers get `lanes`, which clang already compiles to one mask move." Check: `cove emit` on any file writes a `cove_types.h` containing `#define COVE_VECTOR_TEST`.

3. **`src/backend/c_printer.cpp`: print the whole test.** Add `WHOLE_TEST_MIN_LANES`, `WHOLE_TEST_MAX_BYTES` and `whole_mask_type` just above `vector_equality_text` (line 398), and replace the body of `vector_equality_text` with the one in [Implementation](#implementation). Update its doc comment to: "`v == w` or `v != w` on vectors (spec 7.11): the lane mask in its temporary, then the lanes Cove reads, joined by `&` for `==` and `|` for `!=`, so a 3-lane vector's fourth lane never decides; for a mask whole_mask_type sizes, that test and the mask read as one integer, in `COVE_VECTOR_TEST`, which picks the second for gcc." Check: `make` passes clang-tidy, and the code lines added in `src/` (`git diff --numstat main -- src/`, minus comments and blanks) are at most 25.

4. **`tests/run/vector_types/main.cove`, `expected.txt`: cover each mask size.** Add the typedefs after `typedef float Vec8 …;` (line 11):

    ```cove
    typedef unsigned char Bytes16 [[vector(16)]];
    typedef unsigned char Bytes8 [[vector(8)]];
    typedef unsigned char Bytes4 [[vector(4)]];
    typedef short Shorts8 [[vector(8)]];
    ```

    Then add the block below just before `return 0;` in `main`. It uses no self-comparison of integer vectors, which gcc's `-Wtautological-compare` rejects under `-Werror`.

    ```cove
    Bytes16 b = { 1, 2, 3 };
    Bytes16 same = b;
    Bytes16 last = b;
    last[15] = 9;
    printf("%d %d %d %d\n", b == same, b == last, b != same, b != last);

    Bytes8 c8 = { 1 };
    Bytes4 c4 = { 1, 2, 3, 4 };
    Shorts8 s8 = { -1, 0, 0, 0, 0, 0, 0, 5 };
    printf("%d %d %d %d %d %d\n", c8 == 0, c8 != 0, c4 == (Bytes4){ 1, 2, 3, 4 }, (c4 & 0x80) == 0,
           s8 == (Shorts8){ -1, 0, 0, 0, 0, 0, 0, 5 }, s8 != (Shorts8){ -1 });

    float zero = 0;
    Vec4 n = { zero / zero, 1, 2, 3 };
    Vec8 e = { 1, 2, 3, 4, 5, 6, 7, 8 };
    printf("%d %d %d %d %d\n", n == n, n != n, (Vec4){ -0.0f } == (Vec4){}, e == e + 0, e != e + 1);
    ```

    Append to `expected.txt`:

    ```text
    1 0 0 1
    0 1 1 1 1 1
    0 1 1 1 1
    ```

    Check: `make test` passes `vector_types`. The existing line `printf("%d %d %d\n", a == c, a != c, v == 9);` stays: its `a` and `c` are 3-lane vectors whose hidden lanes differ (0 and NaN after `a / a * a`), so its `1 0 0` also guards the 3-lane rule.

5. **`docs/spec.md` 7.11, Lowering.** In the `text` block (lines 945–946), keep the `bool e = a == c;` row. Replace the `bool d` row and add a `bool g` row after it:

    ```text
    bool d = v != x;                T t0; bool d = ((t0 = (v != x)), (bool)COVE_VECTOR_TEST((t0[0] | t0[1] | t0[2] | t0[3]) != 0, (int128_t)t0 != 0));
    bool g = v == x;                T t0; bool g = ((t0 = (v == x)), (bool)COVE_VECTOR_TEST((t0[0] & t0[1] & t0[2] & t0[3]) != 0, ~(int128_t)t0 == 0));
    ```

    After the block, before "Why each form is C23-equivalent", add a paragraph: "A mask of at least 4 lanes and at most 16 bytes gets two tests in `COVE_VECTOR_TEST(lanes, whole)`, which the shared types header defines as its second argument for gcc and as its first for other compilers: the whole test reads the mask as one integer of its size, `int`, `long` or `int128_t` (7.10). gcc compiles the lane test with one store to memory per lane and the whole test in a few instructions; clang compiles the lane test to one mask move. Any other mask, such as `a == c` above, gets the lane test alone." At the end of the "Why each form…" paragraph, before the `-Wno-psabi` sentence, add: "A cast of a vector to an integer of its size keeps its bytes, as GNU C defines it; a mask whose lanes are all -1 has every bit set and one whose lanes are all 0 has none, in any byte order, so `~(int128_t)t0 == 0` holds exactly when every lane is equal and `(int128_t)t0 != 0` when some lane differs." Check: `grep -c COVE_VECTOR_TEST docs/spec.md` gives 3 or more.

6. **`docs/rationale.md`, Vector types.** Add to the `cove` block (after `same_xy`, line 565) a function `bool same(Vec4 a, Vec4 b) { return a == b; }`, written over four lines like `same_xy`. Add its lowering to the `c` block after `vectors__same_xy`: `bool vectors__same(vectors__Vec4 a, vectors__Vec4 b) {`, `{ [[maybe_unused]] typeof(int __attribute__((vector_size(4 * sizeof(int))))) t;`, `return ((t = (a == b)), (bool)COVE_VECTOR_TEST((t[0] & t[1] & t[2] & t[3]) != 0, ~(int128_t)t == 0)); }`, `}`, in the layout `same_xy` uses. Replace the last sentence of **Cost** (line 588) with: "`==` costs a reduction over the mask: a few instructions for a mask of up to 16 bytes and 4 or more lanes, which gcc reads as one integer and clang turns into one mask move; with gcc, a wider mask costs a read per lane." Add two bullets to **Not chosen**: "One test for every compiler: reading the mask whole costs clang up to three instructions where it already turns the lane test into one mask move, as for `(b & 0x80) == 0`, and the lane test costs gcc a store per lane." and "Reading a mask over 16 bytes in 8- or 16-byte pieces: gcc without AVX then compares the vectors one lane at a time, which is worse than the lane test." Check: `make test` still compiles `vectors.cove` from the document, and `make docs` builds.

7. **`CLAUDE.md`.** In item 5, replace "and `==` and `!=` as a reduction of the mask (`vector_lanes`, `swizzle_write_text` in `src/backend/c_printer.cpp`)" with "and `==` and `!=` as a reduction of the mask, for a mask of 4 or more lanes and at most 16 bytes inside the prelude's `COVE_VECTOR_TEST` beside the mask read as one integer, which gcc gets (`whole_mask_type`; `vector_lanes`, `swizzle_write_text` in `src/backend/c_printer.cpp`)". In the same item, after "Its prelude declares `int128_t` and `uint128_t` … (spec 7.10).", add "It also defines `COVE_VECTOR_TEST` (spec 7.11)." In the known-gaps paragraph's vector-types sentences, add: "gcc compiles the `==` and `!=` of a vector whose mask is over 16 bytes, or of 2 or 3 lanes, from the lane test, the wide ones with a read from memory per lane". In the Decisions entry "Vector types", append to its plan choices: "a mask of at least 4 lanes and at most 16 bytes also gets a whole test, read as `int`, `long` or `int128_t`, which the prelude's `COVE_VECTOR_TEST` gives gcc while other compilers keep the lane test (`plans/implemented/vector-equality-reduction.md`)". Check: `grep -c COVE_VECTOR_TEST CLAUDE.md` gives 3.

8. **Check the generated code** as listed in [Verification](#verification).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `tests/run/vector_types/main.cove` |
| Modify | `tests/run/vector_types/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

Printed tests, with `Vec4 v, x` (4 × `float`), `Vec3 a, c`, `Vec2 u, w`, `Vec8 e, f` (8 × `float`), `Bytes16 b`, `Bytes8 c8`, `Bytes4 c4, c4b`, `Shorts8 s8, x8` and `t0` the mask's temporary. Check them by reading `cove emit` output (manual, see Verification):

| Cove | Test after `(bool)` |
|---|---|
| `v == x` | `COVE_VECTOR_TEST((t0[0] & t0[1] & t0[2] & t0[3]) != 0, ~(int128_t)t0 == 0)` |
| `v != x` | `COVE_VECTOR_TEST((t0[0] \| t0[1] \| t0[2] \| t0[3]) != 0, (int128_t)t0 != 0)` |
| `b == 0` | `COVE_VECTOR_TEST((t0[0] & … & t0[15]) != 0, ~(int128_t)t0 == 0)` |
| `s8 != x8` | `COVE_VECTOR_TEST((t0[0] \| … \| t0[7]) != 0, (int128_t)t0 != 0)` |
| `c8 == 0` | `COVE_VECTOR_TEST((t0[0] & … & t0[7]) != 0, ~(long)t0 == 0)` |
| `c4 == c4b` | `COVE_VECTOR_TEST((t0[0] & t0[1] & t0[2] & t0[3]) != 0, ~(int)t0 == 0)` |
| `a == c` | `((t0[0] & t0[1] & t0[2]) != 0)`, unchanged |
| `u == w` | `((t0[0] & t0[1]) != 0)`, unchanged |
| `e == f` | `((t0[0] & … & t0[7]) != 0)`, unchanged |

Results at run time, the same under gcc and clang (unit-tested by `tests/run/vector_types`, step 4):

- 16 × 1-byte lanes: equal vectors give `==` 1 and `!=` 0; vectors that differ only in lane 15 give `==` 0 and `!=` 1.
- 8 × 1-byte `{ 1, 0, … }` against 0: `==` 0, `!=` 1. 4 × 1-byte, equal: 1. `(c4 & 0x80) == 0` with small values: 1.
- 8 × `short`, equal: `==` 1. Differing in lane 7 only: `!=` 1.
- 4 × `float` with a NaN lane, compared with itself: `==` 0, `!=` 1. `{ -0.0f }` against `{}`: `==` 1.
- 8 × `float` (32 bytes, lane test only): `e == e + 0` is 1, `e != e + 1` is 1.
- 3 × `float` whose hidden lanes differ: `a == c` stays 1 and `a != c` stays 0. This is the existing line of `vector_types`.

---

## Verification

- `make`: builds with clang-tidy as the error gate.
- `make test`: everything passes, including `vector_types` with the 3 new lines, the documents' whole-file `cove` blocks (rationale's `vectors.cove`) and the strict C flags.
- `make docs`: the site builds with `--strict`.
- Budget: the code lines added to `src/` are at most 25.
- clang unchanged (manual): write this probe to a scratch directory as `probe.cove`, emit it with the compiler from `main` (`/home/jika/cpp/covelang/build/debug_checked/cove emit probe.cove -d old`) and with the new one (`-d new`). Run `clang-18 -std=c2x -O2 -S -Wno-psabi -o - old/probe.c` and the same on `new/probe.c`, and diff the two outputs: they must be identical apart from file names.

    ```cove
    import c "stdint.h";
    import c "string.h";

    typedef uint8_t Bytes16 [[vector(16)]];
    typedef float Vec4 [[vector(4)]];

    bool all_ascii(const uint8_t *p) {
        Bytes16 b;
        memcpy(&b, p, sizeof b);

        return (b & 0x80) == 0;
    }

    bool any_diff(Bytes16 a, Bytes16 b) {
        return a != b;
    }

    bool same(Vec4 a, Vec4 b) {
        return a == b;
    }
    ```

- gcc improved (manual): `gcc-13 -std=c2x -O2 -S -fcf-protection=none -fno-asynchronous-unwind-tables -o - new/probe.c`. `probe__all_ascii`, `probe__any_diff` and `probe__same` each have at most 10 instruction lines including `ret`, and none has an `andb` or `orb`. Under `old/`, `probe__all_ascii` and `probe__any_diff` have 35 or more and `probe__same` has 15.
- clang path at run time (manual): `cove run tests/run/vector_types/main.cove --cc clang-18` with the `STRICT_C` flags of `tests/run.sh` prints `expected.txt`.

---

## Documentation Impact

- `docs/spec.md` 7.11, Lowering: the new rows, the paragraph on `COVE_VECTOR_TEST` and the C23-equivalence sentence (step 5).
- `docs/rationale.md`, Vector types: the `same` example with its lowering, the Cost sentence and two Not chosen bullets (step 6).
- `CLAUDE.md`: item 5, the known gaps and the Decisions entry (step 7).
- No change to `README.md`, `docs/tour.md`, `docs/from-c.md` or `docs/std/`: they say `==` gives one `bool`, which still holds, and none describes its lowering. `docs/from-c.md`'s row for `_mm_movemask_ps(_mm_cmpeq_ps(a, b)) == 0xF` stays correct.

---

## Potential Challenges

- **A comma in a macro argument would split it.** Both tests are built from lane reads, casts and operators with no comma outside parentheses. Keep it that way if the lane text ever changes.
- **clang-tidy's widening check on `mask->lanes * lane_size(…)`.** The `static_cast<size_t>` in the helper avoids it.
- **The rationale's `cove` block is compiled by `make test`.** Write `same` so the whole file still compiles without warnings, like `same_xy`.
- **gcc's `-Wtautological-compare` rejects `x == x` on integer vectors under `-Werror`.** The test block compares copies (`same`, `e + 0`). `n == n` on a float vector is allowed and is the NaN check.

---

## Critical Files

- [src/backend/c_printer.cpp:398](src/backend/c_printer.cpp#L398): `vector_equality_text`, the precedent and the function that changes; `binary_text` at line 415 calls it.
- [src/backend/emit_c.cpp:37](src/backend/emit_c.cpp#L37): `PRELUDE` and its doc comment, with the compiler test `COVE_PRE_C23` as precedent.
- [src/sema/types.cpp:89](src/sema/types.cpp#L89): `lane_size`; [src/sema/types.cpp:345](src/sema/types.cpp#L345): `TypeTable::lane_mask`, which gives the mask its lane types.
- [src/sema/check_expr.cpp:503](src/sema/check_expr.cpp#L503): where the checker holds the mask's temporary (unchanged).
- [docs/spec.md:936](docs/spec.md#L936): 7.11's Lowering bullet.
- `plans/implemented/vector-types.md`: the plan that introduced the reduction.

---

## Non-Goals

- **Masks over 16 bytes.** gcc without AVX keeps compiling these badly (for example 105 instructions for `==` on 32 × 1-byte lanes). Every whole or piecewise read measured made gcc compare the vectors one lane at a time, which is worse. A fix would have to test `__AVX__` or split the vector with shuffles. That is a separate plan if the user wants one.
- **3-lane vectors.** They keep the lane test. Overwriting the hidden lane and then reading the mask whole helped some lane types and hurt others (see the addendum).
- **2-lane vectors.** gcc would gain 1 or 2 instructions on 1-, 2- and 4-byte lanes but loses on 8-byte lanes. The 4-lane minimum keeps the rule to one comparison.
- **gcc on aarch64.** No cross gcc is installed, so it was not measured. The whole test there is 2 lane moves, an AND or OR and a compare, against 16 lane moves and 15 operations for the lane test.
- **Using `__builtin_reduce_and` or other builtins.** gcc 13 does not have them, and clang needs no change.

---

## Addendum: Measurements

Method: each case is a function `bool f(const V *a, const V *b)` whose body is the exact text Cove prints (temporary, assignment, test) for `*a == *b` or `*a != *b`. It is compiled with `-std=c2x -O2 -S -fno-asynchronous-unwind-tables -fcf-protection=none -Wno-psabi`, and the count is its instruction lines, including `ret`. Compilers: gcc 13.3 and clang 18.1 on x86-64, and clang 18 with `--target=aarch64-linux-gnu`. The generator scripts are in `/tmp/claude-1000/-home-jika-cpp-covelang/8c800c35-f77b-4af1-b07a-3b278fa7952d/scratchpad/m/` (`gen5.py` is the chosen lowering), which is temporary.

**gcc 13, x86-64, old → new** (the 7 shapes that change; everything else prints the same C):

| Vector | Read as | `==` -O2 | `!=` -O2 | `==` -O2 -mavx2 | `!=` -O2 -mavx2 |
|---|---|---|---|---|---|
| 4 × 1 byte | `int` | 14 → 7 | 16 → 9 | 12 → 7 | 14 → 9 |
| 8 × 1 byte | `long` | 29 → 7 | 31 → 9 | 20 → 7 | 22 → 9 |
| 16 × 1 byte | `int128_t` | 37 → 9 | 39 → 10 | 35 → 9 | 37 → 10 |
| 4 × `short` | `long` | 12 → 7 | 14 → 9 | 12 → 7 | 14 → 9 |
| 8 × `short` | `int128_t` | 19 → 9 | 21 → 10 | 19 → 9 | 21 → 10 |
| 4 × `int` | `int128_t` | 14 → 9 | 16 → 10 | 11 → 9 | 13 → 10 |
| 4 × `float` | `int128_t` | 15 → 9 | 15 → 8 | 11 → 9 | 11 → 8 |

`-O3` gives the same counts as `-O2`. `-Os` does too, except 4 × `int` (15 → 9, 17 → 10). No case gets worse at any of these levels.

The user's probe `all_ascii` (`(b & 0x80) == 0` on 16 bytes) becomes `movdqu, pcmpeqd, pcmpgtb, movaps, movq, movq, andq, cmpq, sete, ret` under gcc. That is the ~8-instruction form, with the mask stored once and read back as two 8-byte halves, instead of `movhlps` and two `movq` from registers. In a loop over 16 Ki pairs (gcc -O2, this machine), a 16-byte `==` took 4.5 ns per compare with the lane test, 0.67 ns with the `int128_t` read and 0.85 ns with two 64-bit pieces read from registers.

**clang 18, x86-64 and aarch64:** identical C after preprocessing, so identical code. For reference, today's counts for `==`/`!=` are 4/4 (4 or 8 × 1 byte), 6/6 (any 16-byte mask) and 9/9 (32 bytes) on x86-64, and 5/5, 9/8 and 11/10 on aarch64.

**Unchanged, gcc -O2 (`==`/`!=`):** 1 lane 4–7; 2 lanes 7–12; 3 lanes 10–28 (3 × `double` 28/23); 32 bytes 20–163 (32 × 1 byte 105/163, 8 × `float` 63/60, 4 × `double` 35/31); 64 bytes 32–323 (64 × 1 byte 201/323).

**Forms measured and not chosen:**

| Form | Result |
|---|---|
| The whole test for every compiler (no macro) | Plain `a == b` and `a != b`: clang counts equal to the lane test for all 7 shapes. But `(b & 0x80) == 0` on 16 × 1 byte: clang x86-64 5 → 8 (`pmovmskb`+`test` becomes `pcmpeqd`+`movmskps`+`xor`), aarch64 7 → 8 |
| `== -1` instead of `~ … == 0` | Same gcc code. clang 16 × 1 byte `==` 6 → 8 |
| Two 64-bit pieces, `(long x2)t` (the brief's proposal) | gcc ≤ 16 bytes: same counts, in registers. clang 16 × 1 byte `==` 6 → 8, `!=` 6 → 10. Over 16 bytes, gcc without AVX: 32 × 1 byte `==` 105 → 178 |
| `int128_t` pieces over 16 bytes | gcc 32 × 1 byte `==` 105 → 173. clang 9 → 24 |
| 3 lanes: hidden lane set to -1 or 0, then whole | gcc 3 × 1 byte 11 → 8, but 3 × `int` 11 → 14 |

All the chosen forms compile without a diagnostic under `tests/run.sh`'s `STRICT_C` flags with `-pedantic-errors -Werror -Wall -Wextra`, also with `-Wconversion -Wno-sign-conversion` as test builds add, with both gcc 13 and clang 18. A random test (200,000 vector pairs per shape, NaN lanes included) gave the same results as a lane-by-lane check under both compilers.

---

## Notes

[^why-macro]: One C text cannot be best for both compilers. Reading the mask as an integer fixes gcc, but clang then loses track of the fact that each byte of the mask is a copy of its sign bit. For a test such as `(b & 0x80) == 0` it no longer emits `pmovmskb` and `test` (5 instructions → 8 on x86-64, 7 → 8 on aarch64). The brief requires that no case get worse on either compiler, and the macro is the only form measured that meets that for every expression shape: clang compiles exactly today's text. The cost is a longer line of generated C for these masks. The macro form follows the prelude's existing compiler tests.

[^thresholds]: 4 lanes: with fewer, the lane test is at most two reads, and gcc's whole test gains 0 to 2 instructions on 1-, 2- and 4-byte lanes but loses on 8-byte lanes (2 × `long` `==` 10 → 11 or 12, 2 × `double` 8 → 9). Three lanes would need the hidden lane handled, and that measured mixed. 16 bytes: the size of an SSE or NEON register. Over it, gcc without AVX lowers the comparison itself one lane at a time as soon as the mask is reinterpreted, so every whole or piecewise read measured was worse than the lane test. The numbers are in the addendum.

[^eq-form]: `(S)t == -1` and `~(S)t == 0` give gcc the same code. clang compiles `~(S)t == 0` as well as the lane test, and `== -1` two instructions worse. clang only sees the lane test through the macro, so `~ … == 0` matters only if a future change drops the macro. It costs nothing to choose it now.

[^keep-temporary]: Leaving out the temporary for masks with a whole test would let such a `==` appear outside a function body and change where a statement gets braces. Spec 7.11 and CLAUDE.md's gap list would then have to say which vector `==` needs a temporary. The macro also needs the temporary, because its lane argument reads the mask several times. Measured with and without the temporary, gcc and clang produce the same instructions.

## Implementation Notes

- **The test block reuses `vector_types`'s `Vec8 e`.** Step 4's block declares `Vec8 e = { 1, 2, 3, 4, 5, 6, 7, 8 };`, but `main` already declares `e` with that value for `add8(e, e)` and never changes it, so a second declaration would not compile. The block uses the existing `e`; the printed results are the plan's.
- **The run test pins the results, not the lowering.** The new lines print the same with the old lane test and the new whole test, so they passed before the backend changed; they guard the answers of whichever test the C compiler gets.
- **Audit round 1: the lowering is tested, under both compilers.** The plan left the printed tests to a manual check and `tests/project/test_vector_types.sh` out of its Files table, so nothing failed if the whole test, its integer type, its size limits or the macro went missing, and `make test` ran only gcc's branch of the macro. The invariant: every vector `==` and `!=` whose mask has at least 4 lanes and at most 16 bytes prints `COVE_VECTOR_TEST` with the mask read as `int`, `long` or `int128_t`, and every other mask prints the lane test alone. `test_vector_types.sh`, which already greps the lowering of `a == c`, now greps the macro's two definitions in `cove_types.h` and the lowering of `b == same`, `b != same` (`int128_t`), `c8 != 0` (`long`), `(c4 & 0x80) == 0` (`int`) and the 32-byte `e == e + 0` (lane test only), and runs the module with each of `gcc` and `clang` that passes the C23 probe, under `-pedantic-errors -Werror`, as `test_generic_impls.sh` loops over compilers (the probe added after the final audit). The script fails with main's compiler at the first new check and passes with the branch's. Test-only.
- **Size.** The code lines in `src/` grew by about 26 (`git diff main -- src/` without comments, blank lines and the 11 moved lines of `lane_size`), against the budget of 25: the plan's code as written, with the `COVE_VECTOR_TEST` assignment wrapped over two lines.
