---
depends-on: [traits-with-type-parameters]
---

# The Bound `ops::Float` — Implementation Plan

## Overview

`std::ops` gains `trait Float {}`, a bound that only `float` and `double` satisfy. In a generic body over `T: ops::Float`, a `T` is a real floating type: it takes `+ - * /`, their compound assignments, the comparisons, unary `-` and `+`, and casts, with another `T` or a number literal, which becomes a `T`; and `T<4>` is a vector of `T` lanes, `T<4,4>` a matrix of `T` elements. Today `T<4>` is the error "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T'" and `a * b` on a `T` needs `ops::Mul`. This is plan 2 of the lane-type generics redo ([research/lane-type-generics.md](../research/lane-type-generics.md), section 5.2). Line numbers are at e5783633, the tip of `feature/traits-with-type-parameters`.

The work changes no consumer one by one. `is_floating` ([src/sema/types.cpp:110](../src/sema/types.cpp#L110)) answers "is this a real floating type?" for every arithmetic rule of the checker, and it now answers yes for a `T` bounded by `Float`. One table in `reject_type_parameter` lists what the bound adds to a `T`. One helper converts the operand beside a `T` to it. One function, `lane_bytes`, gives a lane's size to every reader. The checker ([src/sema/check_expr.cpp](../src/sema/check_expr.cpp) and its neighbours), the type rules ([src/sema/types.cpp](../src/sema/types.cpp)), the operator-trait table ([src/sema/impls.cpp](../src/sema/impls.cpp)), one parser error and three places of the printer change. The library change is the trait alone; plan 3 writes impls over `T<3>` and plan 4 rewrites `std::math` with it.

**Budget.** `src/`: at most 240 added code lines, counted by the formula in `## Verification`, and at most 200 more added than removed. The estimate is about 200 added and 40 removed ([Addendum: Size](#addendum-size)). With comments and blank lines, at most 380 added lines. `tests/`: at most 420 added lines.

---

## Architecture Decisions

### Six rules change, each answered in one place

| Rule on the base | Readers at e5783633 | New single answer |
|---|---|---|
| A. A real floating type is `float`, `double` or `long double`. | 5 in types.cpp (`holds_integer` :291, `holds_every_value` :320, `promoted` :840, `is_arithmetic` :972, `is_complex` :976), and through `is_arithmetic` 11 more (check_exact.cpp :163, :166, :211; check_expr.cpp :1129, :1280, :1430; collect_impls.cpp :141; impls.cpp :328, :332, :335; types.cpp :861), `promoted` 4 (check_constant.cpp :576, :631; check_expr.cpp :1129, :1224), `common_arithmetic` 7 (check_constant.cpp :634; check_expr.cpp :1168, :1177, :1180, :1230, :1431) | `is_floating(type)`, true also for `is_float_param(type)`: a type parameter with a bound `Float`. `promoted`, `common_arithmetic`, `holds_integer` and `holds_every_value` each get the one case that would read a builtin kind off a `T`. |
| B. A type satisfies a std::ops trait as C defines its operators, a type parameter only through its bounds. | 2: `satisfies` (check_type.cpp:285), `collect_impl`'s operator-trait error (collect_impls.cpp:406) | `satisfies_intrinsically(type, trait)` takes the trait's symbol and answers `Float` too; a type parameter goes through it like any other type. `is_float_trait(trait)` recognizes the trait, beside `find_operator_trait`. |
| C. A generic body may do with a `T` only what works for every type (spec 8.4). | 10 calls of `reject_type_parameter` (check_expr.cpp :256, :756, :1084, :1205, :1347, :1781, :2013, :2154, :2556; check_results.cpp:72); the bounded-operator branch of `binary_type` (:1197) | `FLOAT_OPERATIONS`, a table inside `reject_type_parameter` keyed by the operation's name the callers already pass. No caller changes; `binary_type` sends only a `T` without `Float` to `bounded_operator_type`. |
| D. A type parameter converts only to and from itself (spec 8.4). | `check_type_parameter_conversion` (check_expr.cpp:355), called by `check_conversion` (:411), `branches_type` (:1424) and check_exact.cpp :101, :142 | the same function, which now covers a vector of `T` lanes too; a literal becomes a `T` in `convert_to_item` (:1829), the one place that already retypes a value for its target. `convert_to_float_param` converts the operand beside a `T`, for binary operators, compound assignment and `?:`. |
| E. A lane's size is its builtin's. | 6: `lane_mask` (types.cpp:606), `valid_vector` (:1144), `vector_type` (:1181), `vector_attribute_type` (:1230), `check_cpu_function` (check_inline.cpp:230), `paired_text` (c_printer.cpp:295) | `lane_bytes(const SemType *lane)`: a builtin's size, 8 for a `Float` `T`, else 0. `lane_size(BuiltinKind)` becomes private to types.cpp. |
| F. A matrix's element is the keyword `float` or `double`; the parser rejects a named one. | 4: the parser's fatal error (parse_decl.cpp:1086), `matrix_type` (types.cpp:1198), its callers `lower_vector` (check_type.cpp:63) and `head_type` (lookup.cpp:230); the printer's `base_type_text` (c_printer.cpp:1013) | `matrix_type(types, element, written, problem)` judges the element from its lowered type and its written form: `float`, `double` or a `Float` `T`, and a typedef name is still an error. The parser's error goes. |

The precedent is the operator traits: built-in types satisfy `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div` as C defines them, recognized by module and name (`find_operator_trait`, [src/sema/impls.cpp:308](../src/sema/impls.cpp#L308)), with no impl, and their copies keep C's operator. `Float` is one more such trait, and its copies keep C's operators too.[^precedent]

### A `T` bounded by `Float` is a real floating type

`is_float_param(type)` is true for a type parameter, qualified or not, with a bound whose symbol `is_float_trait`. `is_floating` returns `is_float_param(type)` beside its builtin test, so `is_arithmetic(T)` is true and `is_integer(T)` and `is_complex(T)` stay false. Four functions that read a builtin kind get the `T` case:

| Function | For a `Float` `T` |
|---|---|
| `promoted(T)` | `T`: its floating branch moves above the `kind != Builtin` test |
| `common_arithmetic(T, X)` with `X` arithmetic | `T`, since the checker has already converted `X` to `T` or reported it |
| `holds_integer(T, v)` | as `float`: at most 24 significant bits |
| `holds_every_value(T, float)` | false: its floating clause applies to two builtins only |

No consumer of `is_arithmetic` or `promoted` changes.[^arith-readers]

### Only unqualified `float`, `double` and a `Float` `T` satisfy `Float`

`satisfies_intrinsically(type, trait)` answers `Float` with `type->quals == 0 && is_floating(type)`, `long double` excluded. `satisfies` calls it first with the type as written, and for `Float` stops there: no impl and no other bound meets it. A `Float` `T` satisfies all six operator traits too, as `float` and `double` do, so it can be passed to `sum<U: ops::Add>`.

| Bound | Type argument | Result |
|---|---|---|
| `U: ops::Float` | `float`, `double`, a `Float` `T` | satisfied |
| `U: ops::Float` | `const float` | `'const float' does not satisfy the bound 'Float' of type parameter 'U' of 'half': only 'float' and 'double', unqualified, satisfy it (spec 8.7)` |
| `U: ops::Float` | `int`, `long double`, `float<4>` | the same error, naming the type |
| `U: ops::Add` | a `Float` `T` | satisfied |

`impl ops::Float for P` is an error at collection: `'P' takes no impl of 'Float' from std::ops: only 'float' and 'double' satisfy it (spec 8.8)`.[^quals]

### What the bound adds is one table

`reject_type_parameter` keeps its signature and its ten callers. Inside it, `FLOAT_OPERATIONS` lists the operation names, as callers already spell them, that a `Float` `T` takes: `'+'`, `'-'`, `'*'`, `'/'`, `'=='`, `'!='`, `'<'`, `'<='`, `'>'`, `'>='`, `'+='`, `'-='`, `'*='`, `'/='` and `a cast`. A `Float` `T` passes when the operation is in the table and the other operand is absent (a unary operator), arithmetic, a vector, a matrix or unknown. Anything else is an error:

| With `T: ops::Float`, `T x, y; T *p;` | Result |
|---|---|
| `x * y`, `-x`, `+x`, `x += y`, `x < y`, `(T)n`, `(int)x` | allowed |
| `x % y`, `!x`, `~x`, `x++`, `x && y`, `x << 1`, `if (x)`, `x ? 1 : 2`, `x[0]`, `x()` | `'%' is not available for type parameter 'T'; its bound 'ops::Float' adds '+', '-', '*', '/', their compound assignments, the comparisons, unary '-' and '+', and casts, each with an arithmetic value (spec 8.4)` (the operation's name first) |
| `x + p`, `(T)p` | the same error, for `'+'` and `a cast` |

A `T` without `Float` keeps today's message. `binary_type` sends an operator of the table to `bounded_operator_type` only when a `T` operand lacks `Float`; a `Float` `T` follows C's rules.[^table]

### Beside a `T`, the other operand converts to it, and only a literal becomes one

`convert_to_float_param(a, b, loc)` converts the operand beside a `Float` `T` to that `T` with `convert_value`. `binary_type` calls it after the matrix and vector branches, `assign_type` for a compound assignment to a target that is no vector, and `branches_type` first, so `?:` picks its type after it.

`convert_to_item` turns a number literal into a `T` when the target is a `Float` `T`: the literal, under any parentheses and unary `-` or `+`, and each of those around it take the type `T`. Any other value of another type stays an error of rule D, with a hint:

| Value converted to `T` | Result |
|---|---|
| `0`, `2`, `-1`, `0.5`, `0.1`, `1e10`, `(0.5)`, `0.5f`, `2u` | a `T` |
| `16777217` (25 significant bits) | `the literal '16777217' cannot be a 'T': 'T' may be 'float', which does not hold it exactly (spec 8.4)` |
| `1e300`, `1e-50` | `the literal '1e300' cannot be a 'T': 'T' may be 'float', where it would be infinite or zero (spec 8.4)` |
| `1.0L`, `'a'`, `n`, `k` with `constexpr double k = 0.5;`, `1.0 / 3.0`, `2 * 3` | `cannot convert 'double' to 'T': a type parameter converts only to and from itself; a number literal becomes a 'T' bounded by 'ops::Float', and a cast converts any other arithmetic value, as in '(T)x' (spec 8.4)` |

An integer literal is held when `holds_integer(T, value)`; a floating literal without an `l` suffix when `float_keeps_literal(text)`: its value as a `float` is finite, and nonzero unless the literal is zero.[^literals]

### Strict places judge a literal as `float`

An `[[exact]]` parameter of type `T` and the default of a parameter of type `T` (spec 7.13, 7.15) take a floating literal only when `float` holds it exactly, as `fits_floating` judges for a `float` parameter. `check_exact_argument` reports any other adopted floating literal: `argument 3 is the constant 0.1, which 'float' does not hold exactly, so neither does its parameter of type 'T' in the copy for 'float' (spec 7.13, 8.4)`. Integer literals are already exact when adopted.

### Vectors of `T` lanes

- **Size.** `lane_bytes(T)` is 8, `double`'s, so `T<8>` is the widest vector of `T` lanes and `T<16>` gets the existing size error with `; a 'T' bounded by 'ops::Float' counts as 'double', 8 bytes` before `(spec 7.11)`. A `T` without `Float` gets `; a type parameter is one only with the bound 'ops::Float'` after the lane error.
- **Scalars.** `vector_operator_type` converts a scalar operand to the lane type with `convert_value`, for every lane type: beside `T` lanes a literal becomes a `T`, a `double` is an error, and for builtin lanes nothing changes but that a structure operand is now Cove's error.[^scalar-all]
- **Two vectors.** After the lane-count check, `check_type_parameter_conversion(left, right)` rejects `T<4>` beside `float<4>`.
- **Comparisons.** `==`, `!=`, `<`, `<=`, `>`, `>=` on a vector of `T` lanes are an error: `'<' on 'T<4>' needs a lane mask, of 'int' lanes in the copy for 'float' and 'long' lanes in the copy for 'double', which a generic body cannot name; compare the lanes one by one (spec 7.11, 8.4)`.
- **Conversions.** `check_type_parameter_conversion` treats a vector of `T` lanes as it treats `T`: `T<4> v = fv;` with `float<4> fv` is an error. Two vectors of different lane counts keep `shape_rule`'s message alone.
- **Casts.** A cast between a vector and another type keeps its bytes, so a cast where either side is a vector and either side is a `T` or a vector of `T` lanes needs both sides to be vectors of the same lane with as many stored lanes: `(T<4>)v3` with `T<3> v3` is allowed; `(float<4>)v`, `(T)v`, `(T<4>)fv` and `(T)fv2` are `cannot cast 'float<2>' to 'T': a cast between a vector and another type keeps its bytes, and a 'T' or 'T<N>' has as many as the copy's 'float' or 'double' gives (spec 7.11, 8.4)`.
- **`gnu::vector_size`** on a `T` lane is an error: `'gnu::vector_size' counts bytes, which differ between 'float' and 'double', so it takes no lane type 'T'; write 'T<4>' (spec 7.11)`.
- **Brace lists.** `check_vector_list` checks each item without a target first; a vector item spreads and its lane type must pass `check_type_parameter_conversion` against the target's, and any other item converts to the lane type. So `T<4> w = { v3, 1 };` spreads a `T<3>`.

`%`, `~` and the bitwise operators on `T<N>` stay C's, as on `float<N>` (the recorded vector-types gap), and fail in every copy.

### Matrices of `T` elements

`matrix_type(types, element, written, problem)` reads the counts from `written` and takes an element that is `float`, `double` or a `Float` `T`. A written element that is a typedef name, `written.kind == TypeKind::Named` with no `name.local.type_param`, is an error, as the parser reported it: `a matrix's elements are written 'float' or 'double', or as a type parameter bounded by 'ops::Float', as in 'float<4,4>' or 'T<4,4>'; a typedef names the whole matrix: 'typedef float<4,4> Mat4;' (spec 7.17)`. So `typedef T Real;` gives `Real<4>`, a vector of `T` lanes, but `Real<4,4>` is that error, as `typedef float Real; Real<4,4>` is (user decision: keep the typedef rule). Any other element: `a matrix's elements are 'float', 'double' or a type parameter bounded by 'ops::Float', not 'int' (spec 7.17)`.

`matrix_operator_type` converts a scalar operand to the element type with `convert_value`, so `m * 0.5` takes a `T` in a body and nothing changes for builtin elements.

### Printing

Three places print what a copy needs, each from the copy's argument:

| Place | Change |
|---|---|
| `unconverted_text`, `FloatLiteral` (c_printer.cpp:1298) | a literal whose type is a `T` that the copy binds to `float`, written without `f` or `F`, prints with `f`: `x * 0.5` is `x * 0.5f` in the copy for `float` and `x * 0.5` in the copy for `double` |
| `base_type_text` (c_printer.cpp:1012) | a matrix written with a type parameter element takes its builtin from `active_instances().type_argument(*param)`: `T<2,2>` is `cove_float_x2x2__` and `cove_double_x2x2__` |
| `paired_text` (c_printer.cpp:289) | reads the product's type through `active_instances().substituted(…)` and sizes it with `lane_bytes` |

A vector of `T` lanes needs nothing: `base_type_text` already prints `T` as its argument inside `vector_spelling`.

### Brace lists of `T`

`is_unseen` ([src/sema/check_compose.cpp:116](../src/sema/check_compose.cpp#L116)) is false for a `Float` `T`, so a `T` in a brace list is a scalar that takes one item: `T c[3] = { 1, 0.5, x };` converts each item to `T` and adopts its literals.

### The editor index and tools

Nothing changes. Hover and the index describe types with `describe_type`, which already writes `T`, `T<4>` and `T<2,2>`. `bound_methods` lists `Float`'s methods, of which there are none.

---

## Public API

### Language

```cove
// lib/std/ops.cove
trait Float {}
```

### Compiler

```cpp
// src/sema/impls.h
/** True if `trait` is std::ops' `Float` (spec 8.8). */
bool is_float_trait(const Symbol &trait);

/**
 * True if `type` satisfies the std::ops trait `trait` with no impl (spec 8.8): `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div`
 * as C defines their operators, `Float` for unqualified `float`, `double` and a type parameter bounded by it.
 */
bool satisfies_intrinsically(const SemType *type, const Symbol &trait);   // was (const SemType *, std::string_view)

// src/sema/types.h
/** True for a type parameter with the bound std::ops' `Float`, qualified or not (spec 8.8). */
bool is_float_param(const SemType *type);

/** The bytes of one lane of `lane`: a builtin's LP64 size, 8 for a `Float` `T`, `double`'s, else 0 (spec 7.11). */
size_t lane_bytes(const SemType *lane);                                  // replaces lane_size(BuiltinKind) in the header

const SemType *matrix_type(TypeTable &types, const SemType *element, const Type &written, std::string &problem);
                                                                        // was (…, const std::string &columns, const std::string &rows, …)

// src/sema/check_internal.h
/** The number literal `expr` is, under parentheses and unary `-` or `+`, or null. */
const Expr *adoptable_literal(const Expr *expr);

/** True if `float` keeps the floating literal `text` finite, and nonzero unless it is zero (spec 8.4). */
bool float_keeps_literal(const std::string &text);

// Checker member
void convert_to_float_param(Expr *a, Expr *b, const Loc &loc);
```

---

## Internal Structure

`is_floating` and its new neighbour, in types.cpp, which includes `sema/impls.h`:

```cpp
bool is_float_param(const SemType *type) {
    auto is_float = [](const NamePath &bound) { return bound.sym != nullptr && is_float_trait(*bound.sym); };

    return type->kind == SemKind::Param && std::ranges::any_of(type->param->bounds, is_float);
}

bool is_floating(const SemType *type) {
    return (type->kind == SemKind::Builtin && float_rank(type->builtin) != FloatRank::NotFloating) || is_float_param(type);
}
```

`is_float_trait` shares the module test with `find_operator_trait` through a local `in_std_ops(trait)` in impls.cpp.

`reject_type_parameter`'s new branch, before its error:

```cpp
// The operations C defines on real floating values, which the bound ops::Float adds on a `T` (spec 8.4, 8.8).
constexpr std::array<std::string_view, 15> FLOAT_OPERATIONS = {"'+'",  "'-'",  "'*'",  "'/'",  "'=='", "'!='", "'<'", "'<='",
                                                               "'>'",  "'>='", "'+='", "'-='", "'*='", "'/='", "a cast"};
bool partner = other_of_type == nullptr || is_arithmetic(other_of_type) || is_unknown(other_of_type) ||
               other_of_type->kind == SemKind::Vector || other_of_type->kind == SemKind::Matrix;

if (is_float_param(type) && partner && std::ranges::find(FLOAT_OPERATIONS, what) != FLOAT_OPERATIONS.end()) {
    continue;
}
```

`other_of_type` is the other entry of `{operand, other}` in the loop. The error for a `Float` `T` is the message of the table above; for any other `T` it is today's.

`convert_to_float_param`:

```cpp
void Checker::convert_to_float_param(Expr *a, Expr *b, const Loc &loc) {
    if (is_float_param(a->sem)) {
        convert_value(b, _types.without_quals(a->sem), loc);
    } else if (is_float_param(b->sem)) {
        convert_value(a, _types.without_quals(b->sem), loc);
    }
}
```

`convert_to_item`'s new branch, last in its chain; its early return also lets a `Float` `T` target through (`bool to_float = is_float_param(target);`):

```cpp
} else if (const Expr *literal = to_float ? adoptable_literal(expr) : nullptr; literal != nullptr) {
    std::optional<uint64_t> value = literal->kind == ExprKind::IntLiteral ? integer_literal_value(literal->text) : std::nullopt;
    bool held = literal->kind == ExprKind::IntLiteral
                    ? value.has_value() && holds_integer(target, static_cast<WideInt>(*value))
                    : float_keeps_literal(literal->text);

    if (!held) {
        error(literal->loc, …);   // the two literal messages of the table above
    }

    for (Expr *step = expr;; step = step->lhs) {   // the literal and each parenthesis and sign around it
        step->sem = held ? _types.without_quals(target) : _types.unknown();

        if (step == literal) {
            break;
        }
    }
}
```

`float_keeps_literal` and `fits_floating` share one local helper in check_exact.cpp that drops digit separators and the suffix and returns the suffix, so the literal's digits are read once. `float_keeps_literal` is false for an `l` suffix.

`cast_type`'s new check, before `reject_type_parameter`:

```cpp
// A cast between a vector and another type keeps its bytes; a `T` or a vector of `T` lanes has as many as the copy's
// argument gives (spec 7.11, 8.4).
auto by_param = [](const SemType *t) { return is_float_param(t) || (t->kind == SemKind::Vector && t->base->kind == SemKind::Param); };
bool same_bytes = to->kind == SemKind::Vector && from->kind == SemKind::Vector && to->base == from->base &&
                  stored_lanes(to->lanes) == stored_lanes(from->lanes);
```

with `to` and `from` the cast's type and operand's type without qualifiers, the operand's decayed; the error fires for a `Cast` when either is a vector, either is `by_param`, neither is unknown and not `same_bytes`, and `cast_type` then returns unknown.

---

## Ordered Implementation Steps

1. **`lib/std/ops.cove`.** Add `trait Float {}` after `Div`, with a doc comment in the layout `docs/conventions.md` (Doc comments) gives traits: what it means (only `float` and `double` satisfy it, with no impl; a body over a `T` bounded by it uses `T` as a real floating type, number literals as `T`, `T<N>` and `T<C,R>`) and an `Example:` with `T lerp<T: ops::Float>(T a, T b, T t) { return a + (b - a) * t; }`. Extend the module doc comment's first sentence with `Float`. Check: `grep -n 'trait Float' lib/std/ops.cove`.
2. **`src/sema/impls.cpp`, `impls.h`.** Add `in_std_ops` (anonymous namespace) and `is_float_trait`; make `find_operator_trait` use `in_std_ops`. Change `satisfies_intrinsically` to take `const Symbol &trait`: `Float` first, then `find_operator_trait`, returning false for any other trait; its `arithmetic` becomes `is_arithmetic(type) || type->kind == SemKind::Vector`. Check: `grep -n 'satisfies_intrinsically' src/sema/*.cpp` lists only impls.cpp and check_type.cpp.
3. **`src/sema/types.cpp`, `types.h`.** Include `sema/impls.h`. Add `is_float_param`; extend `is_floating`. Change `holds_integer` (`type->kind != SemKind::Builtin && !is_float_param(type)` returns false; `float`'s significand for a `Float` `T`), `holds_every_value` (floating clause for two builtins), `promoted` (floating branch above the builtin test), `common_arithmetic` (after the arithmetic test: a `Float` `T` on either side returns that `T` without qualifiers). Add `lane_bytes`; move `lane_size` into the anonymous namespace and drop its declaration from types.h:367; make `lane_mask`, `valid_vector`, `vector_type` and `vector_attribute_type` read `lane_bytes`. Add the two vector hints and the `vector_size` error of the vector decision. Change `matrix_type` to `(types, element, written, problem)` with the element rule and messages of the matrix decision. Check: `grep -rn 'lane_size' src/ | grep -v 'src/sema/types.cpp'` gives nothing.
4. **Callers of the changed signatures.** `check_type.cpp` `lower_vector` (:63) and `lookup.cpp` `head_type` (:230) pass the `Type`; `check_inline.cpp:230` uses `lane_bytes(t->base)`. `check_type.cpp` `satisfies` (:285): `if (satisfies_intrinsically(type, trait)) return true; if (is_float_trait(trait)) return false;`, dropping `row` and the `Param` exclusion; `check_bounds`' message (:355) adds `: only 'float' and 'double', unqualified, satisfy it` for `Float`. Check: `make PROFILE=release` builds.
5. **`src/sema/collect_impls.cpp`.** Before the operator-trait error (:406), an impl of `Float` is the collection error of the satisfaction decision. Check: the grid script's `fails` case.
6. **`src/parse/parse_decl.cpp`.** Delete the fatal error at :1086–1089 and update the comment at :1069 (the element may be a type parameter). Check: `grep -n 'a typedef names the whole matrix' src/parse/` gives nothing.
7. **`src/sema/check_expr.cpp`.** In this order: `reject_type_parameter`'s table and message; `check_type_parameter_conversion` (vector of `T` lanes, `shape_rule` computed first and the type-parameter error skipped when it is `ShapeRule::Vector`, the hint for a `Float` `T` beside an arithmetic type); `adoptable_literal` and the `convert_to_item` branch; `convert_to_float_param`; `binary_type` (the bounded branch only for a `T` without `Float`, then after the vector branch `convert_to_float_param(expr->lhs, expr->rhs, expr->loc)`); `assign_type` (a compound assignment whose `reject_type_parameter` passed and whose target is no vector calls `convert_to_float_param(expr->lhs, expr->rhs, expr->loc)`); `vector_operator_type` (scalar conversion, two-vector check, comparison error); `matrix_operator_type` (an operand that is neither matrix nor vector converts to `element`, after the error return); `branches_type` (`convert_to_float_param(a_expr, b_expr, loc)` before it reads the types); `cast_type`'s vector check. Declare the new functions in `check_internal.h`. Check: the grid's run and error cells.
8. **`src/sema/check_exact.cpp`.** Extract the digit-and-suffix helper from `fits_floating`; add `float_keeps_literal`; in `check_exact_argument`'s type-parameter branch (:100), report an adopted floating literal that `fits_floating(text, float)` rejects, with the message of the strict-places decision, before `check_type_parameter_conversion`. Check: grid row R14.
9. **`src/sema/check_compose.cpp`.** `is_unseen`: `type->kind == SemKind::Param && !is_float_param(type)`. `check_vector_list` (:573): `check_initializer(item.value, item.value->is_list ? target->base : nullptr)`; then a spread item gets `check_type_parameter_conversion(target->base, value->sem->base, value->loc)` and any other single item `convert_value(value, target->base, value->loc)`. Check: grid row R10.
10. **`src/backend/c_printer.cpp`.** The three printing changes. Check: grid row R13.
11. **Tests.** Add `tests/project/test_float_grid.sh` (`## Expected Behaviour`); update `tests/diagnostics/vector_types/expected.txt` lines 32 and 35 for the new hint. Run the grid script, `tests/diagnostics/vector_types`, `tests/errors/matrix_element_typedef`, `test_impl_grid.sh`, `test_vector_types.sh`, `test_matrix_types.sh` and `test_generic_bounds.sh`, each under the heavy-job lock.
12. **Documentation, ssot, ARCHITECTURE.md.** As `## Documentation Impact` lists. Run `make PROFILE=release api-docs`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/ops.cove` |
| Modify | `src/sema/impls.cpp`, `src/sema/impls.h` |
| Modify | `src/sema/types.cpp`, `src/sema/types.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/check_inline.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_internal.h` |
| Modify | `src/sema/check_exact.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/project/test_float_grid.sh` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `docs/spec/8-generics.md`, `docs/spec/7-11-vector-types.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/rationale/generics.md`, `docs/tour.md`, `README.md`, `docs/from-c.md`, `docs/conventions.md`, `docs/std/ops.md` |
| Modify | `docs/api/std/ops.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/bounds-and-operator-traits.md`, `.agents/ssot/vector-types.md`, `.agents/ssot/matrix-types.md`, `.agents/ssot/generics.md`, `.agents/ssot/README.md` |
| Modify | `ARCHITECTURE.md` |

---

## Expected Behaviour

### The grid

`tests/project/test_float_grid.sh` is one table-driven script in the shape of `test_impl_grid.sh`: a fixture, a heredoc of cells `ROW COL kind text`, and one loop. Columns are the three kinds of the construct: C1 a `T`, C2 a vector `T<N>`, C3 a matrix `T<C,R>`, always with `T: ops::Float`. `source/main.cove` holds one generic function per run cell and calls it for `float` and for `double`, printing `R<row> C<col> f <value>` and `R<row> C<col> d <value>` with `%g`. `errors.cove`, compiled with `cove check` once, holds one generic function per error cell; checker errors do not stop the build, so every error cell is a line of its stderr.

Cell kinds: `run` a line of `cove run`; `error` a text in `cove check errors.cove`'s stderr; `emit` a line of the C `cove emit` writes for `main.cove` under `build/debug/c/`; `index` a line of `cove check --index source/main.cove`, written as `test_impl_grid.sh`'s `index` cells are; `none` why a cell is empty.

| Way of reaching | C1 `T` | C2 `T<N>` | C3 `T<C,R>` |
|---|---|---|---|
| R1 arithmetic with its own kind | `a * x + y` with 2, 3, 0.5: `f 6.5`, `d 6.5` | `(x * y + x).y` with `{1,2,3,4}`, `{2,2,2,2}`: `f 6`, `d 6` | `(m + m * m)[1][0]` with `{{1,0},{2,1}}`: `f 6`, `d 6` |
| R2 with a scalar `T` | none: R1 is `T` with `T` | `(k * v / k + v).z` with k 2, `{1,2,3,4}`: `f 6`, `d 6` | `(m * k)[1][0]` with k 3: `f 6`, `d 6` |
| R3 with a literal | `x * 2 + 0.5` with 3: `f 6.5`, `d 6.5` | `(v * 2).w` with `{1,2,3,3}`: `f 6`, `d 6` | `(m * 0.5)[1][0]` with `{{1,0},{12,1}}`: `f 6`, `d 6` |
| R4 comparison | `a < b ? b : a` with 2, 6: `f 6`, `d 6` | error `'<' on 'T<4>' needs a lane mask` | error `'<' does not take 'T<2,2>' and 'T<2,2>'` (today's matrix message) |
| R5 unary `-`, `+` | `-(+x)` with -6: `f 6`, `d 6` | `(-v).x` with `{-6,0,0,0}`: `f 6`, `d 6` | `(-m)[0][0]` with `{{-6,0},{0,1}}`: `f 6`, `d 6` |
| R6 compound assignment | `x += 1; x *= 2;` from 2: `f 6`, `d 6` | `v *= k; v += v;` from `{1.5,…}`, k 2: `f 6`, `d 6` | error `'+=' does not take a matrix` (today's) |
| R7 conversion | `T z = 6;` `f 6`, `d 6`; error for `T z = d;` with `double d`: `cannot convert 'double' to 'T': a type parameter converts only to and from itself; a number literal becomes` | error for `T<4> v = fv;`: `cannot convert 'float<4>' to 'T<4>': a type parameter converts only to and from itself` | error for `T<2,2> m = fm;`: `cannot convert 'float<2,2>' to 'T<2,2>': a matrix converts only to and from its own type` |
| R8 cast | `(int)((T)n * 1.5)` with n 4: `f 6`, `d 6` | `((T<4>)v3).z` with `T<3> v3 = {1,2,6}`: `f 6`, `d 6`; error for `(float<4>)v`: `a cast between a vector and another type keeps its bytes` | none: a matrix is a C struct, whose casts are today's error |
| R9 `?:` with a literal | `c ? x : 6` with c 0: `f 6`, `d 6` | none: a vector beside a scalar in `?:` is C's, as for `float<4>` | none: as C2 |
| R10 brace list | `T a[3] = { 1, 0.5, x }; a[0] + a[1] + a[2]` with 4.5: `f 6`, `d 6` | `T<4> w = { v3, 3 }; w.x + w.w` with `v3 = {3,0,0}`: `f 6`, `d 6` | `T<2,2> m = {{1, 6}, {0, 1}}; m[0][1]`: `f 6`, `d 6` |
| R11 element access | none: a `T` has no members | `v.x + v[1] + v.zw.y` with `{1,2,0,3}`: `f 6`, `d 6` | `m[1][0] + m[0].y` with `{{0,1},{5,0}}`: `f 6`, `d 6` |
| R12 size | `sizeof(T)`: `f 4`, `d 8` | `sizeof(T<3>)`: `f 16`, `d 32` | `sizeof(T<2,2>)`: `f 16`, `d 32` |
| R13 printed C | emit `x * 0.5f` in the `float` copy and `x * 0.5` in the `double` copy (the cell's text is the line the printer writes, with its temporaries if any) | emit `0.5f` beside `v` in the `float` copy | emit `cove_float_x2x2__` and `cove_double_x2x2__` in the copies' declarations of `m` |
| R14 `[[exact]]` and default | `lerp(T a, T b, [[exact]] T t = 0.5)` called `lerp<float>(2, 10, 0.5)`: `f 6`, `d 6`; error for `[[exact]] T t = 0.1`: `is the constant 0.1, which 'float' does not hold exactly` | none: no `[[exact]]` vector parameter in spec 7.13 | none: as C2 |
| R15 bounds | `sum<U: ops::Add>(x, x)` called with a `T` of 3: `f 6`, `d 6`; error for `half<int>(1)`: `only 'float' and 'double', unqualified, satisfy it` | `sum<U: ops::Add>(v, v).x` with a `T<4>`: `f 6`, `d 6` | none: a matrix satisfies no operator trait (spec 8.8) |
| R16 typedef of `T` | `typedef T Real; Real r = x;` with 6: `f 6`, `d 6` | `typedef T Real; Real<4> v = { 6, 0, 0, 0 };` `v.x`: `f 6`, `d 6` | error for `typedef T Real; Real<2,2> m;`: `a matrix's elements are written 'float' or 'double', or as a type parameter` |
| R17 editor index | the `decl` line of a local `T y` has type `T` | of `T<4> v`, type `T<4>` | of `T<2,2> m`, type `T<2,2>` |
| R18 operation not added | error for `x % y`: `'%' is not available for type parameter 'T'; its bound 'ops::Float' adds`; and for `!x` and `if (x)` | none: `%` on vectors of floating lanes is C's (vector-types gap) | none: `%` on a matrix is today's matrix error |
| R19 literal out of range | error for `T z = 16777217;`: `the literal '16777217' cannot be a 'T'`; for `T z = 1e300;`: `where it would be infinite or zero` | error for `v * 1e300`: `the literal '1e300' cannot be a 'T'` | none: the scalar of C3 converts as C2's |

After the loop, the script checks the build-stopping cases with `fails`, each in its own file:

| Case | Result |
|---|---|
| `struct P { int x; } impl ops::Float for P {}` | `'P' takes no impl of 'Float' from std::ops: only 'float' and 'double' satisfy it (spec 8.8)` |
| `T<16> v;` with `T: ops::Float` | `so 'T<16>' does not fit; a 'T' bounded by 'ops::Float' counts as 'double', 8 bytes (spec 7.11)` |
| `typedef T V [[gnu::vector_size(16)]];` in a body | `'gnu::vector_size' counts bytes, which differ between 'float' and 'double'` |
| `half<const float>(x)` | `'const float' does not satisfy the bound 'Float'` |

All cells are unit-testable; R17 also gets the manual check of `## Verification`.

### Tests that change

- `tests/diagnostics/vector_types/expected.txt` lines 32 and 35: `not 'T'` gains `; a type parameter is one only with the bound 'ops::Float'` before ` (spec 7.11)`.
- `tests/errors/matrix_element_typedef` keeps its `expect` line: the checker's message starts with the parser's old text.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- No old entry point is left:

    ```sh
    grep -rn 'lane_size' src/ | grep -v '^src/sema/types.cpp'                   # nothing
    grep -rn 'satisfies_intrinsically(unqualified, row' src/                    # nothing
    grep -rn "a typedef names the whole matrix" src/parse/                       # nothing
    ```

- Size, from the worktree, against the commit the branch starts from:

    ```sh
    base=e5783633
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # added code, at most 240
    git diff $base -U0 -- src/ | grep '^-[^-]' | grep -vE '^-\s*(//|/?\*|$)' | wc -l    # removed code; added − removed at most 200
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 380
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 420
    ```

- The grid script and the tests of step 11 pass; one full `make test` at the end of the chain, run as the project's guard says.
- `make PROFILE=release api-docs` leaves no diff once `docs/api/std/ops.md` is committed.
- Manual: in VS Code, hover on `v` in `T<4> v` inside a body over `T: ops::Float` shows `T<4>`, and hover on `ops::Float` shows the trait's doc comment.

---

## Documentation Impact

- **Spec.** 8.4: the table gets a row for `T: ops::Float` (allowed: `a + b`, `a < b`, `-a`, `a += b`, `(T)n`, `(int)a`, `T z = 0;`, `T<4>`, `T<4,4>`; still errors: `a % b`, `!a`, `if (a)`, `a++`), the literal rule and its two errors, and the conversion paragraph's hint. 8.7: the satisfaction list adds `Float`. 8.8: the trait list gains `Float`, which built-ins satisfy as `float` and `double` only, unqualified, with no impl, and a `Float` `T` satisfies all seven; the Operands paragraph says a `Float` `T` follows C's rules instead. 7.11: lanes may be a `Float` `T`, sized as `double`; row 24's `T<4>` error is for a `T` without `Float`; comparisons and casts of vectors of `T` lanes; `vector_size` on a `T`. 7.13: an `[[exact]]` or default `T` judges a literal as `float`. 7.17: the element may be a `Float` `T`; the typedef row keeps its error, now naming the type parameter form.
- **Rationale.** `docs/rationale/generics.md`: a section on `ops::Float` (what; Cove beside its generated C, the `0.5f` of the `float` copy; why a closed bound instead of operator bounds plus a literal trait; cost: none, the copies are what one writes by hand; not chosen: adopting named constants, lane masks of `T`).
- **Tour.** The bounds part (`docs/tour.md`, around line 881) adds `ops::Float` with `lerp`.
- **README.** The generics line (`README.md:91`) mentions `T: ops::Float` for one body over `float` and `double`.
- **From C.** The C-patterns table adds the row "twin `float` and `double` functions (`sqrtf`/`sqrt` style)" → "one body over `T: ops::Float`".
- **Conventions.** `docs/conventions.md`: write one generic body over `T: ops::Float` instead of a `float` and a `double` twin.
- **std guide.** `docs/std/ops.md`: the `Float` section; `docs/api/std/ops.md` by `make PROFILE=release api-docs`.
- **ssot.** `bounds-and-operator-traits.md`: the user decisions (name `ops::Float`; typedef rule kept; clang builtins on `T` left as they are) and the plan choices (unqualified only; no impl; literals only; float-range check; strict places as `float`; `FLOAT_OPERATIONS`); a known gap: a clang builtin called with a `T` keeps its current check, so its copies' C compiler judges it. `vector-types.md`: `T<N>` sized as `double`, its comparisons rejected, casts by bytes, `vector_size` on `T` rejected; the `%`/bitwise gap now covers `T<N>`. `matrix-types.md`: `T<C,R>`, the typedef rule's check moved to the checker. `generics.md`: a pointer to `T<N>` converts as one to `T` does, judged by each copy's C compiler. `README.md`: the index lines of these four.
- **ARCHITECTURE.md.** Stage 2: the parser reads any type name before two counts. Stage 4: `is_float_param`, `FLOAT_OPERATIONS`, `convert_to_float_param`, literal adoption in `convert_to_item`, `lane_bytes`, `matrix_type`'s element rule. Stage 5: the `f` suffix and the matrix spelling of a copy.

---

## Potential Challenges

- **`common_arithmetic` before conversion.** `binary_type` holds the operand types it read before `convert_to_float_param`; `common_arithmetic(T, int)` returning `T` keeps the result right without reading them again.
- **A vector scalar for builtin lanes.** `convert_value` of a builtin scalar to a builtin lane reports nothing new; run `tests/diagnostics/vector_types` and `test_vector_types.sh` to confirm, and stop if a new error appears there.
- **Matrix of `T` in a generic struct's member.** An instance's struct prints its members from lowered types, which `c_type_spelling` spells from the substituted builtin; if a written-type path prints instead, `base_type_text`'s type-argument lookup covers it.
- **`is_float_param` before resolution.** A bound's `sym` is null during collection, so `is_float_param` is false there; nothing in collection needs it.

---

## Critical Files

- [src/sema/impls.cpp:300-336](../src/sema/impls.cpp#L300) — `find_operator_trait` and `satisfies_intrinsically`, the precedent.
- [src/sema/types.cpp:63-120](../src/sema/types.cpp#L63), [:284-345](../src/sema/types.cpp#L284), [:826-890](../src/sema/types.cpp#L826), [:1143-1245](../src/sema/types.cpp#L1143) — the floating, value, promotion and vector/matrix rules.
- [src/sema/check_expr.cpp:265-382](../src/sema/check_expr.cpp#L265), [:742-781](../src/sema/check_expr.cpp#L742), [:1080-1318](../src/sema/check_expr.cpp#L1080), [:1421-1445](../src/sema/check_expr.cpp#L1421), [:1829-1858](../src/sema/check_expr.cpp#L1829), [:2549-2568](../src/sema/check_expr.cpp#L2549).
- [src/sema/check_exact.cpp:20-120](../src/sema/check_exact.cpp#L20) — `fits_floating`, `check_exact_argument`.
- [src/sema/check_compose.cpp:116](../src/sema/check_compose.cpp#L116), [:573-605](../src/sema/check_compose.cpp#L573).
- [src/backend/c_printer.cpp:288-330](../src/backend/c_printer.cpp#L288), [:1003-1016](../src/backend/c_printer.cpp#L1003), [:1290-1303](../src/backend/c_printer.cpp#L1290); [src/backend/instances.cpp:349-375](../src/backend/instances.cpp#L349).
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.4, 8.7, 8.8; [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md); [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md).
- [tests/project/test_impl_grid.sh](../tests/project/test_impl_grid.sh) — the grid script's shape.

---

## Non-Goals

- **Impls over `T<3>` and per-function hiding.** Plan 3; `impl<T: ops::Float> … for T<3>` is not exercised here, and `head_type`'s new `matrix_type` call only carries the written type.
- **`std::math`.** Plan 4 rewrites it over `ops::Float`, including whether `math::Vector<T>` and `math::Matrix<T>` take the bound.
- **Clang builtins on a `T`** (`__builtin_sqrt`, the elementwise builtins): unchanged, by user decision; the ssot gap line says so.
- **Named constants and constant expressions as `T`.** Only literals become a `T`; `(T)k` converts the rest, and the error says so.
- **`%`, `~` and the bitwise operators on `T<N>`.** C's, as on `float<N>`; each copy's C compiler reports them.
- **Pointers to `T<N>`.** A `T<4> *` converts as a `T *` does: each copy's C compiler judges it (spec 8.4).
- **`long double`.** It does not satisfy `Float`; a `T` is never `long double`.

---

## Addendum: Size

| Part | Added code | Removed code |
|---|---|---|
| types.cpp/h: `is_float_param`, `is_floating`, four value rules, `lane_bytes` and its readers, hints, `vector_size` error, `matrix_type` | 50 | 15 |
| impls.cpp/h: `in_std_ops`, `is_float_trait`, `satisfies_intrinsically` | 16 | 6 |
| check_type.cpp, lookup.cpp, check_inline.cpp, collect_impls.cpp | 12 | 5 |
| parse_decl.cpp | 0 | 4 |
| check_expr.cpp/check_internal.h: table, conversion, adoption, helper, five operator sites, cast check | 90 | 6 |
| check_exact.cpp: shared helper, `float_keeps_literal`, `[[exact]]` branch | 18 | 4 |
| check_compose.cpp | 6 | 2 |
| c_printer.cpp | 8 | 2 |
| **Total** | **≈ 200** | **≈ 44** |

Tests: the grid script about 330 lines (fixture about 200, cells about 70, loop and `fails` cases about 60), the expected-file update 2 lines.

---

## Addendum: First-attempt choices

| First-attempt choice | Here |
|---|---|
| 1 only numeric literals become `T` | kept |
| 2 the literal must survive in `float` | kept |
| 3 `[[exact]]`, defaults and fitted constants judged as `float` | kept for `[[exact]]` and defaults; inference fits no constant to a `T` inside a body |
| 4 no qualifiers; an impl of `Float` an error | kept |
| 5 `++ -- % bitwise ! && ||` and conditions excluded | kept, as `FLOAT_OPERATIONS`' absences |
| 6 no masks for `T<N>`; `%`, bitwise and `~` errors | comparisons kept; the `%`/bitwise/`~` errors dropped (C's, as on `float<N>`) |
| 7 `T<N>` sized as `double`; vector casts only between equal stored lanes of `T` | kept, the cast rule widened to a `T` beside a vector |
| 8 parser error for `Real<4,4>` moves to the checker | kept |
| 9 `bounded_operator_type` lets an unknown operand pass, narrowed to `Float` | replaced: a `Float` `T` no longer goes through `bounded_operator_type` |
| 10 `ops::Float` on `math::Vector<T>` left to plan 4 | kept |
| the macro question of the first attempt | dropped (user decision: builtins stay as they are) |

---

## Notes

[^precedent]: The first attempt (branch `feature/float-type-parameters`, set aside 2026-12-21) added a `floating_param` test at each consumer: `binary_type`, `assign_type`, `conditional_type`, the matrix scalar rule, `check_exact`, the printer. Each review round found another consumer. Making `is_floating` answer the `T` puts the fact under every arithmetic rule at once, as `satisfies_intrinsically` already puts "C defines the operators" under every operator-trait check.

[^arith-readers]: Each reader was checked at e5783633. check_exact.cpp:211 sits behind a `to->kind != SemKind::Builtin` gate, collect_impls.cpp:141 and impls.cpp:328 test `Builtin` first (impls.cpp's test is dropped on purpose, so a `Float` `T` satisfies `Add` to `Div`), check_expr.cpp:1129 is unary `-` and `+`, which give `promoted(T)`, `T`, check_expr.cpp:1280 lets a `T` be a matrix's scalar, which then converts to the element type, and check_expr.cpp:1430 is `?:`, which has converted its branches first. `common_arithmetic`'s floating path indexes `FLOATING_KINDS` by `real_floating_rank`, -1 for a `T`, so without its `T` case two `T` operands would index out of range. check_constant.cpp's readers see only integer constants: `cast_constant` returns no value for a cast to a non-integer type, so no constant ever has type `T`.

[^quals]: Spec 8.3 lets a type argument keep its qualifiers, and spec 8.4 records what a copy needs of a qualified one. A `const float` argument would make `T<4>` a vector of `const float` lanes after substitution, which `vector_type` never builds, and every `x += …` a need to report. Requiring an unqualified argument is one test; inference already drops an argument's own qualifiers, so `lerp(cx, cy, 0.5)` with `const float` values infers `float`.

[^table]: Keying the table by the name the callers already pass keeps the ten call sites as they are, and the one list is also the list the message prints. A flag parameter set at four call sites was the alternative; it spreads the list over four files.

[^literals]: Choices of the first attempt, kept: only number literals become a `T`, since a named `double` constant beside a `T` is a narrowing in the `float` copy that the user should write as a cast; a literal must survive in `float`, since `1e300f` is infinite and `16777217` rounds, which the `float` copy's C compiler would accept silently or warn about only there. `0.1` is accepted: rounding a decimal fraction is what `float x = 0.1;` does in C, and spec 7.13's exactness applies only at `[[exact]]` and defaults.

[^scalar-all]: Restricting the conversion to `T` lanes would be a rule for one case. For builtin lanes `convert_value` reports only what C23 6.5.17.2 rejects for structures and matrices, which gcc's broadcast rule rejects too, so applying it to every lane adds no error to valid code.

---

## Implementation Notes

- **Pending user review: size.** The budget is 240 added code lines and 200 net by the Verification formula; the branch adds 284 and removes 73 (net 211), 440 added lines in all against 380; `tests/` adds 265 against 420 (after audit round 1's fixes). The overrun is spread over the plan's parts: check_expr.cpp 118 against 90, most of it multi-line messages, check_exact.cpp 44 against 18, as extracting `floating_digits` and `under_signs` counts the moved lines as added. Chose to keep the plan's design rather than cut a check, since no part repeats another.
- **Pending user review: the planner's open question 2**, a scalar beside a vector or matrix converts to the lane or element type for every lane type — chose yes, as recommended, because a rule for `T` lanes alone would be a rule per case; all 510 run, errors and diagnostics cases pass unchanged with it.
- **Pending user review: open question 3**, `%`, `~` and the bitwise operators on `T<N>` — left to the C compiler, as recommended, as on `float<N>`; the vector-types gap line says so.
- **Pending user review: open question 4**, a gap line for clang builtins on `T` — added to `.agents/ssot/bounds-and-operator-traits.md`, as recommended.
- `satisfies_intrinsically` answers `Float` with `type->quals == 0 && is_float_or_double(type)`, a new predicate in types.h that `matrix_type`'s element rule reads too, since the plan's `is_floating` is private to types.cpp and also answers `long double`. The two rules are one set, so one predicate answers both.
- `satisfies_intrinsically`'s `arithmetic` is `(is_arithmetic(type) && type->kind != SemKind::Tag) || Vector`, not the plan's `is_arithmetic(type) || Vector`: `is_arithmetic` holds for enums, which would then satisfy `Add` to `Div`; `tests/diagnostics/generic_bounds` caught it.
- `convert_to_float_param` returns whether an operand was a `Float` `T`, and `branches_type` calls `check_type_parameter_conversion` only when it was not: the conversion has then been checked, and `c ? d : x` with a `double d` would otherwise get a second error, "cannot convert 'T' to 'double'", beside the first.
- `adoptable_literal` takes only an integer literal or a floating one of type `float` or `double`, so `1.0L` keeps its type and gets rule D's error, as the plan's table says, and a decimal-floating literal stays one Cove cannot tell; `float_keeps_literal` then needs no case for the `l` suffix.
- One walk under parentheses and unary signs, `under_signs` (check_exact.cpp, with the sign it applies), serves `adoptable_literal`, `fits_as_constant`, `passed_default` and the `[[exact]]` check, which each had or would have had a loop of their own.
- Functions the plan wrote inline are members of their own, for length: `adopt_literal` (the branch of `convert_to_item`), `check_adopted_literal` (the `[[exact]]` and default check) and `reject_vector_cast` (the cast check).
- The conversion hint depends on the direction: to a `Float` `T`, "a number literal becomes a 'T' bounded by 'ops::Float', and a cast converts any other arithmetic value, as in '(T)x'"; from one to an arithmetic type, "a cast converts it, as in '(float)x'", where the literal clause would not apply.
- `tests/diagnostics/matrix_types/expected.txt` lines 8 and 9 change for the new element message, which the plan's list of tests that change left out; `tests/errors/matrix_element_typedef` keeps its `expect` line, as planned.
- `lib/std/ops.cove`'s module description is shortened to 55 words, within the API reference's limit of 60, which the extended first sentence passed (`test_impl_grid.sh` copies the module).
- The grid's error cells name their line of `errors.cove`, since R19's two `1e300` cells share a text; the emit cells of R13 C3 are the printer's `{{{k, 0}, {0, k}}}`, and R13 C2's run cell reads lane `y` of `(fv * 4) * 0.5`, 4.
- The ssot files date the user decisions on the typedef rule and on clang builtins by the plan, 2026-12-22, which records them without a date.
- Audit round 1 found that a compound assignment converted whichever side was not the `T`, as step 7's symmetric helper does, so `sum += x` with a `double sum` told the user to cast the target: `assign_type` now converts only the value, to a `Float` `T` target or by `check_type_parameter_conversion` from a `T` value (grid cell R6 C1, line 20). The bound's message, `Float`'s doc comment and spec 8.4 and 8.8 said its operations take "an arithmetic value", where only another `T`, a number literal or a vector or matrix of `T` do; they now say so, and that `+`, `-`, `*` and `/` also take a vector or matrix of `T`. Round 2 found the helper's doc comment, ARCHITECTURE.md and the ssot line still giving compound assignment to `convert_to_float_param`; they now name `assign_type`. Round 3 found no blocking issue; its advisory that "the four" could be read as the compound assignments led to naming `+`, `-`, `*` and `/` in the message, the doc comment and spec 8.4. A negated unsigned literal, `-2u`, which C makes no -2, is no longer adopted and gets rule D's error (cell R19 C1, line 21). The printer reads a `T`'s argument only for a matrix, where an unbound parameter cannot occur.
- Checks run (release build, under the heavy-job lock): the grid; `test_impl_grid.sh`, `test_vector_types.sh`, `test_matrix_types.sh`, `test_generic_bounds.sh`; every `tests/run`, `tests/errors` and `tests/diagnostics` case (510), since the conversions of every binary operator changed; `cove test --filter` for `math_test`, `sort_test`, `heap_test` and `types_test` in a copy of `tests/std`; `cove fmt --check lib/std/ops.cove`; `make PROFILE=release api-docs`; the whole-file blocks of each changed document; the website's strict build. The full `make test` is left to the end of the redo chain (user decision, 2026-12-21).
