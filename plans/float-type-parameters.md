---
depends-on: [trait-type-parameters]
---

# Float type parameters — Implementation Plan

## Overview

`ops::Float` is a new bound in `std::ops` that `float` and `double` satisfy and no other type can. A generic body over `T: ops::Float` may do floating arithmetic on `T`, write numeric literals as values of `T`, cast to and from `T`, and use the vector `T<N>` and the matrix `T<C,R>`, so that one generic body replaces a `float` function and its `double` twin:

```cove
T lerp<T: ops::Float>(T a, T b, T t) {
    return a + (b - a) * t;
}

T<3> halfway<T: ops::Float>(T<3> a, T<3> b) {
    return (a + b) * 0.5;      // 0.5 is a T: printed 0.5f in the float copy, 0.5 in the double copy
}
```

This is layer 2 of [research/lane-type-generics.md](../research/lane-type-generics.md) (sections 5.2 and 5.4, Decisions; in the main tree only). It builds on plan `trait-type-parameters`, which gives traits type parameters and is implemented first; this branch stacks on that one. The work is in the checker ([src/sema/check_expr.cpp](../src/sema/check_expr.cpp), [check_type.cpp](../src/sema/check_type.cpp), [check_macros.cpp](../src/sema/check_macros.cpp), [check_exact.cpp](../src/sema/check_exact.cpp), [check_compose.cpp](../src/sema/check_compose.cpp), [check_impl.cpp](../src/sema/check_impl.cpp)), the type table ([src/sema/types.cpp](../src/sema/types.cpp)), the trait table ([src/sema/impls.cpp](../src/sema/impls.cpp)), one parser check ([src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp)) and three spots of the C printer ([src/backend/c_printer.cpp](../src/backend/c_printer.cpp)). `lib/std/ops.cove` gains the trait. Line numbers below are at commit f7b2f2ec of `feature/std-math-array-functions`; plan `trait-type-parameters` moves some of them, so find each place by the symbol named beside it.

**Budget:** at most 330 added lines of code under `src/` (560 with comments and blank lines), counted by the formula in `## Verification`; the estimate is about 265 code lines ([Addendum: Size](#addendum-size)). At most 420 added lines under `tests/`.

---

## Architecture Decisions

### `ops::Float` is a trait the compiler knows by its name and module

`trait Float {}` in `lib/std/ops.cove` declares no functions. The compiler finds it as it finds the operator traits, by its name and the module `std::ops` (`find_operator_trait`, [impls.cpp:219](../src/sema/impls.cpp#L219)), through a new `is_float_trait(const Symbol &)` beside it.[^precedent-ops] Every other part of the language that knows Float asks `floating_param(type)`: the type is a type parameter with the bound `ops::Float`.

### Only `float` and `double`, without qualifiers, satisfy `Float`; an impl of it is an error

`satisfies` answers `Float` before anything else: true for `float` and `double` with no qualifiers and for an unqualified type parameter bounded by `Float`, false for every other type.[^unqualified] `impl ops::Float for X` is an error in `collect_impls`, beside the operator traits' rule ([collect_impls.cpp:385](../src/sema/collect_impls.cpp#L385)): `'Float' from std::ops takes no impl: 'float' and 'double' satisfy it, and no other type can (spec 8.8)`. The bound check's error for Float ends `…of 'lerp': only 'float' and 'double', unqualified, satisfy 'Float' (spec 8.7, 8.8)`.

### A Float-bounded parameter satisfies the six operator traits and takes C's operators

A `T: ops::Float` satisfies `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div`, so it may be passed to `larger<U: ops::Ord>` (spec 8.8). Its operators are C's: `bounded_operator_type` ([check_impl.cpp:678](../src/sema/check_impl.cpp#L678)) gives `int` for `==`, `!=`, `<`, `<=`, `>`, `>=` and `T` for `+`, `-`, `*`, `/`, and records no trait function, so the printer writes C's operator, as for an `int` today. On a `T`, unary `-` and `+` and the compound assignments `+=`, `-=`, `*=` and `/=` work too. `%`, the bitwise operators, `++`, `--`, `!`, `&&`, `||` and a `T` as a condition stay errors (spec 8.4's existing message).[^operator-set]

### A numeric literal beside a `T` becomes a `T`

A numeric literal is *adopted* by `T` when it is converted to `T` (an initializer, an argument, a return value, an assignment) or is an operand of a binary operator or a `?:` branch beside a `T`, a `T<N>` or a `T<C,R>`: the checker gives it, and the parentheses and unary `-` or `+` around it, the type `T`. The precedent is a string literal converted to `Str`, which `convert_to_item` retypes in place ([check_expr.cpp:1819](../src/sema/check_expr.cpp#L1819)).[^adoption] An adopted literal must hold its value in every type `T` can be:

| Literal beside a `T` | Result |
| --- | --- |
| `0.5`, `-2`, `0x1p-3`, `0.5f`, `1e-40` | adopted |
| `0.1` | adopted: it rounds in `float` as it would in a `float` function |
| `16777217` | error: `'T' may be 'float', which does not hold the constant 16777217 exactly (spec 8.4)` |
| `1e39`, `1e-46` | error: `'T' may be 'float', whose range does not hold the constant 1e39 (spec 8.4)` |
| `0.5L`, `N`, `1.0 / 3.0`, a `constexpr double` | not adopted: `both operands of '*' must have type 'T'; cast another value to it, as in '(T)N' (spec 8.8)` |

The range rule rejects a nonzero literal that becomes 0 or infinity in `float`, which clang reports for `1e-46f`; `1e-40` becomes a subnormal `float`, which clang accepts.[^range]

### An exact parameter, a default or a fitted constant of type `T` is judged in `float`

A literal passed to an `[[exact]]` parameter of type `T`, a default of a `T` parameter, and a constant argument that inference fits to a `T` must hold its value exactly in `float` (spec 7.13): `T scale<T: ops::Float>(T x, T k = 0.5)` is fine, `= 0.1` is the error `the default has type 'double', and parameter 'k' of type 'T' takes no conversion; 'T' may be 'float' (spec 7.13)`.[^exact-float]

### The printer writes an adopted floating literal with `f` in a `float` copy

In a copy where `T` is `float`, an adopted floating literal without a suffix prints with `f`: `0.5` becomes `0.5f`. Without the suffix, `x * 0.5` would compute in `double` and `float<4> * 0.1` would not compile.[^clang-vectors] An adopted integer literal prints as written.

### `T<N>` and `T<C,R>` are vectors and matrices whose lanes are a type parameter

A vector or matrix whose lane type is a Float-bounded `T` is the interned `Vector` or `Matrix` type with the `Param` as its lane, which `TypeTable::substitute` already turns into `float<4>` or `double<4>` in each copy ([types.cpp:674](../src/sema/types.cpp#L674)). An unbounded type parameter as a lane is an error that names the bound. Sizes are checked as if `T` were `double`, so `T<16>` is an error and `T<8>` is not. The parser stops rejecting a named element before two counts ([parse_decl.cpp:927](../src/parse/parse_decl.cpp#L927)); the checker gives the same error for a typedef there and accepts a Float-bounded type parameter.[^parser-matrix]

On such a vector, the operations std::math's code uses work: arithmetic with the same vector type, a `T` or an adopted literal; unary `-`; swizzles; subscripts; brace lists; matrix products; casts to a vector of `T` with as many stored lanes. Comparisons, `%`, the bitwise operators and `~` on a vector of `T` are errors.[^no-masks]

| Expression, `T<4> v`, `T<4,4> m`, `T k` | Result |
| --- | --- |
| `v * k`, `v * 0.5`, `v + v`, `-v`, `v.xyz`, `v[i]`, `m * v`, `m * 2` | `T<4>` or `T<4,4>`, as for `float<4>` |
| `v * 0.5f` with `T<4> v` | `T<4>` |
| `v * (float)k` | error: `'*' does not take 'T<4>' and 'float': a vector of 'T' takes a vector of 'T' with as many lanes, a 'T' or a numeric literal (spec 7.11, 8.4)` |
| `v < v`, `v == v` | error: `'<' on 'T<4>' needs a lane mask, of 'int' lanes for 'float' and 'long' lanes for 'double', which a generic body cannot name; compare its lanes one by one (spec 7.11, 8.4)`, with `'=='` for the second |
| `v % v`, `~v` | error: `'%' does not take 'T<4>', whose lanes are 'float' or 'double' (spec 7.11)` |

### A cast converts between a `T` and any real arithmetic type

`(T)x` and `(float)t`, `(int)t`, `(T)u` for another Float-bounded `U` are allowed, as `float` and `double` allow them; so is `(T<4>)w` for `T<3> w`, the same storage. Any other cast involving a vector of `T` is the error `cannot cast 'T<4>' to 'int<4>': a vector of a type parameter casts only to a vector of it with as many stored lanes, since its size depends on 'T' (spec 7.11, 8.4)`. Every other cast of a `T` keeps spec 8.4's error.

### A macro or builtin call on a `T` is asked twice, once per type `T` can be

When a call's arguments name one Float-bounded type parameter and no other, `macro_call_type` ([check_macros.cpp:180](../src/sema/check_macros.cpp#L180)) asks libclang about the call with `float` in place of `T`, then with `double`. The two answers decide the type:

| Call, `T x`, `T<4> v` | Answer with `float` | Answer with `double` | Type |
| --- | --- | --- | --- |
| `__builtin_elementwise_abs(x)` | `float` | `double` | `T` |
| `__builtin_elementwise_sqrt(v)` | `float<4>` | `double<4>` | `T<4>` |
| `__builtin_shufflevector(v, v, 0, 1, 2)` | `float<3>` | `double<3>` | `T<3>` |
| `__builtin_sqrt(x)` | `double` | `double` | `double` |
| a call whose answers are `int<4>` and `long<4>` | `int<4>` | `long<4>` | untold: `this call of 'f' has type 'int<4>' with 'float' for 'T' and 'long<4>' with 'double', which a generic body cannot name` |

A call whose question fails keeps today's untold type, its reason saying which type was in place of `T`. A call on two different type parameters, or on one without `Float`, keeps today's untold type (`blocked_call_type`).[^closed-set]

---

## Public API

### Language

```cove
// lib/std/ops.cove
trait Float {}       // satisfied by float and double, unqualified; takes no impl

// In a body generic over T: ops::Float
T a = 0;             // adopted literal
T b = a * 0.5 - 1;   // C's operators; literals adopted
a += b;              // compound assignment
T<4> v = { a, b, 0, 1 };
T<4,4> m = …;
T<4> w = m * v;      // the matrix product
float f = (float)a;  // casts between T and real arithmetic types
T s = __builtin_elementwise_sqrt(a);   // typed T: asked with float and with double
```

Spec rules, which the spec pages state in these words or better:

- **2.4:** a macro or builtin call whose arguments depend on one type parameter with the bound `ops::Float`, and on no other, is asked twice, with `float` and with `double` in its place; the two types give its type, `T` where one has `float` and the other `double` at the same place, or it is a type Cove cannot tell when they differ otherwise.
- **7.11:** a vector's lane type may be a type parameter with the bound `ops::Float`; such a vector is sized as if its lanes were `double`, takes the operations the table above shows, and has no lane mask.
- **7.13:** an `[[exact]]` parameter, a default or a fitted constant of a type parameter with the bound `ops::Float` takes a literal that `float` holds exactly.
- **7.17:** a matrix's element type may be a type parameter with the bound `ops::Float`; a typedef there stays an error.
- **8.4:** a new part, "Floating type parameters": a type parameter with the bound `ops::Float` takes C's operators, literals and casts as the tables above show.
- **8.7:** `Float` is satisfied by `float` and `double` without qualifiers, and by a type parameter bounded by it; the satisfaction table gains a `Float` column.
- **8.8:** `std::ops` holds seven traits; `Float` declares no functions and takes no impl, and a type parameter bounded by it satisfies the six operator traits.

### Compiler

```cpp
// src/sema/impls.h, beside find_operator_trait
bool is_float_trait(const Symbol &trait);           // `Float` of std::ops
const SemType *floating_param(const SemType *type); // `type` itself if a type parameter with the bound ops::Float, qualifiers ignored, else null

// src/sema/types.h, beside stored_lanes
const SemType *lane_param(const SemType *type);     // the type parameter that is `type`, a vector's lanes or a matrix's elements; else null
const SemType *matrix_type(TypeTable &types, const SemType *element, const std::string &columns,
                           const std::string &rows, bool named, std::string &problem);   // gains `named`

// src/sema/check_internal.h, class Checker
const Expr *adoptable_literal(const Expr *expr);    // static: the numeric literal under parens and unary -/+, or null
bool adopt_literal(Expr *expr, const SemType *param);      // retype to `param`, report what float cannot hold
void adopt_beside(Expr *operand, const SemType *other);    // adopt `operand` when `other` is or holds a Float-bounded T
bool floating_cast(const SemType *from, const SemType *to);
const SemType *closed_type(const SemType *with_float, const SemType *with_double, const SemType *param);
Substitution _closed;                               // while asking a closed question: the type parameter -> float or double

// src/sema/check_internal.h, free functions beside fits_as_constant
bool float_holds_range(const std::string &text);    // check_exact.cpp: the floating literal is no nonzero value float makes 0 or infinite
```

---

## Internal Structure

`floating_param` and `lane_param`:

```cpp
const SemType *floating_param(const SemType *type) {
    bool bounded = type != nullptr && type->kind == SemKind::Param &&
                   std::ranges::any_of(type->param->bounds, [](const NamePath &bound) {
                       return bound.sym != nullptr && is_float_trait(*bound.sym);
                   });

    return bounded ? type : nullptr;
}

const SemType *lane_param(const SemType *type) {
    const SemType *lane = type->kind == SemKind::Matrix ? type->base->base
                          : type->kind == SemKind::Vector ? type->base
                                                          : type;

    return lane->kind == SemKind::Param ? lane : nullptr;
}
```

`floating_param` ignores qualifiers; its callers pass a type without them where a `const T` must count (`convert_to_item`, `assign_type`), and `satisfies` checks `quals == 0` itself. `lane_param` needs no bound check: `lower_vector` lets only a Float-bounded parameter be a lane.

The routing at the top of `binary_type` ([check_expr.cpp:1178](../src/sema/check_expr.cpp#L1178)), before the existing operator-trait branch:

```cpp
// A literal beside a Float-bounded T, T<N> or T<C,R> becomes a T (spec 8.4).
adopt_beside(expr->lhs, right);
adopt_beside(expr->rhs, left);
left = _types.without_quals(expr->lhs->sem);   // re-read: adoption retypes
right = _types.without_quals(expr->rhs->sem);

// A vector or matrix of T goes to the vector and matrix rules, which check its other operand.
bool lanes_of_param = (left->kind == SemKind::Vector || left->kind == SemKind::Matrix) && lane_param(left) ||
                      (right->kind == SemKind::Vector || right->kind == SemKind::Matrix) && lane_param(right);
```

With `lanes_of_param` true, the operator-trait branch and `reject_type_parameter` are skipped, so a `T` scalar beside a `T<4>` reaches `vector_operator_type` or `matrix_operator_type`.

The rule a vector operand of `T` lanes adds in `vector_operator_type` ([check_expr.cpp:1237](../src/sema/check_expr.cpp#L1237)), before its lane-count check:

```cpp
if (const SemType *lane = lane_param(vector)) {
    const SemType *other = vector == left ? right : left;
    // error 1: comparisons (mask), error 2: % & | ^ << >>, error 3: other is neither `vector`, `lane` nor unknown
}
```

In `matrix_operator_type` ([check_expr.cpp:1265](../src/sema/check_expr.cpp#L1265)) the scalar rule becomes: with a `Param` element, the other operand is a scalar only if it is that element or unknown; otherwise as today. A `T` beside a `float<4,4>` is then the existing matrix error.

The closed question in `macro_call_type`:

```cpp
// After the arguments: if `blocking` is a Float-bounded T, or a type whose only type parameter is one, and nothing unknown blocks:
_closed = {{blocking_param->param, _types.builtin(BuiltinKind::Float)}};
// ... re-run the argument loop and ask: answer `f` ...
_closed = {{blocking_param->param, _types.builtin(BuiltinKind::Double)}};
// ... ask again (not for a statement): answer `d` ...
_closed.clear();
return closed_type(f.value, d.value, blocking_param);   // untold with its reason when either has no value
```

`question_argument` puts each argument type through `_types.substitute(type, _closed)` before its `type_param_in` check. `closed_type` walks both answers together: equal types give that type; `float` against `double` gives `param`; two vectors, two matrices or two pointers with equal lanes, columns or qualifiers give the same shape around the walk of their bases; anything else gives null, which `macro_call_type` turns into the untold type of the table.

---

## Ordered Implementation Steps

1. **`lib/std/ops.cove`:** add `trait Float {}` after `trait Div`, with a doc comment in the layout of the others: what it means (a type parameter that stands for `float` or `double`), what a body may do with it (arithmetic, literals, casts, `T<N>`, `T<C,R>`), that it takes no impl, and an `Example:` block with `lerp`. Extend the module doc comment's first sentence to name `Float`. Check: `grep -n "trait Float" lib/std/ops.cove` finds one line.
2. **`src/sema/impls.cpp` and `impls.h`:** add `is_float_trait` (kind `Trait`, module `std::ops`, name `Float`) and `floating_param` beside `find_operator_trait`. Check: `make` builds.
3. **`src/sema/collect_impls.cpp`:** after the operator traits' error (line 385), reject an impl whose trait `is_float_trait`, with the message of the decision. Check: case 24 of `## Expected Behaviour` gives the error.
4. **`src/sema/check_type.cpp`, `satisfies`:** first, if `is_float_trait(trait)`, return `type->quals == 0` and (`float`, `double` builtin, or `floating_param(type)`). In the `Param` branch, also return true when `find_operator_trait(trait)` is not null and `floating_param(unqualified)`. In `check_bounds`, the error for a Float bound appends the clause of the decision. Check: cases 1, 2 and 23.
5. **`src/sema/types.cpp` and `types.h`:** add `lane_param`. In `valid_vector`, size a `Param` lane as `lane_size(BuiltinKind::Double)`, commented "a type parameter's lanes may be 'double' (spec 7.11)". In `vector_type`, accept a `Param` lane past the lane-kind check, and when it does not fit, end the message with `, as 'T' may be 'double'` before `(spec 7.11)`. In `vector_attribute_type`, a `Param` lane is the error `'vector_size' does not take a type parameter's lanes, whose size depends on it; write 'T<4>' (spec 7.11)`. `matrix_type` gains `bool named`: `real` also holds for a `Param`; when `named` and the element is no `Param`, the problem is the typedef message now in the parser. Check: `make` builds.
6. **`src/parse/parse_decl.cpp`:** delete the `fatal` for a non-builtin base before `,` (lines 930–933). **`src/sema/lookup.cpp`, `head_type`** (line 230) and **`check_type.cpp`, `lower_vector`** (line 61): pass `named` as `type.kind == TypeKind::Named`. In `lower_vector`, before `vector_type` or `matrix_type`, a `Param` lane that is not `floating_param` is the error `a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T'; a type parameter is one only with the bound 'ops::Float' (spec 7.11, 8.8)`, or for a matrix `a matrix's elements are 'float' or 'double', not 'T'; a type parameter is one only with the bound 'ops::Float' (spec 7.17, 8.8)`. Check: `tests/errors/matrix_element_typedef` still passes; update lines 32 and 35 of `tests/diagnostics/vector_types/expected.txt` to the new message.
7. **`src/sema/check_exact.cpp`:** split the digit and suffix handling at the top of `fits_floating` into a helper both use, and add `float_holds_range(text)`: the digits through `std::strtof`; false when the result is infinite, or 0 while `std::strtod` of the digits is not 0. Declare it in `check_internal.h`.
8. **`src/sema/check_expr.cpp`, adoption:** add `adoptable_literal` (an `IntLiteral`, or a `FloatLiteral` whose suffix is none, `f` or `F`, under `Paren` and unary `-` or `+`), `adopt_literal` and `adopt_beside`. `adopt_literal(expr, param)` checks the literal (an integer literal's value from `prefixed_constant` must survive `static_cast<double>(static_cast<float>(v)) == v`; a floating literal must pass `float_holds_range`), reports the errors of the table, and on success sets `sem = param` on the literal and on each `Paren` and unary node above it. `adopt_beside(operand, other)` calls `adopt_literal` when `adoptable_literal(operand)` and `lane_param(other)` is a `floating_param`. In `convert_to_item`, extend the early return so that a target whose unqualified type is a `floating_param` goes on, and add the branch: `floating_param(_types.without_quals(target))` and `adoptable_literal(expr)` → `adopt_literal(expr, _types.without_quals(target))`, so `const T k = 0.5;` adopts too. Check: case 5.
9. **`check_expr.cpp`, operators:** in `binary_type`, add the routing of `## Internal Structure`. In `bounded_operator_type` ([check_impl.cpp:678](../src/sema/check_impl.cpp#L678)), first return an unknown operand as it is (with its reason), for every bound; then, for a `floating_param` operand, require `lhs == rhs` (the existing error gains `; cast another value to it, as in '(T)N'` for Float), and return `int` for `Eq`/`Ord`, `lhs` otherwise, with no `record_operator`. In `unary_type`, skip `reject_type_parameter` for `-` and `+` on a `floating_param` (the result is the operand without qualifiers); `-` and `+` on a vector of `T` lanes pass as today; any other unary operator on a vector with `lane_param` is the `'~' does not take 'T<4>', whose lanes are 'float' or 'double' (spec 7.11)` error. In `assign_type` (line 755), for `+=`, `-=`, `*=`, `/=` on a `floating_param` target call `convert_value(expr->rhs, target, expr->loc)` in place of `reject_type_parameter`; with a vector target of `T` lanes, call `adopt_beside(expr->rhs, target)` before `vector_operator_type`. In `conditional_type` (line 1336), call `adopt_beside` on each branch with the other's type before `branches_type`. Check: cases 3, 4, 6–9.
10. **`check_expr.cpp`, vectors and matrices:** add the rule of `## Internal Structure` to `vector_operator_type` and the scalar rule to `matrix_operator_type`. Check: cases 12–16.
11. **`check_expr.cpp`, conversions:** in `check_type_parameter_conversion` (line 356), `involved` becomes `lane_param(target) != nullptr || lane_param(value) != nullptr`, so `T<4>` and `float<4>` do not convert to each other. Check: case 17.
12. **`src/sema/check_compose.cpp`, `check_vector_list`** (line 581): when the lane is a `Param` and the item has no designators and is no list, check the item with a null target; if its type is no vector, `convert_value(value, target->base, value->loc)`; if it is one, check it with `check_conversion(_types.vector(target->base, value->sem->lanes), value->sem, value->loc)`. Check: case 11.
13. **`check_exact.cpp`, `check_exact_argument`** (line 98): before the `Param` branch's `check_type_parameter_conversion`, when `floating_param(to)` and the leaf is an adopted floating literal (`adoptable_literal`) that `fits_floating(text, float)` rejects, report the existing "takes no conversion" error with `names.fix` plus `; 'T' may be 'float'`, with the value's type `double`. Check: case 10.
14. **`check_expr.cpp`, casts:** add `floating_cast` per the decision, using `stored_lanes`. In `cast_type` (line 2546), call it first; when it is true, skip `reject_type_parameter`; when it is false and `lane_param` holds for either side's vector, report the vector cast error. Check: cases 18–20.
15. **`src/sema/check_macros.cpp`:** add `_closed` and `closed_type`; in `question_argument` substitute through `_closed`; in `macro_call_type`, ask the two closed questions of `## Internal Structure` when the blocking type's only type parameter is a `floating_param`, a statement asking once with `float`. Check: cases 21 and 22.
16. **`src/backend/c_printer.cpp`:** in `unconverted_text` (line 1191), a `FloatLiteral` whose `sem` is a `Param` prints with `f` appended when `active_instances().substituted(expr->sem)` is `float` and its text has no `f`/`F` suffix. In `base_type_text` (line 1002), a matrix whose base is named takes its element from `active_instances().type_argument(*base->name.local.type_param)->builtin`. In `paired_text` (line 287), read the column from `active_instances().substituted(expr->lhs->sem)`. Check: case 25's `sizeof` lines and case 26.
17. **Tests:** add `tests/run/float_type_parameters/` (`main.cove`, `expected.txt`) for cases 1–9, 11–16, 18, 19, 21, 25–27, and `tests/diagnostics/float_type_parameters/` (`main.cove`, `expected.txt`) for the error cases; add one test to `tests/std/source/math_test.cove` (case 28). Each test program's generated C must compile under `tests/run.sh`'s strict flags.
18. **Documents:** every item of `## Documentation Impact`, then `make PROFILE=release api-docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/ops.cove` |
| Modify | `src/sema/impls.cpp`, `src/sema/impls.h` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/types.cpp`, `src/sema/types.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/check_exact.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/run/float_type_parameters/main.cove`, `tests/run/float_type_parameters/expected.txt` |
| Create | `tests/diagnostics/float_type_parameters/main.cove`, `tests/diagnostics/float_type_parameters/expected.txt` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `docs/spec/2-modules.md`, `docs/spec/7-11-vector-types.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/7-17-matrix-types.md`, `docs/spec/8-generics.md` |
| Modify | `docs/rationale/generics.md`, `docs/tour.md`, `README.md`, `docs/from-c.md`, `docs/conventions.md`, `docs/std/ops.md` |
| Modify | `docs/api/std/ops.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/generics.md`, `.agents/ssot/bounds-and-operator-traits.md`, `.agents/ssot/vector-types.md`, `.agents/ssot/matrix-types.md`, `.agents/ssot/README.md` |
| Modify | `ARCHITECTURE.md` |

---

## Expected Behaviour

All cases are testable by `make test`: run cases print in `tests/run/float_type_parameters/expected.txt`, error cases in `tests/diagnostics/float_type_parameters/expected.txt`.

| # | Input | Result |
| --- | --- | --- |
| 1 | `lerp(1.0f, 3.0f, 0.25f)` and `lerp(1.0, 3.0, 0.25)` | `T = float` and `T = double`; prints `1.5` twice |
| 2 | `lerp(1, 3, 0)` (all `int`) | error at the call: `'int' does not satisfy the bound 'Float' of type parameter 'T' of 'lerp': only 'float' and 'double', unqualified, satisfy 'Float' (spec 8.7, 8.8)` |
| 3 | `larger(a, b)` inside `lerp`, `larger<U: ops::Ord>` | compiles: a Float-bounded `T` satisfies `Ord` |
| 4 | `T z = 0; z += a; z = -z;` | compiles; the result has type `T` |
| 5 | `T k = 16777217;`; `T k = 1e39;`; `T k = 1e-46;` | the errors of the adoption table |
| 6 | `a * N`, `constexpr int N = 3` | error `both operands of '*' must have type 'T'; cast another value to it, as in '(T)N' (spec 8.8)`; `a * (T)N` compiles |
| 7 | `a < 0.5 ? a : 0.5` | type `T`; both literals adopted |
| 8 | `a % b`, `a++`, `if (a)` | spec 8.4's existing error, unchanged |
| 9 | `a * __builtin_elementwise_abs(a)` | type `T` (was the false error "both operands of '*' must have type 'T'") |
| 10 | `T scale<T: ops::Float>(T x, T k = 0.1)` | error: `the default has type 'double', and parameter 'k' of type 'T' takes no conversion; 'T' may be 'float' (spec 7.13)`; `= 0.5` compiles |
| 11 | `T<4> v = { a, b, 0, 1 };`, `T<4> w = (T<4>){ v.xyz, 1 };` | compile; `(T<4>){ f3, 1 }` with `float<3> f3` is the error `cannot convert 'float<3>' to 'T<3>': a type parameter converts only to and from itself (spec 8.4)` |
| 12 | `T dot3<T: ops::Float>(T<3> a, T<3> b) { T<3> p = a * b; return p.x + p.y + p.z; }` on `Vec3f` and `Vec3d` | `T` inferred from the vectors; prints the dot products |
| 13 | `T<4,4> m`, `m * v`, `m * m`, `m * 2`, `m + m` | types `T<4>`, `T<4,4>`, `T<4,4>`, `T<4,4>`; the `double` copy uses the paired forms of `double<4,4>` |
| 14 | `v * (float)k` | the vector error of the vector table |
| 15 | `v < v`, `v == v` | the mask error of the vector table |
| 16 | `v % v`, `~v` | the lane-kind errors of the vector table |
| 17 | `float<4> f = v;` with `T<4> v` | error: `cannot convert 'T<4>' to 'float<4>': a type parameter converts only to and from itself (spec 8.4)` |
| 18 | `(float)a`, `(int)a`, `(T)3.5f`, `(T)u` with `U: ops::Float` | compile |
| 19 | `(T<4>)w` with `T<3> w` | compiles |
| 20 | `(int<4>)v`, `(T<4>)f4` with `float<4> f4` | the vector cast error |
| 21 | `T r = __builtin_elementwise_sqrt(a);`, `T<3> s = __builtin_shufflevector(v, v, 0, 1, 2);` | types `T` and `T<3>`; the copies print the calls unchanged |
| 22 | `double d = __builtin_sqrt(a);` | type `double`; `T r = __builtin_sqrt(a);` is `cannot convert 'double' to 'T'…` |
| 23 | `struct Ray<T: ops::Float> { T<3> origin; T<3> dir; }` with `Ray<float>` and `Ray<double>`; `Ray<int>` | the first two compile and print; `Ray<int>` is the bound error of case 2 |
| 24 | `impl ops::Float for Fixed {}` | error: `'Float' from std::ops takes no impl: 'float' and 'double' satisfy it, and no other type can (spec 8.8)` |
| 25 | `int half_size<T: ops::Float>(T x) { return (int)sizeof(x * 0.5); }` with `float` and `double` | prints `4` and `8`: the `float` copy prints `0.5f` |
| 26 | `T<16> v;`, `T<8> v;`, `U<4> v` with unbounded `U`, `U<3,3> m` | `T<16>`: `… so 'T<16>' does not fit, as 'T' may be 'double' (spec 7.11)`; `T<8>` compiles; the two lane errors of step 6 |
| 27 | `(T<4>, T) split<T: ops::Float>(T<4> v)` returning `v, v.w` | compiles: a type list of `T<4>` and `T` |
| 28 | `bool invertible_any<X: math::Matrix<T>, T: ops::Float>(const X *m) { T d = m.determinant(); return d > 1e-6 \|\| d < -1e-6; }` on a `Mat3f` and a `Mat3d` (`tests/std`) | both true for the identity |
| 29 | `typedef float Real; typedef Real<4,4> Mat4;` | error (now from the checker): `a matrix's elements are written 'float' or 'double', as in 'float<4,4>'; a typedef names the whole matrix: 'typedef float<4,4> Mat4;' (spec 7.17)` |

---

## Verification

- `make` and `make lint` pass.
- Size, from the worktree, against plan `trait-type-parameters`' tip, where this branch starts:

    ```sh
    base=$(git merge-base HEAD feature/trait-type-parameters)
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 560
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 330
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 420
    ```

- `cove emit` of `tests/run/float_type_parameters/main.cove` shows `0.5f` in the `float` copy of `half_size` and `0.5` in the `double` copy.
- `grep -n "a matrix's elements are written" src/parse/` finds nothing; `grep -n "a matrix's elements are written" src/sema/types.cpp` finds the message.
- `python3 tools/docs/gen_api.py --check` passes after `make PROFILE=release api-docs`; `docs/api/std/ops.md` shows `trait Float`, and its example builds (`api/examples`).
- The new and changed `tests/run`, `tests/errors`, `tests/diagnostics` checks pass alone, then `cove test` in `tests/std`, then the whole `make test`, run through the project's memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- Manual: in VS Code, hover `Float` in `<T: ops::Float>` and see its doc comment; complete after `ops::` and see `Float` among the traits.

---

## Documentation Impact

- **Spec:** [docs/spec/2-modules.md](../docs/spec/2-modules.md) line 128 (the macro-call paragraph: the closed question); [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md) (the table row at line 24 splits: `T<4>` for an unbounded `T` an error, for `T: ops::Float` a vector; a paragraph with the vector table of this plan); [docs/spec/7-13-exact-parameters.md](../docs/spec/7-13-exact-parameters.md) (one sentence: judged in `float`); [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md) (the element rule); [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.4 (a new part "Floating type parameters" with the adoption, operator and cast rules and their tables; the existing table's rows `(int)a`, `T z = 0;`, `a += b`, `-a` say "without `ops::Float`"), 8.7 (satisfaction and a `Float` column), 8.8 ("seven traits", `Float`, its rules).
- **Rationale:** [docs/rationale/generics.md](../docs/rationale/generics.md) gains a part "Floating type parameters": a whole-file example (`// lerp.cove`, `lerp` and `halfway` called with `float` and `double`) beside its generated C showing `0.5f` and `0.5`; why (one body for std::math's twins, research section 1); cost (none: each copy is the C a hand-written `float` or `double` function would be); not chosen (an open `Float` trait with impls; lane masks for `T<N>`, footnote no-masks; integer literals rounded in `float`).
- **Tour:** [docs/tour.md](../docs/tour.md), section 8's "Bounds and operators" (line 877): a paragraph and fragment with `lerp` and `halfway`.
- **README:** line 90, the Generics bullet, gains "and `ops::Float` for one body over `float` and `double`, with their vectors and matrices".
- **`docs/from-c.md`:** a row in the C-patterns table: "the same function written for `float` and for `double` (`lerpf`, `lerp`)" → "one generic over `T: ops::Float`".
- **Conventions:** [docs/conventions.md](../docs/conventions.md), "Functions" (line 553): a function whose `float` and `double` versions differ only in the type is one generic over `T: ops::Float`, its literals written without `f`.
- **`docs/std/ops.md`:** a row for `Float` in the table (lines 45–64) and a paragraph: what it allows, that it takes no impl.
- **API reference:** `make PROFILE=release api-docs` rewrites `docs/api/std/ops.md`.
- **Decisions:** [.agents/ssot/bounds-and-operator-traits.md](../.agents/ssot/bounds-and-operator-traits.md) Decisions: the user's decisions of 2026-12-20 (`ops::Float` as a closed bound; the element type carried by trait type parameters); Details: this plan's choices, open to change: unqualified satisfaction, no impl, the six operator traits implied, literal adoption and its exactness and range rules, `[[exact]]`, defaults and fitted constants judged in `float`, casts, compound assignment and unary `-`/`+` in and `++`/`--`/conditions out, the closed question. [.agents/ssot/vector-types.md](../.agents/ssot/vector-types.md) and [matrix-types.md](../.agents/ssot/matrix-types.md) Plan choices: `T<N>` sized as `double`, no mask (Known gaps: comparisons of `T<N>` lanes are errors; a pointer conversion between `T<4> *` and `float<4> *` stays left to C, as for `T *`); the typedef check moved to the checker. [.agents/ssot/generics.md](../.agents/ssot/generics.md): one line pointing to the bounds file. The index lines of the three files in [.agents/ssot/README.md](../.agents/ssot/README.md) gain "`ops::Float`".
- **[ARCHITECTURE.md](../ARCHITECTURE.md):** item 2 (the parser no longer rejects a named matrix element), item 4 (`floating_param`, adoption, `lane_param` in the vector and matrix rules, the closed question in `macro_call_type`), item 5 (the `f` suffix, the matrix spelling and `paired_text` read the copy's types).

---

## Potential Challenges

- **Adoption retypes a node after `check_expr` typed it:** `binary_type` must re-read `left` and `right` after `adopt_beside`, as the snippet does; any later code that caches `lhs`/`rhs` must use the re-read values.
- **A literal adopted in one place and read as `double` elsewhere:** the default printed at a call site is the default's text; the `float`-exact rule makes it exact there, so the C compiler's conversion loses nothing. Do not add a printer scope for defaults.
- **The closed question doubles libclang questions** for calls on `T`; the answers are cached by text per module, and only calls in generic bodies pay. Ask the second question only when the first gave a value.
- **`lane_mask` and `lane_size` read `builtin` of a `Param`,** whose default is `Int`: every path to them on a vector of `T` must be closed by the errors of step 10 first. `grep -n "lane_mask\|lane_size" src/sema/*.cpp` and check each caller.
- **Strict C flags:** `tests/run.sh`'s `STRICT_C` must accept every copy; if a copy warns, the cause is a missed `f` suffix or a missed error in the checker, not a flag to drop.
- **Plan `trait-type-parameters` changes `satisfies` and `check_bounds`** to take trait arguments; apply step 4 to their new signatures.

---

## Critical Files

- [src/sema/check_expr.cpp:1819](../src/sema/check_expr.cpp#L1819) — `convert_to_item`, the precedent for adoption (a literal retyped to `Str`).
- [src/sema/impls.cpp:219](../src/sema/impls.cpp#L219) — `find_operator_trait`, the precedent for knowing a trait of `std::ops` by name.
- [src/sema/check_impl.cpp:678](../src/sema/check_impl.cpp#L678) — `bounded_operator_type`.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp) — `binary_type` (1178), `vector_operator_type` (1237), `matrix_operator_type` (1265), `check_type_parameter_conversion` (355), `cast_type` (2539), `assign_type` (742), `unary_type` (1070).
- [src/sema/check_macros.cpp](../src/sema/check_macros.cpp) — `question_argument` (114), `macro_call_type` (180).
- [src/sema/types.cpp](../src/sema/types.cpp) — `valid_vector` (1132), `vector_type` (1162), `matrix_type` (1187), `substitute` (674).
- [src/backend/c_printer.cpp](../src/backend/c_printer.cpp) — `paired_text` (285), `base_type_text` (994), `unconverted_text` (1183); [src/backend/instances.cpp:374](../src/backend/instances.cpp#L374) — `type_argument`.
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.4, 8.7, 8.8; [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md); [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md).
- [plans/trait-type-parameters.md](trait-type-parameters.md) — the signatures this plan builds on.
- [research/lane-type-generics.md](../research/lane-type-generics.md) sections 5.2, 5.4 and 8 (in the main tree only).

---

## Non-Goals

- **Lane masks for `T<N>`:** comparisons of vectors of `T` are errors; a body compares lanes one by one or calls a builtin on `T` values. A mask type that follows `T` would need a second family of types; std::math's float code compares no vectors.
- **Methods on `T<N>` values, impls with `T` in their head, family impls, per-function hiding, and merging std::math's twins and quaternions:** plans 3 and 4. A body here calls functions, builtins and bound methods, not `v.length()` on a `T<3>`.
- **Adding `ops::Float` as a bound to `math::Vector<T>` and `math::Matrix<T>`:** plan 4, which merges the impls that would then be checked against it.
- **Adopting constants other than literals** (`N`, `1.0 / 3.0`, a `constexpr double`): they take a cast, `(T)N`, which says plainly that the value converts.
- **`long double`, `_Float16` and complex types as `Float`:** std::math has no such vectors and matrices; spec 7.11 has no `long double` lanes.
- **Pointer conversions between `T<4> *` and `float<4> *`:** left to the C compiler, as for `T *` today (an existing known gap of spec 8.4).

---

## Addendum: Size

Code lines, counted as the `## Verification` formula counts them, braces on lines of their own included:

| Part | Code lines |
| --- | --- |
| `is_float_trait`, `floating_param`, the impl error | 18 |
| `lane_param`, `valid_vector`, `vector_type`, `vector_attribute_type`, `matrix_type`'s `named` | 21 |
| `lower_vector`'s lane errors, `head_type`, `satisfies`, `check_bounds`' clause | 18 |
| `float_holds_range` and the split of `fits_floating` | 12 |
| `adoptable_literal`, `adopt_literal`, `adopt_beside`, `convert_to_item`'s branch | 46 |
| `binary_type`'s routing, `bounded_operator_type`, `unary_type`, `assign_type`, `conditional_type` | 37 |
| `vector_operator_type`'s rule, `matrix_operator_type`'s scalar rule | 25 |
| `check_vector_list`, `check_type_parameter_conversion`, `check_exact_argument` | 16 |
| `floating_cast` and `cast_type` | 20 |
| `_closed`, `question_argument`, the two questions, `closed_type` | 45 |
| C printer: the `f` suffix, `base_type_text`, `paired_text` | 11 |
| Declarations in `check_internal.h`, `impls.h`, `types.h` | 12 |
| **Total** | **about 265** |

The budget of 330 leaves a quarter for the conventions' braces and multi-line messages, which made earlier plans exceed their estimates by up to a third. The research report estimated 200 to 350 code lines for this layer ([research/lane-type-generics.md](../research/lane-type-generics.md) section 8).

---

## Notes

[^precedent-ops]: Searched for: how the compiler knows a trait of std by name (`find_operator_trait`, `OPERATORS`), how a bound adds operations to a type parameter (`bounded_operator_type`, `satisfies_intrinsically`), and how a value is retyped on conversion (`convert_to_item` for `Str` and slices). The operator traits are known by name and module, satisfied by built-in types with no impl, and refused an impl on built-in types; `Float` is the same kind of trait with an empty body and a closed set of types. No new mechanism is needed.

[^unqualified]: A type parameter bounded by `Float` is used as a vector's lane and a matrix's element, which take no qualifiers in their spelling (`vector_spelling` writes `typeof(const float __attribute__((vector_size(…))))` badly), and assigned to in arithmetic such as `a += b`. Allowing `const float` would make `T<4>` and `a += b` fail in one copy only. The operator traits keep ignoring qualifiers, as today.

[^operator-set]: The set is what std::math's `float` code uses (research section 4) plus what makes a `T` read like a `float`: unary minus and compound assignment are in that code's style elsewhere in std. `++` and `--` on a floating value are rare and mistaken more often than meant; a condition `if (t)` on a float is a C pattern that conventions avoid. Both stay errors, and can be added later without breaking code.

[^adoption]: Adoption gives the literal the type of every copy it ends up in: in the `float` copy `0.5f`, in the `double` copy `0.5`. Without it, `x * 0.5` on a `float` would compute in `double` and round back, which a hand-written `float` function does not do, and `T z = 0;` would be the error spec 8.4 gives today. Constants that are not literals were left out: retyping a named constant's use would make its expression's type differ from its declaration's, which hover and other readers of `Expr::sem` would then show, and a cast says the conversion plainly. `0.1` rounds in `float` as `0.1f` does, which is what the `float` function std::math has today writes; only values whose rounding would turn them into a different kind of number (overflow to infinity, underflow to 0, an integer that changes) are refused.

[^range]: Probed with clang 20 (`-Wall -Wextra -pedantic`): `x * 1e-46f` warns "magnitude of floating-point constant too small for type 'float'" (`-Wliteral-range`), `x * 1e-40f` (subnormal) and `x * 1.17549435e-38f` do not. Under `-Werror` the warning fails the copy, so the checker reports it at the literal, once, for every `T`.

[^exact-float]: These three places already require a constant to keep its value in the parameter's type (spec 7.13, 7.15, and the inference rule the user decided on, that a fitted constant must fit by value). With a `T` parameter, the narrowest type `T` can be decides, as at every call where `T` is decided. It also keeps the default's text exact when the caller prints it in a `float` context, where no substitution scope exists to add an `f`.

[^clang-vectors]: Probed with clang 20: `float4 * 0.5` and `float4 * 16777216` compile, `float4 * 0.1`, `float4 * 16777217` and `float4 * int_variable` are errors (a scalar converts to a vector's lane only without loss), `double4 * 0.1f` compiles. Printing `0.1f` in the `float` copy and `0.1` in the `double` copy makes every adopted literal valid beside a vector of either.

[^parser-matrix]: The parser rejected `Real<4,4>` because it cannot tell a typedef from a type parameter at a return type's position, where `T<3,3> f<T: ops::Float>(…)` names `T` before its declaration. The checker can, and the same message keeps `tests/errors/matrix_element_typedef` passing; it is now an error instead of a fatal one, so later errors in the file are reported too.

[^no-masks]: An ordering comparison of a `float<4>` gives an `int<4>` mask and of a `double<4>` a `long<4>` mask (spec 7.11), so no one type follows `T`; `==` holds the mask in a temporary of the same type. A mask family following `T` (`mask_of<T>`) was considered and left out: std::math's `float` code compares no vectors (research section 4), and a body can compare lanes, or call a builtin, whose closed question then reports that the result cannot be named. `%`, the bitwise operators and `~` do not exist for floating vectors in C.

[^closed-set]: `Float` has exactly two types, so asking libclang about both answers the call's type exactly instead of leaving it untold, which the research report proposed (leave such calls to C). The untold type would make `a * __builtin_elementwise_abs(a)` unusable in a body and every result need a cast; std::math's code calls `__builtin_elementwise_*` and `__builtin_shufflevector` on its vectors throughout. Two different type parameters would need four questions, and a parameter without `Float` has no closed set, so both keep today's answer.
