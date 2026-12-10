---
depends-on: [language-slices]
---

# Sub-slices with `x[a:b]` — Implementation Plan

## Overview

`x[a:b]` gives the elements of an array or a slice from `a` up to `b`, end excluded, as a `Slice`. Either bound may be left out: `x[:b]` starts at 0, `x[a:]` runs to the end, and `x[:]` is the whole array or slice. The bounds are checked in every build, as `s[i]` is since plan [language-slices](language-slices.md). Constant bounds on an array of known length are checked when the program is compiled, and such a sub-slice costs nothing at run time and is a constant, so a `static` initializer can hold one.

```cove
int counts[] = { 1, 2, 3, 4 };
Slice<int> mid = counts[1:3];     // { 2, 3 }; was (Slice<int>){ counts, 4 }.slice(1, 3)
long t = total(counts[2:]);       // 7
Slice<int> all = counts[:];       // where no slice is the target, as `auto all = counts[:];`
Slice<int> bad = counts[2:9];     // error: '[2:9]' is not within the 4 elements of 'int[4]' (spec 7.14)
static int keep[6];
static Slice<int> part = keep[1:3];   // a constant: { keep + 1, 2 }
```

`x[a:b]` is the call `x.slice(a, b)`, `x[a:]` the call `x.slice_from(a)`, on the array converted to a slice first, except on an array with constant bounds, which is the brace list `{ x + a, b - a }`. The parser reads the `:` form into the existing `Index` node ([src/parse/parse_expr.cpp:298](../src/parse/parse_expr.cpp#L298)); the checker turns it into that call ([src/sema/check_expr.cpp](../src/sema/check_expr.cpp), `index_type`), as plan language-slices turns `s[i]` into `s.at(i)[0]`, or keeps it as an array converted with its bounds. Plan language-slices' twin rule already prints `slice` and `slice_from` as `_slice` and `_slice_from` with the call's place once std::slice has those methods; the printer gains only the brace list. This is the second of three plans; [std-slice-apis](std-slice-apis.md) follows.

**Budget (hard): at most 160 added lines in `src/`, at most 110 of them code** (raised by the user on 2026-12-11 from 155 and 105, for the review's fixes), both by the formulas in `## Verification`; about 5 lines are removed. A prototype of this whole plan on top of plan language-slices' prototype came to 142 added lines, 98 of them code.[^prototype] `lib/std/slice.cove` grows by about 25 lines. Tests are about 120 lines and documents about 80. If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-10 on `research/language-slices.md` ([.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md)); not open.

1. Sub-slicing is written `x[a:b]`, with an exclusive end and either bound optional (`x[:b]`, `x[a:]`, `x[:]`), on arrays and slices.
2. `s[i]` and `Slice::at` check in every build, through a failure path of their own that prints the place; no profile key turns it off (plan language-slices).
3. Answers of 2026-12-10 to this plan's questions:
    - `x[a:b]`, `slice()` and `slice_from` check their bounds in every build (this plan's proposal, confirmed).
    - Where std::slice's impl is not in scope, the error for `x[a:b]` names what was written, `[a:b]`, and the import that is missing, not `slice`.
    - A bounded sub-slice of a static array with constant bounds works in a static initializer: no call that the C compiler rejects. It is handled, not recorded as a gap.
4. Standing rules: diagnostics are exact or say they cannot tell; a hard size budget and the simplest design; the spec, rationale, README, tour and std pages updated in the same change; no rows added to `docs/performance.md`.

---

## Architecture Decisions

### `slice` checks in every build, as `at` does

`Slice::slice` loses its debug `assert` and checks `start <= end && end <= len` in every build, through `_slice` and a failure function `_range_failed`, built exactly as plan language-slices builds `at`, `_at` and `_index_failed`. A bad range prints `<file>:<line>: range <a>:<b> is not within a slice of length <n>` and aborts.[^every-build] The user confirmed this on 2026-12-10.

### `x[a:b]` is a brace list or a call of `slice` or `slice_from`

The `Index` node gets a second form: `op` is `":"`, `rhs` is the start or null, and `cond` is the end or null. `index_type` hands that form to a new `Checker::sub_slice_type`, which:

1. Checks `x` and both bounds.
2. Reports `x` that is neither an array nor a slice, and std::slice's impls not in scope (`### std::slice must be in scope`).
3. `x[:]`: converts an array `x` to `Slice<element>` through plan language-slices' `convert_value`, and the node becomes parentheses around it, or around the slice.
4. An array of known length that converts to a slice, with both bounds constants Cove knows (`constant_value`, spec 7.13), a missing start counting as 0 and a missing end as the length: checks the bounds against the length, and the node stays an `Index`, converted (`converted_from` is the array), with the missing bounds filled in as literals. It prints as a brace list (`### Lowering`).
5. Otherwise converts an array `x` through `convert_value`, so every refusal of plan language-slices applies with its note (no lvalue, no length) and ends the check there, then rewrites the node, in place, into the call that defines it, and checks it as a call.

| Cove | Becomes |
| --- | --- |
| `a[1:3]`, `a[2:]`, `a[:N]` on an array of known length, constant bounds | the node itself, the array converted with its bounds |
| `x[a:b]` | `x.slice(a, b)` |
| `x[:b]` | `x.slice(0, b)` |
| `x[a:]` | `x.slice_from(a)` |
| `x[:]` | `(x)`, the converted array or the slice itself |

`x` is evaluated once in every row: `slice_from` reads the length inside the method. The call goes through `member_call_type`, as `s[i]`'s does, so impl scope (spec 3.5), the receiver's address or a temporary copy, generic copies and const checks come from there.[^rewrite]

`[a:b]` does not auto-deref, as `[]` does not: `ps[1:2]` with `ps` a `Slice<int> *` is an error. `Str` is not a slice; `str[1:2]` is the same error, and `Str` keeps `slice(start, end)`.

### std::slice must be in scope

`sub_slice_type` needs `Slice<element>` for an array before any target type exists. It finds the module named `std::slice` among `_program.modules`, then its `Slice` through `scope.find_own("Slice")`, and builds the instance with `_types.instance_tag(…)` and `_types.tag_type(…)`. When no module of the program is `std::slice`, or its impls are not in scope in this file (`impl_in_scope`, spec 3.5), the error is `'[a:b]' needs 'import std::slice;' (spec 7.14)` at the `[`, for every form, the brace-list one included, so one rule says where `[a:b]` works. This is plan language-slices' rule for `[]`.

### A converted value records the type it was converted from once

`x[:]` converts the array in `sub_slice_type`, and the parentheses it becomes are converted again where a slice is the target (`total(a[:])`); a constant sub-slice is converted again the same way (`total(a[1:3])`, to a `Slice<const int>`). `converts_to_slice` reads `expr->converted_from` when it is set, and `convert_to_item` keeps an existing `converted_from`, so the second conversion still sees the array, and a constant sub-slice prints its brace list as the new slice type, with no union.[^double]

### Constant bounds on an array are checked when compiling, and need no call

When `x` is an array of known length and both bounds are constants Cove knows, a start below 0, a start past the end bound or an end past the length is an error at the `[`, and bounds within it need no check when the program runs:

| Cove, with `int a[4]` | Result |
| --- | --- |
| `a[2:9]` | error: `'[2:9]' is not within the 4 elements of 'int[4]' (spec 7.14)` |
| `a[3:1]` | error: `'[3:1]' is not within the 4 elements of 'int[4]' (spec 7.14)` |
| `a[-1:]` | error: `'[-1:4]' is not within the 4 elements of 'int[4]' (spec 7.14)` |
| `a[1:3]`, `a[FROM:]` with `static constexpr int FROM = 2` | the brace list, no call |
| `a[1:n]` | the call; `_slice` checks it when it runs |

The brace list is a constant expression when the array has static storage (C23 6.6: an address constant plus an integer constant), so `static Slice<int> part = keep[1:3];` compiles.[^constant]

### `[a:b]` in a member designator is an error

A member designator (`offsetof(struct S, a[1])`, spec 2.4) names one element. `check_designator` ([src/sema/check_macros.cpp:401](../src/sema/check_macros.cpp#L401)) reports `'[a:b]' makes a slice, which a member designator cannot name (spec 2.4)` for the `:` form. Without this the printer prints `a[1:2]` as `a[1]`.[^designator] The resolver's and the checker's walks over a designator's subscripts visit `cond` beside `rhs`.

### A returned sub-slice of an automatic array is an error

`reject_dangling_slice` (plan language-slices) looks through a call of a std::slice method into its receiver, so `return buf[1:n];` with `buf` a local array gives plan language-slices' error, `the slice would outlive the array it views, which ends when the function returns (spec 7.14)`, at `buf`. `return buf[1:3];`, a constant sub-slice, is an `Index` converted from the array, which plan language-slices' `is_automatic` already follows to `buf`, so it gives the same error at the `[`. `return s[1:3];` with `s` a slice is not reported, as `return s;` is not.

### Lowering

In module `main`, file `main.cove`, with `static int keep[6]`, `static constexpr int FROM = 2`, `int counts[4]`, `size_t n` and `Slice<int> all` (printed C from the prototype):

| Cove, line | Generated C |
| --- | --- |
| `static Slice<int> part = keep[1:3];`, 5 | `static struct std__slice__Slice__int main__part = { (main__keep) + (1), (3) - (1) };` |
| `static Slice<const int> tail = keep[4:];`, 6 | `static struct std__slice__Slice__const_int main__tail = { (main__keep) + (4), (6) - (4) };` |
| `total(counts[FROM:])`, 34 | `main__total((struct std__slice__Slice__const_int){ (counts) + (main__FROM), (4) - (main__FROM) })` |
| `Slice<int> mid = counts[1:n];`, 35 | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, sizeof (counts) / sizeof (counts)[0] }, 1, n, "main.cove", 35);` |
| `Slice<int> whole = counts[:];`, 36 | `struct std__slice__Slice__int whole = ((struct std__slice__Slice__int){ counts, sizeof (counts) / sizeof (counts)[0] });` |
| `all[1:]`, 37 | `std__slice__Slice___slice_from__int(&all, 1, "main.cove", 37)` |

A brace list prints as a whole initializer's braces or as a compound literal of the slice's C type, as plan language-slices' `converted_slice_text` prints an array, which it extends. The bounds print as written, in parentheses, and a missing one as its literal; `(b) - (a)` is evaluated by the C compiler as an integer constant expression.

---

## Public API

`lib/std/slice.cove`, beside plan language-slices' `_index_failed`, `at` and `_at`:

```cove
/** Reports bounds `start:end` that cross or pass the end of a slice, at `file` and `line`, and aborts. */
[[noreturn, gnu::cold]] void _range_failed(size_t start, size_t end, size_t len, const char *file, int line);

impl<T> Slice<T> {
    /**
     * The elements from `start` up to `end`, checked in every build: bounds that cross or pass the end print them, the
     * length and the line of the call, and abort. `s[a:b]` is `s.slice(a, b)`; Cove calls `_slice` with the call's place.
     */
    inline Slice<T> slice(size_t start, size_t end) const { return self._slice(start, end, "", 0); }

    /** The elements from `start` to the end, checked as `slice` is: `s[a:]`. */
    inline Slice<T> slice_from(size_t start) const { return self._slice(start, self.len, "", 0); }

    /** `slice`, with the place of the call that Cove passes for it: a file and a line. */
    inline Slice<T> _slice(size_t start, size_t end, const char *file, int line) const;

    /** `slice_from`, with the place of the call that Cove passes for it. */
    inline Slice<T> _slice_from(size_t start, const char *file, int line) const;
}
```

`_range_failed`'s body: `fprintf(stderr, "%s:%d: range %zu:%zu is not within a slice of length %zu\n", file, line, start, end, len);` then `abort();`. `_slice`'s body: `if (start > end || end > self.len) { _range_failed(start, end, self.len, file, line); }`, then today's `slice` body after its `assert` (the comment on `null + 0` and the `return`). `_slice_from`'s body: `return self._slice(start, self.len, file, line);`. `import std::libc::assert;` goes if nothing else in the module uses it.

---

## Internal Structure

**Parser**, in `parse_postfix_tail` ([parse_expr.cpp:300](../src/parse/parse_expr.cpp#L300)), replacing `index->rhs = parse_expression();`:

```cpp
            index->rhs = at(":") ? nullptr : parse_expression();

            // `x[a:b]`, a sub-slice, with either bound left out (spec 7.14): the end is `cond`.
            if (accept(":")) {
                index->op = ":";
                index->cond = at("]") ? nullptr : parse_expression();
            }
```

`x[]` stays the existing parse error from `parse_expression`. `a ? b : c` inside the brackets parses as today, since `?:` takes its own `:`.

**`ast.h`**: the doc comment of `Expr::op` adds "and `:` for an Index that is a sub-slice `x[a:b]`, whose start is `rhs` and end `cond`, either null when left out (spec 7.14)".

**`index_type`** starts with:

```cpp
    if (expr->op == ":") {
        return sub_slice_type(expr);
    }
```

**`sub_slice_type`, `constant_bounds_within` and `bound`**, after `made_expr` in `check_expr.cpp`, with their doc comments:

```cpp
/**
 * The type of `x[a:b]`, with either bound left out (spec 7.14), on an array or a slice, with std::slice in scope. `x[:]`
 * becomes the array converted to a slice, or the slice, in parentheses. Constant bounds on an array of known length are
 * checked here, and the node stays, the array converted with its bounds (`converted_from`). Any other becomes the call
 * `x.slice(a, b)`, `x.slice(0, b)` or `x.slice_from(a)`, on the array converted first.
 */
const SemType *Checker::sub_slice_type(Expr *expr) {
    const SemType *object = check_expr(expr->lhs);
    check_expr(expr->rhs);
    check_expr(expr->cond);
    bool array = object->kind == SemKind::Array;
    const SemType *element = array ? object->base : slice_element(object);
    const Module *slices = nullptr;

    for (const std::unique_ptr<Module> &module : _program.modules) {
        slices = module->name == "std::slice" ? module.get() : slices;
    }

    if (element == nullptr || slices == nullptr || !impl_in_scope(*_module, *slices)) {
        error(expr->loc, element == nullptr
                             ? "'[a:b]' takes an array or a slice, not '" + describe_type(object) + "' (spec 7.14)"
                             : "'[a:b]' needs 'import std::slice;' (spec 7.14)");

        return _types.unknown();
    }

    const SemType *slice = _types.tag_type(_types.instance_tag(*slices->scope.find_own("Slice"), {element}));
    bool whole = expr->rhs == nullptr && expr->cond == nullptr;

    if (array && !whole && object->length.has_value() && converts_to_slice(expr->lhs, element)) {
        std::optional<bool> within = constant_bounds_within(expr, *object->length);

        if (within.has_value()) {
            expr->converted_from = *within ? object : nullptr;

            return *within ? slice : _types.unknown();
        }
    }

    if (array) {
        convert_value(expr->lhs, slice, expr->lhs->loc);

        if (expr->lhs->converted_from == nullptr) {
            return _types.unknown();  // refused, with convert_value's error and note
        }
    }

    if (whole) {
        expr->kind = ExprKind::Paren;

        return expr->lhs->sem;
    }

    Expr *member = made_expr(ExprKind::Member, expr->loc);
    member->op = ".";
    member->op_loc = expr->loc;
    member->lhs = expr->lhs;
    member->member = Ident{expr->cond != nullptr ? "slice" : "slice_from", expr->loc};
    expr->args = expr->cond != nullptr ? std::vector<Expr *>{bound(expr->rhs, 0), expr->cond}
                                       : std::vector<Expr *>{bound(expr->rhs, 0)};
    expr->kind = ExprKind::Call;
    expr->op.clear();
    expr->lhs = member;
    expr->rhs = nullptr;
    expr->cond = nullptr;

    return compute_type(expr);
}

/**
 * Whether the bounds of `expr`, `x[a:b]` on an array of `length` elements, are within it, reported when not; nullopt
 * when a bound is no constant Cove knows (spec 7.14). Missing bounds become the literals 0 and `length`.
 */
std::optional<bool> Checker::constant_bounds_within(Expr *expr, uint64_t length) {
    using State = ConstantValue::State;
    ConstantValue start = expr->rhs != nullptr ? constant_value(expr->rhs) : ConstantValue{State::Known, 0, nullptr};
    ConstantValue end = expr->cond != nullptr ? constant_value(expr->cond) : ConstantValue{State::Known, length, nullptr};

    if (start.state != State::Known || end.state != State::Known) {
        return std::nullopt;
    }

    if (start.value < 0 || start.value > end.value || end.value > length) {
        error(expr->loc, "'[" + decimal_text(start.value) + ":" + decimal_text(end.value) + "]' is not within the " +
                             std::to_string(length) + " elements of '" + describe_type(expr->lhs->sem) +
                             "' (spec 7.14)");

        return false;
    }

    expr->rhs = bound(expr->rhs, 0);
    expr->cond = bound(expr->cond, length);

    return true;
}

/** `value`, or when it is null, a checked literal of `missing`: a bound `x[a:b]` leaves out (spec 7.14). */
Expr *Checker::bound(Expr *value, uint64_t missing) {
    if (value == nullptr) {
        value = made_expr(ExprKind::IntLiteral, Loc{});
        value->text = std::to_string(missing);
        check_expr(value);
    }

    return value;
}
```

`check_expr(nullptr)` returns null, so missing bounds need no test before `bound`. `check_expr` caches each node's `sem`, so the bounds and the receiver are not checked twice when the call is. `converts_to_slice(expr->lhs, element)` is asked before the constant path, so an array that does not convert (no lvalue, no length known to Cove) takes the `convert_value` path, which reports it with its note and returns before a second error from looking up `slice` on an array. A constant sub-slice's `sem` is the slice and its `converted_from` the array, so every later conversion and `reject_dangling_slice` treat it as a converted array.

**The printer.** In plan language-slices' `converted_slice_text`, the brace list of a converted array becomes:

```cpp
    // `x[a:b]` on an array with constant bounds keeps its node, and its bounds (spec 7.14).
    std::string start = expr->kind == ExprKind::Index ? "(" + expr_text(expr->rhs) + ")" : "";
    std::string value = expr->kind == ExprKind::Index
                            ? "{ (" + expr_text(expr->lhs) + ") + " + start + ", (" + expr_text(expr->cond) + ") - " +
                                  start + " }"
                            : "{ " + object + ", sizeof (" + object + ") / sizeof (" + object + ")[0] }";
```

The rest of the function, the whole initializer's braces or the compound literal, is unchanged.

**`converts_to_slice`** reads `const SemType *type = expr->converted_from != nullptr ? expr->converted_from : expr->sem;` with the comment "An array already converted, by `a[:]`, converts again from the array (spec 7.14)". **`convert_to_item`**'s slice branch sets `expr->converted_from = expr->converted_from != nullptr ? expr->converted_from : expr->sem;`.

**`reject_dangling_slice`** gets a branch between its `Conditional` branch and its report:

```cpp
    } else if (value->kind == ExprKind::Call && value->method != nullptr && value->lhs->kind == ExprKind::Member &&
               value->method->module->name == "std::slice") {
        reject_dangling_slice(value->lhs->lhs);  // `buf[a:b]`, the call `buf.slice(a, b)` (spec 7.14)
```

**Designators.** In `check_designator` ([check_macros.cpp:401](../src/sema/check_macros.cpp#L401)), first in the `Index` branch:

```cpp
            if (step->op == ":") {
                error(step->loc, "'[a:b]' makes a slice, which a member designator cannot name (spec 2.4)");

                return;
            }
```

In the loop before it ([check_macros.cpp:341](../src/sema/check_macros.cpp#L341)) `check_expr(step->cond);` follows `check_expr(step->rhs);`, and in the resolver's `MacroRole::Member` loop ([src/sema/resolve.cpp:1672](../src/sema/resolve.cpp#L1672)) `resolve_expr(step->kind == ExprKind::Index ? step->cond : nullptr);` follows the `rhs` line, so a name in the end bound is resolved and checked before the error.

**Declarations** in [check_internal.h](../src/sema/check_internal.h), beside `made_expr`: `const SemType *sub_slice_type(Expr *expr);`, `std::optional<bool> constant_bounds_within(Expr *expr, uint64_t length);` and `Expr *bound(Expr *value, uint64_t missing);`.

---

## Ordered Implementation Steps

1. **Parser and AST comment.** Change `parse_postfix_tail` and `Expr::op`'s doc comment as shown. Check: `make PROFILE=release` builds and `make test`'s `tests/run` programs are unchanged (the guard, or `tests/run.sh` filtered to `run/` as `guarded-test.sh` allows).
2. **std::slice.** Add `_range_failed`, `slice_from`, `_slice` and `_slice_from`, and change `slice` as in `## Public API`. Update the module's head comment: slices check their indices and ranges in every build. Check: `cove check --tests` in `tests/std`.
3. **Double conversion.** Change `converts_to_slice` and `convert_to_item`.
4. **`sub_slice_type`, `constant_bounds_within` and `bound`.** Add them, declare them, and call `sub_slice_type` first in `index_type`.
5. **Printer.** Extend `converted_slice_text` in [src/backend/c_printer.cpp](../src/backend/c_printer.cpp). Check: `cove run` on the `## Expected Behaviour` program prints its lines, and `cove build` with the strict flags of `tests/run.sh` compiles it.
6. **Dangling sub-slices.** Add the branch to `reject_dangling_slice`.
7. **Designators.** Change `check_designator`, the loop before it and the resolver's loop.
8. **Tests.** `## Expected Behaviour`.
9. **Documents.** `## Documentation Impact`, ARCHITECTURE.md included.
10. **Measure.** `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_results.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `lib/std/slice.cove` |
| Create | `tests/run/sub_slices/main.cove`, `tests/run/sub_slices/expected.txt` |
| Create | `tests/diagnostics/sub_slices/main.cove`, `tests/diagnostics/sub_slices/expected.txt` |
| Create | `tests/errors/sub_slice_without_std_slice/main.cove`, `tests/errors/sub_slice_without_std_slice/expect` |
| Modify | `tests/std/source/slice_test.cove` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/std/slice.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/array-slices.md`, `.agents/ssot/slices.md` |

---

## Expected Behaviour

**Runs (`tests/run/sub_slices`).** With `int counts[] = { 1, 2, 3, 4 }`, `static int keep[6] = { 1, 2, 3, 4, 5, 6 }`, `Slice<int> all = counts[:]` and `long total(Slice<const int> s)` summing `s[i]`, one line per case, computed by hand (the prototype printed `5 3 9 4` for the first four):

- `total(counts[1:3])` is 5; `total(counts[:2])` is 3; `total(all[1:])` is 9; a function returning `keep[2:]` gives `len` 4, and no error, since `keep` is static.
- Static initializers: `static Slice<int> part = keep[1:3];` sums to 5 and `static Slice<const int> tail = keep[4:];` to 11; `total(counts[FROM:])` with `static constexpr int FROM = 2` is 7, and `total(counts[1:n])` with `size_t n = 3` is 5. The prototype printed `5 11 7 5`.
- `counts[:]` and `all[:]` have `len` 4; `auto whole = counts[:];` is a `Slice<int>`.
- `counts[i:i]` with `i` 4 has `len` 0; `(Slice<int>){}[0:0]` has `len` 0 and `data` null.
- A `const int ca[3]`: `ca[1:]` is a `Slice<const int>` of `len` 2.
- Chains: `p?.a[1:3].data` (a constant sub-slice) and `p?.s[1:3].data` (a call) with `p` a `struct Box *` (`int a[4]; Slice<int> s;`) over `{ 1, 2, 3, 4 }`; their elements 0 and 1 read 2 and 3, as the prototype printed; `v.as_slice()[1:2]` on a `List`.
- A generic body: `Slice<T> middle<T>(Slice<T> s) { return s[1:s.len - 1]; }` on `int` and `double`.
- The generated C compiles under `tests/run.sh`'s strict flags.

**Errors (`tests/diagnostics/sub_slices`).** One line each, plus the notes plan language-slices gives:

```text
main.cove:9:22: error: '[2:9]' is not within the 4 elements of 'int[4]' (spec 7.14)
main.cove:10:22: error: '[a:b]' takes an array or a slice, not 'int *' (spec 7.14)
```

and, with the line numbers the file gives: `a[3:1]`, `a[-1:]`, `ps[1:2]` on a `Slice<int> *`, `text[1:2]` on a `Str` (the type spelled as `describe_type` spells it), `make().items[0:1]` (plan language-slices' error and its lvalue note), `offsetof(struct S, a[0:1])` (the designator error), `return buf[1:3];` (the dangling error at the `[`) and `return buf[1:n];` (at `buf`) from functions returning `Slice<int>` with `buf` a local array. The expected file is the output of the implemented compiler, checked line by line against this list.

**Errors (`tests/errors/sub_slice_without_std_slice`).** `int main() { int a[3] = {}; return (int)a[0:2].len; }` with no import fails with `'[a:b]' needs 'import std::slice;' (spec 7.14)`.

**Scope (`tests/project/test_slice_scope.sh`, plan language-slices' check).** Its `main.cove` also reads `a[1:2].len` on a local `int a[4]` and `m::get()[0:1].len`; both fail with `'[a:b]' needs 'import std::slice;' (spec 7.14)` at their `[`, as the prototype printed.

**Runtime (`tests/std/source/slice_test.cove`).** `slice_past_the_end_aborts_in_debug_builds` becomes `slice_past_the_end_aborts_in_every_build`: `test::expect_abort("range 0:5 is not within a slice of length 4")` without the `debug_checks()` test, then `(void)s.slice(0, 5);`. New tests: `a_sub_slice_past_the_end_aborts_in_every_build` (`size_t n = 5;` then `(void)s[1:n];`, expecting `range 1:5 is not within a slice of length 4`), `crossed_bounds_abort_in_every_build` (`(void)s[3:n - 3];` with `n` 5, expecting `range 3:2`), and `sub_slices_of_an_array` (the four forms on an array, checking `data` and `len`). `make test` runs `tests/std` in debug, `--release` and `--release --cflag -UNDEBUG`; the abort tests pass in all three.

---

## Verification

- `make` (debug_checked, through clang-tidy) and `make PROFILE=release` build.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` minus plan language-slices' count prints at most 110 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` minus that plan's at most 160 (all lines). Measure plan language-slices' two counts on its merged branch first; when this plan's branch starts from it, `git diff <its tip> -- src` gives this plan's counts directly.
- `make test` through the guard (`guarded-test.sh`), never directly: the new tests pass, `slice_test`'s abort tests pass in every build of `tests/std`, and no other test changes.
- `cove run` on the spec's example prints the line it shows.
- `cove query callers Slice::slice` on `tests/run/sub_slices/main.cove` lists the lines of its `x[a:b]` and `x[:b]`, recorded at their `[` by plan language-slices' index rule; `Slice::slice_from` lists the `x[a:]` lines.

---

## Documentation Impact

- **`docs/spec.md` 7.14** (plan language-slices' section), a new paragraph after `s[i]`'s:
    - `x[a:b]`, with `x` an array of known length that is an lvalue or a value whose type is a slice, with any qualifiers, is `x.slice(a, b)` on `x` converted to a slice of its element type first; `x[:b]` is `x.slice(0, b)`, `x[a:]` is `x.slice_from(a)`, and `x[:]` is `x` converted, or the slice itself. `x` is evaluated once. The end is excluded. `[a:b]` needs std::slice's impls in scope (3.5); where they are not, the error names `[a:b]` and `import std::slice;`. `[a:b]` does not auto-deref, and `Str` has no `[a:b]`. It is not a member designator (2.4).
    - The bounds are checked in every build, as `s[i]`'s are: `start > end` or `end > len` prints `<file>:<line>: range <a>:<b> is not within a slice of length <n>` to `stderr` and aborts. Constant bounds on an array of known length that do not satisfy `0 <= a <= b <= length` are an error when compiling.
    - On an array of known length with bounds that are integer constant expressions Cove knows (7.13), a missing one counting as 0 or the length, the sub-slice is the slice `{ x + a, b - a }`, with no call and no check when the program runs; of an array with static storage it is a constant expression (C23 6.6), so a static initializer may hold it. `x[:]` of an array is a brace list too.
    - The lowering table of `### Lowering` above.
    - The whole-file example of 7.14 gets one line: `io::printf("%ld\n", total(counts[1:]));`, and the text says what it prints (`10`, after `double_all`).
- **`docs/rationale.md`, `## Arrays as slices`** (plan language-slices' section): a paragraph on `x[a:b]` with one row of Cove beside its generated C; **Why**: the bounds of a sub-range are the second place a hand-written length goes wrong, and `x[:]` gives a slice where no target type is written (`auto`, a receiver); `slice` checks in every build so that a slice's length can be trusted by `s[i]`'s check. **Cost**: two compares and a cold call per sub-slice, which clang removes when it can prove the bounds. **Not chosen**: `x[a..b]` (the lexer reads `1..3` as one preprocessing number, `research/language-slices.md` 5.5); an inclusive end as C3's; `slice` checked under `asserts` only.
- **`docs/tour.md`** (the sentence plan language-slices adds at line 476): add ", and `counts[1:3]` is a slice of elements 1 and 2".
- **`docs/from-c.md`:** a row: `f(&a[i], n - i)` or `f(a + i, j - i)` → `f(a[i:])` or `f(a[i:j])`, checked in every build, linking `rationale.md#arrays-as-slices`.
- **`README.md`:** plan language-slices' line becomes "…where one is wanted, `x[a:b]` gives a sub-slice, and `s[i]` and `x[a:b]` are checked in every build (…)".
- **`docs/std/slice.md`:** the example's `total(mine.slice(1, 5))` becomes `total(mine[1:5])`; the method table's `slice` row (line 72) says checked in every build, costing two compares that clang removes when it can prove the bounds, and a new row for `slice_from(start)`; plan language-slices' bullet on `at` (line 80) names `slice` and `slice_from` too, and `x[a:b]`.
- **`ARCHITECTURE.md`:** item 2 (parser), one clause: `x[a:b]` is an `Index` with `op` `":"` and its end in `cond`; item 4, after plan language-slices' sentence on the `s[i]` rewrite: `sub_slice_type` rewrites `x[a:b]` into a call of `slice` or `slice_from`, finding std::slice among the program's modules, or, on an array with constant bounds that `constant_bounds_within` checks, keeps the node as a converted array; item 5, `converted_slice_text` prints that node as `{ x + a, b - a }`.
- **`.agents/ssot/array-slices.md`**: in Decisions, the three answers of 2026-12-10 (every-build checks of `x[a:b]`, `slice` and `slice_from`; the error naming `[a:b]` and the import; a constant sub-slice of a static array in a static initializer). Plan choices (plan language-slices-subslicing): `_slice` and `_range_failed`; `x[a:b]` rewritten into the call, `x[:]` into parentheses, a constant sub-slice of an array kept as a converted `Index` printed `{ x + a, b - a }`; the program-wide search for std::slice; constant bounds checked on arrays only, a slice's bounds when the program runs; a designator error. No known gap.
- **`.agents/ssot/slices.md`**, Plan choices: "`slice` checks with a debug `assert`" (as plan language-slices left it) becomes "`slice` and `slice_from` check in every build (plan language-slices-subslicing)".

---

## Potential Challenges

- **`expect_abort`'s text.** It matches the text the child prints to `stderr`; check that `_range_failed`'s message contains the expected substring exactly, `range 0:5 is not within a slice of length 4`.
- **`Str::slice` is a different method.** `Str` has its own `slice`, still debug-checked; only `Slice::slice` changes. `cove query callers Slice::slice` in `tests/std` lists the callers whose cost changes; std's hot code calls `Str::slice` or reads `s.data[i]`.

---

## Critical Files

- [src/parse/parse_expr.cpp:290-310](../src/parse/parse_expr.cpp#L290): `parse_postfix_tail`.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `index_type`, plan language-slices' `converts_to_slice`, `convert_to_item`, `convert_value` and `made_expr`; `constant_value` and `decimal_text` (spec 7.13).
- [src/sema/check_macros.cpp:335-410](../src/sema/check_macros.cpp#L335) and [src/sema/resolve.cpp:1670](../src/sema/resolve.cpp#L1670): the designator walks.
- [lib/std/slice.cove](../lib/std/slice.cove), as plan language-slices leaves it.
- `research/language-slices.md` section 5.5.

---

## Non-Goals

- **`[a:b]` on `Str`, `List`, `String` or a pointer:** an error; `Str` keeps `slice`, a `List` gives `as_slice()[a:b]`.
- **A step (`x[a:b:c]`) or a capacity bound as Go's:** slices have no capacity.
- **Constant bounds on a slice checked when compiling:** a slice's length is a run-time value.
- **Slice versions of std's pointer-and-length APIs:** plan std-slice-apis.

---

## Notes

[^prototype]: Built in a worktree of `main` at ec27e642 on top of plan language-slices' prototype, and discarded. It made every step of this plan; measured as that plan's prototype was, as the difference of the whole `src/` diff (386 added lines, 259 code) and plan language-slices' share (244, 161): 142 added lines, 98 code, across `parse_expr.cpp`, `ast.h`, `check_expr.cpp`, `check_internal.h`, `check_results.cpp`, `check_macros.cpp`, `resolve.cpp` and `c_printer.cpp`. With both plans' prototypes, every `tests/run` program printed its `expected.txt` and every `tests/errors` and `tests/diagnostics` test passed (426 checks, run one by one with the release build, not through `make test`), and `cove check --tests` of `tests/std` passed. The `## Expected Behaviour` program compiled under the strict flags and printed its values. An earlier version without the constant path, the designator step and the dangling branch printed `offsetof(struct S, a[0:1])` as `a[0]` with no error, compiled `return buf[1:3];` silently, and left `static Slice<int> part = keep[1:3];` to the C compiler's `initializer element is not a compile-time constant`.

[^every-build]: `s[i]` checks against `s.len`. If `slice` checked only in debug builds, `s[0:9]` on a slice of 4 would give, in a release build, a slice of length 9 whose `s[6]` passes its check and reads past the array, so the every-build check of `s[i]` would protect nothing after a sub-slice. Checking `slice` too keeps the rule "a slice's length can be trusted" true. The cost is what `s[i]`'s is: two compares on the cold path's branch, removed when clang can prove them.

[^rewrite]: As for `s[i]` in plan language-slices: checking `x[a:b]` as an `Index` of its own would repeat `member_call_type`'s method lookup, impl scope, receiver kind, generic copies and const checks. The rewrite reuses plan language-slices' `made_expr`, and the twin rule prints the call with its place, with no printer change for the call.

[^constant]: The user asked on 2026-12-10 that such an initializer work. A sub-slice whose bounds Cove has already checked needs no run-time check, so the brace list is also the cheapest form everywhere else; a call stays for bounds known only when the program runs, and for slices, whose length is a run-time value.

[^double]: Without it, `total(a[:])` printed `{ (struct Slice){ a, … }, sizeof ((struct Slice){ a, … }) / … }`, a slice of the slice's own bytes, and the prototype summed 0. Reading the array's type from `converted_from` makes the second conversion see the array; the printer then prints the brace list once.

[^designator]: The prototype, without this step, compiled `__builtin_offsetof(struct S, a[0:1])` with no diagnostic, printing `a[0]`: the printer's `Index` case prints `lhs[rhs]`. The designator walk runs on macro arguments, which never reach `index_type`.

## Implementation Notes

Deviations from the plan's code, each needed for a correct result, for the decisions of 2026-12-10 that plan language-slices records, or for the budget:

- **The bounds are checked by `check_slice_position(position, "bound")`,** as the user decided on 2026-12-10, so a bound of no integer type is an error (`a[1:d]` with a `double d`), and a negative constant bound gets that function's error, `a slice's bound cannot be negative`, not the plan's `'[-1:4]' is not within …`: `constant_bounds_within` returns nullopt for a negative bound, so one mistake gets one error.
- **A missing start is the literal 0, made at the `[` as `s[i]`'s `0` is, and `x[:]` is `x[0:]`.** The plan made `x[:]` parentheses around the converted array or the slice, which made `s[:] = t` assign `t` to `s`, silently, and `a[:] = s` assign to a compound literal; now `x[:]` is a constant sub-slice of an array of known length, `{ (a) + (0), (4) - (0) }`, or the call `x.slice_from(0)`, which clang folds. This removes the plan's `whole` path and its `bound` helper; a missing end of a constant sub-slice prints as the array's length (`converted_slice_text`), and `constant_bounds_within` reads it as the length.
- **A constant sub-slice is no lvalue:** `reject_lane_group_operation`, which already reports `=`, `&`, `++` and `--` on a swizzle's new vector, reports them on a converted expression, which only a sub-slice can be there, as `'=' needs an lvalue, but '[a:b]' makes a new slice (spec 7.14)`; C accepted the assignment to a compound literal, a silent no-op. A sub-slice by a call is the C compiler's `expression is not assignable`.
- **An `auto` object's initializer prints with its type** (`declarator_entry_text`): `auto pair = a[1:3];` printed the bare brace list, which C cannot infer a type from. Before this plan no converted value initialized an `auto` object.
- **`converts_to_slice` is unchanged.** `convert_to_item` keeping an existing `converted_from` is enough: a converted value's `sem` is a slice, which converts to a `Slice<const T>` by the slice path, and the printer then prints the array's brace list with the new type.
- **`converted_slice_text` tests `expr->op == ":"`, not `ExprKind::Index`,** since an element of an array of arrays (`grid[1]`) is an `Index` that converts too; `tests/run/sub_slices` prints `total(grid[1])`.
- **No `op_loc` on the made `Member`,** as in plan language-slices, so the index writes no `.` record at the `[`.
- An unknown base (`nothing[1:2]` with `nothing` undeclared) returns its type without a second error.
- Tests beyond the plan's list: `tests/diagnostics/sub_slices` also has `a[0:-1]`, `a[1:d]`, `a[1:3] = *ps` and `&a[:]`; `tests/run/sub_slices` has `total(grid[1])`, `total(grid[1][1:])`, `total(counts[:])` and `auto pair = counts[1:3]`; `tests/std/source/slice_test.cove` has `a_sub_slice_to_the_end_aborts_past_the_end`.

Manual checks (2026-12-10): `cove query callers Slice::slice tests/run/sub_slices/main.cove` lists `middle`'s line 35 and `main`'s lines 45, 52, 53, 66 and 75, the calls of `x[a:b]`, and `Slice::slice_from` lines 44 and 50, `all[1:]` and `all[:]`; the spec's whole-file example prints `17 12` and `10`.

Audit round 1 fixes, each with the rule it restores and the places that read it, the tests first:

- **A member of a constant sub-slice is no lvalue either.** `a[1:3].len = 1`, `a[1:3].len++` and `&a[1:3].len` wrote to a compound literal with no diagnostic. Rule: `converted_from` is set only on a value converted to a slice target, which is never the operand of `=`, `&`, `++` or `--` nor the base of a member written to, and on a constant sub-slice; so a `.` chain without auto-deref that reaches a converted node names a member of a compound literal. `reject_lane_group_operation` walks such a chain before its test; its readers, assignments, compound assignments, `&`, `++`, `--` and destructuring targets, all mean a write or an address. `a[1:3].data[0] = x` stays valid, since the walk stops at the subscript. `tests/diagnostics/sub_slices` has the three writes and `a[1:3].data[0] = 5`.
- **`import std::slice;` used only by a constant sub-slice is no longer called unused.** Rule: every form of `x[a:b]` needs std::slice's impls in scope (`sub_slice_type`); a call records it through `Expr::method`, which `find_unused_imports` reads, and a constant sub-slice, which calls nothing, now records it there by its own test, `op == ":"` with `converted_from` set, through its slice type's module. The editor's unused hint and its fix read the same detection. `tests/diagnostics/sub_slice_import` runs `--warn-unused-imports` on such a file and expects nothing.
- **A constant sub-slice's compound literal prints in parentheses** (`converted_slice_text`), so `LEN_OF(a[1:3])`, a C function-like macro, gets one argument; the bare compound literal's comma split it. Rule: a converted value printed with no target is a sub-slice only, so only `op == ":"` changes; a whole initializer keeps its bare braces. `tests/run/sub_slices` passes `counts[1:3]` and `counts[1:n]` to a header's macro.
- To fit the budget, the parser's comment on `x[a:b]`, which `Expr::op`'s doc comment repeats, and `expr->op.clear()` in the rewrite, which no reader of a `Call` needs, went.

Advisories of round 1 not acted on: `reject_dangling_slice` assumes every std::slice method gives a view of its receiver, or a pointer into it, true of every method today; the lvalue rule lives in `reject_lane_group_operation`, named for swizzles, since renaming it would add lines at its five callers; the loop finding std::slice is not `std::ranges::find_if`; the printer builds the array's text for a sub-slice and drops it; `cove query callers Slice::slice` lists no constant sub-slice, which calls nothing; `[a:b]` on a pointer or `Str` gets no note.

Final round (round 3) fix, made after the review cap without a further round, its tests first:

- **An array whose element cannot be a type argument has no sub-slice.** `sub_slice_type` built `Slice<element>` by `instance_tag` from an array's element without the check a written type argument gets, so `grid[0:1]` on an `int grid[2][3]` compiled silently into an instance printed under `Slice<int>`'s C name, and an array of a block-scope or untagged struct gave C errors. Rule: every `Slice` instance's argument passes `unusable_type_argument` (spec 8.3), as `lower_type_args` checks a written one; an array's element now does, reported at the `[` with the reason; a slice's element came from an instance already checked. Readers: the instance table and every module that prints the instance. `tests/diagnostics/sub_slices` has `grid[0:1]` and an array of a block-scope struct. To fit the budget, the module search became `std::ranges::find_if`, as `Indexer::loaded` searches, and two comments went.
- The spec's lvalue sentence now says which errors a sub-slice gets: Cove's for the constant form, the C compiler's for a call.

Advisories of the final round not acted on: crossed constant bounds on a slice, `s[3:1]`, are found when the program runs, as every bound on a slice is; `is_lvalue` still calls a constant sub-slice an lvalue, which only receivers read, where a copy or an address both work; `reject_dangling_slice` follows every std::slice method's receiver, as above; `docs/from-c.md`'s row assumes `n` is the array's length; file-scope `static auto` fails in clang without sub-slices too (base).

After the rebase onto 008fb2f2 (2026-12-11), the coordinator's fixes, their tests first, with no review round:

- **No second error for an array of an unknown element.** `Nope arr[3]; arr[0:1]` reported a second error at the `[` after `Nope`'s own. Rule: an unknown type was reported where it was written, so a sub-slice of an unknown array or of an array of an unknown element is unknown, silently (`sub_slice_type`). `tests/diagnostics/sub_slices` has `unknown_element`.
- **A returned pointer is named a pointer.** `return buf[0:2].at(0);` said the slice would outlive the array. Rule: `reject_dangling_slice` carries whether a std::slice method on the way returned a pointer, through `?:` and nested methods, and its error says `the pointer would outlive the array it points into`; spec 7.14 has the sentence, `tests/diagnostics/sub_slices` has `pointer_into`.
- Spec 7.14's lowering sentence now cites C23 6.2.5 for the same representation and alignment of pointers to qualified or unqualified versions of compatible types.
- The parent's new rules reach every form, with tests and no code change: `Slice<volatile int> vol = counts[1:3]` (qualifiers added), a constant and a run-time sub-slice passed to an `[[exact]]` `Slice<int>`, accepted, and to an `[[exact]]` `Slice<const int>`, refused, and a constant sub-slice returned in a list and destructured.
- Merge fixes: spec 7.14's list and table call the run-time bound `k`, since the parent's destructuring example declares `n`; ARCHITECTURE.md's `reject_dangling_slice` sentence reads in one clause.
- `sub_slice_type` converts the object to the slice unconditionally, a slice being one already, so the refusal test is `array && converted_from == nullptr`; two lines toward the fixes above.

Size, by `## Verification`'s formulas against plan language-slices' tip: 160 added lines in `src/`, 110 of them code (budget 160 and 110, raised by the user on 2026-12-11 from 155 and 105): within the original budget before the fixes above, which cost five lines more than the cuts found; carrying the pointer through `?:` costs two of them.
