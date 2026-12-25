---
depends-on: [check-repeated-work, silent-wrong-results, c-questions-one-path, types-before-static-calls, checker-context, c-name-lookup]
---

# Enumerator Values — Implementation Plan

## Overview

Cove needs each enumerator's value and type before it can type the enum. Today it writes every enum's values as C before it has checked them, and asks libclang about the whole enum, also when it knows every value. Two functions type the unchecked values a second time and know only some forms. So correct programs such as `enum { ROOM = sizeof(p.data) }` get errors that say Cove cannot tell.

This plan gives an enumerator's value one path:

1. Cove evaluates it (`constant_value`).
2. If Cove does not evaluate it, the checker checks the expression as any other, and libclang is asked for that one value. The answer is kept with the enumerator.
3. The enum's underlying type follows from the values. libclang is asked once per program for each width the values need, not once per enum.

A question also declares each `constexpr` object once and names it, where it now copies the initializer at every use. That copying is why chains take time that triples per link.

The change is in `src/sema/check_constant.cpp`, with small edits in `check_macros.cpp`, `check.cpp`, `check_internal.h` and `types.h`.

**Size budget (hard), `src/`:** at most **270** added lines, and at least **80** more lines removed than added. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

---

## Wrong Results Today

Each row was run with the release build of the base branch, `feature/checker-context` at 155872af, since rebased to eec344e0 without a change to `check_constant.cpp`. The programs are in `## Expected Behaviour`.

| # | What goes wrong | Cause |
|---|---|---|
| 1 | A false "cannot tell" error for an `[[exact]] int` argument whose enumerator is `sizeof(p.data)`, `sizeof((int[3]){ 1, 2, 3 })`, `sizeof(f())` or `sizeof((&xs[1])[0])` | the value is written before it is checked |
| 2 | The same for `sizeof(g + g)` with `impl ops::Add`, and for `==` on vectors and a `?:` that converts to a slice | as 1 |
| 3 | The same for `sizeof(NAME)` with `constexpr char NAME[] = "abc";`, with libclang's `used type 'char[1]' where arithmetic or pointer type is required` | an array is written as a cast of its initializer |
| 4 | The same for a macro whose expansion names a local, as `USES_K + sizeof(int)` | the question stands outside a function |
| 5 | In `enum Big { H = 3000000000, N = H * 2, T = H + 1 }`, the index says that Cove does not evaluate `N` and `T`, and `[[exact]] long` refuses them | an enumerator beyond `int` has no type inside its own enum |
| 6 | In `enum Ty { TA = sizeof(int), TC = (typeof(TA))7 }`, the same for `TC`. `typeof(TA)` keeps the unknown type | as 5 |
| 7 | **A wrong value.** With `constexpr int K = __LINE__;` on line 10 and `#define ADDK(x) (K * 0 + K + (x))`, Cove takes `ADDK(1000)` for the constant 1002. The program's value is 1010 | a local the expansion names is declared before the lines that refuse `__LINE__` |
| 8 | `sizeof(typeof(get_of(&p)))` in an enum outside a body gets `cannot infer type parameter 'E'`, which is false. The error that applies, that a type definition cannot name a function, is not the one shown | enums are decided before the traits' type arguments are read |
| 9 | `int a[ID(XS[0])]` with `constexpr int XS[2] = { 3, 4 };` gets the error that the length is not constant, and `enum { EE = ID(XS[1]) }` the reason `expression is not an integer constant expression`. clang takes both | an object with a brace list is written as a stand-in, whose value C cannot read |
| 10 | Chains of unknown values take three times as long per link (below) | text is copied at every use |

Row 10, for `A<n> = A<n-1> + A<n-1> - A<n-1>` from `A0 = sizeof(int)`, `cove check`, cold:

| Links | enumerators | `constexpr` objects, last in an enumerator | `constexpr` objects, last in `int a[ID(A<n>)]` |
|---|---|---|---|
| 9 | 0.09 s | 0.08 s | |
| 11 | 0.5 s | 0.5 s | |
| 12 | 1.5 s, 255 MB | 1.5 s, 182 MB | 4.4 s, 1.2 GB |
| 13 | 4.5 s, 589 MB | | |

---

## What It Costs Today

Questions to libclang, counted by a library loaded into the base's compiler that logs each parse, with an empty cache:

| Program | All questions | Enum questions now | Expected after |
|---|---|---|---|
| `cove check --tests` in `tests/std` | 305 | 12 | 2 |
| `cove check` of each `tests/run/*/main.cove` | 6083 | 343 | about 120 |
| the same for `tests/diagnostics` and `tests/errors` | 2419 | 106 | about 75 |

Of the 343, about 330 are enums whose values Cove knows. "Expected after" was computed from the logged questions.

**The gain in time is small for std.** The 12 questions take 0.47 s of 15 to 18 s with an empty cache, and nothing with a filled one. The reasons for the change are the wrong results, the chains and the second typer that goes.[^time]

---

## Architecture Decisions

### The checker checks a value before a question writes it

Where Cove does not evaluate an enumerator's value, `check_expr` runs on it first. Then `written_constant` reads `Expr::sem` and what the checker recorded.

This is what a macro call's question already does ([src/sema/check_constant.cpp:1170](../src/sema/check_constant.cpp#L1170)). The enum question becomes the same kind of question, and `MacroQuestion::at`, which told the two apart, goes. So do `indexed_type` and `cove_operator`.

A value Cove evaluates is not checked early, so its diagnostics stay where they are.

### Each unevaluated value is asked for once, by itself

An enumerator's value is asked for when its turn comes, after those before it are known. So the later ones, other enums and macro questions write it as a number. No question holds another enumerator's text.[^per-value]

`EnumeratorValue` keeps two answers apart:

- `value`, what spec 7.13 says Cove knows. It stays "not evaluated" for `sizeof(int)`, so the index and `[[exact]]` treat it as today.[^public]
- `in_c`, the value the C compiler computes. Only types and questions read it.

| Enumerator | `value` | `in_c` |
|---|---|---|
| `A = 4` | 4 | 4, `int` |
| `B = sizeof(int)` | not evaluated | 4, `int` |
| `C`, after `B` | not evaluated | 5, `int` |
| `H = 3000000000` | 3000000000 | 3000000000, `long` inside the enum |
| `U = 2147483647 + 1` | undefined | -2147483648, `int`, as clang folds it (user decision, 2026-12-17) |
| `X = counted`, a variable | not evaluated | none; `why` holds libclang's reason |

### The underlying type is asked by width

C lets an enum have any integer type that holds its values, and clang picks one by the number of bits they need, the flags and the attributes. So the question holds one enumerator that needs as many bits as the enum's values:

| Values from … to … | Width, signed | Enumerator asked |
|---|---|---|
| 0 to 6, or 0 to 255 | 8, no | 1 |
| 0 to 100000 | 32, no | 65536 |
| -1 to 127 | 8, yes | -1 |
| -1 to 128 | 16, yes | -129 |
| -1 to 2147483648 | 64, yes | -2147483649 |
| -1 to 2^63 | 128, yes | -(2^63) - 1, which clang warns of |

An enum without attributes is asked about in the program's first module, so each width is asked for once. One with attributes is asked about in its own module, as a header may define a name in an attribute.

libclang still gives every type, as the user decided (2026-12-01). Cove copies nothing of clang's choice but that it goes by width.[^width]

### A question declares a `constexpr` object once

`written_name` adds `constexpr int __cove_constant_<n>__ = <initializer>;` to the question's `locals` the first time the object is met, and writes the name each time. The precedent is `declare_expansion_local` ([src/sema/check_macros.cpp:414](../src/sema/check_macros.cpp#L414)), which declares a local the same way.

Any other `constexpr` object, such as an array or one with a brace list, is a stand-in of its type under `sizeof`. Elsewhere it blocks the question with a reason that names it, as a stand-in has no value and C would call it no constant.

### A value that depends on its place is refused for its constants too

`question.locals` is written a second time after `refused_names()`. There a `constexpr` whose initializer reaches `__LINE__` has no value, so neither has what uses it. This closes row 7.

### Enums are decided after the traits' arguments are read

`check_types` opens the enums first, then runs `lower_trait_arguments` and `check_impls`, then decides the enums outside bodies. An enum that one of the two steps needs is still decided when its type is first made, by the hook `TypeTable::decide_enum`.

### An object's value is always kept

`object_value` keeps no unknown value while `_deciding_enums` is true. The flag goes, and every value is kept, but in a copy's `static_assert`. An enum is decided when its type is first made, so a value can change later only in a cycle, which is an error.[^cycle]

---

## Internal Structure

**`check_internal.h`:**

```cpp
/** An enumerator's value as Cove knows it (spec 7.13) and as the C compiler computes it, which its enum's type needs. */
struct EnumeratorValue {
    ConstantValue value;            // without a type, which the enum decides (enumerator_type)
    ConstantValue in_c;             // Known with the type it has inside its enum (C23 6.7.3.3); None for none
    const SemType *why = nullptr;   // where in_c is None: an unknown type with the reason
    bool exact = true;              // in_c is the same wherever the enumerator stands and rests on no Cove tag
};
```

`MacroQuestion` loses `at` and gains:

```cpp
    std::unordered_map<const Decl *, std::string> constants;  // the C of a use of each `constexpr` object it declares
    bool unevaluated = false;        // what is being written is an operand of `sizeof`
```

**The values:**

```cpp
const std::vector<EnumeratorValue> &Checker::enum_values(const TagDecl &tag) {
    lower_tag(&tag);  // decides the enum first, which builds the values of one without a fixed type
    auto [kept, is_new] = _enum_values.try_emplace(&tag);
    std::vector<EnumeratorValue> &values = kept->second;

    if (is_new) {
        Enter own(*this, {.module = spelling_module(tag.loc)}, tag.in_body);

        for (const Enumerator &enumerator : tag.enumerators) {
            values.push_back(enumerator.value != nullptr ? written_value(enumerator) : next_value(values));
        }
    }

    return values;  // partly built while an enumerator's value names an earlier one
}
```

While `values` is shorter than the enum, its size is the index of the enumerator being built.

- **`next_value(values)`**: 0 of type `int` for the first. Else the previous one with 1 added to each Known half. The type stays when it holds the value; else it is `long`, or `unsigned long` after an unsigned type, when that holds it; else `in_c` is None with an unknown `why`. A half that is not Known, `why` and `exact` are copied.
- **`written_value(enumerator)`**: `constant_value`. If Known, `in_c` is that value, of type `int` when `int` holds it, else of its own type. Else it checks, writes and asks, as below. State `None` becomes `Unevaluated`, as today.

**The question of one value**, `V` being the text of `written_constant`. It is written with `MacroQuestion::in_function` and asked with `warnings` true:

```c
    { enum { __cove_e__ = V }; __typeof__(char[__cove_e__ ? 1 : 1]) *__cove_constant__; __auto_type __cove_integer__ = +__cove_e__; }
    { __typeof__(V) *__cove_result__; }
    #define __LINE__ __has_include      // refused_names()
    { <question.locals>
      <computed_length_type("!~(" V ")")> *__cove_fixed__; }
```

The first block must be one line. `read_answer` drops the probes of a line with an error, so `constant` is empty when C rejects the value. `src/sema/c_headers.cpp` needs no change.

| Answer | Result |
|---|---|
| `problem` is `ENUM_TOO_LARGE` | `in_c` None, `why` = `too_large_enum` |
| `constant` is true and `integer` is set | `in_c` = `integer`, of type `int` when it holds it, else of `value`'s type; `exact` = `question.told_exactly() && answer.fixed` |
| else | `in_c` None, `why` = `libclang gives no underlying type of '…': <problem>` |

A blocked question gives `why` = the blocking type's reason and `, so Cove cannot ask libclang the underlying type of '…'`, or the blocking type itself when it has no reason. Both texts are those of `decide_enum` today.

**The width:**

```cpp
/** A value that needs as many bits, and a sign, as the values from `low` to `high` do: 8, 16, 32, 64 or more. */
WideInt value_of_width(WideInt low, WideInt high) {
    constexpr uint32_t NARROWEST = 8;  // the bits of `char`, the narrowest type an enum may have
    uint32_t width = NARROWEST;

    while (width < WIDE_BITS &&
           (low < -(WideInt{1} << (width - 1)) || high >= WideInt{1} << (low < 0 ? width - 1 : width))) {
        width *= 2;
    }

    WideInt half = WideInt{1} << (width / 2);

    return width == NARROWEST ? (low < 0 ? -1 : 1) : low < 0 ? -(half / 2) - 1 : half;
}
```

`low` and `high` start at 0 and take in every `in_c`.

**The one rule of `written_constant`** for what C does not have as written. An expression is *Cove's own* when it is one of these:

| Form | Known by |
|---|---|
| a member access, compound literal, `??`, `?.`, sub-slice, a call of a Cove function | its kind, as today |
| an index of a slice | `slice_element(expr->lhs->sem)` |
| an operator trait's operator | `expr->bound_trait` |
| `==` and `!=` on vectors, any operator on a matrix | an operand's `sem` |
| what the checker converted to a slice or `Str` | `expr->converted_from`, `expr->str_literal` |

What is Cove's own is written as `written_stand_in(expr->sem)` when `question.unevaluated` is set, when `runtime_operand(expr)` is true, or when it is an index of a slice. Else it blocks the question with today's text, `holds a member access, which Cove does not write in a question`. An operator is named `an operator of Cove's own` there.

An expression without a `sem` is no index of a slice and no operator of Cove's own, and blocks where it is Cove's own by its kind.

Examples, with `struct Pair { int a; int b; }`, `origin` a variable and `PP` a `constexpr` object of it:

| Value | Written as | Result |
|---|---|---|
| `sizeof(origin.a)` | `sizeof((*(__cove_value_0 *)0))` | 4 |
| `origin.a` | `(*(__cove_value_0 *)0)` | C's reason: not a constant |
| `PP.a` | blocked | Cove's reason: a member access |
| `sizeof(PP.a)` | as the first | 4 |

---

## Ordered Implementation Steps

0. **Keep the old compiler.** Before the first edit, run `make PROFILE=release` in the worktree and `cp build/release/cove build/release/cove-old`.

1. **Tests first.** Add the tests of `## Expected Behaviour`. Each new row fails with the old compiler.

2. **`check_internal.h`.** Add `EnumeratorValue`. Change `MacroQuestion` as above. `_enum_values` holds `std::vector<EnumeratorValue>`. Remove `_enumerators_in_progress`, `_deciding_enums`, `indexed_type`, `cove_operator` and `enum_constants_type`. Declare `written_value` and `next_value`. Rename `decide_enum_types` to `open_enums`.

3. **The order.** In `check_constant.cpp`, `open_enums` registers every enum and sets the hook, and does nothing else. In `check.cpp`, `check_types` calls `open_enums`, `lower_trait_arguments`, `check_impls`, `decide_enums(false)`, then goes on as today.

4. **`object_value`.** Drop the test of `_deciding_enums`. Correct its comment and that of `_object_values`.

5. **The values.** Rewrite `enum_values`, and add `written_value` and `next_value`, as above. Around `check_expr(enumerator.value)`, put `Scoped` on `_at.literal_beside_str` and `_at.slice_conditionals`, both empty, and call `settle_conditionals()` in that scope. An enum in a body has no `Enter` of its own, and its `?:`s must have their type before the question is written.

6. **The types.** `enumerator_type` gives the first that applies:

    | Case | Type |
    |---|---|
    | the enum has a fixed type | the enum's |
    | the enum is being built, and the enumerator is not built yet | the silent unknown |
    | the enum is being built | `in_c`'s type, else `why` |
    | every `in_c` is Known and `int` holds it | `int` |
    | a Known `in_c` is outside `int` | the enum's |
    | else | the enum's `underlying`, which is unknown and has the reason |

    `enumerator_value` gives None for one not built yet, `value` when it is not Known, and else `value` with `enumerator_type`, or Unevaluated when that type is unknown. `unknown_value`, `keep_enum_values` and `check_tag` ([src/sema/check.cpp:440](../src/sema/check.cpp#L440)) read `.value`.

7. **`decide_enum`.** The part for a fixed type stays. The rest calls `enum_values(decl)`. If an `in_c` is None, `underlying` is the first one's `why`. Else it asks `enum_question(decl.attrs, value_of_width(low, high))`. `enum_question` keeps its `_Generic` over the integer types and loses the values, the head and the arm for constants of the enum's type. Remove `TagInfo::enum_typed_constants` from `types.h`.

8. **`written_constant`.**
    - Take the known value only for a Cove name, as macro questions do today.
    - Apply the rule of `## Internal Structure` before the `switch`. Remove what it replaces from the `switch`.
    - `SizeofExpr` writes its operand with `Scoped unevaluated(question.unevaluated, true)`.
    - An index writes both operands first, also when a stand-in replaces it, as writing them finds an enumerator named too early.

9. **`written_name`.**
    - An enumerator with a Known `in_c`: that value cast to `integer_type_of(enumerator_type(enumerator))`, which is the enum's type where the enum is complete, and `question.exact &= exact`. A type Cove cannot tell blocks the question, as today.
    - One not built yet blocks with `<subject> names '…' before C declares it`, whichever enum it is of.
    - Any other enumerator blocks with its enumerator's `why`.
    - A `constexpr` object that `question.constants` has: that text. Another one of arithmetic or pointer type is checked in its own place (`Enter` with `place_of(*object.group)`, unless `in_body`, and `check_expr` of the initializer), then declared and noted. The use is `((T)__cove_constant_<n>__)`. The line is added to `question.locals` after its initializer is written, so what it names stands above it.
    - Any other `constexpr` variable, by its group's storage: a stand-in when `question.unevaluated` is set, else the question blocks with `<subject> names the 'constexpr' object '…', whose value Cove does not write in a question`. `constexpr_object` gives null for one with a brace list, so test the storage.
    - Any other Cove name is a stand-in, as today.
    - A C name always calls `declare_expansion_locals`. `written_call` does too.

10. **`constant_answer`.** Write `question.locals` again after `refused_names()`, inside the block of `__cove_integer__`.

11. **`declare_expansion_local`** ([src/sema/check_macros.cpp:373](../src/sema/check_macros.cpp#L373)): no change but its comment, where it names the enum question.

12. **Check the invariants** of `## Verification`, then compare the old and new compilers.

13. **Documents**, as `## Documentation Impact` says.

### Where this meets c-name-lookup

[c-name-lookup](c-name-lookup.md) is implemented below this branch. It replaces `find_in_c_file` and `macro_at` by `c_meaning` in `check_exact.cpp`, `check_expr.cpp`, `check_macros.cpp` (near line 688), `check_type.cpp` and `check_c_names.cpp`. It changes no line of `check_constant.cpp`, and none that the steps above change in `check_macros.cpp`. `c_value_type` and `NamePath::c_decl` stay, so no step depends on it. Line numbers in this plan are those of 155872af.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_constant.cpp`, `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_macros.cpp` (a comment), `src/sema/types.h` |
| Modify | `tests/diagnostics/enum_underlying_asked/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/enum_values/` (`main.cove`, `values.h`, `expected.txt`) |
| Modify | `ARCHITECTURE.md`, `docs/spec/7-4-lowering.md`, `docs/spec/7-13-exact-parameters.md`, `.agents/ssot/enum-types.md`, `.agents/ssot/macro-calls.md` |

---

## Expected Behaviour

All cases are testable.

### `tests/diagnostics/enum_underlying_asked`

These lines change from a warning that Cove cannot tell to the error that `.x` needs a struct, with `unsigned int`: `Wrapped`, `Untyped`, `Added`, `CAdded`, `Lanes`, `Branch`, `Stored`, `Text`, `Member` and `Sliced`. Correct the comments beside them. The others stay: `Bad`, `Huge`, `Fwd`, `FwdIdx`, `HB_V` and `ID(hb)` are still ones Cove cannot tell, with the same reasons.

### `tests/diagnostics/enum_values`

One table-driven program. `take_int`, `take_long` and `take_bool` have one `[[exact]]` parameter. `values.h` holds `#define ID(x) (x)`, `#define USES_K (K + 1)` and `#define ADDK(x) (K * 0 + K + (x))`. `struct Packet { char data[64]; int n; }` has a variable `pk`, `Pair` a `constexpr` `PP = { 7, 2 }`.

The rows have the numbers of `## Wrong Results Today`; 11 to 13 pin what must stay.

| Row | Enum, in a function unless noted | Use | Expected |
|---|---|---|---|
| 1 | `ROOM = sizeof(pk.data)`, `LIT = sizeof((int[3]){ 1, 2, 3 })`, `CALL = sizeof(first())`, `ADDR = sizeof((&xs[1])[0])` | `take_int` of each | no error |
| 1b | outside a function, `CELL = sizeof(((struct Cell *)nullptr)->c)` | `take_int(CELL)` | no error |
| 3 | `NAMED = sizeof(NAME)` | `take_int(NAMED)` | no error |
| 9 | `EE = ID(XS[1])` with `constexpr int XS[2] = { 3, 4 };` | `((enum E)0 + 0).x`, and `int a[ID(XS[0])] = {};` | cannot tell: names the `constexpr` object `XS`; no error for `a` |
| 4 | `LOCAL = USES_K + sizeof(int)` beside `constexpr int K = 3;` | `take_int(LOCAL)` | no error |
| 5 | `enum Big { H = 3000000000, N = H * 2, T = H + 1, V }` outside | `take_long` of `N`, `T`, `V`; `take_bool(N)` | no error; the last names the constant 6000000000 |
| 6 | `enum Ty { TA = sizeof(int), TC = (typeof(TA))7 }` outside | `take_long(TC)` | no error |
| 7 | `constexpr int K = __LINE__;` | `take_bool(ADDK(1000))` | `has type 'int', and its [[exact]] parameter of type 'bool' takes no conversion`; no value is named |
| 7b | `enum L { LL = __LINE__ }` | `take_bool(ID(LL + 1000))` | as row 7, as today |
| 8 | outside, `sizeof(typeof(get_of(&p)))` | | no `cannot infer`; only the error that a type definition cannot name the function |
| 10 | 13 links of enumerators, of `constexpr int` and of `constexpr double`, each naming the one before three times | the last in an enumerator, and in `int a[ID(…)]` | no error |
| 11 | `U0 = 2147483647 + 1`, and `V0 = U0 + sizeof(int)` in another enum | `((enum V)0 + 0).x` | `unsigned long`, as today |
| 12 | `W0 = PP.a` | `((enum W)0 + 0).x` | cannot tell: holds a member access, as today |
| 13 | `enum P { PA = QA + sizeof(int) }` and `enum Q { QA = PA + sizeof(int) }` | `((enum P)0 + 0).x` | cannot tell: `'PA' before C declares it` |

`tests/diagnostics/enum_short_types` covers `-fshort-enums`. Add to it an enum for each row of the width table that it lacks, with the type clang gives (`.x` on the enum's value plus 0 shows the promoted type, so use a cast of 300 to tell the 8-bit ones, as `take_bool` there does): `unsigned char` for 0 to 255, `unsigned int` for 0 to 100000, `signed char` for -1 to 127, `short` for -1 to 128, `long` for -1 to 2147483648.

### Intended changes elsewhere

- An error in an enumerator's value that Cove does not evaluate, in an enum outside a body, is reported before the errors of the modules, and errors about impls come before it. In a test's `expected.txt` only the order of lines may change.
- The index gives the value of an enumerator like `N` in row 5 and a type for a name like `TA` in row 6, in place of a reason and no type.
- A cycle between two enums' values has a reason where it had none.
- An array length that a macro takes from an element of a `constexpr` array is left to the C compiler, as any macro's use whose value only it knows.

---

## Verification

**Size**, against the commit the branch starts from:

```sh
git diff --numstat <base>...feature/enumerator-values -- src |
    awk '{ a += $1; d += $2 } END { print "added", a, "net", a - d }'
```

Added is at most 270, net at most -80.

**Invariants:**

- `grep -rnE 'indexed_type|cove_operator|enum_constants_type|enum_typed_constants|_enumerators_in_progress|_deciding_enums|decide_enum_types|question\.at\b' src ARCHITECTURE.md` finds nothing.
- `git diff --stat <base> -- src/sema/c_headers.cpp src/sema/c_headers.h` is empty.

**Same output.** For each `tests/run/*/main.cove` and `tests/diagnostics/*/main.cove`, with the test's `flags` file, run in the test's directory with `cove-old` and `cove`, each with its own `XDG_CACHE_HOME`:

- `emit -d <out>`, then `diff -r` of the two directories and `diff` of the two stderr texts;
- `check --index`, then `diff`.

Do the same for `tests/std` with `check --tests --index`. The only differences are those named in `## Expected Behaviour`.

**Questions.** Run `cove check --tests` in `tests/std` with an empty `XDG_CACHE_HOME`, then count the answers: `find "$XDG_CACHE_HOME" -type f -exec cat {} + | grep -ac '^result '`. The count is about 10 lower than with `cove-old`.

**Time.** Outside the test, a generated chain of 100 links of each kind of row 10 takes under 1 s. Run it with `timeout 40` and `ulimit -v 8000000`: today 13 links take 4.5 s. `check --tests` of `tests/std` with a filled cache is no slower than with `cove-old`, about 1.1 s.

**Tests:** `make test ONLY='diagnostics/enum* diagnostics/exact* diagnostics/constant* diagnostics/macro* diagnostics/c_header_macros diagnostics/variable_length_arrays diagnostics/declaration_places run/declaration_places run/exact_parameters run/file_scope_later_constants project/test_index* project/test_vscode'`, then `make lint`.

---

## Documentation Impact

- **`docs/spec/7-4-lowering.md`**, the item "An enum computes as its underlying type": the type is asked by the width of the values. A value Cove does not evaluate is asked for by itself. Of the list of values whose type Cove cannot tell, a member access, a compound literal and an operator of Cove's own stay only where C evaluates them, outside `sizeof`. Remove the index that Cove types only when it checks the value, the sub-slice, a call of a Cove function and a macro whose expansion names a local.
- **`docs/spec/7-13-exact-parameters.md`**, "enumerators of Cove's enums": inside its own enum an enumerator is an `int` when `int` holds its value, else of its value's type. libclang tells a value Cove does not evaluate, "asked with the enum's definition" goes.
- **`ARCHITECTURE.md`**, items 4 and 6 and the driver's: the order of `check_types`, `enum_values`, `EnumeratorValue`, the two questions, `question.constants`. `grep -oE 'decide_enum_types|enum_typed_constants|__cove_e<k>__|_enum_values' ARCHITECTURE.md` lists the places.
- **`.agents/ssot/enum-types.md`:**
    - Close both known gaps: an operand Cove types only when it checks the value, and the chain of `constexpr` objects.
    - The decisions "Ask libclang for the type", "Typed pointer `+` and `-`" and "Cove's own operators get Cove's reason" (user, 2026-12-17) get a line that this plan types these values where C does not evaluate them, and that the last one's reason stays where C does. The change to the last one is a user decision (2026-12-25): one of Cove's own operators under `sizeof` gives the exact value, as `PAIR = sizeof(g + g)` in a function body. At file scope the error of spec 7.4 stays, as the operator is a function there.
    - In the plan choices, rewrite the entries on how an enum is asked and which forms block. "Not chosen: checking the values before the enum is decided, which would check them twice" goes: `check_expr` keeps its answer.
- **`.agents/ssot/macro-calls.md`:** correct the choice that a call depending on `__LINE__` has no value: until this plan it had a wrong one through a `constexpr` local. The gap about `#define ROOM (__LINE__ + 1)` stays, as the headers' reading causes it.
- **No change** in the tour, the rationale, the README and `docs/std/`: none describes how the type is found.

---

## Potential Challenges

- **A value is needed while the traits' arguments are read.** An enum named in an impl's head or a bound is decided then, before all lists are read, as every enum is today. Only such an enum can still get the false error of row 8.
- **`enum_values` calls itself** through `lower_tag` and the hook. `decide_enum` takes the enum from `_open_enums` first, so the inner call builds the values and the outer one finds them.
- **A reference to a vector that grows.** `written_value` runs code that reads `_enum_values`. Hold no reference to an element across it. The map's nodes stay in place.
- **100 links of `constexpr` objects nest 100 calls** of the evaluator and the writer. That is no deeper than an expression with 100 parentheses.
- **`exact` is lost silently.** A macro question that writes an enumerator's number must take over its `exact`. Row 7b fails if it does not.
- **A `constexpr` object checked early** is checked in its own place, and `_constants_placed` is still false then, as for any declaration asked for ahead of its turn.

---

## Critical Files

- [src/sema/check_constant.cpp:506](../src/sema/check_constant.cpp#L506) — `constant_value` and the evaluator, unchanged but for `object_value`
- [src/sema/check_constant.cpp:571](../src/sema/check_constant.cpp#L571) — `constant_answer`, the precedent for a question about a checked expression
- [src/sema/check_constant.cpp:859](../src/sema/check_constant.cpp#L859) — `enum_values` to `decide_enum`, which this plan rewrites
- [src/sema/check_constant.cpp:1074](../src/sema/check_constant.cpp#L1074) — `written_constant`, `written_name`, `indexed_type`, `cove_operator`
- [src/sema/check_macros.cpp:373](../src/sema/check_macros.cpp#L373) — `declare_expansion_local`, the precedent for declaring a constant in a question
- [src/sema/c_headers.cpp:4414](../src/sema/c_headers.cpp#L4414) — `read_answer`, which reads the probes
- [plans/implemented/checker-context.md](implemented/checker-context.md) — `Place`, `Enter`, `Scoped`, and when an enum in a body is decided

---

## Non-Goals

- **Showing libclang's value as Cove's own**, so that the index says 4 for `WORD = sizeof(int)`. Spec 7.13 says that Cove does not evaluate `sizeof`. `in_c` makes the change small if it is wanted.
- **`sizeof` in a question of a Cove struct with an alignment or packing.** A question still leaves them out. `exact` keeps such a value from being used as known.
- **Values beyond 64 bits that only libclang knows.** They stay ones Cove cannot tell, with clang's warning as the reason.
- **Lowering types once** (report, 3.5).

---

## Notes

[^size]: Removed: `indexed_type` and `cove_operator` (about 115 lines with comments), most of `enum_question`, `enum_values` to `enumerator_value` and `decide_enum` (about 150 of 230), and about 90 of the 190 lines of `written_constant` and `written_name`. Added: about 45 for `written_value` and its question, 20 for `next_value`, 20 for the width, 25 for the one rule, 20 for declared constants, 15 for the struct, and the rewritten rest.

[^time]: Measured on 155872af with a library loaded by `LD_PRELOAD` that wraps `clang_parseTranslationUnit2` and `clang_reparseTranslationUnit`. A question costs about 2 ms when the module's C file has been parsed already, and 20 to 95 ms when it is the module's first, as libclang then builds the precompiled start of the file. A later question of the module would pay that instead, so not all of the 0.47 s is won. Over `tests/run`, enum questions are 5.9 s of 60 s.

[^per-value]: An enum with many values Cove does not evaluate asks more questions than now, one each. The tests have about a dozen such enumerators in all. One question for the whole enum was rejected: `typeof(TA)` in a later value needs `TA`'s type before the enum's definition is complete (row 6), and the text of one value would again hold that of others.

[^public]: The user decided on 2026-12-17 that a constant whose value Cove does not evaluate passes `[[exact]]` only by its type. Making libclang's value public would change which arguments pass, so it is a question for the user and not part of this plan.

[^width]: Checked with clang 20, with and without `-fshort-enums`, for 18 ranges of values. Without the flag: `unsigned int` up to 32 bits, `int` with a negative value, then the `long` types. With it: `unsigned char`, `signed char`, `unsigned short`, `short`, and so on. A range that needs more than 64 bits gives the warning `-Wenum-too-large`. Finding the type from the flags without asking was rejected: a target may shorten enums without the flag. Asking with each enum's own lowest and highest value was rejected, as 0 to 1 and 0 to 2 would be two questions.

[^cycle]: `constexpr int K = B;` beside `enum E { A = K, B = 2 }` is the one shape found: `K` is evaluated while `E` is built, before `B`. `cove check` reports it, `'K' cannot be declared: Cove cannot order it before the declarations its type or initializer names`.

---

## Implementation Notes

All are pending review by the user.

- **One type field.** The plan's `EnumeratorValue` has `in_c` with a type and `why`. It has `in_c` as a number and one `type`: the type the enumerator has where it is named, inside its enum until the enum is decided and outside it afterwards, or the unknown type with the reason where `in_c` is none. `decide_enum` sets the outside type once, so `enumerator_type` reads it and the plan's six cases are not worked out at each use.
- **An enumerator named too early is noted by the checker.** The plan finds one by writing both operands of an index. The checker rewrites `s[i]` to `s.at(i)[0]`, so its operands no longer stand in the index, and `sizeof(f(B))` with a later `B` was not found either. `built_value`, which every use asks, notes it while the value is checked (`_named_early`). An index of a slice needs no rule of its own, as it is a call of a Cove function once checked.
- **A macro's use is checked before its question.** The plan checks a value only after `constant_value`, but `constant_value` itself asks libclang about a macro's call, and a question reads what the checker found. Unchecked, `ID(sizeof(v == v))` with a header's vector `v` got the value 16, and is 1. `constant_answer` checks the use, and `object_value` an initializer it does not evaluate. So an error in a macro's argument in an enumerator's value is reported early too.
- **`1` more than the greatest `long`** wraps, as clang has it: in `enum { A = 9223372036854775807, B }`, `B` is the least `long`, which the index now shows too; it showed 9223372036854775808. After the greatest `unsigned long` comes 0. In an enum with a fixed type it stays the error it was.
- **What C has is written as C has it.** Step 9 gives a reason instead for a member access, a compound literal and a `constexpr` object with a brace list. A value C needs was missing there: `COUNT(PRIMES)`, with a header's `sizeof(a) / sizeof((a)[0])`, lost the type it had, and a stand-in in the object's place hid the variable `n` of `ROUND_UP(n, COUNT(PRIMES))`. The question now declares each such object once with its initializer (`written_initializer`), as it does a scalar, and with its lengths as written, so `[]` has the length its list gives. So `ID(PRIMES[1])`, `PP.a` and `ID(PRIMES[2])` as an array's length have their values, where `W0 = PP.a` could not be told and the length was a false error.
- **libclang tells whether a value is needed.** The forms left (`??`, `?.`, Cove's own operators, a swizzle, a sub-slice) are constant in no C, but a header macro's `sizeof` may hold one, which Cove does not parse. So a stand-in is always written and noted (`MacroQuestion::unwritten`), and the note is the reason only where libclang finds no constant.
- **`value_of_width`** has no case of its own for 8 bits: it gives 16 and -9 there.
- **The test of row 8** is a program of its own, `tests/diagnostics/enum_value_inferred`, as the backend reports its error only where the checker reports none. `tests/diagnostics/member_macro_calls` changes in the order of its lines.
- **The index** also gives a value to an enumerator whose macro's argument is an enumerator Cove does not evaluate, as `LATER = SPACE(SELF)` with `SELF = sizeof(int)`, as it did outside the enum.
