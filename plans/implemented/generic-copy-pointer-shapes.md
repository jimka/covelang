---
depends-on: [std-math-slow-rows]
---

# Matrix and Vector Pointer Conversions in Generic Copies — Implementation Plan

## Overview

Two shape rules for conversions now hold in generic copies too. Spec 7.17's rule says a pointer to a matrix converts only to and from a pointer to its own type, or to and from `void *` one level deep. Spec 7.11's rule says a vector converts only to a vector of its lane count, also behind pointers. Today, with `void zero<T>(T *p) { float *f = p; *f = 0; }`, the use `zero<float<4,4>>(&m)` passes Cove's checker. Only clang warns, inside the generated copy, naming the prelude's struct (`cove_float_x4x4__ *`). The same holds for `void narrow<T>(T *p) { Vec3 *q = p; }` used as `narrow<Vec4>(&v)`. Spec 8.4's copy check misses both because it judges qualifiers only. After this change each use is Cove's error, in the form spec 8.4 already gives a copy that breaks a need: an error at the use and a note at the line in the body.

```text
main.cove:20:5: error: 'main::zero<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)
main.cove:2:16: note: 'main::zero<float<4,4>>' converts here
main.cove:21:5: error: 'main::narrow<float<4>>' cannot be copied: it converts a 'float<4> *' to a 'float<3> *', and a vector converts only to a vector of its lane count (spec 7.11)
main.cove:7:15: note: 'main::narrow<float<4>>' converts here
```

One new member function, `shape_rule`, decides both rules, in the body and again in each copy. It takes over the matrix block of `Checker::check_conversion` ([src/sema/check_expr.cpp:372](../src/sema/check_expr.cpp#L372)) and the lane-count test of `check_type_parameter_conversion` ([src/sema/check_expr.cpp:325](../src/sema/check_expr.cpp#L325)). It answers which rule a conversion breaks, or that a type parameter behind a pointer decides. A generic body records each undecided conversion as a `CopyNeed` ([src/sema/check_internal.h:262](../src/sema/check_internal.h#L262)). `broken_need` ([src/sema/check_copies.cpp:197](../src/sema/check_copies.cpp#L197)) puts the copy's type arguments into both types and asks `shape_rule` again. The diagnostics tests `matrix_types` and `vector_types` get the new cases. Spec 7.11, 7.17 and 8.4, the generics rationale, `ARCHITECTURE.md` and the ssot files record the rules. The branch starts from `feature/std-math-slow-rows` (`3090840b`), the tip of the unmerged chain that holds `matrix-pointer-shapes`, whose matrix block this plan moves.

**Budget:** at most 60 lines of code added to `src/`, and at most 96 added lines counting comments and blank lines (the Verification formula). About 22 of the code lines are the matrix block and the lane-count test moving into `shape_rule` unchanged, so `src/` grows by at most 50 lines in all (`git diff --numstat`: added minus removed).[^budget]

---

## Architecture Decisions

### The user's decisions (2026-12-19)

1. Spec 7.17's matrix rule is checked in generic copies. A `T *` whose argument is a matrix, converted to `float *` in a generic body, is Cove's error with the 7.17 message, at the right place in the copy, following the convention generic copies already have, instead of clang's warning naming the prelude struct.
2. Spec 7.11's lane-count rule is checked in generic copies too. A `T *` whose argument is `float<4>`, converted to `float<3> *` in a generic body, gets the same copy error, ending `(spec 7.11)`.

### One function decides both rules, in the body and in each copy

`shape_rule(target, value)` holds both rules. `check_type_parameter_conversion` asks it for the lane-count error, `check_conversion` for the matrix error and for whether to record a need, and `broken_need` for each copy with the copy's type arguments put into both types. So the body and its copies are judged by the same code.[^precedent]

### What `shape_rule` answers

It returns `enum class ShapeRule : uint8_t { None, Undecided, Matrix, Vector }`. It first takes off the pointer and array levels both types share (`to` and `from` are what is left), noting whether any of them was an array. Then it follows each side's own pointers and arrays (`held`).

| Case, in this order | Answer |
| --- | --- |
| `void *` one level deep, a type Cove cannot tell, or `to == from` | `None` |
| a matrix held on either side, and neither `to` nor `from` is a type parameter | `Matrix` |
| `to` and `from` both vectors of different lane counts, and no shared level was an array | `Vector` |
| a type parameter held on either side, past at least one shared level | `Undecided` |
| anything else | `None` |

With `T *p`, `T **pp`, `float *f` and `Vec3`, `Vec4` for `float<3>`, `float<4>`:

| Body | Answer | Why |
| --- | --- | --- |
| `float *g = p;` | `Undecided` | `T` decides: fine for `float`, an error for `float<4,4>` |
| `T *q = f;` | `Undecided` | the reverse direction |
| `Vec3 *q = p;` | `Undecided` | fine for `float<3>`, an error for `float<4>` |
| `void **v = pp;` | `Undecided` | an error for `float<4,4>`: `void *` only one level deep |
| `void *v = p;` | `None` | `void *` one level deep takes any argument |
| `const T *c = p;` | `None` | `to == from` once qualifiers are off |
| `float<4,4> *w = pp;` | `Matrix` | the left side holds a matrix and the right side a pointer, whatever `T` is, so the body reports it, as today |
| `Vec4 *w = &v3;` with `Vec3 v3` | `Vector` | as today |
| `Vec4 (*a)[2] = &arr;` with `Vec3 arr[2]` | `None` | spec 7.11 looks through pointers only; the C compiler's, as today |
| `T x = 1.0f;` | `None` | depth 0: spec 8.4's own rule reports it in `check_type_parameter_conversion` |

The answers match today's two rules except the `Undecided` rows, which today pass silently.[^order]

### A conversion need is a `CopyNeed` with a `value`

`CopyNeed` gets a field `const SemType *value = nullptr`. A need with a `value` has no `param`. It stands for "convert `value` to `target` as if by assignment". `check_conversion` records one for each `Undecided` answer. `broken_need` judges it first, before it looks up `param`.[^need-shape]

### The copy's message: spec 8.4's form with the rule's clause

The error and its notes follow spec 8.4's convention for copies: an error at the use, a `through '<copy>', used here` note for each copy on the way, and `'<copy>' converts here` at the conversion in the body. The clause after `it` is `converts a '<value>' to a '<target>', and ` followed by the rule:

| Rule | Clause ending |
| --- | --- |
| `Matrix` | `a matrix converts only to and from its own type (spec 7.17)`, the constant `MATRIX_CONVERSION_RULE`, which the body's error uses too |
| `Vector` | `a vector converts only to a vector of its lane count (spec 7.11)`, the body's wording without its hint to spread or swizzle, which a single copy cannot act on |

`<value>` and `<target>` are the two types with the copy's arguments put in. `broken_need`'s clause now ends with its own spec reference. The two existing clauses get ` (spec 8.4)`, and `check_copies_of` stops adding it, so their messages do not change.[^message]

### A qualifier need on the same conversion is reported first

`float *f = p;` with `T *p` records spec 8.4's qualifier need in `check_type_parameter_conversion` and then the shape need in `check_conversion`. `check_copies_of` reports the first broken need, so `zero<const float<4,4>>(&m)` gets the existing "discards its qualifiers" error, and nothing new. Both are true; one error per use is spec 8.4's rule.

---

## Internal Structure

No public API changes. The new declarations, all in `src/sema/check_internal.h`; `value` goes last in `CopyNeed`, so the positional `CopyNeed{&param, target, to_self, loc}` of `note_copy_need` still builds:

```cpp
/** The reason spec 7.17 gives where a matrix meets another type in a conversion, ending a message. */
inline constexpr const char *MATRIX_CONVERSION_RULE = "a matrix converts only to and from its own type (spec 7.17)";

/** The shape rule a conversion breaks: none, one a type parameter decides (spec 8.4), spec 7.17's or spec 7.11's. */
enum class ShapeRule : uint8_t { None, Undecided, Matrix, Vector };

struct CopyNeed {
    const TypeParam *param = nullptr;
    const SemType *target = nullptr;
    bool to_self = false;
    Loc loc;
    const SemType *value = nullptr;
};

// class Checker, beside check_type_parameter_conversion:
ShapeRule shape_rule(const SemType *target, const SemType *value);
```

---

## Implementation

`shape_rule`, placed in `src/sema/check_expr.cpp` just before `check_type_parameter_conversion`'s doc comment (line 298), since both callers follow it. The loop and `held` are today's lines 375–392, with the names `to` and `from` and the `arrays` flag added:

```cpp
/**
 * The shape rule converting `value` to `target` as if by assignment breaks. Vector: a vector converts only to a vector
 * of its lane count, also behind as many pointers as both types have (spec 7.11). Matrix: a matrix converts only to and
 * from its own type, also behind as many pointers and arrays as both types have, qualifiers aside, or behind more on
 * either side, as `int *` from `float<4,4> **` or `float<4,4> (*)[2]`, one level of pointer converting to and from
 * `void *` (spec 7.17). Undecided where a type parameter behind a pointer decides, which each copy judges again (spec
 * 8.4); None otherwise, also for a type Cove cannot tell and for a type parameter itself, which spec 8.4 judges.
 */
ShapeRule Checker::shape_rule(const SemType *target, const SemType *value) {
    const SemType *to = _types.without_quals(target);
    const SemType *from = _types.without_quals(_types.decayed(value));
    int depth = 0;
    bool arrays = false;  // spec 7.11 looks through pointers only

    while (to->kind == from->kind && (to->kind == SemKind::Pointer || to->kind == SemKind::Array)) {
        arrays = arrays || to->kind == SemKind::Array;
        to = _types.without_quals(to->base);
        from = _types.without_quals(from->base);
        depth++;
    }

    // Past the levels both share, what a side's own pointers and arrays hold.
    auto held = [depth](const SemType *type) {
        while (depth > 0 && (type->kind == SemKind::Pointer || type->kind == SemKind::Array)) {
            type = type->base;
        }

        return type;
    };

    bool exempt = (is_void(to) && depth <= 1) || (is_void(from) && depth == 1) || is_unknown(to) || is_unknown(from);
    bool param = held(to)->kind == SemKind::Param || held(from)->kind == SemKind::Param;
    bool matrix = held(to)->kind == SemKind::Matrix || held(from)->kind == SemKind::Matrix;
    bool lanes = to->kind == SemKind::Vector && from->kind == SemKind::Vector && to->lanes != from->lanes && !arrays;

    if (exempt || to == from) {
        return ShapeRule::None;
    }

    if (matrix && to->kind != SemKind::Param && from->kind != SemKind::Param) {
        return ShapeRule::Matrix;
    }

    if (lanes) {
        return ShapeRule::Vector;
    }

    return param && depth > 0 ? ShapeRule::Undecided : ShapeRule::None;
}
```

In `check_type_parameter_conversion`, the pointer loop and the vector test, lines 325–334, become one test; the `error` call inside is unchanged:

```cpp
    if (shape_rule(target, value) == ShapeRule::Vector) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': a vector " +
                       "converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle " +
                       "it (spec 7.11)");
    }
```

`check_conversion`'s matrix block, lines 372–404, becomes:

```cpp
    ShapeRule rule = shape_rule(target, value);

    // A type parameter behind a pointer decides the shape rules, so each copy judges them again (spec 8.4).
    if (rule == ShapeRule::Undecided) {
        _copy_facts[_function].needs.push_back(CopyNeed{.target = target, .loc = loc, .value = value});
    }

    if (rule == ShapeRule::Matrix) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': " +
                       MATRIX_CONVERSION_RULE);

        return true;
    }
```

`broken_need`'s new first branch, in `src/sema/check_copies.cpp`, before `auto bound = substitution.find(need.param);`:

```cpp
    if (need.value != nullptr) {
        const SemType *target = _types.substitute(need.target, substitution);
        const SemType *value = _types.substitute(need.value, substitution);
        ShapeRule rule = shape_rule(target, value);
        std::string types = "converts a '" + describe_type(value) + "' to a '" + describe_type(target) + "', and ";

        return rule == ShapeRule::Matrix   ? types + MATRIX_CONVERSION_RULE
               : rule == ShapeRule::Vector ? types + "a vector converts only to a vector of its lane count (spec 7.11)"
                                           : "";
    }
```

`value` is stored as `check_conversion` received it, before decay, so the copy's message spells an array as the body's error does (`'float<4,4>[2]'`). `shape_rule` decays it itself.

---

## Ordered Implementation Steps

1. **`src/sema/check_internal.h`: the constant and the enum.** After `is_unknown` (lines 245–248), add a blank line, then `MATRIX_CONVERSION_RULE` and `ShapeRule`, each with its doc comment and a blank line between, as in Internal Structure. Check: `awk 'length > 120' src/sema/check_internal.h` prints nothing new.

2. **`src/sema/check_internal.h`: `CopyNeed`.** Add `const SemType *value = nullptr;` as the last field, after `Loc loc;`. Rewrite the doc comment (lines 257–261) to:

    ```cpp
    /**
     * What a generic body needs of the argument of `param` (spec 8.4): with no `target` and not `to_self`, a modifiable
     * type, since the body assigns to a value holding it; else no qualifier the pointee of `target`, the pointer type a
     * `T *` converts to, lacks, or with `to_self` no qualifier, as for a bound's `Self *`. With `value`, and no `param`,
     * that converting `value` to `target` as if by assignment keeps spec 7.11's and 7.17's rules (Checker::shape_rule).
     */
    ```

    Check: `grep -n 'CopyNeed{&param, target, to_self, loc}' src/sema/check_copies.cpp` still matches line 74, unchanged.

3. **`src/sema/check_internal.h`: the declaration.** Add `ShapeRule shape_rule(const SemType *target, const SemType *value);` on the line before `void check_type_parameter_conversion(…);` (line 474).

4. **`src/sema/check_expr.cpp`: `shape_rule`.** Add the function from Implementation, followed by a blank line, before `check_type_parameter_conversion`'s doc comment (line 298).

5. **`src/sema/check_expr.cpp`: `check_type_parameter_conversion`.** Replace lines 325–334, the `while` loop over pointers and the `if` on two vectors, with the block from Implementation. Keep `to` and `from`, which `param_pointer` still reads. In its doc comment, change `or when both are vectors of different lane counts, also behind as many pointers (spec 7.11)` to `or when shape_rule finds two vectors of different lane counts (spec 7.11)`, and rewrap to 120 columns.

6. **`src/sema/check_expr.cpp`: `check_conversion`.** Replace lines 372–404, from the comment `// A matrix converts only to and from its own type, …` through the `}` after `return true;`, with the block from Implementation. Keep the blank line before `bool judged`. In the doc comment (lines 357–364), replace `a matrix only to and from its own type, also behind pointers, where one level converts to and from `void *` (spec 7.17)` with `spec 7.17's matrix rule (shape_rule), leaving a conversion a type parameter decides to each copy (spec 8.4)`, and rewrap to 120 columns. Check: `grep -c 'to_matrix' src/sema/check_expr.cpp` prints 0.

7. **`src/sema/check_copies.cpp`: the spec reference moves into the clause.**
    - In `check_copies_of`, lines 144–145: drop `+ " (spec 8.4)"`, so the call reads `error(root.loc, "'" + copy_spelling(_types, steps[0].copy) + "' cannot be copied: it " + broken);` on one line.
    - In `broken_need`, append ` (spec 8.4)` to both existing clauses: `"', which " + why + " (spec 8.4)"` (line 209) and `"', which discards its qualifiers (spec 8.4)"` (line 218).
    - Rewrite the doc comment at line 196 to `/** What `need` finds wrong with its argument in `substitution`, as the clause after "it" with its spec reference; empty when nothing is. */`, wrapped to 120 columns.
    - Check: `tests/diagnostics/const_type_arguments/expected.txt` and `tests/errors/const_type_argument_sort/expect` need no change (step 12 runs them).

8. **`src/sema/check_copies.cpp`: the conversion need.** Add the branch from Implementation as the first statement of `broken_need`, followed by a blank line. Check: `make PROFILE=release` and `make` build without warnings.

9. **`tests/diagnostics/matrix_types/main.cove`: the matrix cases.** In line 3, the file's header comment, change `casts from and to a matrix and brace lists.` to `casts from and to a matrix, brace lists and pointer conversions in generic copies.`, keeping it one line, so no later line moves. Append to the end of the file (it ends at line 125), so the new lines are 126–168:

    ```cove

    /** A `T *` converted to a `float *`, which a matrix argument cannot take (spec 8.4, 7.17). */
    void zero<T>(T *p) {
        float *f = p;
        *f = 0;
    }

    /** A `float *` converted to a `T *`. */
    T *from_floats<T>(float *f) {
        return f;
    }

    /** A `T **` converted to a `void **`, which a matrix argument cannot take. */
    void hide<T>(T **pp) {
        void **v = pp;
        (void)v;
    }

    /** A conversion no argument can make allowed, reported in the body only. */
    void deep<T>(T **pp) {
        float<4,4> *wrong = pp;
        (void)wrong;
    }

    /** A copy that makes `zero`'s copy for its own argument. */
    void zero_through<T>(T *p) {
        zero<T>(p);
    }

    /** Uses whose copies keep spec 7.17's rule or break it. */
    void copies(float<4,4> *m, float<4,4> **pm, float *x) {
        zero<float<4,4>>(m);
        zero(m);
        zero<float>(x);
        zero<const float<4,4>>(m);
        (void)from_floats<float<4,4>>(x);
        (void)from_floats<float>(x);
        hide<float<4,4>>(pm);
        deep<float<4,4>>(pm);
        (void)generic<float>(x);
        (void)generic<float<4,4>>(m);
        zero_through<float<4,4>>(m);
    }
    ```

    Check: `sed -n '129p;135p;140p;146p;152p;157p;165p;167p' tests/diagnostics/matrix_types/main.cove` prints `float *f = p;`, `return f;`, `void **v = pp;`, `float<4,4> *wrong = pp;`, `zero<T>(p);`, `zero<float<4,4>>(m);`, `(void)generic<float>(x);` and `zero_through<float<4,4>>(m);`.

10. **`tests/diagnostics/matrix_types/expected.txt`: the matrix lines.** Append, after the current last line (`main.cove:124:15: …`):

    ```text
    main.cove:146:25: error: cannot convert 'T * *' to 'float<4,4> *': a matrix converts only to and from its own type (spec 7.17)
    main.cove:157:5: error: 'main::zero<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:129:16: note: 'main::zero<float<4,4>>' converts here
    main.cove:158:5: error: 'main::zero<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:129:16: note: 'main::zero<float<4,4>>' converts here
    main.cove:160:5: error: 'main::zero<const float<4,4>>' cannot be copied: it converts a 'const float<4,4> *' to a 'float *', which discards its qualifiers (spec 8.4)
    main.cove:129:16: note: 'main::zero<const float<4,4>>' converts here
    main.cove:161:11: error: 'main::from_floats<float<4,4>>' cannot be copied: it converts a 'float *' to a 'float<4,4> *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:135:12: note: 'main::from_floats<float<4,4>>' converts here
    main.cove:163:5: error: 'main::hide<float<4,4>>' cannot be copied: it converts a 'float<4,4> * *' to a 'void * *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:140:16: note: 'main::hide<float<4,4>>' converts here
    main.cove:165:11: error: 'main::generic<float>' cannot be copied: it converts a 'float *' to a 'float<4,4> *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:109:21: note: 'main::generic<float>' converts here
    main.cove:167:5: error: 'main::zero_through<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)
    main.cove:152:5: note: through 'main::zero<float<4,4>>', used here
    main.cove:129:16: note: 'main::zero<float<4,4>>' converts here
    ```

    The body's error (line 146) comes before the copies' errors, which `check_copy_needs` reports after every body. Lines 159, 162, 164 and 166 add nothing.

11. **`tests/diagnostics/vector_types/`: the vector cases.** In `main.cove` line 2, the header comment, change `operators, conversions, subscripts,` to `operators, conversions, also in generic copies, subscripts,`, keeping it one line. Append to the end of `main.cove` (it ends at line 98), so the new lines are 99–110:

    ```cove

    /** A `T *` converted to a `Vec3 *`, which a vector of another lane count cannot take (spec 8.4, 7.11). */
    void narrow<T>(T *p) {
        Vec3 *q = p;
        (void)q;
    }

    /** Uses whose copies keep spec 7.11's rule or break it. */
    void narrow_copies(Vec4 *v, Vec3 *w) {
        narrow<Vec4>(v);
        narrow(w);
    }
    ```

    Append to `expected.txt`, after its last line (`main.cove:97:14: …`):

    ```text
    main.cove:108:5: error: 'main::narrow<float<4>>' cannot be copied: it converts a 'float<4> *' to a 'float<3> *', and a vector converts only to a vector of its lane count (spec 7.11)
    main.cove:102:15: note: 'main::narrow<float<4>>' converts here
    ```

    Line 109, `narrow(w)` with `T` inferred as `float<3>`, adds nothing. Check: `sed -n '102p;108p' tests/diagnostics/vector_types/main.cove` prints `Vec3 *q = p;` and `narrow<Vec4>(v);`.

12. **Run the affected checks** with the release build, as `check_diagnostic` and `check_error` in `tests/run.sh` (lines 383–419) run them, each under the heavy lock, with `S=/tmp/claude-1000/s/900594461387/scratchpad` or any scratch directory:

    ```sh
    for name in matrix_types vector_types const_type_arguments generics_bodies type_argument_inference sub_slices; do
        d=tests/diagnostics/$name/
        flock $S/heavy.lock build/release/cove emit "$d/main.cove" -d $S/out 2>&1 >/dev/null |
            grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | sed "s|^$d||" | diff - "$d/expected.txt" && echo "ok $name"
    done
    flock $S/heavy.lock build/release/cove emit tests/errors/const_type_argument_sort/main.cove -d $S/out 2>&1 >/dev/null |
        grep -qF -- "$(cat tests/errors/const_type_argument_sort/expect)" && echo "ok const_type_argument_sort"
    ```

    Each prints its `ok` line. Only the expected files of `matrix_types` and `vector_types` changed (steps 10 and 11).

13. **`docs/spec/7-11-vector-types.md`: Conversions** (line 42). After `The rule holds through pointers too: `Vec4 *q = &p;` is an error.`, add: `In a generic body, a conversion that a type parameter behind a pointer decides, such as `Vec3 *q = p;` with a `T *p`, is judged in each copy with its type arguments put in, and an error is reported at the use that makes the copy (8.4).`

14. **`docs/spec/7-17-matrix-types.md`: Conversions.** At the end of the **Conversions** bullet, after `… as for a structure (7.1, C23 6.5.5).`, add: `In a generic body, a conversion that a type parameter behind a pointer decides, such as `float *f = p;` with a `T *p`, is judged in each copy with its type arguments put in, and an error is reported at the use that makes the copy (8.4).`

15. **`docs/spec/8-generics.md`: section 8.4.**
    - Line 152: change `Conversions through pointers and in brace lists are left to the C compiler.` to `Conversions through pointers and in brace lists are left to the C compiler, apart from what a copy needs by spec 7.11 and 7.17 (below).`
    - In the table under **What a body needs of its arguments** (lines 156–160), add a row after the `free(p)` row:

        `| `float *f = p;`, `T *q = f;` with `float *f`, `void **v = &p;`, `float<3> *w = p;`: a conversion as if by assignment whose types hold a type parameter behind a pointer | an argument with which the conversion keeps spec 7.11's and 7.17's rules: a vector converts only to a vector of its lane count, a matrix only to and from its own type, and to and from `void *` one level deep |`

    - Line 172: add `void zero<T>(T *p) { float *f = p; *f = 0; }` and `void narrow<T>(T *p) { float<3> *q = p; (void)q; }` to the list of functions, before `and struct C { const int k; }`.
    - In the table after it (lines 174–178), add three rows: `| `zero<float>(&x)` | allowed: a `float *` to a `float *` |`, `| `zero<float<4,4>>(&m)` | an error: `'main::zero<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)` |` and `| `narrow<float<4>>(&v)` | an error: `… it converts a 'float<4> *' to a 'float<3> *', and a vector converts only to a vector of its lane count (spec 7.11)` |`.

16. **`docs/rationale/generics.md`: the list of needs** (lines 136–138). Add a fourth bullet after the `const`-qualifier one: `- a conversion that spec 7.11 and 7.17 allow for a vector or a matrix, where a type parameter behind a pointer decides it, such as `float *f = p;` with a `T *p`;`. In the next paragraph, after its first sentence, add: `A vector or matrix argument a conversion cannot take is reported the same way, where clang would warn inside the copy, for a matrix naming the prelude's struct.`

17. **`ARCHITECTURE.md`, item 4 (Type checker).**
    - In the vector sentence, change `` `check_type_parameter_conversion` also rejects converting between vectors of different lane counts, also through pointers `` to `` `check_type_parameter_conversion` also rejects converting between vectors of different lane counts, also through pointers (`shape_rule`) ``.
    - In the matrix sentence, change `` `check_conversion` any conversion but to the same type, also behind as many pointers and arrays as both types have, qualifiers aside, or behind more on either side, a pointer to a matrix to and from `void *` apart `` to `` `check_conversion` any conversion but to the same type (`shape_rule`), also behind as many pointers and arrays as both types have, qualifiers aside, or behind more on either side, a pointer to a matrix to and from `void *` apart ``.
    - In the sentence on copy needs, change `` (`CopyNeed`: `note_assigned` from `assign_type`, the pointer rule of `check_type_parameter_conversion`, `note_self_pointers` from `bound_method_call_type`) `` to `` (`CopyNeed`: `note_assigned` from `assign_type`, the pointer rule of `check_type_parameter_conversion`, `note_self_pointers` from `bound_method_call_type`, and a conversion `shape_rule` answers Undecided for in `check_conversion`, `CopyNeed::value`, which `broken_need` asks `shape_rule` again with the copy's arguments put in, for spec 7.11's and 7.17's rules) ``.

18. **`.agents/ssot/matrix-types.md`.**
    - Under Decisions, after the 2026-12-19 paragraph (line 22), add: `User decisions of 2026-12-19, implemented by plan `generic-copy-pointer-shapes`: spec 7.17's pointer rule holds in generic copies too. A conversion that a type parameter behind a pointer decides, such as `float *f = p;` with a `T *p` whose argument is a matrix, is Cove's error with the 7.17 message, reported as spec 8.4 reports a copy that breaks a need: at the use, with a note at the conversion in the body. Before, clang only warned and named the prelude's struct. The user then widened the plan to spec 7.11's lane-count rule ([Vector types](vector-types.md)).`
    - Under Plan choices, after the `matrix-pointer-shapes` paragraph, add: `Plan choices of `plans/implemented/generic-copy-pointer-shapes.md`, not the user's and open to change: one function, `shape_rule`, judges the matrix and vector rules in the body and in each copy; it answers Undecided only where a type parameter behind at least one shared pointer or array level decides, and a conversion no argument can make allowed, such as `float<4,4> *` from a `T **`, stays the body's error; the copy's clause is `converts a '<value>' to a '<target>', and a matrix converts only to and from its own type (spec 7.17)`, each of `broken_need`'s clauses carrying its own spec reference; a qualifier need recorded for the same conversion is reported first.`
    - In Known gaps, line 48, change `Three pointer conversions are left to the C compiler, whose warning names the prelude's struct, `cove_float_x4x4__`: a pointer that drops a qualifier; in a generic copy, a `T *` whose T is a matrix converted to `float *`, since spec 8.4's copy check judges qualifiers only (a later plan checks the rule in generic copies, user decision 2026-12-19); and an argument of a function-like C macro.` to `Two pointer conversions are left to the C compiler, whose warning names the prelude's struct, `cove_float_x4x4__`: a pointer that drops a qualifier, and an argument of a function-like C macro, also a `T *` one in a generic body.` Keep the line's last sentence.

19. **`.agents/ssot/vector-types.md`.**
    - Under Decisions, after the last paragraph, add: `User decision of 2026-12-19, widening plan `generic-copy-pointer-shapes`: spec 7.11's lane-count rule holds in generic copies too. A `T *` whose argument is `float<4>`, converted to `float<3> *` in a generic body, is Cove's error at the use that makes the copy, ending `(spec 7.11)`, as spec 8.4 reports a copy that breaks a need, instead of clang's warning.`
    - Under Plan choices, after the last paragraph, add: `Plan choices of `plans/implemented/generic-copy-pointer-shapes.md`, not the user's and open to change: the lane-count test moved into `shape_rule`, beside the matrix rule, still through pointers only, so an array level between them leaves the conversion to the C compiler as before; the copy's clause is `a vector converts only to a vector of its lane count (spec 7.11)`, without the body message's hint to spread or swizzle.`

20. **`.agents/ssot/generics.md`.** Under Plan choices, after the `type-argument-inference` paragraph, add: `Plan choices from plan `generic-copy-pointer-shapes`, not the user's and open to change (2026-12-19): a fourth need, a conversion as if by assignment whose spec 7.11 or 7.17 answer a type parameter behind a pointer decides, recorded as `CopyNeed::value` with no `param` and judged by the same `shape_rule` with the copy's arguments put in; its clause ends with the rule's reference, `(spec 7.11)` or `(spec 7.17)`, the other clauses `(spec 8.4)`; a `T *` given to an `[[exact]]` parameter calls only `check_type_parameter_conversion`, so it records no shape need.`

21. **`.agents/ssot/README.md`.** In the Matrix types line (line 72), change `a pointer only to and from a pointer to its own type or `void *`;` to `a pointer only to and from a pointer to its own type or `void *`, also in generic copies;`. In the Vector types line (line 71), change `3 lanes stored as 4;` to `3 lanes stored as 4; lane counts agree in conversions, behind pointers and in generic copies;`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `tests/diagnostics/matrix_types/main.cove` |
| Modify | `tests/diagnostics/matrix_types/expected.txt` |
| Modify | `tests/diagnostics/vector_types/main.cove` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `docs/spec/7-11-vector-types.md` |
| Modify | `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/matrix-types.md` |
| Modify | `.agents/ssot/vector-types.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

These use the functions of steps 9 and 11, plus `generic<T>` of the existing matrix test (`float<4,4> *m = t;` at line 109). "Copy error" means `'<copy>' cannot be copied: it converts a '<value>' to a '<target>', and <rule>` at the use, followed by `'<copy>' converts here` at the conversion in the body, `<rule>` being the matrix or vector clause of the message decision.

| # | Use | Result | Test |
| --- | --- | --- | --- |
| 1 | `zero<float<4,4>>(m);` | matrix copy error, `'float<4,4> *'` to `'float *'`, note at line 129 | diagnostics |
| 2 | `zero(m);`, `T` inferred | the same error: an inferred call is checked as its explicit form | diagnostics |
| 3 | `zero<float>(x);` | nothing: `float *` to `float *` | diagnostics |
| 4 | `zero<const float<4,4>>(m);` | the existing qualifier error, `'const float<4,4> *'` to `'float *'`, `which discards its qualifiers (spec 8.4)`; no matrix error | diagnostics |
| 5 | `(void)from_floats<float<4,4>>(x);` | matrix copy error, `'float *'` to `'float<4,4> *'`, note at the `return` value | diagnostics |
| 6 | `(void)from_floats<float>(x);` | nothing | diagnostics |
| 7 | `hide<float<4,4>>(pm);` | matrix copy error, `'float<4,4> * *'` to `'void * *'` | diagnostics |
| 8 | the body of `deep`, `float<4,4> *wrong = pp;` with `T **pp` | the body's error `cannot convert 'T * *' to 'float<4,4> *': …`, as today | diagnostics |
| 9 | `deep<float<4,4>>(pm);` | nothing more: a conversion the body reports records no need | diagnostics |
| 10 | `(void)generic<float>(x);` | matrix copy error, `'float *'` to `'float<4,4> *'`, note at line 109: the first broken need of two | diagnostics |
| 11 | `(void)generic<float<4,4>>(m);` | nothing | diagnostics |
| 12 | `zero_through<float<4,4>>(m);`, whose copy makes `zero`'s | matrix copy error at the use, a `through 'main::zero<float<4,4>>', used here` note at line 152, then the note at line 129 | diagnostics |
| 13 | `narrow<Vec4>(v);` | vector copy error, `'float<4> *'` to `'float<3> *'`, ending `(spec 7.11)`, note at line 102 | diagnostics |
| 14 | `narrow(w);`, `T` inferred as `float<3>` | nothing | diagnostics |
| 15 | every existing line of `matrix_types`, `vector_types` (the body's vector errors at lines 39, 50 and 71 included) and `const_type_arguments` | unchanged, text included | diagnostics |
| 16 | `void *v = p;` in a body, used with a matrix argument | nothing: `void *` one level deep | by hand (Verification) |

---

## Verification

- `make PROFILE=release` and `make` (debug_checked) build without warnings, each under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`, and `make lint` finds nothing.
- **Size:** `git diff 3090840b -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 60 (code), and `git diff 3090840b -- src | grep '^+' | grep -v '^+++' | wc -l` at most 96 (all lines). `git diff --numstat 3090840b -- src | awk '{ a += $1; r += $2 } END { print a - r }'` prints at most 50. `git diff --stat 3090840b -- src` names only the three files of the table.
- **The affected tests**, without `make test`: step 12's commands print seven `ok` lines.
- **Case 16 by hand:** a scratch `main.cove` with `void any<T>(T *p) { void *v = p; (void)v; }` and `any<float<4,4>>(&m)` gives no diagnostic from `build/release/cove emit`.
- **std:** `make test` (through the user's guard, run by the user) passes: the new need can break only for a type argument that is or holds a vector or matrix behind pointers, and such a copy's conversion is one clang already warns about, which the strict C flags of std's tests would have failed. If a std test fails with the new copy error, std relied on clang's warning: report it in the plan's Implementation Notes rather than adding a cast silently.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- `docs/spec/7-11-vector-types.md` and `docs/spec/7-17-matrix-types.md`, Conversions (steps 13–14), and `docs/spec/8-generics.md`, section 8.4 (step 15). No open question of section 9 is touched.
- `docs/rationale/generics.md`, the list of needs (step 16). `docs/rationale/vector-types.md` and `docs/rationale/matrix-types.md` do not cover pointer conversions, so they stay.
- The tour, `docs/from-c.md`'s C-patterns table, the README's feature list, `docs/conventions.md` and `docs/std/` do not cover copy needs or shape rules for pointers, so they stay.
- `ARCHITECTURE.md` and four ssot files (steps 17–21). Nothing under `lib/` changes, so `make api-docs` is not needed.

---

## Potential Challenges

- **Positional `CopyNeed` initializer.** `note_copy_need` builds `CopyNeed{&param, target, to_self, loc}` positionally. Put `value` last, so that line keeps building, and use designated initializers in the new one, in field order (`.target`, `.loc`, `.value`).
- **`shape_rule` runs twice per conversion.** `check_conversion` calls `check_type_parameter_conversion`, which asks it for vectors, then asks it itself for matrices and needs. Each call is a short walk down two types; keep both, since `?:` and `[[exact]]` arguments reach `check_type_parameter_conversion` without `check_conversion`, and must not report matrices there.[^twice]
- **A need outside a function.** `_copy_facts[_function]` with a null `_function` adds an entry no walk reads, as `note_copy_need` already does; no guard is needed.
- **Columns and order in the expected files.** Steps 10 and 11's lines were derived from the existing expected files' spellings and locations, not from a run. The columns count from the four-space indentation of steps 9 and 11. If the compiler prints the copy errors in another order, check that the roots are reported in the order the calls appear, which `_copy_roots` keeps, before changing a line.
- **The branch moves.** `feature/std-math-slow-rows` was at `3090840b` when this plan was written. Before step 4, check that lines 325–334 and 372–404 of `src/sema/check_expr.cpp` still hold the vector test and the matrix block, and lines 196–221 of `src/sema/check_copies.cpp` still hold `broken_need`. If they moved, adjust the line numbers, not the code.

---

## Critical Files

- [src/sema/check_expr.cpp:365](../src/sema/check_expr.cpp#L365): `check_conversion`, with the matrix block at lines 372–404 that moves into `shape_rule`.
- [src/sema/check_expr.cpp:305](../src/sema/check_expr.cpp#L305): `check_type_parameter_conversion`, with the lane-count test at lines 325–334, and the qualifier need for a `T *` (line 322), the precedent for recording a need from a conversion check.
- [src/sema/check_copies.cpp:114](../src/sema/check_copies.cpp#L114): `check_copies_of`, the walk and the message convention; `broken_need` at line 197.
- [src/sema/check_internal.h:262](../src/sema/check_internal.h#L262): `CopyNeed` and `CopyFacts`.
- [tests/diagnostics/const_type_arguments/expected.txt](../tests/diagnostics/const_type_arguments/expected.txt): the existing copy errors, whose text must not change.
- [tests/diagnostics/matrix_types/main.cove](../tests/diagnostics/matrix_types/main.cove), [tests/diagnostics/vector_types/main.cove](../tests/diagnostics/vector_types/main.cove) and their `expected.txt`.
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) (8.4), [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md) and [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md).

---

## Non-Goals

- **Vectors through arrays.** `Vec4 (*)[2]` from `Vec3 (*)[2]` stays the C compiler's, in the body and in copies, as today: spec 7.11's rule looks through pointers only, and the user's decision concerns copies, not that reach.
- **A `T *` in a `?:`, at an `[[exact]]` parameter, or passed to a function-like C macro.** None of them records a shape need, since none goes through `check_conversion` with a type parameter; the `?:` and macro cases are recorded gaps (`.agents/ssot/generics.md`, `.agents/ssot/matrix-types.md`), and step 20 records the `[[exact]]` one.
- **Explicit casts.** `(float *)p` converts with C's meaning in every copy, as spec 7.11, 7.17 and 8.4 say.
- **One error per conversion.** A use whose copy breaks two needs gets the first, as spec 8.4 already rules.

---

## Notes

[^budget]: Estimated from the snippets. `shape_rule` is 33 code lines, 8 doc-comment lines, one comment and 8 blank lines. The new block in `check_conversion` is 9 code lines, one comment and 3 blank lines, and its doc comment rewrap adds about 2 lines. `check_type_parameter_conversion` changes one code line and about 2 doc-comment lines. `check_internal.h` adds 4 code lines (the constant, the enum, the field, the declaration) and about 9 comment and blank lines. `check_copies.cpp` adds 9 code lines in the new branch, 3 changed lines and about 3 blank or comment lines. That is about 59 code lines and 95 in all. The removed matrix block is 33 lines and the removed pointer loop and vector test 5 more, of which about 22 are code; with the changed lines that is about 47 lines removed, so the net growth is about 48. How git pairs the moved lines can lower the added counts, never raise them.

[^precedent]: Searched for how a generic body hands a check to its copies. One mechanism exists: `CopyNeed`, recorded while the body is checked (`note_assigned`, the qualifier rule in `check_type_parameter_conversion` at [src/sema/check_expr.cpp:322](../src/sema/check_expr.cpp#L322), `note_self_pointers`) and judged per copy by `broken_need` during `check_copies_of`'s walk. This plan adds a fourth need to that mechanism rather than a second walk. Running the copy's own C types through `check_conversion` itself was considered and rejected: `check_conversion` also reports C23 6.5.17.2, slices and instance pointers, which spec 8.4 judges in the body already, so it would report them twice, and it writes errors at a location in the body rather than returning an answer. Keeping the lane-count test where it was and adding a second predicate for copies was also considered; one function keeps both rules' walks in one place, and `Undecided` already covers every case where either depends on a type parameter, since a type parameter where the shared pointers end is held on its side.

[^order]: `None` before `Matrix` keeps today's exemptions: `void *` one level deep and an unknown type win over a matrix. `Matrix` needs both `to` and `from` not to be a type parameter, because a type parameter at the end of the shared levels can stand for more pointers or arrays, which change where the comparison stops (`T *` to `void **` with `T` a `float<4,4> *`). A type parameter held past a side's own levels does not move the stop, so a matrix on the other side decides `Matrix` for every argument, which is why `float<4,4> *w = pp;` stays the body's error. `Vector` cannot meet a type parameter, since both `to` and `from` are vectors. The `arrays` flag keeps spec 7.11's reach to pointers, as the old loop, which stopped at the first array, had it. `Undecided` needs at least one shared level, since at depth 0 a type parameter on either side is spec 8.4's own error ("a type parameter converts only to and from itself"), and recording a need there would report it a second time in each copy.

[^need-shape]: Two other shapes were considered. Reusing the qualifier need, judging the rules on its `T *` and `target`, covers only `T *` to a pointer, recorded only when the body drops no qualifier, and misses `T *q = f;`, `void **v = pp;` and `T (*)[2]`. A separate list in `CopyFacts` would need its own loop in `check_copies_of` and its own reporting; one list keeps one walk and one message path.

[^message]: The body's errors say `cannot convert 'A' to 'B': …` with the rule. A copy's error must say which copy and where, so it keeps spec 8.4's frame, `'<copy>' cannot be copied: it …`, and carries the rule and its reference in its clause. Keeping ` (spec 8.4)` appended in `check_copies_of` would end the new messages with two references; moving the reference into each clause keeps the two existing messages identical. The vector clause drops the body's hint, `spread it, as in '(Vec4){ v, 0 }', or swizzle it`: in a copy the conversion is right for other arguments, so the fix is the argument or the generic, not the expression.

[^twice]: Moving the vector error into `check_conversion` was considered, which would ask `shape_rule` once. `branches_type` (`?:`) and `check_exact_argument` call `check_type_parameter_conversion` directly, so they would lose the lane-count error they give today. Reporting matrices from `check_type_parameter_conversion` instead would report a `?:` of two matrix pointers a second time beside `pointer_branches_type`'s C23 6.5.16 error, which the `matrix-pointer-shapes` plan already avoided.

---

## Implementation Notes

- **Start point.** The branch starts from `834ae0cd` (`main` with `matrix-pointer-shapes`, `std-math-slow-rows` and `cove fmt` merged), not `3090840b`, and the sizes are measured against it. `src/` adds 55 code lines and 95 in all, 47 net, within the accepted 60, 96 and 50.
- **Line numbers in `matrix_types`.** The commit `6f7a0caf`, made after the plan was drafted, added one line to `tests/diagnostics/matrix_types/main.cove`, so the file ended at line 126, not 125. Every new line of the test is one further down than steps 9 and 10 and the table in Expected Behaviour say (`zero`'s conversion at line 130, the uses at lines 158–168). The columns, the texts and the order are the plan's, confirmed by the build. `vector_types` is as planned.
- **Rationale.** Step 16's new sentences come after the paragraph's last sentence rather than its first, since that last sentence, "The C compiler would otherwise report it", refers to the first.
- **Area summaries.** The summary lines at the top of `.agents/ssot/matrix-types.md` and `.agents/ssot/vector-types.md` got the same words as their lines in the index, which repeat them.
- **`[[exact]]` parameters (audit round 1).** Non-Goals and step 20 say that a `T *` given to an `[[exact]]` parameter reaches only `check_type_parameter_conversion` and so leaves a gap. It does not: `check_exact_argument` calls that function only for a bare `T`. Invariant: an `[[exact]]` parameter takes a `T *` only as a `T *` or as a `void *`, both allowed for every argument, and the body reports any other pointer type (spec 7.13), so no copy can break spec 7.11 or 7.17 there. `.agents/ssot/generics.md` states this instead of the gap; no code changed.
- **Case 16, by hand.** `void *v = p;` in a generic body, used with a `float<4,4>` and a `float<4>` argument, gives no diagnostic from `build/release/cove emit`. The same run gave the copy error for a generic impl's method, a `T (*)[2]`, a call argument, an assignment and a `T **`.
- **Answered by the user on 2026-12-20: fix it, in a commit of its own after this plan (audit round 2).** The question was: should a `T *` given to an `[[exact]] void *` parameter record spec 8.4's qualifier need? Today `check_exact_argument` accepts it without one, so a `const` argument gets only clang's warning in the copy. The branch did not cause this and does not touch that code. Chose to record it as a known gap in `.agents/ssot/generics.md` rather than fix it here, because it is the older qualifier need, outside this plan; the fix is about 2 to 4 lines in `src/sema/check_exact.cpp` and a diagnostics case.
- **Tests added on the user's answer of 2026-12-20:** `void *v = p;` with a matrix argument, which case 16 checked by hand, and a `T (*)[2]` converted to a `void *` and to a `float *`, in `tests/diagnostics/matrix_types`.
