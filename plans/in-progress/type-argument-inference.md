---
depends-on: [type-parameter-defaults]
---

# Type-Argument Inference — Implementation Plan

## Overview

A call of a function with type parameters of its own may leave out its type arguments, which are then inferred from the types of the call's arguments: `max(a, b)` is `max<int>(a, b)` for two `int`s, `arena.at(r)` is `arena.at<Item, uint32_t>(r)` for a `Ref<Item>`, and `arena.ref(p)` is `arena.ref<Item, uint32_t>(p)`, `I` taking its default. An inferred call makes the copy its explicit form makes, under the same C name, and is checked as that call is, with one rule more, the user's: a constant argument that decides no type parameter must keep its value in the type the other arguments chose, as the argument of an `[[exact]]` parameter must, so `max(u, -1)` with an `unsigned int u` is an error where `max<unsigned int>(u, -1)` is `UINT_MAX`. The function's own type parameters are inferred; a generic impl's come, as today, from the receiver or from the struct's arguments before `::`. This plan builds on plan `type-parameter-defaults`, which adds `TypeParam::default_sem` and `fill_type_defaults`, and comes before plan `std-link-widths`, which is revised afterwards to use it.

The work touches two stages. Resolution stops reporting a missing list on a call's callee ([src/sema/resolve.cpp:570](src/sema/resolve.cpp#L570)). The checker infers in one new file, `src/sema/check_infer.cpp`, from the three places that lower a function's own type arguments: `Checker::generic_function_type` for a call by name ([src/sema/check_expr.cpp:838](src/sema/check_expr.cpp#L838)), `Checker::generic_call_type` for a method call and `Tr::m(p, …)` ([src/sema/check_impl.cpp:465](src/sema/check_impl.cpp#L465)), and `Checker::bound_method_call_type` for a bound's method ([src/sema/check_impl.cpp:514](src/sema/check_impl.cpp#L514)). Inference fills `NamePath::type_arg_types`, the list those places fill from written arguments, so bounds, copy needs, C names, the backend, mocks and the index see an inferred call as an explicit one and need no change. The constants inference holds to its types go through spec 7.13's check (`src/sema/check_exact.cpp`), whose messages gain an ending. The parser does not change: `max(1, 2)` of a generic `max` parses today and fails in resolution with `'max' is generic; write its type arguments, as in 'max<int>' (spec 8.3)` (checked 2026-12-17 with `build/release/cove`).

**Budget:** at most 170 added lines of code under `src/` (295 with comments and blank lines), counted by the formula in `## Verification`; the estimate is 150 code lines, of which about 100 in `check_infer.cpp`. At most 370 added test lines. The user's constant-fit decision (2026-12-17) grew the budget by 20 code lines (from 150), 35 lines in all (from 260) and 40 test lines (from 330). Line numbers below are `main`'s at 3067a29d, before plan `type-parameter-defaults` moves some of them; find each function by name.

---

## Decisions made by the user

Recorded in [.agents/ssot/generics.md](.agents/ssot/generics.md) ("Type-argument inference", 2026-12-17, uncommitted in the main tree when this plan was written):

- A call of a generic function, at file scope or in an impl, and a method call through `.`, on a generic impl too, may leave out its type arguments. They are inferred from the types of its arguments matched against the parameter types. A type parameter no argument decides takes its default; with none, it is an error that shows the spelling with type arguments.
- Type arguments stay all or none: inference never completes a written list. A written list may still stop before defaulted parameters (plan `type-parameter-defaults`).
- Inference from the type a result is assigned to is not chosen.
- An inferred call makes the same copy, with the same C name, as the explicit one. Bodies are still checked once.
- In an inferred call, a constant argument that decides no type parameter must fit the type the other arguments chose, by value, as an `[[exact]]` argument must (spec 7.13). So `max(u, -1)` with an `unsigned u` is an error, not `UINT_MAX`. The explicit call `max<unsigned int>(u, -1)` keeps C's conversion; explicit calls do not change (2026-12-17).
- Motivating cases: `arena.at(r)` and `arena.ref(p)` with `impl Arena { const T *at<T, I: Index>(Ref<T, I> r) const; Ref<T, I> ref<T, I: Index = uint32_t>(const T *p); }`, `test::equal(a, b)` and `sort::sort(data, n)`.

Every other choice below is this plan's, open to change.

---

## Architecture Decisions

### Inference fills the list a written one fills

Inference produces the function's own type arguments, full, defaults included, in `NamePath::type_arg_types` of the callee's name (for a member call, of the member's name), the list `lower_type_args` and `fill_type_defaults` fill from written arguments. Every later step reads that list and stays as it is. The precedent is plan `type-parameter-defaults`' `fill_type_defaults`, which completes the same list so that "every later step sees a full argument list", and `lower_type_args` itself ([src/sema/check_type.cpp:280](src/sema/check_type.cpp#L280)), which keeps `NamePath::type_args` as written and only the lowered list changes.[^same-list]

### Only the function's own type parameters are inferred

A call infers the type parameters that follow the function's name, the only list a call may leave out. A generic impl's parameters come from the receiver (`s.map(half)` on a `Stack<int>`), from the struct's arguments before `::` (`Stack<int>::from(a, 3, f)`) or from `Self` (`Self::make(x)`), as today. `Stack::from(a, 3, f)` stays the error `'from' is generic; write the type arguments of its struct, as in 'Stack<int>::from' (spec 8.6)`.[^own-only]

| Call | Inferred | Taken as today |
| --- | --- | --- |
| `max(a, b)`, `box::max(a, b)` | `max`'s `T` | |
| `s.map(half)` on a `Stack<int>` | `map`'s `U` | the impl's `T` from `s` |
| `Stack<int>::from(a, 3, f)`, `Self::from(a, 3, f)` | `from`'s own | the impl's `T` before `::` |
| `n.apply(half)`, `Mapper::apply(&n, half)`, `a.apply(half)` on a bounded `T` | `apply`'s `U` | |
| `Stack::from(a, 3, f)` | nothing: an error, as today | |

### Matching: part by part, the parameter's qualifiers taken off

Each argument's type is matched with its parameter's declared type, the impl's parameters and a trait's `Self` already put in. One recursive walk, `match_type_args`, follows both types part by part (`type_parts`: an instance's arguments, a function's parameters, then a pointee or result), as `type_param_in` walks a type ([src/sema/check_expr.cpp:124](src/sema/check_expr.cpp#L124)). Typedefs are already seen through, as `SemType`s hold none.

- Where the parameter's type is one of the function's own type parameters, that parameter gets the argument's type at that place without the qualifiers the parameter's type writes there.
- Where both are of one kind and shape (pointers, functions with as many parameters, instances of one generic struct), the walk goes on into their parts. Anything else decides nothing, and the call's check of its arguments reports the mismatch, as for an explicit call.
- At the top, the argument's own qualifiers go first, as a value has none (C23 6.3.2.1), and an array or a function becomes a pointer, except an array beside a `Slice<…>` parameter, which is matched by its element type (spec 7.14).

| Parameter type | Argument | Gives |
| --- | --- | --- |
| `T` | `const int n` | `T = int` |
| `const T *` | `Item *` or `const Item *` | `T = Item` |
| `T *` | `const Item *` | `T = const Item`, which spec 8.4's needs then check |
| `Ref<T, I>` | `Ref<Item, uint32_t>` | `T = Item`, `I = unsigned int` |
| `Slice<const T>` | `int arr[8]` | `T = int` |
| `Slice<T>` | `const int arr[8]` | `T = const int` |
| `U (*)(int)` (`U (*f)(int)`) | `half`, a `double (int)` | `U = double` |
| `int (*)(const T *, const T *)` | `by_age`, an `int (const Person *, const Person *)` | `T = Person` |
| `T *` | `5` | nothing |

This qualifier rule is C++'s template deduction for pointers, and it gives the qualified arguments spec 8.3 and 8.4 already allow.[^qualifiers]

### Constants decide last

A constant argument decides a type parameter only where no other argument does. Inference runs two passes over the arguments: the first over those that are not constants, the second over the constants, for the parameters the first left undecided. In the second pass a constant decides by its own C type, as any argument does.

A constant argument, after parentheses and unary `+` and `-`, is a literal (integer, floating, character, string, `true`, `false`, `nullptr`), or an expression `constant_value` evaluates ([src/sema/check_constant.cpp:427](src/sema/check_constant.cpp#L427)): an enumerator, a `constexpr` object, a macro with a value, and arithmetic and casts over those (spec 7.13). `Checker::decides_late` tells one.

| Call | Gives | Why |
| --- | --- | --- |
| `test::equal(n, 3)`, `size_t n` | `equal<unsigned long>` | `n` decides; 3 does not |
| `test::equal(x, 3)`, `int64_t x` | `equal<long>` | the same |
| `max(l, 2)`, `long l` | `max<long>` | the same; 2 then fits `long` (below) |
| `test::equal(c, RED)`, `enum Color c` | `equal<enum Color>` | an enumerator is a constant |
| `max(1, 2)` | `max<int>` | only constants: their C types decide |
| `max(1, 2L)` | error: argument 1 gives `int`, argument 2 `long` | two constants disagree |
| `box::max("pear", "apple", less_str)`, `bool less_str(const char *, const char *)` | `max<const char *>` | `less_str` decides; the literals do not |
| `test::equal(s, "abc")`, `Str s` | `equal<Str>` | `s` decides; the literal then converts to `Str` (spec 7.7) |

[^late-constants]

### An inferred call is checked as its explicit form, its constants by value

Once its type arguments are inferred, the call goes on as the call with them written: the same bounds (spec 8.7), the same copy needs (spec 8.4), and the same argument check and conversions (`check_call_arguments`), with one difference, the user's: a constant that decided nothing must keep its value.

A **fitted constant** is a constant argument (the set `decides_late` tells, the same as for deciding) whose parameter's type, qualifiers aside, is one of the function's own type parameters that the first pass, over the arguments that are not constants, decided. `check_call_arguments` judges it by the `[[exact]]` rules of spec 7.13 (`check_exact_argument`), as if its parameter were `[[exact]]`, so it passes only as a constant of the type's own kind (`nullptr` for a pointer, an enumerator of its enum, a one-byte character for `char`), a constant that type holds exactly, or a constant of that same type, qualifiers below the top level aside, so a string literal passes for a `const char *`; a string literal also converts to `Str` (spec 7.7). A constant for a parameter whose type only contains a type parameter, as `0` for a parameter `T *p`, is no fitted constant and converts as C does: the user's rule names the type the other arguments chose, and there the type is `T`'s pointer. A parameter that is `[[exact]]` keeps its own message.

Which constants are fitted is the set that decides late, so the two rules cannot disagree: whatever does not decide by its own type is held to the type chosen for it.

| Call | Result |
| --- | --- |
| `max(u, 1)`, `unsigned u` | `max<unsigned int>`: 1 fits |
| `max(b, -5)`, `int8_t b` | `max<signed char>`: -5 fits |
| `max(u, -1)`, `unsigned u` | error at `-1` (below) |
| `max(f, 0.1)`, `float f` | error at `0.1`: 0.1 is not exact in a `float` |
| `max(f, 0.5)`, `max(d, 1)`, `double d` | pass: both exact |
| `max(ip, 0)`, `int *ip` | error at `0`, which has type `int`; `max(ip, nullptr)` passes |
| `max(l, N)`, a header's `#define N 3` | pass: a macro with a value is a constant that `long` holds |
| `box::max("pear", "apple", less_str)` | pass: each literal is a `char *` for `T = const char *` (rule 3) |
| `max(1, 2)` | `max<int>`: both constants decided, so neither is fitted |
| `max<unsigned int>(u, -1)` | `UINT_MAX`, as C converts: an explicit call is unchanged |
| `test::equal(n, -1)`, `size_t n` | the `[[exact]]` parameter's own error: `argument 2 of 'equal' is the constant -1, which its [[exact]] parameter of type 'unsigned long' does not hold exactly on every 64-bit target (spec 7.13)` |

The message is spec 7.13's for an argument of `its parameter`, followed by what was inferred and the spelling that converts as C does. For `max(u, -1)`, at `-1`:

```text
argument 2 of 'max' is the constant -1, which its parameter of type 'unsigned int' does not hold exactly on every 64-bit target; 'T' of 'max' is 'unsigned int', from argument 1, so the constant must keep its value; write 'max<unsigned int>(…)' to convert it as C does (spec 7.13)
```

The other 7.13 messages take the same ending: a constant of another type, `argument 2 of 'pick' has type 'int', and its parameter of type 'enum Color' takes no conversion; 'T' of 'pick' is …`, and the cannot-tell one. A constant without a value (an overflow) keeps 7.13's message, since writing the type arguments does not give it one. To carry the ending, `ExactNames` gains a field `fix`, empty for `[[exact]]` parameters, which the four 7.13 messages that take an `ExactNames` put before their citation.[^explicit-equivalent]

### Three errors, each with the spelling to write

Inference reports one error per call, at most, and then gives the callee an unknown type, so nothing else about the call is reported. Each message names the type parameter and the function, says why, and shows the call with type arguments written after the function's name, each parameter spelled with the type found for it, its default, or `int` where there is neither (as `example_args` spells missing arguments today, [src/sema/resolve.cpp:605](src/sema/resolve.cpp#L605)). All end `(spec 8.3)`:

| Case | Where | Message |
| --- | --- | --- |
| Two arguments give one parameter different types, qualifiers counted | the second argument | `cannot infer type parameter 'T' of 'max': argument 1 gives 'int' and argument 2 gives 'long'; write the type arguments after its name, as in 'max<int>(…)' (spec 8.3)` |
| No argument decides a parameter, and it has no default | the callee (`callee_ident`) | `cannot infer type parameter 'T' of 'make': no argument decides it, and it has no default; write the type arguments after its name, as in 'make<int>(…)' (spec 8.3)` |
| An inferred type cannot be a type argument (spec 8.3's table, `unusable_type_argument`) | the argument that gave it | `cannot infer type parameter 'T' of 'first': argument 1 gives 'int[4]', which cannot be a type argument: an array type cannot be copied; write the type arguments after its name, as in 'first<int>(…)' (spec 8.3)` |

A named argument is spelled `argument '.value'`, as `[[exact]]` messages spell one ([src/sema/check_expr.cpp:506](src/sema/check_expr.cpp#L506)). Where an argument's type is the silent unknown an earlier error left, inference reports nothing and fails, and a silent unknown never clashes with another type. Only the first clash, and the first undecided parameter, is reported.

### Which arguments take part

Each argument written for a parameter takes part: a positional one for the parameter at its position after `self`, a named one (spec 7.16) for the parameter of its name, found in the declaration whose names calls use (`declaration_of`). A parameter left out for its default (spec 7.15), a named argument not finished, and the arguments of `...` take no part. So `void show<T>(const T *p = nullptr)` called as `show()` is the "no argument decides it" error.

### Resolution lets a callee leave out its list

`Resolver::resolve_type_args` ([src/sema/resolve.cpp:544](src/sema/resolve.cpp#L544)) gets a parameter `bool called`, true for the name that is a call's callee, parentheses excluded. It skips `report_missing_type_args` for a called function. A new member `const Expr *_callee`, set to `expr->lhs` before a call's callee is resolved, tells it, as the members `_declaring` and `_initializer` carry what is being resolved ([src/sema/resolve.cpp:1861](src/sema/resolve.cpp#L1861)). Every other use of a generic function's name without a list, `&max`, `(max)(1, 2)` or `int (*f)(int) = id;`, stays the error it is today.

### The checker finds the call through `_called_by`

`Checker::generic_function_type(NamePath &)` types a name and does not see the call around it. `Checker::call_type` sets a new member `const Expr *_called_by` to the call around `check_expr(expr->lhs)`, with `std::exchange`, as `check_unread` sets `_unread` ([src/sema/check_expr.cpp:178](src/sema/check_expr.cpp#L178)). `generic_function_type` takes the call from it when `&_called_by->lhs->name == &path`. The method-call paths already hold the call. `infer_type_args` checks the call's arguments first (`check_expr` keeps each type), so a call by name has its arguments typed before its callee.

### Hover and the index show the explicit call's facts

`cove check --index` records the callee's `use` line with its type, the function's type with the type arguments put in ([src/sema/index.cpp:1780](src/sema/index.cpp#L1780), [src/sema/index.cpp:1828](src/sema/index.cpp#L1828)). For `max(1, 2)` that is `int (int, int)`, as for `max<int>(1, 2)`, and hover shows it. No index line, completion or editor code changes. Rename, change signature and extract work on argument lists and names, which inference does not change; change signature's check of the proposed text refuses a change that breaks an inferred call, as it refuses any new error.[^hover]

### The first type parameter still takes no default

Plan `type-parameter-defaults`' rule that a generic's first type parameter has no default stays, for functions as for structs. No case of the brief needs a default on a function's first parameter, and lifting the rule later changes the meaning of no code that compiles.[^first-default]

---

## Public API

Language: no new syntax. Spec 8.3 gains the inference rules (`## Documentation Impact`).

Internal declarations, all in `namespace cove`:

```cpp
// src/sema/check_internal.h, ExactNames (line 43) gains a last field; its doc comment adds what `fix` holds
/** Names in [[exact]] messages: `argument 2 of 'same'`, `its [[exact]] parameter` and `argument`, or a default's; and
 *  for a constant of an inferred call (spec 8.3), what was inferred and the call to write, put before the citation. */
struct ExactNames { std::string value; std::string parameter; std::string noun; std::string fix = ""; };

// src/sema/check_internal.h, beside ExactNames
struct InferredTypeArgs;    // defined in check_infer.cpp

// src/sema/check_internal.h, class Checker: a new section after the check_exact.cpp one (line 482)
// check_infer.cpp: type-argument inference (spec 8.3)
bool infer_type_args(const Expr &call, const SemType *function, const std::vector<TypeParam> &own, const Decl &names,
                     std::vector<const SemType *> &out);
bool settle_type_args(const Expr &call, InferredTypeArgs &inferred, const std::string &name,
                      std::vector<const SemType *> &out);
bool decides_late(const Expr *arg);

// src/sema/check_internal.h, class Checker, after _macro_argument (line 681)
/** The call whose callee is being checked; a generic function named there without its own type arguments infers them
 *  from the call's (spec 8.3). Null elsewhere. */
const Expr *_called_by = nullptr;
/** Each fitted constant of an inferred call, with the text its 7.13 error ends with (spec 8.3); `check_call_arguments`
 *  takes an entry out when it checks the argument. */
std::unordered_map<const Expr *, std::string> _fitting_constants;

// src/sema/resolve.cpp, class Resolver: changed signature and a new member beside _initializer (line 1864)
void resolve_type_args(NamePath &path, bool called = false);
const Expr *_callee = nullptr;  // the callee of the call being resolved, whose generic function may leave out its list
```

---

## Internal Structure

`src/sema/check_infer.cpp`, after the license header and a file comment like `check_exact.cpp`'s (lines 1 to 7):

```cpp
/** What inference has found so far for each own type parameter of one call (spec 8.3). */
struct InferredTypeArgs {
    const std::vector<TypeParam> &own;
    std::vector<const SemType *> types;  // per parameter: null until an argument decides it
    std::vector<size_t> by;              // per parameter: the index in Expr::args of the argument that decided it
    std::vector<bool> fixed;             // per parameter: decided by the first pass, which the second does not change
    std::vector<std::pair<size_t, size_t>> fitting;  // per fitted constant: its index in Expr::args, its parameter's
    size_t clash = SIZE_MAX;             // the first parameter two arguments decide differently
    size_t clash_by = 0;                 // the second of those arguments, an index in Expr::args
    const SemType *clash_type = nullptr; // the type it gives
};

namespace {

/** Match `param`, a parameter's type, with `arg`, an argument's, part by part into `inferred` (spec 8.3). */
void match_type_args(TypeTable &types, const SemType *param, const SemType *arg, InferredTypeArgs &inferred,
                     size_t by) {
    auto own = std::ranges::find(inferred.own, param->param, [](const TypeParam &p) { return &p; });

    if (param->kind == SemKind::Param && own != inferred.own.end()) {
        auto i = static_cast<size_t>(own - inferred.own.begin());
        const SemType *type = types.with_quals(types.without_quals(arg), arg->quals & ~param->quals);
        const SemType *&found = inferred.types[i];

        if (inferred.fixed[i]) {
            return;
        }

        // The silent unknown an earlier error left wins and clashes with nothing.
        if (found == nullptr || is_unknown(type)) {
            found = type;
            inferred.by[i] = by;
        } else if (found != type && !is_unknown(found) && inferred.clash == SIZE_MAX) {
            inferred.clash = i;
            inferred.clash_by = by;
            inferred.clash_type = type;
        }

        return;
    }

    bool same_shape = param->kind == arg->kind && param->params.size() == arg->params.size() &&
                      (param->kind != SemKind::Tag || param->tag->sym == arg->tag->sym);
    std::vector<const SemType *> params = type_parts(param);
    std::vector<const SemType *> args = type_parts(arg);

    for (size_t i = 0; same_shape && i < std::min(params.size(), args.size()); i++) {
        match_type_args(types, params[i], args[i], inferred, by);
    }
}

} // namespace
```

`Checker::infer_type_args(call, function, own, names, out)`:

1. `params` is `_types.decayed(function)->base->params`, as `check_call_arguments` reads them. `skipped` is 1 when `call.lhs->kind == ExprKind::Member && names.has_self` (a method's `self`), else 0. `first_named` is `call.args.size() - call.arg_names.size()`.
2. `check_expr` each of `call.args`.
3. For `late` in `false`, then `true`: for each argument `i` with `decides_late(arg) == late`, find its parameter `at`: `skipped + i` for a positional one; for a named one, finished, the index of the parameter of `names.type->params` with its name; skip it when there is none or `at >= params.size()`. Then:

    ```cpp
    const SemType *element = slice_element(params[at]);
    bool slice = element != nullptr && arg->sem->kind == SemKind::Array;  // spec 7.14
    match_type_args(_types, slice ? element : params[at],
                    slice ? arg->sem->base : _types.without_quals(_types.decayed(arg->sem)), inferred, i);
    ```

   After the first pass, set `fixed[i]` for each parameter with a type. In the second pass, before matching, an argument whose parameter's type, `_types.without_quals(params[at])`, is a `SemKind::Param` of `own` at index `j` with `fixed[j]` is a fitted constant: push `{i, j}` onto `fitting`.
4. Return `settle_type_args(call, inferred, names.name.name, out)`.

`Checker::settle_type_args(call, inferred, name, out)` reports per `## Architecture Decisions` (*Three errors*), in this order, and returns false after the first error:

1. A clash: at `call.args[clash_by]->loc`, naming `by[clash]`'s argument and type and `clash_by`'s.
2. Each parameter without a type takes `own[i].default_sem` (plan `type-parameter-defaults`); `by[i]` is set to `SIZE_MAX` to mark a default. A parameter still without one: the error at `callee_ident(&call).loc`.
3. Each type an argument gave: the silent unknown (`is_unknown` with an empty `reason`) returns false with no error; a non-empty `unusable_type_argument(type, true)` is the error at that argument.
4. Otherwise, for each `{i, j}` of `fitting`, `_fitting_constants[call.args[i]]` is the ending `; '<own[j].name>' of '<name>' is '<describe_type(types[j])>', from <label of by[j]>, so the constant must keep its value; write '<example>' to convert it as C does`. Then `out = inferred.types` and true.

Two lambdas build the text, the errors' and the fitted constants' alike: the argument's label, `argument <i + 1>` or `argument '.<name>'` past `first_named`, and the example, `name<…>(…)`, each parameter spelled `describe_type` of its type, or `int` where it has none or its type is unusable. `Checker::decides_late(arg)` strips parentheses and unary `+` and `-`, then returns true for the six literal kinds of `ExprKind` and for `constant_value(arg).state != ConstantValue::State::None`.

---

## Ordered Implementation Steps

1. **Inference** — create `src/sema/check_infer.cpp` as in `## Internal Structure`, with the license header, a file comment summarising the rules of spec 8.3's **Inference**, and a sectioned doc comment on each function. Declare `InferredTypeArgs`, the three members and `_called_by` in [src/sema/check_internal.h](src/sema/check_internal.h) as in `## Public API`. Check: `make` builds (the Makefile finds every `src/**/*.cpp`).

2. **Member and trait calls** — [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
    - `generic_call_type` (line 465): compute `generic_impl` and `args` (the receiver's `tag->type_args`) first. When `written.type_args.empty() && !function.decl->type_params.empty()`, the own arguments come from `infer_type_args(*call, _types.substitute(decl_type(function.decl), bind_function_type_args(function, args)), function.decl->type_params, *declaration_of(&function), written.type_arg_types)`; otherwise from `own_type_arguments` and `fill_type_defaults`, as plan `type-parameter-defaults` leaves them. Return null when either fails; the rest is unchanged. This covers `s.m(x)`, a generic impl's method and `Tr::m(p, x)` (`trait_call_type`, line 627).
    - `bound_method_call_type` (line 514): at line 544, when `member->name.type_args.empty() && !own.empty()`, call `infer_type_args(*call, _types.substitute(decl_type(found.declared), {{&trait.trait_def->self_param, _types.without_quals(found.bound_type)}}), own, *found.declared, member->name.type_arg_types)` in place of `own_type_arguments`.

   Check: `b.map(twice)` in `tests/diagnostics/generic_methods/main.cove` (line 27) no longer reports `'map' takes 1 type argument, but 0 were given`.

3. **Calls by name** — [src/sema/check_expr.cpp](src/sema/check_expr.cpp):
    - `call_type` (line 1501): `const Expr *outer = std::exchange(_called_by, expr);` before `check_expr(expr->lhs)`, `_called_by = outer;` after, with a one-line comment citing spec 8.3.
    - `generic_function_type` (line 838): first `const Expr *call = _called_by != nullptr && &_called_by->lhs->name == &path ? _called_by : nullptr;`. When `path.type_args.empty() && path.sym->type_params() != nullptr`, the own arguments are usable when the heads are and `call != nullptr && infer_type_args(*call, _types.substitute(decl_type(path.sym->decl), bind_function_type_args(*path.sym, path.head_type_arg_types)), *path.sym->type_params(), *declaration_of(path.sym), path.type_arg_types)`; otherwise as plan `type-parameter-defaults` leaves them. A null `call` returns unknown without an error, since resolution reported the name. Update the doc comment: the own arguments are written or inferred.

   Check: `make`; nothing reaches the new path until step 5.

4. **Fitted constants** — spec 7.13's check, reused:
    - [src/sema/check_internal.h](src/sema/check_internal.h): `ExactNames` gains `fix`, and `Checker` `_fitting_constants`, as in `## Public API`.
    - [src/sema/check_exact.cpp](src/sema/check_exact.cpp): the four messages built from an `ExactNames`, `report_cannot_tell` (line 51), `report_unheld_constant` (line 57), the type message of `check_exact_argument` (line 144) and the branch message of `check_exact_branches` (line 171), put `names.fix` before ` (spec 7.13)`. `report_no_value` takes no `ExactNames` and is unchanged.
    - [src/sema/check_expr.cpp](src/sema/check_expr.cpp) `check_call_arguments` (line 498): take the argument's entry out of `_fitting_constants` (`extract`) before the branch, and take the `[[exact]]` branch when `exact_parameter(declaration, at)` or there is an entry. The parameter's name is `its [[exact]] parameter` for an `[[exact]]` one, else `its parameter`, and `fix` is the entry's text only when the parameter is not `[[exact]]`. A comment cites spec 8.3.

   Check: `make`; existing `[[exact]]` messages are unchanged, as `fix` is empty for them.

5. **Resolution** — [src/sema/resolve.cpp](src/sema/resolve.cpp): add `bool called = false` to `resolve_type_args` (line 544) and its doc comment ("`called`: `path` is a call's callee, which may leave out a function's own type arguments (spec 8.3)"). Line 570 becomes: report the missing list unless `called && path.sym->kind == SymbolKind::Function`; the count check of the `else` is unchanged, and so is the impl-head check after it. In `resolve_expr` (line 1514), set `_callee = expr->lhs;` for a `Call` just before `resolve_expr(expr->lhs)` (line 1530), and pass `expr == _callee` at line 1522. Declare `_callee` after `_initializer` (line 1864) with a doc comment. Check: `max(1, 2)` builds in a scratch file; `int (*f)(int) = id;` still gives `'id' is generic; write its type arguments, as in 'id<int>' (spec 8.3)`.

6. **Existing tests** — each now meets inference:
    - [tests/diagnostics/generics_names/main.cove](tests/diagnostics/generics_names/main.cove) line 13: `int a = id(1);` becomes `int a = id != nullptr;`, a use that is no call, with `id` at the same column; `expected.txt` is unchanged.
    - [tests/diagnostics/generic_methods/expected.txt](tests/diagnostics/generic_methods/expected.txt): delete `main.cove:27:15: error: 'map' takes 1 type argument, but 0 were given (spec 8.6)`; `b.map(twice)` infers `U = int`.
    - [tests/diagnostics/generic_bounds/expected.txt](tests/diagnostics/generic_bounds/expected.txt): delete `main.cove:49:60: error: 'apply' takes 1 type argument, but 0 were given (spec 8.6)`; `a.apply(f)` infers `U = double`.
    - `tests/diagnostics/type_parameter_defaults_bounds/expected.txt` (plan `type-parameter-defaults`, row 28): `s.get()` now reports, at the same place, `cannot infer type parameter 'T' of 'get': no argument decides it, and it has no default; write the type arguments after its name, as in 'get<int, int>(…)' (spec 8.3)`.

   Check: those three diagnostics tests pass alone.

7. **New tests** — write each expected output from `## Expected Behaviour`, not from the compiler, and run each alone before the suite:
    - `tests/run/type_argument_inference/` with `box.cove`, `geo.cove`, `lib.cove`, `main.cove` and `expected.txt`, rows R1 to R19.
    - `tests/diagnostics/type_argument_inference/` with `main.cove` and `expected.txt`, rows D1 to D13, all checker errors, so no resolution error stops them.
    - `tests/errors/inferred_constant_fit/` with `main.cove` and `expect`, case E1.
    - [tests/project/test_generics.sh](tests/project/test_generics.sh): the C-equality case C1, after the existing C-names cases.
    - [tests/project/test_index.sh](tests/project/test_index.sh): the `use` line case I1.

8. **Documentation** — as `## Documentation Impact` lists. Check: `make docs` and the document checks of `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `src/sema/check_infer.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_exact.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `tests/diagnostics/generics_names/main.cove` |
| Modify | `tests/diagnostics/generic_methods/expected.txt` |
| Modify | `tests/diagnostics/generic_bounds/expected.txt` |
| Modify | `tests/diagnostics/type_parameter_defaults_bounds/expected.txt` |
| Create | `tests/run/type_argument_inference/box.cove`, `geo.cove`, `lib.cove`, `main.cove`, `expected.txt` |
| Create | `tests/diagnostics/type_argument_inference/main.cove`, `expected.txt` |
| Create | `tests/errors/inferred_constant_fit/main.cove`, `expect` |
| Modify | `docs/spec/7-13-exact-parameters.md` |
| Modify | `tests/project/test_generics.sh` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**Run test** `tests/run/type_argument_inference/`. `box` declares:

- `trait Index { size_t to_size() const; void set_size(size_t n); }` with impls for `uint32_t` and `uint64_t`, and `struct Ref<T, I: Index = uint32_t> { I offset; }`;
- `struct Item { int key; }`, `struct Store { Item items[4]; }` and `impl Store` with `const T *at<T, I: Index>(Ref<T, I> r) const`, the `T` at `r.offset.to_size()` bytes from `items`, and `Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const`, whose offset is `p`'s distance in bytes from `items`;
- `T max<T: ops::Ord>(T a, T b)`, `T larger<T: ops::Ord>(T a, T b) { return max(a, b); }`, `T head<T>(Slice<const T> s)` returning `s[0]`, `T pick<T>(T first, T second, bool take_second = false)` and `int twice_of<T>(T x, inline int (*f)(T))` returning `2 * f(x)`;
- `struct Box<T> { T v; }` with `impl<T> Box<T> { U map<U>(U (*f)(T)) const; static U echo<U>(U x); }`;
- `trait Mapper { U apply<U>(U (*f)(int)) const; }`, `struct Num { int n; }` with `impl Mapper for Num { V apply<V>(V (*f)(int)) const }` returning `f(self.n)`, and `double mapped<T: Mapper>(const T *a, double (*f)(int)) { return a.apply(f); }`.

`geo` declares `struct Point { int x; }` with `impl ops::Ord for Point`; `lib` imports `geo` and declares `geo::Point make(int x)`. `main` imports `box`, `lib`, `std::io`, `std::sort` and `std::types`, not `geo`, and has `static int plus_one(int x)` and `static double half(int x)` (`x / 2.0`). It prints, on one line, `5 7 4 4 8 42 1.5 8 2.5 7 4.5 4.5 4.5 9 1 4 5 -5 4294967295`:

| # | Expression in `main` | Prints | Rule |
| --- | --- | --- | --- |
| R1 | `box::max(3, 5)` | 5 | only constants: `max<int>` |
| R2 | `box::max(l, 2)`, `long l = 7` | 7 | `l` decides `long`; 2 does not |
| R3 | `box::head(arr)`, `int arr[3] = { 4, 5, 6 }` | 4 | an array beside `Slice<const T>`: `T = int` |
| R4 | `sizeof(r.offset)`, `box::Ref<box::Item> r = s.ref(&s.items[2]);` | 4 | `T = Item` from `const T *`, `I` its default |
| R5 | `sizeof(w.offset)`, `w = s.ref<box::Item, uint64_t>(&s.items[1])` | 8 | a written list still works |
| R6 | `s.at(r).key` after `s.items[2].key = 42` | 42 | `T` and `I` from `Ref<Item, unsigned int>` |
| R7 | `box::pick(x, .second = y)`, `double x = 1.5, y = 2.5` (two declarations) | 1.5 | a named argument takes part; `take_second` left out |
| R8 | `box::twice_of(3, plus_one)` | 8 | `T = int` from both; the copy for `plus_one` |
| R9 | `b.map(half)`, `box::Box<int> b = { 5 }` | 2.5 | the impl's `T` from `b`, `U = double` from `half` |
| R10 | `box::Box<int>::echo(l)` | 7 | the struct's arguments written, `U = long` inferred |
| R11 | `n.apply(half)`, `box::Num n = { 9 }` | 4.5 | a trait impl's generic method |
| R12 | `box::Mapper::apply(&n, half)` | 4.5 | `Tr::m(p, …)` |
| R13 | `box::mapped(&n, half)` | 4.5 | `T = Num`; inside, a bound's method `a.apply(f)` infers `U = double` |
| R14 | `box::larger(2, 9)` | 9 | inside a generic body, `max(a, b)` is `max<T>(a, b)` |
| R15 | `data[0]` after `sort::sort(data, 4)`, `int data[4] = { 3, 1, 4, 2 }` | 1 | std's `sort<T: ops::Ord>(T *data, size_t n)`: `T = int` |
| R16 | `box::max(lib::make(1), lib::make(4)).x` | 4 | `T = geo::Point`, a type `main` cannot spell, and its `Ord` impl |
| R17 | `box::max(u, 1)`, `unsigned u = 5` | 5 | `T = unsigned int` from `u`; 1 fits it |
| R18 | `box::max(b, -5)`, `int8_t b = -100` | -5 | `T = signed char`; -5 fits it |
| R19 | `box::max<unsigned int>(u, -1)` | 4294967295 | an explicit call converts as C does |

**Diagnostics test** `tests/diagnostics/type_argument_inference/`, one file `main.cove` importing `std::ops`, `std::test` and `std::types`, with `T max<T>(T a, T b)`, `T bmax<T: ops::Ord>(T a, T b)`, `T first<T>(const T *p)`, `T make<T>() { return (T){0}; }`, `void show<T>(const T *p = nullptr)`, `void set<T>(T *p, T v) { *p = v; }` and `struct Vec2 { float x; }`. Each row is one statement in `main`, with `int i`, `long l`, `const char *cp`, `char *p`, `int grid[4]`, `void *v`, `Vec2 w`, `size_t n`, `const int k`, `float f` and `int *ip` declared before them:

| # | Statement | Result |
| --- | --- | --- |
| D1 | `int a = make();` | at `make`: `cannot infer type parameter 'T' of 'make': no argument decides it, and it has no default; write the type arguments after its name, as in 'make<int>(…)' (spec 8.3)` |
| D2 | `show();` | at `show`: the same message for `show`, as in `'show<int>(…)'`: a parameter left out takes no part |
| D3 | `(void)max(i, l);` | at `l`: `cannot infer type parameter 'T' of 'max': argument 1 gives 'int' and argument 2 gives 'long'; write the type arguments after its name, as in 'max<int>(…)' (spec 8.3)` |
| D4 | `(void)max(1, 2L);` | at `2L`: the same message as D3 |
| D5 | `(void)max(cp, p);` | at `p`: `… argument 1 gives 'const char *' and argument 2 gives 'char *'; … as in 'max<const char *>(…)' (spec 8.3)` |
| D6 | `(void)first(&grid);` | at `&grid`: `cannot infer type parameter 'T' of 'first': argument 1 gives 'int[4]', which cannot be a type argument: an array type cannot be copied; write the type arguments after its name, as in 'first<int>(…)' (spec 8.3)`, the array spelled as `describe_type` spells it |
| D7 | `(void)first(v);` | at `v`: `… argument 1 gives 'void', which cannot be a type argument: it is void; … as in 'first<int>(…)' (spec 8.3)` |
| D8 | `(void)max(nullptr, nullptr);` | at the first `nullptr`: `… argument 1 gives '<the type of nullptr, as describe_type spells it>', which cannot be a type argument: it is the type of nullptr; …` |
| D9 | `(void)bmax(w, w);` | at `bmax`: `'struct Vec2' does not satisfy the bound 'Ord' of type parameter 'T' of 'bmax' (spec 8.7)` |
| D10 | `test::equal(n, -1);` | at `-1`: `argument 2 of 'equal' is the constant -1, which its [[exact]] parameter of type 'unsigned long' does not hold exactly on every 64-bit target (spec 7.13)` |
| D11 | `set(&k, 1);` | at `set`: `'set<const int>' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)`, with the note at `*p = v` that spec 8.4's format gives |
| D12 | `(void)max(f, 0.1);` | at `0.1`: `argument 2 of 'max' is the constant 0.1, which its parameter of type 'float' does not hold exactly on every 64-bit target; 'T' of 'max' is 'float', from argument 1, so the constant must keep its value; write 'max<float>(…)' to convert it as C does (spec 7.13)` |
| D13 | `(void)max(ip, 0);` | at `0`: `argument 2 of 'max' has type 'int', and its parameter of type 'int *' takes no conversion; 'T' of 'max' is 'int *', from argument 1, so the constant must keep its value; write 'max<int *>(…)' to convert it as C does (spec 7.13)`; `max(ip, nullptr)` passes |

**C equality** C1, in [tests/project/test_generics.sh](tests/project/test_generics.sh): a project with `source/box.cove` declaring `max<T: ops::Ord>`, `Ref`, `Index`, `Store` with `at` and `ref`, `Box<T>` with `map` and `echo`, and `twice_of` as the run test does, and two modules, `inferred.cove` and `explicit.cove`, line for line the same except that `explicit.cove` writes every type argument. Each defines `int run(box::Store *s)` with `box::max(1, 2)`, `box::max(l, 2)`, `s.ref(&s.items[0])`, `s.at(r)`, `b.map(half)`, `box::Box<int>::echo(3)`, `box::twice_of(3, plus_one)`, `test::equal(l, 7)` and `sort::sort(data, 4)` (explicit: `max<int>`, `max<long>`, `ref<box::Item>` or `ref<box::Item, uint32_t>`, `at<box::Item, uint32_t>`, `map<double>`, `echo<int>`, `twice_of<int>`, `equal<long>`, `sort<int>`). `main.cove` imports both and calls each `run`. After `"$COVE" build`, `diff <(sed 's/inferred/explicit/g' build/debug/c/inferred.c) build/debug/c/explicit.c` prints nothing: the same copies, C names and `#line` lines.

**Error test** E1, `tests/errors/inferred_constant_fit/main.cove`:

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

int main(void) {
    unsigned int u = 5;
    return (int)max(u, -1);
}
```

`expect` holds the error of `## Architecture Decisions` at the `-` of `-1`:

```text
main.cove:9:24: error: argument 2 of 'max' is the constant -1, which its parameter of type 'unsigned int' does not hold exactly on every 64-bit target; 'T' of 'max' is 'unsigned int', from argument 1, so the constant must keep its value; write 'max<unsigned int>(…)' to convert it as C does (spec 7.13)
```

**Index** I1, in [tests/project/test_index.sh](tests/project/test_index.sh): with `gen.cove` holding `T max<T>(T a, T b) { return a; }` and `main.cove` holding `int m = gen::max(1, 2) + gen::max<int>(3, 4);`, `cove check --index` gives a `use` line at each `max`, kind `function`, target `gen.cove`'s `max`, detail `int (int, int)` and access `call`, the same for both.

**Manual** M1: in VS Code with the packaged extension, hover over `max` in `box::max(l, 2)` of the run test shows `long (long, long)`.

D1 to D13 come from the checker, so one diagnostics test holds them. Each row's message is derived from the rules above; D9 to D11 are the messages of spec 8.7, 7.13 and 8.4 for the explicit call, and D12 and D13 spec 7.13's with the fitted constant's ending. E1 repeats D12's rule as the user's motivating case, alone, so its `expect` is the whole error.

---

## Verification

- `make` and `make lint` pass.
- Size, from the worktree, against the commit plan `type-parameter-defaults` ends on:

    ```sh
    git diff <base> --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 295
    git diff <base> -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 170
    git diff <base> --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 370
    ```

- `grep -n 'type inference of type arguments' docs/spec/8-generics.md` finds nothing.
- The new and changed `tests/run`, `tests/errors`, `tests/diagnostics` and project tests pass alone, then the whole `make test`, run through the project's memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- `make docs` builds with `--strict`.
- M1 by hand.

---

## Documentation Impact

- **[docs/spec/8-generics.md](docs/spec/8-generics.md):**
    - Line 19: drop type inference from the list not yet in Cove. The sentence after it becomes: a call may leave out a function's own type arguments, which its arguments decide (8.3); every other use writes them, up to the defaults of 8.2, so the rest can be added later without changing what existing code means.
    - 8.1: one sentence that a call may leave out the type arguments (8.3).
    - 8.3: the first sentence says a generic is named with its type arguments except where a call infers a function's own. Add a **Inference** paragraph with the rules of `## Architecture Decisions` in this order: which calls and which parameters (own only; the struct's before `::` never); which arguments take part; matching, with the matching table; constants last, with the constants table; clashes, defaults, usable types; the inferred call checked as its explicit form, same copy and C name; then the fitted constants: a constant argument that decides no type parameter, whose parameter's type is a type parameter the other arguments decided, must keep its value in that type, as the argument of an `[[exact]]` parameter must (7.13), so `max(u, -1)` with an `unsigned int u` is an error, while `max<unsigned int>(u, -1)` converts `-1` as C does; its error is 7.13's, naming `its parameter`, followed by the type inferred, the argument it came from and the call to write, quoted for `max(u, -1)`; the three errors, quoted. State that an argument decides by the type it has before the call converts it, so a `?:` of two arrays, a pointer, decides nothing for a `Slice<…>` parameter.
    - [docs/spec/7-13-exact-parameters.md](docs/spec/7-13-exact-parameters.md) **Which calls are checked**: one sentence after the first: a constant argument of a call that infers its type arguments is checked by these rules too where its parameter's type is a type parameter the call's other arguments decide, marked or not, and its error then ends with what was inferred and the call to write (8.3).
    - 8.6: the bullet on a generic impl's functions adds that the function's own arguments may be inferred, `s.map(half)`, `Stack<int>::from(a, 3, f)`, and that `Stack::from(…)` stays an error, as the struct's arguments choose the impls searched.
    - 8.7: **Calling a bound's methods** and **Trait functions with type parameters** add the inferred forms, `a.apply(half)`, `Mapper::apply(&p, half)`.
- **[docs/tour.md](docs/tour.md)** section 8 (line 683): the second fragment's calls become `box::push(&s, 7);`, `box::top(&s)` and `box::max("pear", "apple", less_str)`, each with a short comment naming the type argument inferred, and one paragraph after the existing one: a call may leave out type arguments its arguments decide; a constant decides only where nothing else does, and otherwise must keep its value in the type the others chose, so `box::max(u, -1)` with an `unsigned int u` is an error where `box::max<unsigned int>(u, -1)` is `UINT_MAX`; a call where nothing decides one, or two arguments disagree, is an error that shows the spelling to write; link spec 8.3. The sentence on `push<const int>(&s, 3)` keeps its explicit list.
- **[docs/rationale/generics.md](docs/rationale/generics.md):** "The developer always writes the type arguments, so a call says which copy it makes" (line 46) becomes a sentence that a call may leave out what its arguments decide and still makes the copy its explicit form makes. Before **Cost**, a paragraph with a whole-file block and its generated C:

    ```cove
    // infer.cove
    import std::ops;

    T max<T: ops::Ord>(T a, T b) {
        return a < b ? b : a;
    }

    long larger(long a, int b) {
        return max(a, 2) + max<long>(a, b);
    }
    ```

   whose C is `return infer__max__long(a, 2) + infer__max__long(a, b);`, one copy for both. Why: generic code reads like the C it replaces, `max(a, b)`, and `arena.at(r)` needs no width. A constant that decides nothing must keep its value in the inferred type, as an `[[exact]]` argument must: nothing written at the call says which type `-1` goes to in `max(u, -1)`, so a silent `UINT_MAX` would surprise its reader, while the explicit `max<unsigned int>(u, -1)` names the type and keeps C's conversion. **Cost**: none at run time; the same copies. **Not chosen**, replacing the "Type inference of type arguments: deferred" bullet: inference from the type a result is assigned to (the user's decision); completing a written list; constants deciding as other arguments do (C++'s rule, which makes `test::equal(n, 3)` with a `size_t n` a conflict); converting such a constant as C does, which makes `max(u, -1)` `UINT_MAX` (the user's decision); judging every constant, including one for a `T *` parameter, by the exact rules, which would refuse `0` there although the user's rule names only the type chosen for a parameter; inferring the struct's arguments before `::`; inference across statements, as Rust's.
- **[docs/from-c.md](docs/from-c.md)** C-patterns table, after the `qsort` row (line 270): "A type-generic macro, `#define MAX(a, b) ((a) > (b) ? (a) : (b))`" → "`T max<T: ops::Ord>(T a, T b)`, called as `max(x, y)`", linking `rationale/generics.md`.
- **[README.md](README.md)** line 89: the generics item adds that a call may leave out type arguments its arguments decide, `max(a, b)`.
- **[ARCHITECTURE.md](ARCHITECTURE.md):** line 7: `resolve_type_args` accepts a call's callee without its own list (`Resolver::_callee`); line 8: `check_infer.cpp`'s `infer_type_args`, `settle_type_args` and `decides_late`, called from `generic_function_type` (through `_called_by`), `generic_call_type` and `bound_method_call_type`, filling `NamePath::type_arg_types`; the fitted constants it records in `Checker::_fitting_constants`, which `check_call_arguments` checks by `check_exact_argument` with the `ExactNames::fix` ending.
- **[.agents/ssot/generics.md](.agents/ssot/generics.md):** line 3 says inference is implemented; the inference decision (line 15) ends "Implemented by plan `type-argument-inference`" with the date, in place of "Planned as …", and its "(a plan choice of `type-argument-inference`)" points to the plan-choices paragraph; its constant-fit sentence, the user's, stays as written. A plan-choices paragraph for this plan lists: own parameters only, never the struct's before `::`; matching part by part with the parameter's qualifiers taken off, an array beside a slice by its element; constants decide last, by their C types; the inferred call checked as its explicit form; a fitted constant is one of the constants that decide late, for a parameter whose type is a type parameter the first pass decided, judged by spec 7.13's rules through `check_exact_argument`, its message 7.13's with `its parameter` and the ending naming the inferred type, the argument it came from and the explicit call, and a constant for a parameter that only contains the type parameter (`T *`) converts as in C; the three errors and their spelling; one error per call; hover unchanged; the first type parameter still takes no default. **Known gaps** gains: an argument decides by the type it has before the call converts it, so a `?:` of two arrays decides nothing for a slice parameter and needs the type arguments written.
- **[.agents/ssot/README.md](.agents/ssot/README.md)** line 66: "explicit type arguments" becomes "type arguments written or inferred from a call's arguments (plan `type-argument-inference`)".
- No change: `docs/conventions.md`[^conventions-later], `docs/std/`, `docs/api/` and `lib/`, the VS Code extension and grammar.

---

## Potential Challenges

- **A callee typed before its arguments** — `infer_type_args` checks the arguments first; `check_expr` keeps each type, so `call_type`'s own loop over them adds nothing.
- **A fitted constant's entry** — `settle_type_args` records it before `check_call_arguments` runs for the same call, on both the by-name and the member paths, and `check_call_arguments` takes it out, so a later check of the same `Expr` sees none. An inference that fails records nothing, so a failed call adds no 7.13 error to its inference error.
- **`_called_by` in nested calls** — `call_type` restores it with `std::exchange`, and `generic_function_type` reads it before checking any argument, so an inner call never sees the outer one.
- **Recursion and generic bodies** — the walk treats only the parameter side's own type parameters as unknowns, so `f(x)` inside `f<T>` gives `T = T`, and `max(a, b)` inside `larger<T>` gives `max<T>`; R14 tests it.
- **A type the calling module cannot spell** — the backend already includes what a copy and a bound impl need, as for an operator on such a struct; R16 tests it.
- **The diff in C1** — the two modules must keep their statements on the same lines, since `#line` carries line numbers; only the module name differs after `sed`.
- **Plan `type-parameter-defaults` must be merged first** — `default_sem`, `fill_type_defaults` and its row-28 test are its.

---

## Critical Files

- [src/sema/check_expr.cpp](src/sema/check_expr.cpp) — `call_type`, `generic_function_type`, `check_call_arguments` (argument positions, named arguments, `[[exact]]`), `type_param_in` (the walk's precedent), `check_unread` (the `std::exchange` precedent).
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp) — `member_call_type`, `method_call_type`, `generic_call_type`, `own_type_arguments`, `bound_method_call_type`, `trait_call_type`.
- [src/sema/check_type.cpp](src/sema/check_type.cpp) — `lower_type_args`, `unusable_type_argument`, `check_function_bounds`.
- [src/sema/check_exact.cpp](src/sema/check_exact.cpp) and [src/sema/check_constant.cpp](src/sema/check_constant.cpp) — `check_exact_argument`, `fits_as_constant` and the four messages that take `fix`; `constant_value` and the message forms of a per-feature checker file.
- [src/sema/types.h](src/sema/types.h) — `SemType`, `type_parts`, `slice_element`, `bind_function_type_args`, `TypeTable::substitute`.
- [src/sema/resolve.cpp](src/sema/resolve.cpp) — `resolve_type_args`, `report_missing_type_args`, `resolve_expr`.
- [plans/type-parameter-defaults.md](plans/type-parameter-defaults.md) — `default_sem`, `fill_type_defaults` and the shape of `generic_function_type` and `generic_call_type` after it.
- [docs/spec/8-generics.md](docs/spec/8-generics.md), [docs/spec/7-13-exact-parameters.md](docs/spec/7-13-exact-parameters.md), [docs/spec/7-14-arrays-as-slices.md](docs/spec/7-14-arrays-as-slices.md).

---

## Non-Goals

- Inference from the type a result is assigned to (the user's decision).
- Completing a written list, as C++'s `f<int>(x, y)` deduces the rest: lists stay all or none.
- Inferring a generic impl's parameters from the arguments of `Stack::from(…)`: the struct's arguments choose the impls searched.[^own-only]
- Inferring the type arguments of a generic function passed as an argument, `sort_with(a, n, less)` with a generic `less`: that name is no callee, so it still needs `less<int>`.
- Lifting the first type parameter's no-default rule for functions.[^first-default]
- Offering named arguments in completion for a call whose type arguments are not decided yet, such as `pick(.` before any argument: the call's inference error says why, and its callee has no type to offer names from.
- Rewriting std's and the tests' ~1,500 explicit calls, mostly `test::equal<int>(a, b)` and `test::equal<size_t>(a, b)`: they keep working. A later change rewrites them, with the convention.[^conventions-later]
- std's `Arena::at`, `Arena::ref` and `Ref`: plan `std-link-widths`.
- Holding the constants of an explicit call to their type: `max<unsigned int>(u, -1)` keeps C's conversion (the user's decision).

---

## Notes

[^same-list]: An alternative was a separate "inferred" list beside `type_arg_types`. Every consumer, `check_function_bounds`, `note_copy_use`, `Instances` ([src/backend/instances.cpp:155](src/backend/instances.cpp#L155)), `c_printer`'s copy names ([src/backend/c_printer.cpp:700](src/backend/c_printer.cpp#L700)) and mocks, would then need to read two lists. No existing code unifies two types, so `match_type_args` is new; the nearest structural walk is `type_param_in`, which it follows.

[^own-only]: The struct's arguments before `::` are needed before the function is known: `Stack<char>::f` finds the functions of an impl on that instance, which may hide or add to the generic impl's (spec 8.6), and resolution looks the impls up by them (`resolve_type_path`). Inferring them would need lookup to wait for the arguments' types. The receiver already gives them for method calls, and `Self` inside the impl.

[^qualifiers]: Taking the parameter's qualifiers off keeps the two common cases right: a `const T *` parameter reads, so `first(&n)` should be `first<int>` whether `n` is `const` or not, and a `T *` parameter of a `const int` really gets a `const int`, as `peek<const int>` would, which spec 8.4 then checks against what the body needs. The argument's top-level qualifiers go because the argument is a value, which has none after lvalue conversion; this is why `[[exact]] T got` with a `const int` variable infers `int`.

[^late-constants]: 624 of std's test calls are `test::equal<size_t>(x, <literal>)` and 44 `equal<uint64_t>`, where the literal is an `int`. If constants decided as other arguments do, as in C++, each would be a conflict and need its list. Rust's integer literals likewise take their type from the other operand, falling back to `i32`; the second pass here falls back to the constant's C type. String literals are constants so that `test::equal(s, "abc")` is `equal<Str>` and the literal converts as spec 7.7 says. A floating literal counts too, so `equal(f, 0.5f)` and `max(d, 1.0)` follow the same rule.

[^explicit-equivalent]: The user decided that a constant deciding nothing must keep its value, so `max(u, -1)` cannot silently be `UINT_MAX`, while `max<unsigned int>(u, -1)`, whose type is written at the call, keeps C's conversion. Reusing spec 7.13's check, rather than a second constant check, keeps one definition of "keeps its value" (rules 1 to 4, `?:` branches, the cannot-tell cases) and its messages; the only new text is the ending, carried by `ExactNames::fix` through the four messages that already take an `ExactNames`. The check covers only a parameter whose type is the type parameter itself, the user's "the type the other arguments chose": for `T *p`, `0` is a null pointer constant of the chosen pointer type, which the exact rules would refuse though C gives it no other value. The ending names the inferred type and its argument because the parameter's type, `unsigned int`, appears nowhere at the call, and the explicit spelling because it is the way to ask for C's conversion.

[^hover]: Showing the inferred list itself, as an inlay hint or in hover's text, would need a new index line. The function type with the arguments put in already says what was inferred, exactly, and is what an explicit call shows.

[^first-default]: Plan `type-parameter-defaults` kept the rule because, before inference, `f(2.5)` with `void f<T = int>(T x)` would have meant `f<int>` and later `f<double>`. With inference that risk is gone, and a default on the first parameter would only serve a call with no argument deciding it, `make()`. No case needs it, and a function with a defaulted first parameter is a parse error today, so allowing it later changes no code that compiles. Keeping the rule keeps plan `type-parameter-defaults`' test `type_default_first` as it is.

[^conventions-later]: `docs/conventions.md` says the standard library follows it. A rule "leave out type arguments the arguments decide" added now would be false of std until its ~1,500 explicit calls are rewritten, so the rule goes in with that rewrite.

---

## Implementation Notes

- **Size:** 381 added lines under `src/`, 231 of code by the plan's formula, against a budget of 295 and 170; tests add 333 lines (budget 370). Before the audit it was 362 and 221; round 1's fix added 6 code lines and round 2's 4. `check_infer.cpp` alone has 171 code lines against the estimate of about 100: the conventions' braces and multi-line expressions, the two error-text lambdas and the guards below. Nothing outside the plan's design was added.
- **Built on phase 1 as it is:** `TypeParam::default_sem` is read by collection for every declaration (`default_read` is the flag), so `settle_type_args` takes it as the plan says. `generic_function_type`, `generic_call_type` and `bound_method_call_type` had the shapes the plan expected after plan `type-parameter-defaults`; in `bound_method_call_type` the bounded type without qualifiers, `self`, is now computed once for the inference's substitution and the existing one.
- **Resolution skips the count check too:** the plan kept the `else` of `resolve_type_args`' missing-list check unchanged, but that branch reports `'max' takes 1 type argument, but 0 were given` for an empty list, so a callee that leaves out its function's own list now skips both (`missing` names the case).
- **Defaults before the errors:** `settle_type_args` gives each undecided parameter its default first and then reports, so the spelling a clash shows has the defaults in it rather than `int` (invariant: an error's example spells each parameter by the type found, else its default, else `int`).
- **A type as an argument decides nothing:** `check_expr` types `ExprKind::TypeArg` as `sizeof`'s `size_t`, which would have decided `T` and could have made a false clash; inference skips it, and `check_call_arguments` reports the type as before.
- **A callee type that is no function:** `infer_type_args` returns false without an error where `decl_type` gives the silent unknown (a declaration still being typed), instead of reading `base` of a non-pointer.
- **D11 and the order of D-rows:** the explicit call's spec 8.4 message spells the copy with its module, `'main::set<const int>' cannot be copied: …`, and copy needs are checked after every body (`check_copy_needs`), so D11's error and note are the last lines of `expected.txt`.
- **`test::equal` with `Str` and enums:** std::test's `equal` needs `Show`, which `Str` and enums lack, so the plan's `test::equal(s, "abc")` and `test::equal(c, RED)` would fail its bound even written explicitly. Spec 8.3's constants table uses `same(s, "abc")` with `bool same<T>(T a, T b)` instead, checked by hand with the release build, as was `test::equal(c, RED)`'s inference (`equal<enum Color>` up to the bound).
- **C1:** the project runs (`prints '23 23'`) rather than only building, and the diff of `inferred.c` against `explicit.c` changes `test::equal<long>(` back to `test::equal(` in the explicit side: a test report quotes the statement's text, which differs by design; copies, C names and `#line` lines are the same.
- **I1:** `infer.cove` holds the calls in a function body, `int larger(void) { return gen::max(1, 2) + gen::max<int>(3, 4); }`, as a file-scope initializer cannot call a function in C; checked through `cove check --index source/infer.cove`.
- **M1:** VS Code is not available to this run. Hover shows the type `cove check --index` records, and the run test's index gives `max` in `box::max(l, 2)` the detail `long (long, long)` and in `box::max(3, 5)` `int (int, int)`.
- **Fixed after the run (2026-12-18), three messages the user asked to make exact:** a member that no impl defines, in scope or out, on a built-in, vector or matrix type with impls now falls through to the message of a type without impls (`find_member`), so `u.x` on an `unsigned int` says `'.x' needs a struct or union, but the operand has type 'unsigned int' (spec 4.1)` whether or not a module of the program has `impl unsigned int`, where it said `'unsigned int' has no member named 'x'` with impls; `p->x` on such a pointer is left to the C compiler with impls too, as without. A name nothing binds no longer gets `is not generic` from `resolve_type_args` for its type arguments, since that stops before its own error: `import std::slice;` with a bare `Slice<const T>`, found on the way and on main too, now says `'Slice' is not a declared type (spec 2.4)` with the note `write 'slice::Slice', or list it, as in 'import std::slice { Slice };' (spec 2.5)`, an unknown `m::Nothing<int>` only lookup's error, and `report_names` says `is not generic` of a name only the C compiler declares. A generic call with too few or too many arguments, `max()`, gets the argument-count error an explicit call gets, `'max' takes 2 arguments, but 0 were given`, not the inference error: `infer_type_args` counts first, through `check_argument_count`, taken out of `check_call_arguments`. Tests: `tests/diagnostics/builtin_members` and `unimported_generics`, and `max()` in `type_argument_inference`. 34 added code lines under `src/` by the plan's formula (55 lines in all, 20 code lines removed), 63 test lines.
- **Audit round 1, BLOCKING 1 (an unknown argument behind a structured parameter):** `first(s.nomember)` added `no argument decides it` to the member error, as an unknown argument met a `const T *` parameter, whose kind differed, and decided nothing; a C type Cove cannot tell would have done the same instead of saying why. `match_type_args` now matches an unknown argument with each part of the parameter's type, so each type parameter it holds gets the unknown (invariant: an argument of unknown type decides every type parameter its parameter holds, as that unknown; `settle_type_args`, the only reader, then stays silent for the silent unknown and reports a reasoned one as a type that cannot be a type argument, never as undecided). The diagnostics test gains `first(w.nosuch)`, which reports only the member error.
- **Audit round 1, BLOCKING 2 (coverage):** the run test gains a string literal converted to `Str` for an inferred `pick<Str>` and one passed for `pick<const char *>`, both fitted constants; the diagnostics test a clash naming `argument '.second'`; `generics_names` the parenthesized callee `(id)(c)`, which stays the missing-list error. Not tested: the ending on `check_exact_branches`' message, which no inferred call reaches, since a `?:` is no constant `decides_late` tells and so decides by its own type, and on the cannot-tell message, which needs an enumerator whose type Cove cannot tell; both are the same `names.fix` every 7.13 message built from `ExactNames` takes.
- **Audit round 2, finding 1 PARTIAL and BLOCKING A (an unknown after a clash):** an unknown that reached a type parameter after a clash had been recorded made `settle_type_args` report the clash with the unknown as one side, `argument 3 gives '<unknown>' and argument 2 gives 'long'`. `settle_type_args` now looks for an unknown type first and ends there: silently for the silent unknown, or for one a default left, whose declaration reported it; else with the error that the argument's type cannot be a type argument as Cove cannot tell it (invariant: no inference error names an unknown type as a side of a clash or a parameter as undecided while an argument's type is unknown; the other three errors keep the plan's order after it). The diagnostics test gains `pick3(i, l, w.nosuch)`, only the member error, and `pick3(i, l, h)` with `h` a `_Float16` from the test's `half.h`, the cannot-tell error.
- **Audit round 3:** both earlier findings closed and no BLOCKING finding; two comments in `check_infer.cpp` that still described only the silent unknown were brought up to date. Its advisories are left as they are: which of two unknown arguments speaks depends on their order (neither choice misleads), and an unknown ends the call's inference, so an independent clash on another type parameter shows once the first error is fixed, as the one-error-per-call rule of the decisions has it.
