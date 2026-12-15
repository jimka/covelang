# Default Arguments — Implementation Plan

## Overview

Any parameter of a function may have a default, `int width = TAB * 2`. A call by name fills the parameters in order, and each parameter it leaves out passes its default, which it must have: the type checker places the written arguments and records which parameters are left out, and the C printer writes their defaults into the call. The C function, its prototype and its type do not change, so calls through pointers, mocks' fakes and C callers of an `[[export]]` function pass every argument.

```cove
constexpr int TAB = 4;

int indent(int depth, int width = TAB * 2, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int a = indent(2);           // C: defaults__indent(2, 8, false)
int b = indent(2, 3);        // C: defaults__indent(2, 3, false)
```

The work is in the parser ([src/parse/parse_decl.cpp:1371](../src/parse/parse_decl.cpp#L1371)), name resolution ([src/sema/resolve.cpp:282](../src/sema/resolve.cpp#L282)), the type checker ([src/sema/check.cpp:226](../src/sema/check.cpp#L226), [src/sema/check_expr.cpp:377](../src/sema/check_expr.cpp#L377), [src/sema/check_exact.cpp](../src/sema/check_exact.cpp)) and the C printer ([src/backend/c_printer.cpp:475](../src/backend/c_printer.cpp#L475)), with two `Param` fields, one `Expr` field and a placing step, `place_arguments`, that the named-arguments plan extends. std's 18 allocator parameters default to `nullptr`, and `std::fmt`'s `parse_int` and `parse_uint` default their base to 10. VS Code's Change Signature refuses a function with defaults. The spec gets section 7.15. Named arguments (`f(1, .y = 2)`) are the next plan, `named-arguments`, and build on the call representation this plan adds.

**Budget (hard): at most 215 added lines of code in `src/` and at most 328 added lines in all**, by the formulas in `## Verification`; the user raised it from 165 and 250 on 2026-12-14 for the fixes the Implementation Notes list last, to the sizes they measure. About 110 code lines are new logic; 13 move `c_integer_text` from the backend to `src/sema/types.cpp`, and about 30 are existing lines of the `[[exact]]` checker that change to take the names its messages print.[^budget] `editors/vscode/signature.js` gains at most 6 lines, and nothing else under `editors/` changes. If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-13 on [research/default-and-named-arguments.md](../research/default-and-named-arguments.md) (its Decisions section), decision 4 after this plan's first draft; not open.

1. A default is a constant, not an expression evaluated at each call.
2. std's 18 public functions whose last parameter is `const Allocator *alloc` get `= nullptr`, and ROADMAP.md's principle 5 is reworded as the report's section 7 says.
3. Two plans: default arguments first (this one), named arguments second.
4. Any parameter may have a default, not only trailing ones. A call by position fills the parameters in order, and every parameter it leaves out must have a default, else it is an error naming that parameter; the named-arguments plan can then leave out a defaulted parameter before one without a default by naming a later one.
5. Standing rules: diagnostics are exact or say they cannot tell; a hard size budget and the simplest design; a feature change updates the spec, tour, rationale, From C to Cove, the README feature list, the conventions and the std pages in the same change.

---

## Architecture Decisions

### A default is written `= value` after a parameter and parsed in pass 2

`parse_parameter_list` ([parse_decl.cpp:1371](../src/parse/parse_decl.cpp#L1371)) accepts `=` after a parameter's declarator. The value is an assignment expression, parsed through `parse_or_defer` as array sizes are ([parse_decl.cpp:1344](../src/parse/parse_decl.cpp#L1344)), since pass 1 does not know other modules' type names. It goes into an `Initializer` that the parser allocates at once and stores in `Param::default_value`; the deferred parse fills its `expr`.[^holder]

### Where a default may stand: the place `[[exact]]` is checked, minus traits and `...`

The precedent is `[[exact]]` on a parameter: `check_derived_exprs` ([check.cpp:226](../src/sema/check.cpp#L226)) visits every parameter of every function type, knows which layer is a declared function's own (`own`), and reports a mark in any other place. Defaults are checked in the same loop. A default is allowed when all of these hold:

- the parameter is in the first layer of a function declared at file scope or in an impl (`own`, from `declares` in `check_group`, [check.cpp:138](../src/sema/check.cpp#L138));
- the function is not a trait's or a trait impl's: `decl->sym != nullptr` (a trait's declarations have no symbol, [collect.cpp:236](../src/sema/collect.cpp#L236)) and `sym->impl == nullptr || sym->impl->trait == nullptr`, the condition `splits` already uses;
- the function type is not variadic (`Type::variadic`, which covers `...` and `...args`).

Anywhere else a default is one error naming the rule. Which parameters of an own layer have one is free (decision 4): a default before a parameter without one is allowed, and a call by position passes it (see below, where a call places its arguments).

| Declaration | Result |
| --- | --- |
| `int f(int a, int b = 1)` at file scope | allowed |
| `static Self make(const Allocator *alloc = nullptr)` in `impl<T> List<T>` | allowed (a generic impl's static function) |
| `int area(int scale = 1) const;` in a trait, or in `impl Area for Box` | error: place |
| `typedef int Op(int a, int b = 1);`, `int (*fp)(int a = 1);`, a block-scope `int g(int x = 1);` | error: place |
| `int sum(int n, int first = 0, ...)` | error: place |
| `int gap(int a = 1, int b)` | allowed; `gap(5, 6)` passes both, `gap(5)` is the left-out error |

### A default is a constant, checked as an `[[exact]]` argument

A default is one of: a literal (integer, floating, character, `true`/`false`, or a string literal whose pieces are all string literals), each under any parentheses and unary `+`/`-`; `nullptr`; or an integer constant expression whose value Cove knows, by `Checker::constant_value` ([check_constant.cpp:421](../src/sema/check_constant.cpp#L421)), the evaluator of spec 7.13. Anything else is an error.

The default is then checked by `check_exact_argument` against the parameter's type, whether the parameter is marked `[[exact]]` or not: it must be a constant of the parameter's own kind or one its type holds exactly.[^exact-rule] So `uint8_t b = 300`, `int *p = 0`, `float x = 0.1` and `enum Unit u = 0` are errors, and a string literal converts to `Str` (spec 7.7) through `convert_to_item` first, as an argument does. A parameter whose type is a type parameter gets spec 8.4's error from the same check, while `T *p = nullptr` passes.[^type-params]

A string literal is a default only for a `Str` parameter or a pointer to `const`.[^string-target]

The check runs with `_in_header` cleared, so a `static constexpr` of the module named in an exported function's default is no error: the default's value is printed at the calls, never in the module's header.[^in-header]

### The exact checker's messages take the names they print

The messages of `check_exact.cpp` name the value (`argument 2 of 'same'`) and say `its [[exact]] parameter`. A default needs `the default of 'b'` and `its parameter`. A new struct `ExactNames { std::string value; std::string parameter; }` replaces the `(size_t position, const std::string &callee)` pair of `check_exact_argument` and `check_exact_branches` and the `const std::string &argument` of `fits_as_constant`, `report_cannot_tell` and `report_unheld_constant`. The three messages that say `its [[exact]] parameter` print `names.parameter` instead. A call's argument passes `ExactNames{"argument 2 of 'same'", "its [[exact]] parameter"}`, so every existing message stays word for word, and no test's expected output changes. `argument_text` is deleted; its text moves to the call site in `check_call_arguments`.

### A literal prints as written, any other integer constant as its value

`Param::default_arg`, set by the checker, is what a call that leaves the parameter out passes:

- a literal or `nullptr`: the parsed default itself, printed as written;
- any other integer constant (a name, arithmetic, a cast): a new `IntLiteral` node made by `made_expr` with the default's `Loc`, whose `text` is `c_integer_text(value)`.

A caller's C file cannot see the defining module's statics or its private C headers, so a name in a default cannot be printed there; its value can.[^printed-by-value] `c_integer_text` ([c_probe.cpp:211](../src/backend/c_probe.cpp#L211)) already spells any value Cove computes as C of the same value. It moves, unchanged, from c_probe.cpp's anonymous namespace to [src/sema/types.cpp](../src/sema/types.cpp) beside `decimal_text`, declared in [src/sema/types.h:351](../src/sema/types.h#L351), so the checker and the probe share it.

| Default | Printed in the call |
| --- | --- |
| `= 10`, `= -1`, `= 'a'`, `= false`, `= 2.5f`, `= nullptr` | as written: `10`, `-1`, `'a'`, `false`, `2.5f`, `nullptr` |
| `= "four"` for a `Str` parameter | the `Str` compound literal, as a converted argument prints |
| `= TAB * 2` with `constexpr int TAB = 4` | `8` |
| `= SCALE`, `#define SCALE 3` in the module's own C header | `3` |
| `= UINT64_MAX` | `18446744073709551615u` |
| `= INT64_MIN` | `((int128_t)-1 * 4294967296 * 4294967296 + 9223372036854775808u)` |

### A call places its arguments; the printer reads the defaults of those left out

`check_call_arguments` ([check_expr.cpp:377](../src/sema/check_expr.cpp#L377)) already receives the callee's declaration for every call by name (`declaration_of(called_function(call))`, a method's, a bound's trait declaration). Two changes:

1. **Count.** `least` is the number of the declaration's parameters after `self` that have no default. A call passes from `least` to `needed` arguments, `self` aside. The count error says `'indent' takes 1 to 3 arguments, but 4 were given`, at the first argument too many or at the callee, as today.
2. **Place.** A call with a declaration that passes the count check, and forwards no `va_list`, goes to a new `place_arguments`. It marks the parameters the written arguments take, in order after `self`; then each parameter left unmarked must have a default, else the error `this call of 'gap' leaves out 'b', which has no default (spec 7.15)` at the callee, with `parameter 2` for a parameter without a name. When some parameter is left out, it sets `Expr::filled`: one entry per parameter after `self`, which is one per argument of the C call after the receiver, null where the next written argument goes, else the `Param` whose default goes there. Otherwise it clears `filled`.

`call_text` prints `filled` when it is not empty, taking each written argument for a null and `without_marks(expr_text(param->default_arg))` for a parameter.[^print-time] A default printed away from its place carries no line mark, so the `#line` mapping stays the call's. A call through a pointer, `(*f)(…)` included, has no declaration and passes every argument.

The written arguments of a call without names take the first parameters, so the conversion loop meets them at their positions, as now. The named-arguments plan extends `place_arguments` by one step between marking and filling, which marks the parameters that names give, and reads positions from `filled`; the left-out error, `filled` and the printer stay as this plan writes them.[^slots]

### std: allocators default to `nullptr`, `parse_int` and `parse_uint` to base 10

The 18 allocator parameters get `= nullptr` (decision 2), and the `alloc` item of each doc comment says null is its default. `parse_uint(Str text, int base = 10)` and `parse_int(Str text, int base = 10)` default their base: base 10 is what the tour and the std guide show, and `parse_double` takes no base.[^parse-int] Call sites in the documents drop `nullptr` and `10`; tests keep theirs, which stay valid, and gain a few calls that leave them out. `sort_stable_with` takes its allocator before its comparator, the last parameter of each `std::sort` function taking one; a default there would change no call, since a call by position passes the comparator and so the allocator too. The named-arguments plan gives it the default, with the calls that leave it out.

### VS Code's Change Signature refuses a function with defaults

`planChange` ([editors/vscode/signature.js:297](../editors/vscode/signature.js#L297)) refuses a function whose parameter list has a default: `'scaled' has default arguments; change its signature by hand.` Its input box already uses `= value` for the value calls pass for a new parameter, and its call rewriting counts every argument, so a function with defaults needs a design of its own.[^change-signature] Hover, completion, rename, extract and the index need nothing: hover shows a declaration's text from its `span` line, defaults included, and the index's function types are unchanged.

### Section 7.15

The rules go in a new spec page, `docs/spec/7-15-default-arguments.md`, after 7.14, as 7.13 and 7.14 were added. Spec 3.4's argument-count sentence and 7.13's list of checked places link to it.

---

## Public API

The language: a parameter declaration may end in `= constant-expression`.

```text
parameter-declaration: attribute-specifier-sequence? declaration-specifiers declarator ('=' assignment-expression)?
```

std, each `alloc` parameter gains `= nullptr`:

```cove
// std::string
static inline Self make(const Allocator *alloc = nullptr);                               // String, lib/std/string.cove:451
static inline (Self, Error) from(Str text, const Allocator *alloc = nullptr);            // String, :469
static inline Self make(const Allocator *alloc = nullptr);                               // Builder, :915
static inline Self over(char *buffer, size_t size, const Allocator *alloc = nullptr);    // Builder, :934
static inline Self over_slice(Slice<char> buffer, const Allocator *alloc = nullptr);     // Builder, :950
// std::list: List :135, SmallList :590, SegmentedList :1198; std::map :392; std::set :56;
// std::ordered: OrderedMap :825, OrderedSet :1050; std::heap :224; std::deque :204; std::pool :110; std::bitset :130
static Self make(const Allocator *alloc = nullptr);
// std::sort
Error sort_stable<T: ops::Ord>(T *data, size_t n, const Allocator *alloc = nullptr);     // lib/std/sort.cove:1145
inline Error sort_stable(const Allocator *alloc = nullptr) const;                        // impl<T: ops::Ord> Slice<T>, :1209
// std::fmt
(uint64_t, Error) parse_uint(Str text, int base = 10);                                   // lib/std/fmt.cove:1412
(int64_t, Error) parse_int(Str text, int base = 10);                                     // :1431
```

Compiler fields and functions:

```cpp
// src/parse/ast.h, struct Param
Initializer *default_value = nullptr;   // Parser: `= value`, its expr parsed in pass 2; null for none
const Expr *default_arg = nullptr;      // Type checking: what a call that leaves the parameter out passes

// src/parse/ast.h, struct Expr
std::vector<const Param *> filled;      // Type checking: the C call's arguments after the receiver, null for the
                                        // next written one, else the parameter whose default goes there

// src/sema/check_internal.h
struct ExactNames { std::string value; std::string parameter; };
void check_default(Param &param, bool allowed);                       // Checker
const Expr *passed_default(Expr *value);                              // Checker
void check_exact_argument(const Expr *arg, const SemType *param, const ExactNames &names);
void check_exact_branches(const Expr *leaf, const SemType *param, const ExactNames &names);
bool fits_as_constant(const Expr *leaf, const SemType *to, const ExactNames &names);
void check_call_arguments(Expr *call, const SemType *function, size_t skipped, const Decl *declaration);  // was const Expr *
static void report_argument_count(const Expr *call, size_t least, size_t needed, size_t given, bool at_least);
bool place_arguments(Expr *call, size_t skipped, const Decl &declaration);   // Checker
void check_derived_exprs(Type *type, bool declares_function = false, bool splits_copies = false,
                         bool takes_defaults = false);

// src/sema/types.h, moved from src/backend/c_probe.cpp
std::string c_integer_text(WideInt v);
```

---

## Internal Structure

The parser, after `function->params.push_back(std::move(param));` ([parse_decl.cpp:1399](../src/parse/parse_decl.cpp#L1399)):

```cpp
if (accept("=")) {
    Initializer *value = _ast.make<Initializer>(peek().loc);
    function->params.back().default_value = value;
    parse_or_defer(")", "to close the parameter list", true, [value](Parser &p) { value->expr = p.parse_assignment(); });
}
```

`check_derived_exprs`, in its parameter loop, after the `inline` checks:

```cpp
check_default(param, own && takes_defaults && !type->variadic);
```

`check_group` ([check.cpp:138](../src/sema/check.cpp#L138)) computes `bool plain = declares && sym != nullptr && (sym->impl == nullptr || sym->impl->trait == nullptr);`, then `splits` becomes `plain && sym->is_generic()`, and the call is `check_derived_exprs(decl->type, declares, splits, plain)`.

`check_default`, in check.cpp after `check_derived_exprs`:

```cpp
void Checker::check_default(Param &param, bool allowed) {
    Expr *value = param.default_value != nullptr ? param.default_value->expr : nullptr;
    // return when value is null
    // !allowed: error(value->loc, PLACE), return
    const Decl *header = std::exchange(_in_header, nullptr);  // calls print its value, never the module's header
    check_expr(value);
    _in_header = header;
    const SemType *type = param_type(param);
    convert_to_item(value, type);
    std::string named = "the default" + (param.name.name.empty() ? "" : " of '" + param.name.name + "'");
    param.default_arg = passed_default(value);
    // default_arg null: error(value->loc, named + NOT_CONSTANT), return
    // a string literal (strip_parens) for a type that is neither is_std_str nor a pointer whose base has QUAL_CONST:
    //     error(value->loc, named + STRING_TARGET), return
    check_exact_argument(value, type, ExactNames{named, "its parameter"});
}
```

`passed_default`:

```cpp
const Expr *Checker::passed_default(Expr *value) {
    const Expr *leaf = strip_parens(value);
    const Expr *number = leaf;   // through unary + and -, and parentheses

    while (number->kind == ExprKind::Unary && (number->op == "-" || number->op == "+")) {
        number = strip_parens(number->lhs);
    }

    bool names = std::ranges::any_of(leaf->args, [](const Expr *piece) { return piece->kind == ExprKind::Name; });
    // literal: number is an IntLiteral, FloatLiteral, CharLiteral or BoolLiteral, or leaf a NullptrLiteral,
    //          or leaf a StringLiteral without names
    // literal: return value
    // constant_value(value).state == Known: made = made_expr(ExprKind::IntLiteral, value->loc);
    //          made->text = c_integer_text(constant.value); return made
    // else return nullptr
}
```

`check_call_arguments`, around the count check ([check_expr.cpp:398](../src/sema/check_expr.cpp#L398)):

```cpp
// A parameter with a default may be left out (spec 7.15).
auto defaulted = [](const Param &param) { return param.default_value != nullptr; };
size_t least = declaration == nullptr ? needed
    : needed - static_cast<size_t>(std::count_if(declaration->type->params.begin() + static_cast<std::ptrdiff_t>(skipped),
                                                 declaration->type->params.end(), defaulted));
bool miscounted = (variadic || !call->forwards_va) && (given < least || (given > needed && !at_least));

if (miscounted) {
    report_argument_count(call, least, needed, given, at_least);
}

// Each written argument's parameter, and the defaults of the parameters left out (spec 7.15).
bool placed = miscounted || declaration == nullptr || call->forwards_va || place_arguments(call, skipped, *declaration);

if (!placed) {
    return;
}
```

The argument loop after it is unchanged but for `ExactNames` (step 5). A miscounted call is converted as now, by position, and gets no `filled`; the backend never runs after its error.

`place_arguments`, in check_expr.cpp after `report_argument_count`:

```cpp
bool Checker::place_arguments(Expr *call, size_t skipped, const Decl &declaration) {
    const std::vector<Param> &params = declaration.type->params;
    size_t positional = std::min(skipped + call->args.size(), params.size());
    std::vector<bool> passed(params.size(), false);
    std::fill(passed.begin() + static_cast<std::ptrdiff_t>(skipped),
              passed.begin() + static_cast<std::ptrdiff_t>(positional), true);
    std::vector<const Param *> filled;

    for (size_t i = skipped; i < params.size(); i++) {
        if (!passed[i] && params[i].default_value == nullptr) {
            std::string name = params[i].name.name.empty() ? "parameter " + std::to_string(i - skipped + 1)
                                                           : "'" + params[i].name.name + "'";
            error(callee_ident(call).loc, "this call of " + callee_name(callee_ident(call)) + " leaves out " + name +
                                              ", which has no default (spec 7.15)");

            return false;
        }

        filled.push_back(passed[i] ? nullptr : &params[i]);
    }

    bool left_out = std::ranges::any_of(filled, [](const Param *param) { return param != nullptr; });
    call->filled = left_out ? filled : std::vector<const Param *>{};

    return true;
}
```

`place_arguments` reads only the parser's facts, the names and whether `default_value` is set, so a call checked before its callee's module is placed alike. It assigns `filled` every time, so a call checked twice keeps no stale entries. A parameter without a name is called `parameter N`, as `check_trait_function` names one ([check_impl.cpp:302](../src/sema/check_impl.cpp#L302)).

`report_argument_count`: `std::string range = least < needed && !at_least ? std::to_string(least) + " to " : "";`, and the count is `range + std::to_string(needed) + " arguments"`, with `" argument"` only when `needed == 1` and `range` is empty; `needed == 0` keeps `"no arguments"`.

`call_text` ([c_printer.cpp:520](../src/backend/c_printer.cpp#L520)) replaces its argument loop:

```cpp
size_t written = 0;
size_t count = expr->filled.empty() ? expr->args.size() : expr->filled.size();

for (size_t i = 0; i < count; i++) {
    const Param *filled = expr->filled.empty() ? nullptr : expr->filled[i];
    const Expr *arg = filled != nullptr ? filled->default_arg : expr->args[written++];
    std::string text = expr->in_function != nullptr ? assert_condition_text(*expr) : expr_text(arg);
    // A default prints away from its place, so it carries no line mark (spec 7.15).
    out += (first ? "" : ", ") + (filled != nullptr ? without_marks(text) : text);
    first = false;
}
```

The messages, exactly:

- PLACE: `a default is given only to a parameter of a function declared at file scope or in an inherent impl, and without '...'; a trait's or trait impl's function, a function pointer, a typedef, a type name or a block-scope declaration takes none (spec 7.15)`
- NOT_CONSTANT, after `named`: ` is no constant whose value Cove knows: a default is a literal, a string literal without macro names, 'nullptr', or an integer constant expression Cove evaluates (spec 7.13, 7.15)`
- STRING_TARGET, after `named`: ` is a string literal, which a parameter takes only as a 'Str' or a pointer to const, since writing to a literal is undefined (spec 7.15)`
- LEFT_OUT, at the callee: `this call of 'gap' leaves out 'b', which has no default (spec 7.15)`, `parameter N` for a parameter without a name

---

## Ordered Implementation Steps

1. **Move `c_integer_text`.** Cut it, with its doc comment, from [src/backend/c_probe.cpp:206-224](../src/backend/c_probe.cpp#L206); paste it after `decimal_text` in [src/sema/types.cpp:343](../src/sema/types.cpp#L343), outside any anonymous namespace (add `<limits>` there if missing); declare it after `decimal_text` in [src/sema/types.h:351](../src/sema/types.h#L351) with the doc comment. Check: `make` builds; `grep -n "c_integer_text" src/backend/c_probe.cpp` shows only its use at the old line 299.
2. **AST fields.** In [src/parse/ast.h](../src/parse/ast.h), `struct Param` (line 263) gains `default_value` and `default_arg` after `sem`, each with a one-line doc comment naming spec 7.15; `struct Expr` gains `filled` after `str_literal` (line 794), with the doc comment of `## Public API`.
3. **Parser.** In `parse_parameter_list`, add the `=` block of `## Internal Structure` right after `push_back`, before the `,` test. Check: `cove emit` on a file with `int f(int a, int b = 2) { return a + b; }` and no call gives no parse error.
4. **Resolution.** In `resolve_params` ([resolve.cpp:282](../src/sema/resolve.cpp#L282)), after `resolve_type(param.type);` and before `declare_local`, resolve `param.default_value->expr` when `default_value` is not null, so a default sees the parameters before it but not its own.
5. **`ExactNames`.** In [src/sema/check_internal.h](../src/sema/check_internal.h) define `ExactNames` after `ConstantValue` (line 35), with a doc comment giving both pairs of names, and change the three declarations at lines 451-453. In [src/sema/check_exact.cpp](../src/sema/check_exact.cpp): delete `argument_text` (line 49); `report_cannot_tell` and `report_unheld_constant` take `const ExactNames &names` and print `names.value` where they printed `argument` and `names.parameter` where they printed `its [[exact]] parameter`; so does the message at line 133; `check_exact_argument`, `check_exact_branches` and `fits_as_constant` take and pass `names`. In `check_call_arguments` ([check_expr.cpp:413](../src/sema/check_expr.cpp#L413)) pass `ExactNames{"argument " + std::to_string(i + 1) + " of '" + declaration->name.name + "'", "its [[exact]] parameter"}`. Check: `cove emit` in `tests/diagnostics/exact_parameters`, `enum_types`, `unknown_reasons` and `slice_conversions` prints their `expected.txt` unchanged (the `check_diagnostic` command of [tests/run.sh:349](../tests/run.sh#L349)).
6. **Defaults at the declaration.** In [src/sema/check.cpp](../src/sema/check.cpp): `check_group` computes `plain` and passes it (line 138-142); `check_derived_exprs` takes `takes_defaults` and runs the loop additions; add `check_default` and `passed_default` after `check_derived_exprs`, declared in check_internal.h beside it. Update `check_derived_exprs`'s doc comment: it also reports a default anywhere but an own layer that takes one, and checks each default. Check: the declarations of the `## Expected Behaviour` table give their errors.
7. **Defaults at the call.** In [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `check_call_arguments` takes `Expr *call` (definition and declaration), computes `least`, passes it to `report_argument_count` and calls `place_arguments`, added after `report_argument_count` with a doc comment and declared in [check_internal.h](../src/sema/check_internal.h) after `check_call_arguments` (line 440); `report_argument_count` prints the range. Update both doc comments: `check_call_arguments` also places the arguments, and `place_arguments` says which parameter each written argument takes, that each left out needs a default, and what `filled` holds. Check: `grep -n "const Expr \*call, const SemType \*function" src/sema` — no match; `gap(5)` and `gap()` give the errors of `## Expected Behaviour`.
8. **Printer.** Replace the loop of `call_text` ([c_printer.cpp:520](../src/backend/c_printer.cpp#L520)). Check: `cove emit` of the spec's example shows `defaults__indent(2, 8, false)`.
9. **Language tests.** Add `tests/run/default_arguments/` and `tests/diagnostics/default_arguments/` (`## Verification`). Run each with run.sh's own commands (`check_run` at line 317, `check_diagnostic` at 349).
10. **VS Code.** In [editors/vscode/signature.js](../editors/vscode/signature.js) add, beside `paramName`, a function `hasDefault(text)` with a doc comment: true when `text`, with its string and character literals removed (`/"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'/g`), holds an `=` that is not part of `==`, `!=`, `<=` or `>=` (`/(?<![=!<>])=(?!=)/`). In `planChange`'s `refusal` list (line 311) add `[old.some(hasDefault), \`'${name}' has default arguments; change its signature by hand.\`]` after the unnamed row. In [tests/project/test_vscode.sh](../tests/project/test_vscode.sh), append `'int defaulted(int a, int b = 2) {', '    return a + b;', '}', ''` to the end of `sigGeo` (line 2142), which puts `defaulted` at line 74, column 5, and add the row `[['geo', 74, 5], 'int a', "'defaulted' has default arguments; change its signature by hand."]` to the refusal table (line 2258).
11. **std.** Add the defaults of `## Public API` to [lib/std](../lib/std). In each of the 18 doc comments, the `alloc` item's `null meaning \`mem::heap\`` becomes `null, its default, meaning \`mem::heap\``; in `parse_uint`'s and `parse_int`'s, the `base` item starts `the base, 2 to 36, 10 by default`. Add the std tests of `## Verification`. Run `make PROFILE=release api-docs`. `sort_stable_with`, whose `alloc` comes before its comparator, gets no default here (`### std`). Check: `grep -rn "const Allocator \*alloc)" lib/std` lists only internal functions, none of the 18.
12. **Documents.** Everything in `## Documentation Impact`.
13. **Full run.** `make`, `make PROFILE=release`, the size formulas, and `make test` through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_exact.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `editors/vscode/signature.js` |
| Modify | `tests/project/test_vscode.sh` |
| Create | `tests/run/default_arguments/main.cove`, `shapes.cove`, `shapes.h`, `expected.txt` |
| Create | `tests/diagnostics/default_arguments/main.cove`, `expected.txt` |
| Modify | `tests/std/source/string_test.cove`, `list_test.cove`, `sort_test.cove`, `fmt_test.cove` |
| Modify | `lib/std/string.cove`, `list.cove`, `map.cove`, `set.cove`, `ordered.cove`, `heap.cove`, `deque.cove`, `pool.cove`, `bitset.cove`, `sort.cove`, `fmt.cove` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |
| Create | `docs/spec/7-15-default-arguments.md` |
| Modify | `docs/spec.md`, `docs/spec/3-impl-blocks-and-traits.md`, `docs/spec/7-13-exact-parameters.md` |
| Create | `docs/rationale/default-arguments.md` |
| Modify | `docs/rationale.md`, `mkdocs.yml` |
| Modify | `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/conventions.md` |
| Modify | `docs/std/README.md`, `docs/std/string.md`, `docs/std/sort.md`, `docs/std/slice.md`, `docs/std/fmt.md`, `docs/std/map.md`, `docs/std/set.md`, `docs/std/ordered.md` |
| Modify | `docs/editors/refactoring.md` |
| Modify | `ROADMAP.md`, `ARCHITECTURE.md` |
| Create | `.agents/ssot/default-arguments.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/memory.md`, `.agents/ssot/exact-parameters.md`, `.agents/ssot/editor-refactoring.md` |

---

## Expected Behaviour

All are testable by `make test` but the last row's, which `test_vscode.sh` checks. With `constexpr int TAB = 4;`, `int indent(int depth, int width = TAB * 2, bool tabs = false)` and `int gap(int a = 1, int b)` in module `defaults`:

| Input | Result |
| --- | --- |
| `indent(2)` | C call `defaults__indent(2, 8, false)`; value 16 |
| `indent(2, 3)` | `defaults__indent(2, 3, false)`; 6 |
| `indent(2, 3, true)` | unchanged C; 2 |
| `(indent)(2)` | defaults filled, as `indent(2)` |
| `indent()` | error at `indent`: `'indent' takes 1 to 3 arguments, but 0 were given` |
| `indent(1, 2, true, 4)` | error at `4`: `'indent' takes 1 to 3 arguments, but 4 were given` |
| `int (*fp)(int, int, bool) = indent; fp(2);` | error: `'fp' takes 3 arguments, but 1 was given` |
| `b.grow()` with `int grow(int by = 1)` in `impl Box` | `<module>__Box__grow(&b, 1)` |
| `Box::make()` with `static Box make(int w = 1)` | `<module>__Box__make(1)` |
| `pick<int>(&x)` with `T *pick<T>(T *a, T *b = nullptr)` | `…pick__int(&x, nullptr)` |
| `shapes::scaled(2)` from `main`, `int scaled(int x, int k = SCALE)` in `shapes`, `#define SCALE 3` in shapes' own header | main's C passes `3`; it compiles though main cannot see `SCALE`; 6 |
| `shapes::step(1)`, `int step(int from, int by = STEP)`, `static constexpr int STEP = 2;` in `shapes` | no "static in its module" error; main's C passes `2`; 3 |
| `top()`, `uint64_t top(uint64_t u = UINT64_MAX)` | passes `18446744073709551615u`; prints 18446744073709551615 |
| `low()`, `int64_t low(int64_t v = INT64_MIN)` | passes the `int128_t` form; prints -9223372036854775808 |
| `length()`, `int length(Str s = "four")` | passes the `Str` compound literal; 4 |
| `label()`, `const char *label(const char *s = "cove")` | passes `"cove"` |
| `String t, Error e = String::from("name");` | `…String__from__inline__((struct std__string__Str){ "name", sizeof("name") - 1 }, nullptr)` |
| `List<int>::make()`, `sort::sort_stable<int>(a, n)`, `s.sort_stable()` | the heap, as with `nullptr` |
| `fmt::parse_int("42")` | 42, as `parse_int("42", 10)` |
| `int gap(int a = 1, int b)` declared | no error (decision 4) |
| `gap(5, 6)` | `…gap(5, 6)`; 11 |
| `gap(5)` | error at `gap`: `this call of 'gap' leaves out 'b', which has no default (spec 7.15)` |
| `gap()` | error at `gap`: `'gap' takes 1 to 2 arguments, but 0 were given` |
| `int area(int scale = 1) const;` in a trait; the same in a trait impl; `typedef int Op(int a, int b = 1);`; `int (*local)(int a = 1);` in a body; `int sum(int n, int first = 0, ...);` | error at the default's value: PLACE |
| `int bad(uint8_t b = 300)` | `the default of 'b' is the constant 300, which its parameter of type '<uint8_t as Cove describes it>' does not hold exactly on every 64-bit target (spec 7.13)` |
| `int bad(int *p = 0)` | `the default of 'p' has type 'int', and its parameter of type 'int *' takes no conversion (spec 7.13)` |
| `float bad(float x = 0.1)` | `the default of 'x' is the constant 0.1, which its parameter of type 'float' does not hold exactly …` |
| `int bad(int n = counter)`, `counter` a variable | `the default of 'n'` + NOT_CONSTANT |
| `int bad(int n = INT_MAX + 1)` | `the default of 'n'` + NOT_CONSTANT (C gives it no value) |
| `int bad(char *s = "x")` | `the default of 's'` + STRING_TARGET |
| `int bad<T: ops::Ord>(T x, T y = 0)` | `cannot convert 'int' to 'T': a type parameter converts only to and from itself (spec 8.4)` |
| `int bad(int = 2)` in a binding without a body | allowed; an error message would name `the default` without a name |
| An `argument 2 of 'same'` message of `[[exact]]` | word for word as before |
| Change Signature on `defaulted` | refused: `'defaulted' has default arguments; change its signature by hand.` |

---

## Verification

- `make` (debug_checked, through clang-tidy) and `make PROFILE=release` build.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 215 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 328 (all lines). `git diff main -- editors/vscode/signature.js | grep '^+' | grep -v '^+++' | wc -l` at most 6.
- **`tests/run/default_arguments/`**: `main.cove` imports `std::io`, `std::types`, `std::string { Str }` and `shapes { scaled, step, Box }`; `shapes.cove` holds `import c "shapes.h";`, `static constexpr int STEP = 2;`, `scaled`, `step` and `impl Box { static Box make(int w = 1); int grow(int by = 1); }` with bodies; `shapes.h` holds `#define SCALE 3`. `main` also declares `gap`, and prints one line per row of `## Expected Behaviour` from `indent(2)` to `label()`, `gap(5, 6)` included, with `printf`'s `%d`, `%llu`, `%lld` and `%s`. It must compile under run.sh's `STRICT_C`, which also shows that no printed default warns.
- **`tests/diagnostics/default_arguments/`**: one declaration per error row of `## Expected Behaviour`, and in `main` the two count errors of `indent`, the pointer call, `gap(5)` and `gap()`. `expected.txt` holds `cove emit`'s lines; check each against the table before committing it.
- **tests/std**: one `[[test]]` each in `string_test.cove` (`String::from("abc")` and `Builder::make()` grow on the heap and free), `list_test.cove` (`List<int>::make()` pushes and frees), `sort_test.cove` (`sort::sort_stable<int>(a, n)` and `as_slice_mut().sort_stable()` sort) and `fmt_test.cove` (`parse_int("42")` and `parse_uint("ff")` failing with `INVALID_NUMBER`). They run in every build of std's tests.
- `make test` through the guard (`guarded-test.sh`), never directly: the new tests pass and no other test's output changes, the whole-file `cove` blocks of the documents included.
- `cove emit` of the spec's example shows `defaults__indent(2, 8, false)`, and `cove run` prints `16 6 2`.

---

## Documentation Impact

- **`docs/spec/7-15-default-arguments.md`** (new), in 7.14's shape:
    - Opening: any parameter of a function may have a default, `T name = value`; a call by name that leaves a parameter out passes its default. Then this whole file, which prints `16 6 2`:

        ```cove
        // defaults.cove
        import std::io;

        constexpr int TAB = 4;

        int indent(int depth, int width = TAB * 2, bool tabs = false) {
            return tabs ? depth : depth * width;
        }

        int main() {
            io::printf("%d %d %d\n", indent(2), indent(2, 3), indent(2, 3, true));

            return 0;
        }
        ```

    - **Where.** Any parameter, also before one without a default. On a function declared at file scope, a static function or method of an inherent impl (3.2), and a generic function or method (8.1, 8.6). Not on a function with `...` or `...args` (7.6), a trait's function or a trait impl's (3.3), a function pointer, a typedef of a function type, a type name or a block-scope declaration. Each is an error.
    - **What.** A literal, as written: an integer, floating, character or Boolean literal, under parentheses and unary `+` and `-`, or a string literal whose pieces are all string literals; `nullptr`; or an integer constant expression whose value Cove knows (7.13, Constants). A string literal is a default only for a `Str` parameter (7.7) or a pointer to `const`. Anything else, `sizeof` included, is an error.
    - **Checked once.** At the declaration, a default is checked as the argument of an `[[exact]]` parameter is (7.13), whether or not the parameter is marked: `uint8_t b = 300`, `int *p = 0` and `float x = 0.1` are errors. A parameter whose type is a type parameter takes none (8.4), but `T *p = nullptr` does.
    - **Calls.** A call by name, `f(…)`, `(f)(…)`, `T::f(…)`, `x.m(…)`, `f<int>(…)` or a promoted method (5.3), passes from the number of its parameters without a default to all of them, `self` aside; the error says `'indent' takes 1 to 3 arguments, but 4 were given`. The arguments take the parameters in order, and each parameter after the last argument must have a default: with `int gap(int a = 1, int b)`, `gap(5)` is the error `this call of 'gap' leaves out 'b', which has no default (spec 7.15)`, and a call passes `a` too, `gap(5, 6)`. A call through a pointer, `(*f)(…)` and `(&f)(…)` included, passes every argument, as the function's type carries no defaults.
    - **Lowering.** The definition, prototype and type are unchanged. The C call passes each left-out default: a literal as written, any other integer constant as its value, so a name the caller's C file cannot see is never printed there. Table: `indent(2)` → `defaults__indent(2, 8, false)`; `indent(2, 3)` → `defaults__indent(2, 3, false)`. C callers of an `[[export]]` function and a mock's fake (7.9) pass every argument. Each build writes every caller's C anew from the default's current value, so a changed default reaches every call at the next build.
- **`docs/spec.md`:** `- [7.15 Default arguments](spec/7-15-default-arguments.md)` after 7.14's line. **`mkdocs.yml`:** `spec/7-15-default-arguments.md` after `spec/7-14-arrays-as-slices.md`.
- **`docs/spec/3-impl-blocks-and-traits.md` 3.4** (line 22 of the section): "A call passes as many arguments as the callee's prototype has parameters, `self` aside, or fewer, the parameters it leaves out having a default (7.15), and at least as many when the prototype ends in `...`; …".
- **`docs/spec/7-13-exact-parameters.md`, Which calls are checked:** add "A parameter's default is checked by these rules where it is declared, marked or not (7.15)."
- **`docs/rationale/default-arguments.md`** (new), in the shape of `named-variadic-parameters.md`: a sentence with the rules' link; the spec's example beside its generated C (abridged: the definition and the `printf` line); **Why** (a trailing argument most calls pass the same, such as std's allocators, null meaning the heap, said nothing at the call; without overloading (spec 8.1) a wrapper needs a second name, as Rust's `new_in`); **Cost** (none at run time: the call is the one C would have written; the function, its prototype and its type are unchanged); **Not chosen** (a default evaluated at each call, as in C++ and Kotlin, which would print another module's names in the caller's C; defaults in traits, whose bound calls and concrete calls could pass different values, C++'s virtual-call trap; an options struct with field defaults, as Zig's, a type per function; `{}` as a default; versioning concerns of C# and Swift, which do not arise while Cove builds every caller from source). Add it to `docs/rationale.md`'s list and to `mkdocs.yml`'s rationale nav, in the group "Inlining and variadic parameters", renamed "Inlining and parameters" in both files.
- **`docs/tour.md`:** a new `### Default arguments` after line 149 ("The comments show what each line compiles to…"), before `### Dot works on pointers`: a fragment `int indent(int depth, int width = 8, bool tabs = false)` with `indent(2)` and `indent(2, 3)` and their C in comments, one sentence on the rules (any parameter, left out after the call's last argument; constants; checked where declared) linking spec 7.15, and one that std's allocator parameters default to `nullptr`, the heap, so `String::from("name")` takes none. Line 563: `sort::sort_stable<int>(a, n)` "keeps equal elements in order, taking its buffer from the heap, or from an allocator passed last".
- **`docs/from-c.md`:** lines 207 and 227 drop `, nullptr`. A new row in "C patterns and their Cove form": `A wrapper \`f_default(x)\` that calls \`f(x, 0)\`, or a macro that supplies an argument` | `int f(int x, int flags = 0)`, called as `f(x)` | `[Default arguments](rationale/default-arguments.md)`.
- **`README.md`**, after line 81 (Named variadic parameters): `- Default arguments: \`int indent(int depth, int width = 8)\` lets a call leave out trailing arguments, filled in where it is compiled, so \`String::from("name")\` needs no \`nullptr\` allocator ([why](docs/rationale/default-arguments.md)).`
- **`docs/conventions.md`:** in Functions, "Give a parameter a default when most calls pass the same value, and put it last where you can, as an allocator comes last and defaults to `nullptr` ([spec 7.15](spec/7-15-default-arguments.md)). Leave an argument out where a call passes its default." In "A function's doc comment", one sentence: a parameter with a default says so in its item, as `null, its default, meaning \`mem::heap\``.
- **`docs/std/README.md`, Rules for every module:** a bullet after Errors: "Allocators: a function that allocates takes a `const Allocator *` from [std::mem](mem.md), last where it can be, defaulting to `nullptr`, null or left out meaning `mem::heap` ([spec 7.15](../spec/7-15-default-arguments.md)); `sort_stable_with` takes it before its comparator, so a call passes it."
- **`docs/std/string.md`:** lines 165, 166, 265 and 278 drop the `nullptr` argument (`Builder::make()`, `Builder::over(local, 256)`, `Builder::over(local, sizeof(local))`, `String::from(scratch.as_str())`). **`docs/std/sort.md`:** line 80 drops `, nullptr`; line 165 says "with `alloc` null or left out"; line 20 shows `s.sort_stable()`. **`docs/std/slice.md`:** lines 11 and 95 show `s.sort_stable()`. **`docs/std/fmt.md`:** lines 219 and 228 use `fmt::parse_int("42")` and `fmt::parse_int("16")`, and the section says the base defaults to 10. **`docs/std/map.md`, `set.md`, `ordered.md`:** "`make()` for the heap, or `make(alloc)`" where they name `make(alloc)`.
- **`docs/editors/refactoring.md`, Changing a signature:** "A function with default arguments is refused; change its signature by hand."
- **`ROADMAP.md` line 13:** "5. **Explicit allocation.** A module that allocates takes an allocator from the caller, null and left out meaning the heap. `std::mem` holds the allocator interface; `String` takes a `const Allocator *` of it (decided 2026-11-22), which std's functions default to `nullptr` (decided 2026-12-13)."
- **`ARCHITECTURE.md`:** item 2, beside `parse_va_param`: `parse_parameter_list` reads a default after `=` into `Param::default_value`, an `Initializer` made at once and filled by the deferred parse. Item 3: `resolve_params` resolves a default after the parameter's type, before declaring it. Item 4: `check_derived_exprs` also calls `check_default`, which reports a default outside an own layer of a file-scope or inherent impl function without `...`, checks it with `_in_header` cleared, requires a constant (`passed_default`, which sets `Param::default_arg`: the literal, or an `IntLiteral` of `c_integer_text`'s value) and checks it with `check_exact_argument` under `ExactNames`; `check_call_arguments` counts from `least`, the parameters without a default, and `place_arguments` marks the parameters the written arguments take, reports one left out without a default, and records the left-out ones in `Expr::filled`. Item 5: `call_text` prints `filled`, a default through `without_marks`. Item 9: Change Signature refuses a function with defaults (`hasDefault`).
- **`.agents/ssot/default-arguments.md`** (new): title "Default arguments"; a one-line summary; **Decisions**: the four of 2026-12-13 (constants; std's allocators and principle 5; two plans; any parameter may have a default, a call by position filling parameters in order and each one left out needing a default). **Plan choices**, "from plan default-arguments, not the user's and open to change": where (functions at file scope and in inherent impls, without `...`); `least` counts the parameters without a default, so the count error admits a call that the left-out error then rejects; one placing step (`place_arguments`) that the named-arguments plan extends; `sort_stable_with`'s allocator without a default while a call cannot leave it out; the constant forms; checked by 7.13's rule (`ExactNames`); a literal printed as written and any other integer constant as its value (`c_integer_text`); a string literal only for `Str` or a pointer to const; `Expr::filled`'s slots; no `{}` default; no rule of its own for type parameters; `parse_int` and `parse_uint` default to base 10; Change Signature refuses a function with defaults. **Known gaps**: hover on a parameter shows its declaration without its default; a block-scope declaration of a function hides its file-scope defaults, as C's would.
- **`.agents/ssot/README.md`:** after the Named variadic parameters line: `- [Default arguments](default-arguments.md): any parameter of functions at file scope and in inherent impls, generic ones included; a call fills parameters in order, each one left out needing a default; a constant checked as an \`[[exact]]\` argument; filled in at each call by name, an integer constant by its value; none in traits, trait impls, with \`...\` or through pointers; std's allocators default to \`nullptr\`.`
- **`.agents/ssot/memory.md`, Decisions:** "Allocator defaults (user decision, 2026-12-13, [default-arguments.md](default-arguments.md)): std's 18 public functions whose last parameter is `const Allocator *alloc` default it to `nullptr`; principle 5 reads 'null and left out meaning the heap'."
- **`.agents/ssot/exact-parameters.md`, Plan choices:** "From plan default-arguments: a parameter's default is checked by the same rule; the messages take their names from `ExactNames`."
- **`.agents/ssot/editor-refactoring.md`, Known gaps:** "Change Signature refuses a function with default arguments (plan default-arguments)."

---

## Potential Challenges

- **`self` shifts parameter indices.** `add_self_parameter` inserts `self` at the front after the list is parsed, so the deferred parse must not capture an index; it captures the `Initializer` (`### A default is written`).
- **Calls checked before the callee's declaration.** Modules are checked one after another, so `default_arg` may not exist when a call is checked; the call stores `Param` pointers and only the printer, which runs after all checking, reads `default_arg`.
- **A null `default_arg`.** It is null only after an error at the declaration, and the backend never runs after an error.
- **`std::fill` and `std::count_if` over iterators with `size_t` offsets:** `make lint`'s clang-tidy wants `static_cast<std::ptrdiff_t>`, as `## Internal Structure` writes them.
- **`least` and the left-out error.** With a default before a parameter without one, `least` admits a call that `place_arguments` rejects: `gap(5)` passes the count and gets the left-out error, which names `b`. Plan named-arguments makes such a call valid by naming `b` (`gap(.b = 5)`); until then the range of `gap()`'s count error, `1 to 2`, is reached only by that error's call.[^least]
- **`make api-docs` moves every entry below a changed line;** run it once, after the last edit under `lib/`.
- **The diagnostics test's columns:** generate `expected.txt` with `cove emit`, then compare every line with `## Expected Behaviour` by hand.

---

## Critical Files

- [src/sema/check.cpp:112-260](../src/sema/check.cpp#L112): `check_group` and `check_derived_exprs`, the precedent for where a parameter mark may stand (`[[exact]]`, `inline`).
- [src/sema/check_expr.cpp:371-432](../src/sema/check_expr.cpp#L371): `check_call_arguments` and `report_argument_count`.
- [src/sema/check_exact.cpp](../src/sema/check_exact.cpp): the rule a default is checked by.
- [src/sema/check_constant.cpp:421](../src/sema/check_constant.cpp#L421): `constant_value`.
- [src/parse/parse_decl.cpp:1340-1430](../src/parse/parse_decl.cpp#L1340): `parse_or_defer` for array sizes, `parse_parameter_list`, `parse_va_param`.
- [src/parse/parser.cpp:469](../src/parse/parser.cpp#L469): `parse_or_defer`.
- [src/backend/c_printer.cpp:475-530](../src/backend/c_printer.cpp#L475): `call_text`.
- [src/backend/c_probe.cpp:206](../src/backend/c_probe.cpp#L206): `c_integer_text`.
- [docs/spec/7-13-exact-parameters.md](../docs/spec/7-13-exact-parameters.md) and [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md): the shape of a spec page.
- [plans/implemented/language-slices.md](implemented/language-slices.md): a plan of this kind, carried out.
- [research/default-and-named-arguments.md](../research/default-and-named-arguments.md): sections 1, 3, 4, 7 and 8.

---

## Non-Goals

- **Named arguments** (`f(1, .y = 2)`): the next plan, `named-arguments`; `place_arguments` and `Expr::filled` are shaped for it.
- **Defaults evaluated at each call** (any expression): decision 1.
- **`{}` as a default**, the zero value of a struct parameter: no std function needs one; it can be added without changing a valid program.[^no-braces]
- **Defaults in traits and trait impls**, and Kotlin's rule of an impl using its trait's defaults: not needed by std.
- **Change Signature for functions with defaults:** refused with a message; supporting it needs its own design.
- **Hover on a parameter showing its default:** the function's hover shows it.
- **Dropping `nullptr` and `10` from tests' and bench/compare's calls:** they stay valid and keep testing the explicit form.

---

## Notes

[^budget]: The research report estimated about 75 code lines, for trailing defaults only. Decision 4 adds `place_arguments` and the `placed` step (about 27 code lines), which replace the first draft's fill block of 6 code lines and trailing check of 5. Its estimate had no rename of the exact checker's message names, which keeps every existing message the same while a default's message says what it is, and no move of `c_integer_text`, which a default printed by its value needs. The diff formula counts a changed line as added, so the about 30 changed lines of `check_exact.cpp` and the 13 moved lines count in full, though they add no logic.

[^holder]: `add_self_parameter` ([parse_decl.cpp:697](../src/parse/parse_decl.cpp#L697)) inserts `self` at the front of a method's parameters after the list is parsed, and the vector may reallocate as later parameters are pushed. A deferred parse that captured an index or a `Param *` would write into the wrong parameter. An `Initializer` allocated in the module's AST does not move; `parse_initializer` makes one the same way ([parse_decl.cpp:1442](../src/parse/parse_decl.cpp#L1442)).

[^exact-rule]: The research proposed checking a default as an initializer, with `[[exact]]`'s rule only for a marked parameter. Cove leaves scalar conversions to the C compiler, and the C compiler sees a default only where it is printed, in each caller's C, so its warning or error for `uint8_t b = 300` or `int *p = 1` would point at every call and never at the default. Checking every default by 7.13's rule reports each such default once, at the default, and needs no rule of its own: a default that C would convert silently is an error that names the exact constant to write.

[^type-params]: The research proposed a rule of its own against defaults on parameters whose type names a type parameter. 7.13's check already gives 8.4's error for a parameter that is a type parameter, and `nullptr` for `T *` is valid in every copy, so the extra rule would only forbid `T *p = nullptr`, which is correct.

[^string-target]: C types a string literal as `char[N]`, and writing to one is undefined. A `char *` parameter defaulting to a literal would hand every call that leaves it out a literal the function may write to, which a written argument does visibly at the call. 7.13's rule compares types without qualifiers below the top level, so it would accept it.

[^in-header]: `note_static_use` reports a module's static named in a declaration that the module's header prints ([check_inline.cpp:169](../src/sema/check_inline.cpp#L169)), and `check_group` sets `_in_header` for an exported function. A default's names are never printed anywhere: a literal has none, and any other constant prints as its value.

[^printed-by-value]: Each module's generated C holds its own C file only (`.agents/ssot/c-headers.md`), and a static is not in the module's header. A default `= SCALE`, a macro of the module's private header, printed as written in a caller's `.c` would not compile there. Generic copies solve the same problem with macro guards around each copy (spec 8.5), which a call's argument cannot have.

[^print-time]: `check_types` checks each module's groups and bodies in turn ([check.cpp:572](../src/sema/check.cpp#L572)), so a call in an earlier module is checked before the callee's declaration and its default. The count needs only whether a parameter has a default, which the parser gives. What the call passes is read when the program is printed, after every check.

[^slots]: The named-arguments plan keeps positional arguments first and named ones in the order the parameters are declared (the research report's decision 2), so its C call is the written arguments with the skipped defaults between them. `filled`'s nulls and parameters say exactly that, in any order of gaps. `place_arguments` keeps a `passed` mark per parameter, though this plan's marks are always a prefix, so that the named-arguments plan only adds the marks of named arguments and counts them out of `positional`; the loop that reports a left-out parameter and builds `filled` serves both plans unchanged.

[^least]: The other count, the parameters before the trailing run of defaults, is exact for calls by position only, and the named-arguments plan would have to replace it with this one. Counting the parameters without a default from the start keeps one count for both plans; the left-out error then says exactly which parameter a call by position misses.

[^parse-int]: `parse_int(text, 10)` is the form the tour and the std guide show, and Rust's `str::parse` and C#'s `int.Parse` read base 10 without being told. Base 2 to 36 still works as before. It is a plan choice, not the user's decision, and the ssot file records it so.

[^change-signature]: The box's `type name = value` means "add a parameter, and every call passes `value`". With defaults it could also mean "add a parameter with this default, and the calls pass nothing", and the call rewriting refuses a call that passes fewer arguments than the function has parameters. Choosing between the meanings belongs with named arguments, whose plan reworks the same code.

[^no-braces]: The research listed `{}`, printed as a compound literal of the parameter's type. It needs a second parse form (an initializer list in a parameter list) and a printed type name, for a case no std function has.

---

## Implementation Notes

- **`report_argument_count`'s other caller.** `check_macro_call` ([src/sema/check_macros.cpp](../../src/sema/check_macros.cpp)) also calls it, for a function-like macro's arguments; it passes `macro->params` as both `least` and `needed`, one changed line in a file the plan's table does not list.
- **`skipped` for a static function called with `.`.** Such a call (`s.unit()`, an error already reported) reached `check_call_arguments` with `skipped` 1 and a declaration without `self`, so counting defaults from `params.begin() + skipped` read past the list and crashed `cove` (diagnostics `builtin_impl_calls`, `c_struct_impl_messages`). The method call in `check_impl.cpp` passes `skipped` 1 only for a function with `self`, so the count of a static function's arguments, its defaults and the names a named argument may take (`b.make(.w = 1)`) start at its first parameter; this replaces a clamp at the top of `check_call_arguments`, and `needed`'s `std::min`, which hid the wrong count. Its comment takes the budget to 323 lines in all, which the user's request to fix it (2026-12-14) raised; code stays 212.
- **`c_integer_text`'s doc comment** stays on its declaration in `types.h` only, as `decimal_text`'s does; `<limits>` moves with it from `c_probe.cpp` to `types.cpp`.
- **`untold_constant_type`'s loop** ([src/sema/check_exact.cpp](../../src/sema/check_exact.cpp)) tests `module` at the lookup rather than in the range's condition. After the `ExactNames` change, `make lint`'s Clang Static Analyzer reached it on a path that iterates the empty vector with `module` null and reported `*module` (a false positive the analyzer's budget hid before); the result is the same, a null entry for each key when the module is unknown.
- **`fits_as_constant`** keeps a local `argument`, a reference to `names.value`, so its two long messages keep their lines.
- **Size.** Code 165 of 165, all lines 248 of 250, `signature.js` 6 of 6. To fit, `ExactNames` has a one-line doc comment, `Param`'s two fields trailing comments, as `inline_loc` has, and `Expr::filled` a line comment; `resolve_params` resolves a default by `resolve_initializer`, which takes a null `Initializer`, where the plan tests `default_value` first.
- **Tests.** In `tests/diagnostics/default_arguments`, the generic `typed` has a body, since a generic function needs one, and the calls of `main` are cast to `void`, so the must-use warnings do not hide the count errors.
- **Audit rounds 1 and 2, a default's constant without a value.** The rule changed from the plan's: `check_default` reads `constant_value`'s state, and a default C gives no value (`Undefined`, `Implementation`) gets the `[[exact]]` rule's own message from `fits_as_constant`, judged as for an `int`, which names the cause and reports for those states whatever the parameter's type, so `INT_MAX + 1` reads `has no value: C leaves an overflow … undefined`; any other default `passed_default` leaves null (`None`, and `Unevaluated`, whose value Cove cannot pass) is NOT_CONSTANT. So every null `default_arg` gets exactly one error, and the printer, which runs only after an error-free check, never meets one. The fix after round 1 had sent the valueless ones to `check_exact_argument`, which reports nothing for an enum parameter given its own enumerator or an enum cast, so `enum Color c = (enum Color)(INT_MAX + 1)` and `enum Size s = LARGE` after `SMALL = sizeof(int)` reached the printer with a null default and crashed `cove`; the diagnostics test now has both. The plan's Expected Behaviour row for `INT_MAX + 1` gave NOT_CONSTANT, the wrong cause.
- **Audit round 1, tests.** The diagnostics test adds `-1 >> 1` (implementation-defined), an unnamed parameter's wrong default (`the default is the constant 300`) and a call that leaves out an unnamed parameter (`leaves out parameter 2`); the `mirrors Resolver::resolve_derived` comment is back on `check_derived_exprs`.
- **Round 3's advisories, fixed at the user's request (2026-12-14).** Each changes one rule; its readers are listed.
    - *The messages shared with `[[exact]]` name a default as a default.* `ExactNames` gains `noun`, `argument` or `default`. The messages say `the default's type`, `the default's value` and `cast the default`. Its readers are `report_cannot_tell` and its three callers in `check_exact.cpp`. `tests/diagnostics/default_arguments` has a default of an enum whose values clang truncates, `int wide(int n = W_ONE)`, and `9223372036854775808`, a literal whose type the implementation chooses, for an `unsigned long` parameter and a `void *` one. The `void *` case reaches the type rule's message.
    - *NOT_CONSTANT gives the reason Cove has.* For an `Unevaluated` default whose constant's type Cove cannot tell, `untold_constant_type` as `fits_as_constant` asks it, the reason follows `knows` in parentheses. Examples are `enum Size s = LARGE` and `(enum Size)1` after `SMALL = sizeof(int)`. A `None` default gets no reason, since no constant is involved. Its one reader is `check_default`.
    - *The `int` stand-in stays*, with a comment saying why it is safe: none of the no-value messages `fits_as_constant` gives names the type it judges against. The shape without it takes those two messages out of `fits_as_constant` into a function of the constant's state. That moves about ten lines, which the 165-line budget does not hold. `.agents/ssot/default-arguments.md` records the rule.
    - *The `placed` step's comment is back*, as the plan wrote it.
    - *Lines to fit.* `least` counts the parameters without a default through `std::views::drop`, in place of `needed` less a `count_if` of a lambda. `place_arguments` clears `filled` by counting its nulls. `check_default`'s `readable` reads the parameter's type, qualifiers kept, as `is_std_str` and the pointer test ignore them.
    - *Size after the fixes:* code 164 of 165, all lines 249 of 250, `signature.js` 6 of 6.
- **Two of the final round's advisories, fixed at the user's request (2026-12-14).**
    - *Regression tests for the places and call forms the spec lists.* `tests/diagnostics/default_arguments` has a default with `...args`, one in a type name, `sizeof(int (*)(int = 1))`, and one in a block-scope `int g(int x = 1);`. Each gets the where-error. `tests/run/default_arguments` calls a promoted method, `c.grow()`, and a generic whose `inline` function-pointer parameter defaults to `nullptr`, with and without a function. None of them exposed a bug.
    - *`hasDefault` leaves out comments* as well as literals, so `int /* default=8 */ w` is no longer refused as having a default. The rule's one reader is Change Signature's refusal of functions with defaults. `test_vscode.sh` retypes such a parameter. `signature.js` stays at 6 lines. A comment after the name, `int w /* default=8 */`, still fails earlier in `paramName`, which reads the last word before the end as the name; that predates this plan and is left as it is.
- **Four items of the last review, fixed at the user's request (2026-12-14), who raised the budget to 185 code lines and 285 in all for them.** Each changes one rule; its readers are listed.
    - *One error for a name nothing declares.* `check_default` returns after checking a default that holds a name nothing declares, which `report_names` reports as `'nosuch' is not declared`: `holds_undeclared` walks the default's operands for a name whose `NameProblem::Unknown` finding libclang does not know either, by `c_answer`, which `c_name_type` now reads too; a name libclang knows is judged as before. The rule's one reader is `check_default`. `tests/diagnostics/default_arguments` has `int undeclared(int n = nosuch);` and `(int)nosuch`.
    - *The least `long` prints as `(-9223372036854775807 - 1)`*, as C's `LONG_MIN` does, where `c_integer_text` printed the 128-bit form. Its readers are `passed_default` and the C probe's enum question (`enum_underlying`). `test_enum_types.sh` asks the type of an enum with that value, `long`, and finds the text in a call that leaves out such a default.
    - *The `int` stand-in is gone.* The two no-value messages moved out of `fits_as_constant` into `report_no_value`, a function of the constant's state, which `fits_as_constant` and `check_default` call; the messages are unchanged.
    - *`Expr::filled` and `Param`'s two fields have doc comments* on their own lines, where the Size note above gave them line comments.
    - *Size after the fixes:* code 186, all lines 285, `signature.js` 6 of 6, against a budget of 185 and 285; this line first gave 184 and 283, measured before `report_no_value`'s last edit.
- **A review of those fixes, fixed at the user's request (2026-12-14).**
    - *The first shape of the undeclared-name rule was a regression.* It returned for any default whose type was the unknown type without a reason, but Cove gives that type without an error to `5()`, `*5` and `5[0]` too, so a function with such a default was accepted, and a call that left it out crashed the printer on a null `default_arg`; and it missed `(int)nosuch`, `!nosuch`, `sizeof(nosuch)`, `&nosuch` and `nosuch == 1`, whose own types are known. The rule now reads the fact itself, as the entry above says, and every other null default gets NOT_CONSTANT again. `tests/diagnostics/default_arguments` has `*5`, `5()` and `5[0]`.
    - *A blank line* separates `c_integer_text`'s first `if` block from the comment of the second.
    - *Size after the fixes:* code 212, all lines 322, `signature.js` 6 of 6, measured by the formulas in `## Verification` against `main` (405f3869); the user raised the budget to these. `c_answer` counts in full, about 15 code lines, as it takes lines out of `c_name_type` that `main` has.
- **A review of the static-call fix, fixed at the user's request (2026-12-14), who raised the budget to 215 code lines and 327 in all for it.**
    - *A generic static function called with `.` gets its type arguments.* `method_call_type` gave such a call the function's declared type, so after the "call it as" error its arguments met `T` and `U` themselves and got "cannot convert 'int' to 'T'". It now runs `generic_call_type` before that error, for a static function too, and gives the call the type `Pair<int>::mk` has; the method path reads the same type as before. Its reader is `check_call_arguments`, through `member->sem`. The advisory's `has_self ? 1 : 0` would take the line to 123 columns, so the bool stays.
    - *Tests.* `tests/diagnostics/builtin_impl_calls` calls a one-parameter static function with `.` with 0, 1 and 2 arguments, which get the count error after the "call it as" one, and the generic `conv<int>` of a struct and `mk` of `Box<int>`, which get only the "call it as" error.
    - *Size after the fix:* code 215, all lines 327, `signature.js` 6 of 6; `generic_call_type`'s call and the line that gives `member->sem` its type count as added where they moved.
- **No conversion after a type-argument error in a `.` call, fixed at the user's request (2026-12-14), who raised the budget to 328 lines in all for it.** Where `generic_call_type` fails, as for `b.conv<int, int>(1)` or `b.conv(1)` on `conv<U>`, a static function's or a method's, `method_call_type` gave the call the declared type, so its arguments met `U` itself and got "cannot convert 'int' to 'U'" after the type-argument error. It now gives the unknown type, so `check_call_arguments` converts and counts nothing, as for a call by name, `conv<int, int>(1)` and `Box::sconv<int, int>(1)`, and its named-argument rule stays silent for such a callee. Its readers: `check_call_arguments` through `member->sem`; the method path returned the unknown type after the error already, so its result and must-use are unchanged. `tests/diagnostics/builtin_impl_calls` has `p.conv<int, int>(1)` and `p.meth<int, int>(1)`, which get only the type-argument error, and the static one the "call it as" error. Size after the fix: code 215, all lines 328.

