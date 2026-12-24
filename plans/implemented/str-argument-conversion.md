---
depends-on: [string-comparisons]
---

# String Types as Str Arguments — Implementation Plan

## Overview

Today a function that reads text takes a `Str`, and a caller holding a `String`, a `Utf8` or a user's string type must write `f(s.as_str())`: `f(s)` is `cannot convert 'struct String' to 'struct Str'`. This plan makes an argument of a *string type* (spec 8.8: a type with an impl of `std::string`'s `AsStr`) become its view where the callee declares the parameter `Str`. The checker turns `f(s)` into the call `f(s.as_str())` in the AST, bound to the `AsStr` impl's function, so the generated C is the hand-written form's, character for character: zero cost. A literal keeps converting as spec 7.7 says. Everywhere else, an initializer, an assignment, a `return`, a parameter whose declared type is a type parameter and a pointer to a string type, the conversion stays an error, now with a note naming `as_str()`.

One helper makes every view, `Checker::view_as_str`, which the comparison rule of plan `string-comparisons` (`compared_struct`) now calls too. It changes `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp` and `src/sema/check_internal.h`, and the doc comment of `AsStr` in `lib/std/string.cove`. It adds `tests/run/str_arguments/` and `tests/diagnostics/str_arguments/`, extends `tests/diagnostics/string_view_scope/`, and updates spec 7.7, 7.13 and 8.8, the README, the tour, `docs/from-c.md`, `docs/conventions.md`, `docs/rationale/strings-and-text.md`, seven pages of `docs/std/`, `ARCHITECTURE.md`, `ROADMAP.md`, four ssot files and `docs/api/` (`make api-docs`).

**Budget (hard), in `src/`: at most 40 added code lines and a net of at most +25; at most 75 added lines and a net of at most +50 with comments and blank lines. In `lib/`: at most 6 added lines and a net of at most +3. A changed line counts as one added and one removed, as the Verification formulas measure.** About 32 added and 15 removed code lines are planned in `src/`.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"A value that is not a literal never converts to a `Str`"** (spec 7.7, last paragraph before the lowering; ssot `string-literals-as-str.md`, `conversions.md`). Arguments are where the rule is read: every call form passes each argument through one loop, in `Checker::check_call_arguments` ([src/sema/check_expr.cpp:621](src/sema/check_expr.cpp#L621)), which ends in `convert_value(args[i], params[at], …, true)` ([:658](src/sema/check_expr.cpp#L658)) or, for an `[[exact]]` parameter, `check_exact_argument`. Its four callers are `call_type` ([src/sema/check_expr.cpp:1912](src/sema/check_expr.cpp#L1912)), `member_call_type` ([src/sema/check_impl.cpp:462](src/sema/check_impl.cpp#L462), [:470](src/sema/check_impl.cpp#L470)), `bound_method_call_type` ([:634](src/sema/check_impl.cpp#L634)) and `trait_call_type` ([:724](src/sema/check_impl.cpp#L724)). The view is made in that loop, once, before both branches, so no caller changes.
2. **"Only a string literal's conversion to `Str` applies at an `[[exact]]` parameter"** (spec 7.13). A view applies too, since the loop makes it before the `[[exact]]` branch, whose rule 3 ("the same type") then passes it.[^exact]
3. **"A comparison's view is made inside `compared_struct`"** ([src/sema/check_impl.cpp:784](src/sema/check_impl.cpp#L784) to 803). Its node-making moves into `view_as_str`, so arguments and comparisons share one way of making a view and one scope check. The out-of-scope error's text and place change with it (below).

Tools read nothing new: the view is ordinary AST that the index, the extract query, unused imports and the backend already handle for comparisons (_Potential Challenges_).

### One helper makes every view

`Checker::view_as_str(Expr *&value, const Loc &place)` replaces `value`, checked, by the call `value.as_str()` when `value`'s type, qualifiers aside, is not `Str` and has an impl of `AsStr` (`find_as_str_functions`, [src/sema/impls.cpp:510](src/sema/impls.cpp#L510)). The call's `Expr::method` is the impl's `as_str`, so no inherent, other trait's or promoted `as_str` replaces it, as `compared_struct` does today. The new `Member` node and its name stand at `place`; the new `Call` takes the value's place. It returns true when it made the view. The precedent is `compared_struct` itself ([src/sema/check_impl.cpp:784](src/sema/check_impl.cpp#L784)), and before it `index_type`'s `s.at(i)` ([src/sema/check_expr.cpp:2218](src/sema/check_expr.cpp#L2218)), both through `made_expr`.

The helper lives in `check_expr.cpp` after `adopt_literal`, beside `convert_to_item`, the other conversion to a language item.

### Only a parameter declared `Str` converts

An argument converts when the parameter's type *as the callee declares it* is `Str`, through any typedef and with any qualifiers: `decl_type(declaration)->params[at]` when the call has a declaration, else the called pointer's own parameter type. A parameter declared as a type parameter does not convert, whatever type argument makes it `Str`.[^declared]

| Call, with `String s`, `Str got` | Declared parameter | Result |
|---|---|---|
| `width(s)`, `int width(Str text)` | `Str` | `width(s.as_str())` |
| `m.get_str(s)`, `Map<String, int> m`, `get_str(Str key)` in a generic impl | `Str` | `m.get_str(s.as_str())` |
| `both(1, s)`, `int both<T>(T value, Str text)` | `Str` | `T = int`; `s` becomes its view |
| `names.push(s)`, `List<Str> names`, `push(T value)` | `T` | the conversion error at `s`, with the `as_str()` note |
| `same<Str>(got, s)`, `int same<T>(T a, T b)` | `T` | the conversion error at `s`, with the note |
| `same(got, s)` | `T` | as today: `cannot infer type parameter 'T' of 'same': argument 1 gives 'struct Str' and argument 2 gives 'struct String'` (spec 8.3) |
| `f(s)`, `int (*f)(Str) = width;` | `Str`, the pointer's type | `f(s.as_str())` |

### The view's member stands at the call's `)`

For an argument, `place` is the call's `)` (`Expr::close`), where no name is written. A member placed at the argument would take the argument's own place, so the index's `accesses` would record the argument's name with the callee's `call` access instead of `read`.[^place] `compared_struct` keeps the operator's place.

### The out-of-scope error is the helper's, at the value

A view whose `AsStr` impl is not in scope (spec 3.5) is reported by `view_as_str` at the value, before it is replaced, in one text for both uses:

```text
main.cove:9:16: error: 'struct Name' becomes a 'Str' here through its 'as_str()'; 'as_str' is defined in an impl in module 'names', which this file does not import (spec 3.5)
```

The view is still made and bound to the impl's function, so nothing more is reported, as today for comparisons. The comparison's error moves from the operator to the operand and takes this text.[^one-message]

### Elsewhere, a note names `as_str()`

`check_conversion`'s refusal of a conversion to `Str` ([src/sema/check_expr.cpp:492](src/sema/check_expr.cpp#L492)) gains a note when the value's type, qualifiers aside, has an impl of `AsStr`, beside the existing `to_str()` note for C strings:

```text
main.cove:27:13: error: cannot convert 'struct String' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)
main.cove:27:13: note: 'struct String' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself only as an argument whose parameter is declared 'Str' (spec 7.7)
```

This covers an initializer, an assignment, a `return`, a value of `return a, b;` and an argument for a parameter declared as a type parameter. A pointer to a string type gets the error alone, since a pointer has no `AsStr` impl.[^no-pointer]

---

## Public API

No user-visible declaration changes. `lib/std/string.cove`'s `AsStr` doc comment gains the argument rule (step 6).

Internal to the compiler, a `Checker` member in `src/sema/check_internal.h`, after `adopt_literal` (line 530):

```cpp
bool view_as_str(Expr *&value, const Loc &place);
```

---

## Internal Structure

`view_as_str`, in `src/sema/check_expr.cpp` after `adopt_literal`:

```cpp
/**
 * Make `value`, checked, of a type with an impl of std::string's `AsStr` other than `Str`, the call `value.as_str()` of
 * that impl's function, its `Member` at `place`, where no name is written, reporting at `value` an impl out of scope
 * (spec 3.5, 7.7, 8.8). True if it made the view; any other value stays as it is.
 */
bool Checker::view_as_str(Expr *&value, const Loc &place) {
    const SemType *own = _types.without_quals(value->sem);
    const TraitFunctions *found = is_std_str(own) ? nullptr : find_as_str_functions(functions_of(_impls, own));

    if (found == nullptr) {
        return false;
    }

    // The view calls the impl's function, which must be in scope as a method's (spec 3.5).
    if (!impl_in_scope(*_module, *found->impl->module)) {
        error(value->loc, "'" + describe_type(own) + "' becomes a 'Str' here through its 'as_str()'" +
                              out_of_scope_hint("as_str", *found->impl->module));
    }

    Expr *member = made_expr(ExprKind::Member, place);
    member->op = ".";
    member->lhs = value;
    member->member = Ident{"as_str", place};
    value = made_expr(ExprKind::Call, member->lhs->loc);
    value->lhs = member;
    value->method = found->find("as_str");  // which no inherent or other trait's `as_str` hides
    check_expr(value);

    return true;
}
```

`compared_struct`'s loop becomes:

```cpp
    // Made at the operator, so no name of the operand shares the member's place (index accesses, spec 8.8).
    for (Expr **operand : {&expr->lhs, &expr->rhs}) {
        if (view_as_str(*operand, expr->loc)) {
            type = (*operand)->sem;
        }
    }
```

`check_call_arguments`, before the loop and in it:

```cpp
    // The parameter types as the callee declares them, a type parameter left as itself, which no view converts to.
    const SemType *declared = declaration != nullptr ? decl_type(declaration) : pointer->base;
    …
        bool exact = exact_parameter(declaration, at);

        // A value of a string type becomes its view for a parameter declared `Str` (spec 7.7), [[exact]] or not, its
        // member at the `)`, where no name is written (index accesses).
        if (at < declared->params.size() && is_std_str(declared->params[at])) {
            view_as_str(call->args[i], call->close);
        }
```

`call->args[i]`, not `args[i]`: `args` is a `const` reference to the vector. A `decl_type` of unknown type has no parameters, so `at < declared->params.size()` covers it.

`check_conversion`, after the `to_str()` note's block:

```cpp
    // A string type's view converts by itself only as an argument; anywhere else `as_str()` writes it (spec 7.7).
    if (is_std_str(to) && find_as_str_functions(functions_of(_impls, from)) != nullptr) {
        note(loc, "'" + describe_type(from) + "' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself "
                  "only as an argument whose parameter is declared 'Str' (spec 7.7)");
    }
```

---

## Ordered Implementation Steps

1. **Tests first.** Create `tests/run/str_arguments/main.cove`, `names.cove` and `expected.txt`, and `tests/diagnostics/str_arguments/main.cove`, from _Expected Behaviour_. Extend `tests/diagnostics/string_view_scope/main.cove` as _Expected Behaviour_ shows. Check: `build/release/cove check tests/run/str_arguments/main.cove` reports `cannot convert 'struct String' to 'struct Str'` errors today.
2. **`src/sema/check_internal.h`.** Declare `view_as_str` after `adopt_literal` (line 530).
3. **`src/sema/check_expr.cpp`.**
    - Add `view_as_str` after `adopt_literal` (ends line 2023), as _Internal Structure_ shows.
    - In `check_call_arguments` (line 564), add `declared` after `params` (line 595) and the view after `bool exact` (line 643). Extend its doc comment's last sentence: "… a string literal becomes a `Str` (spec 7.7), a value of a string type its view where the callee declares the parameter `Str` (view_as_str, spec 7.7), then an [[exact]] parameter …".
    - In `check_conversion`, add the note after the `to_str()` note's block (ends line 506). Its doc comment gains, after "C23 6.5.17.2's": "with a note naming `to_str()` for a C string and `as_str()` for a string type meeting `Str`".
    - `made_expr`'s doc comment (lines 2076–2079): "… and the `x.as_str()` a value of a string type becomes as a comparison's operand or an argument (view_as_str, spec 7.7, 8.8)."
    - Check: `grep -n 'view_as_str(' src/sema/*.cpp` finds the definition and two calls, one here and one after step 4.
4. **`src/sema/check_impl.cpp`.** Replace the loop of `compared_struct` (lines 784–803) as _Internal Structure_ shows. Its doc comment's "each operand of such a type but `Str` made the call `x.as_str()` of that impl's function, reported where the impl is out of scope" becomes "each operand of such a type but `Str` made its view (view_as_str)". Check: `grep -n 'made_expr' src/sema/check_impl.cpp` finds nothing.
5. **Build and run the targeted tests.** `make PROFILE=release`, then `make test ONLY='run/str_arguments run/string_comparisons run/str_literals diagnostics/str_arguments diagnostics/string_view_scope diagnostics/struct_operands diagnostics/incompatible_conversions diagnostics/str_note_out_of_scope'`. Write `tests/diagnostics/str_arguments/expected.txt` and the new `tests/diagnostics/string_view_scope/expected.txt` from the run, after checking each line against _Expected Behaviour_.
6. **`lib/std/string.cove`.** In `AsStr`'s doc comment (lines 80–83), after "compare these views, in either order (spec 8.8)" add ", and a value of one passed for a parameter declared `Str` becomes its view (spec 7.7)". Then `make PROFILE=release api-docs`.
7. **Zero-cost check.** As _Verification_ says.
8. **Spec.** `docs/spec/7-7-string-literals-as-str.md`, `docs/spec/7-13-exact-parameters.md` and `docs/spec/8-generics.md`, as _Documentation Impact_ says.
9. **User docs.** README, tour, `docs/from-c.md`, `docs/conventions.md`, `docs/rationale/strings-and-text.md`, `docs/std/string.md`, `docs/std/text.md`, `docs/std/test.md`, `docs/std/io.md`, `docs/std/fmt.md`, `docs/std/path.md`, `docs/std/map.md` and `ROADMAP.md`, as _Documentation Impact_ says. Write the prose by `WRITING.md`; run `python3 tools/docs/prose_check.py` on each changed page.
10. **`ARCHITECTURE.md`**, item 4, as _Documentation Impact_ says.
11. **ssot.** `.agents/ssot/strings.md`, `string-literals-as-str.md`, `conversions.md`, `exact-parameters.md`, `bounds-and-operator-traits.md` and their lines in `.agents/ssot/README.md`, as _Documentation Impact_ says.
12. **Last checks.** `make lint`; `make test ONLY='docs/* site api-docs api/examples project/test_vscode project/test_query std?debug'` and the step 5 set again; then one full `make test`. The orchestrator runs the stack's `make test-checked`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `lib/std/string.cove` (doc comment) |
| Modify | `docs/api/` (written by `make api-docs`) |
| Create | `tests/run/str_arguments/main.cove` |
| Create | `tests/run/str_arguments/names.cove` |
| Create | `tests/run/str_arguments/expected.txt` |
| Create | `tests/diagnostics/str_arguments/main.cove` |
| Create | `tests/diagnostics/str_arguments/expected.txt` |
| Modify | `tests/diagnostics/string_view_scope/main.cove` |
| Modify | `tests/diagnostics/string_view_scope/expected.txt` |
| Modify | `docs/spec/7-7-string-literals-as-str.md` |
| Modify | `docs/spec/7-13-exact-parameters.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/conventions.md` |
| Modify | `docs/rationale/strings-and-text.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/std/test.md` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/std/path.md` |
| Modify | `docs/std/map.md` |
| Modify | `ROADMAP.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/string-literals-as-str.md` |
| Modify | `.agents/ssot/conversions.md` |
| Modify | `.agents/ssot/exact-parameters.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Grid (one run test, unit-testable)

Rows are the ways an argument reaches a `Str` parameter; columns the kinds of value. "view" means the argument becomes `x.as_str()` of its `AsStr` impl; every cell of the first four columns is a call in `tests/run/str_arguments/main.cove`, so an untested cell is a missing call.

| Call form | `String` lvalue | `Utf8` | user `Name` | `String` not an lvalue | literal | `String *` |
|---|---|---|---|---|---|---|
| direct, `width(x)` | view | view | view of its `AsStr`, not its inherent `as_str` | view of a one-element array | converts (today) | error, no note |
| method, `c.add(x)` | view | view | — | — | converts (today) | — |
| through a pointer, `f(x)` | view | — | — | — | converts (today) | — |
| trait, `Measure::measure(&c, x)` | view | — | — | — | — | — |
| bound, `m.measure(x)` with `M: Measure` | — | view | — | — | — | — |
| generic, declared `Str`, `both(1, x)`, `both<double>(2.0, x)` | view | view | — | — | — | — |
| in a generic body, `width(s)` in `inside<T>` | view, in every copy | — | — | — | — | — |
| named and default, `framed(.right = x, .left = y)`, `framed(x)` | view | view | view | — | the default (today) | — |
| `[[exact]] Str`, `exactly(x)` | view | — | — | — | converts (today) | — |
| std, `io::write_line(x)`, `String::from(x)` | view | — | — | — | converts (today) | — |
| declared `T`, `names.push(x)`, `same<Str>(got, x)` | error + note | error + note | error + note | error + note | converts (today) | error, no note |
| after `...` of a C variadic, `io::printf("%d", x)` | no conversion (C's) | | | | C's `char *` (today) | |

### `tests/run/str_arguments/names.cove`

```cove
// A user's string type: its impl of std::string's `AsStr` makes it pass where a `Str` parameter is declared, through
// that impl's `as_str` even beside an inherent one (spec 7.7).
import std::string { Str, AsStr };

/** A name whose inherent `as_str` is not its bytes, which an argument never calls. */
struct Name {
    Str text;
}

impl Name {
    /** Not the name's bytes, which a view never calls, as `x.as_str()` would. */
    Str as_str() const {
        return "zzz";
    }
}

impl AsStr for Name {
    Str as_str() const {
        return self.text;
    }
}
```

### `tests/run/str_arguments/main.cove`

```cove
// A value of a string type passed for a parameter the callee declares `Str` becomes its view, in every call form, and
// a literal still converts (spec 7.7).
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::text::utf8;
import names;

/** The length of `text`. */
static int width(Str text) {
    return (int)text.len;
}

/** A `String` that is no lvalue: its view is taken of a copy. */
static String named(Str text) {
    String s, Error e = String::from(text);
    (void)e.failed();

    return s;
}

/** A declared `Str` beside a `T` that its argument decides (spec 8.3). */
static int both<T>(T value, Str text) {
    (void)value;

    return (int)text.len;
}

/** A view in a generic body is made once, for every copy (spec 8.4). */
static int inside<T>(T value, String s) {
    (void)value;

    return width(s);
}

/** Two `Str` parameters, one with a default (spec 7.15, 7.16). */
static int framed(Str left, Str right = "]") {
    return (int)(left.len + right.len);
}

/** An [[exact]] `Str` parameter takes a view as it takes a literal (spec 7.13). */
static int exactly([[exact]] Str text) {
    return (int)text.len;
}

/** A running total, for a method call. */
struct Counter {
    int total;
}

impl Counter {
    /** Adds the length of `text`. */
    void add(Str text) {
        self.total += (int)text.len;
    }
}

/** Measures text, for a call through a trait and through a bound (spec 3.4, 8.7). */
trait Measure {
    int measure(Str text) const;
}

impl Measure for Counter {
    int measure(Str text) const {
        return self.total + (int)text.len;
    }
}

/** A bound's method called with a `Utf8` (spec 8.7). */
static int through<M: Measure>(const M *m, utf8::Utf8 u) {
    return m.measure(u);
}

int main() {
    String s, Error e = String::from("abcd");
    utf8::Utf8 u, bool ok = utf8::validate("abc");
    names::Name n = { "ab" };
    const String *p = &s;
    Counter c = { 0 };
    int (*f)(Str) = width;
    defer s.free();

    io::printf("made %d\n", !e.failed() && ok);
    io::printf("direct %d %d %d %d %d %d\n", width(s), width(u), width(n), width(*p), width(named("xy")), width("lit"));
    c.add(s);
    c.add(u);
    io::printf("method %d\n", c.total);
    io::printf("pointer %d\n", f(s));
    io::printf("trait %d %d\n", Measure::measure(&c, s), through(&c, u));
    io::printf("generic %d %d %d\n", both(1, s), both<double>(2.0, u), inside<int>(1, s) + inside<double>(2.0, s));
    io::printf("named %d %d %d\n", framed(.right = s, .left = u), framed(n), framed(s, n));
    io::printf("exact %d\n", exactly(s));

    String t, Error g = String::from(s);
    defer t.free();
    io::printf("copy %d %d\n", !g.failed(), t == s);
    io::write_line(s);

    return 0;
}
```

The implementer may adjust the setup lines (declarations, `defer` order) to the language without changing a call. `expected.txt`, with `s` = "abcd" (4), `u` = "abc" (3), `n`'s text "ab" (2, never the inherent "zzz"):

```text
made 1
direct 4 3 2 4 2 3
method 7
pointer 4
trait 11 10
generic 4 3 8
named 7 3 6
exact 4
copy 1 1
abcd
```

`tests/run.sh` compiles the generated C with `-pedantic-errors -Werror` and the strict warnings, which checks every lowering: a view of an lvalue (`&s`), of a dereference (`&*p`), of a value that is no lvalue (`named("xy")`, copied into a one-element array), of a user type, in a named argument, in a generic copy and through a pointer.

### `tests/diagnostics/str_arguments/main.cove` (unit-testable)

```cove
// A string type becomes a `Str` by itself only as an argument whose parameter is declared `Str`: a type parameter that
// a type argument makes `Str`, a pointer, an initializer, an assignment and a return keep the conversion error, with a
// note naming `as_str()` where the value has one (spec 7.7, 8.3).
import std::list { List };
import std::string { Str, String };

/** The length of `text`. */
static int width(Str text) {
    return (int)text.len;
}

/** Two values of one type. */
static int same<T>(T a, T b) {
    (void)a;
    (void)b;

    return 1;
}

int keep(String s, const String *p, Str got) {
    List<Str> names = {};
    (void)names.push(s);
    int n = same<Str>(got, s);
    n += same(got, s);
    n += width(p);
    Str v = s;
    v = s;
    n += width(v);
    names.free();

    return n;
}

/** A view of a string passed by value. */
Str give(String s) {
    return s;
}

int main() {
    return 0;
}
```

"error" stands for `error: cannot convert 'struct String' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`; "note" for `note: 'struct String' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself only as an argument whose parameter is declared 'Str' (spec 7.7)`, at the error's place.

| Source | Diagnostics, in order |
|---|---|
| `names.push(s)` | at `s`: error, note |
| `same<Str>(got, s)` | at `s`: error, note |
| `same(got, s)` | at `s`: `error: cannot infer type parameter 'T' of 'same': argument 1 gives 'struct Str' and argument 2 gives 'struct String'; write the type arguments after its name, as in 'same<struct Str>(…)' (spec 8.3)`, as today |
| `width(p)` | at `p`: `error: cannot convert 'const struct String *' to 'struct Str': …`, no note |
| `Str v = s;` | at `s`: error, note |
| `v = s;` | at `=`: error, note |
| `return s;` | at `s`: error, note |
| `width(v)` | nothing |

### `tests/diagnostics/string_view_scope` (unit-testable)

`main.cove` gains, before `compared`, `static int width(Str text) { return (int)text.len; }` laid out over lines, and in `compared`, after `n += got < made::name();`, the line `n += width(made::name());`. Its opening comment becomes: "A view of a string type, a comparison's operand or an argument for a parameter declared `Str`, calls its impl of `AsStr`, which must be in scope as a method call's is; out of scope it is an error, never the `as_str()` promoted from a composed `Str` (spec 3.5, 5.2, 7.7, 8.8)."

`expected.txt` has three lines, each `error: 'struct Name' becomes a 'Str' here through its 'as_str()'; 'as_str' is defined in an impl in module 'names', which this file does not import (spec 3.5)`, at the value: the `(` of each `made::name()`, the place a call has (`Expr::loc`), on the lines of `==`, `<` and `width`.

### Unchanged

- `tests/run/string_comparisons`, `tests/run/str_literals`, `tests/diagnostics/struct_operands`, `tests/diagnostics/incompatible_conversions` and `tests/diagnostics/str_note_out_of_scope` print as before.
- Every `f(x.as_str())` in `lib/`, `tests/std` and the documents compiles as before, to the same C.
- A literal argument converts where it did, and nowhere else.

---

## Verification

- Test first: step 1's run test fails to compile before step 3, and the step 5 tests pass after it.
- `make` and `make lint` pass.
- `grep -n 'view_as_str(' src/sema/*.cpp` finds one definition and two calls; `grep -n 'made_expr' src/sema/check_impl.cpp` finds nothing; `grep -rn '"String"\|"Utf8"' src/sema/check_expr.cpp src/sema/check_impl.cpp` finds nothing.
- Zero cost: in a scratch directory, `build/release/cove emit` on

    ```cove
    import std::string { Str, String };

    int width(Str text) {
        return (int)text.len;
    }

    int written(String s) {
        return width(s.as_str());
    }

    int passed(String s) {
        return width(s);
    }
    ```

    writes `written` and `passed` with the same body, `return <module>__width(std__string__String__std__string__AsStr__as_str__inline__(&s));`.
- The targeted checks of steps 5 and 12 and one full `make test` pass.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 40;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 25;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 75, and `git diff --shortstat <base> -- src/` shows at most 50 more insertions than deletions;
    - `lib/`: `git diff <base> -- lib/ | grep -c '^+[^+]'` prints at most 6, and `git diff --shortstat <base> -- lib/` at most 3 more insertions than deletions.

---

## Documentation Impact

`make api-docs` rewrites `docs/api/std/string.md` for `AsStr`'s doc comment. Write every change by `WRITING.md`; the spec states the rule, the others link to it.

- **Spec 7.7** (`docs/spec/7-7-string-literals-as-str.md`):
    - After the bullet "A literal converts when it is a `char` array (2.4) …", add a bullet: "**Views.** A value of a string type other than `Str` (8.8), such as a `String` or a `std::text::utf8::Utf8`, converts to `Str` as an argument whose parameter the callee declares `Str`, in any call form of 3.4, an `[[exact]]` parameter included (7.13), but not after `...`. It becomes `x.as_str()`, a call of the `as_str` of its impl of `AsStr`, which no inherent `as_str`, other trait's `as_str` or `as_str` promoted from a composed field (5.2) replaces, and which must be in scope as a method's (3.5). A parameter declared with a type parameter does not convert, whatever type argument makes it `Str`: with `String s`, `width(s)` and `m.get_str(s)` pass views, while `names.push(s)` for a `List<Str> names` is an error, and an inferred call decides by the argument's own type (8.3). A pointer to a string type does not convert, nor does a value anywhere but an argument: `Str v = s;`, `v = s;` and `return s;` are the conversion error of 7.1, with a note that `as_str()` gives the view. A callee that keeps the `Str` keeps a view of the value's bytes, as with `x.as_str()` written out."
    - In the paragraph "Everywhere else a literal is C's `char` array …", "A value that is not a literal, a `char *` included, never converts to a `Str`: it is" becomes "A value that is not a literal converts to a `Str` only as a view (above); a `char *` never does: it is".
    - Lowering table, after the `n = m::width("abc");` row: `| n = m::width(s); with String s | n = m__width(std__string__String__std__string__AsStr__as_str__inline__(&s)); |`, with the code in backticks as the neighbouring rows have it.
- **Spec 7.13** (`docs/spec/7-13-exact-parameters.md`, line 3): "Of Cove's conversions to a language item, only a string literal's to `Str` (7.7) applies, which `equal_text` relies on" becomes "Of Cove's conversions to a language item, only a string literal's to `Str` and a string type's view (7.7) apply, which `equal_text` relies on".
- **Spec 8.8** (`docs/spec/8-generics.md`, line 471): after "`Str`, `String` and `std::text::utf8`'s `Utf8` implement it." add "A value of one also passes as its view where a `Str` parameter is declared (7.7)."
- **README** (line 86): "String literals as `Str`: `"…"` becomes a pointer and a length where a `Str` is wanted" becomes "String literals as `Str`: `"…"` becomes a pointer and a length where a `Str` is wanted, and a `String` or `Utf8` passes to a `Str` parameter as its view".
- **Tour** (`docs/tour.md`, line 603): after "Comparisons work between any two string types, `s < got`, by their bytes." add "A `String` or `Utf8` passes where a function takes a `Str`, `io::write_line(s)`, as its view; a function that only reads text takes a `Str`."
- **`docs/from-c.md`**, after the row of `strcmp(s, "quit") == 0` (line 236), a row: `| A function taking a pointer and a length it only reads, called as f(s.data, s.len) | f(s) for a Str parameter, with a Str, String, Utf8 or literal s | [Strings and text](rationale/strings-and-text.md) |`, code in backticks as the table writes it.
- **`docs/conventions.md`**, after the bullet "Compare strings with the operators …" (line 544): "- A function that only reads text takes a `Str`. Pass a `String`, a `Utf8` or another string type to it as it is, `width(s)`, rather than `width(s.as_str())`: the call takes its view, at the same cost ([spec 7.7](spec/7-7-string-literals-as-str.md))."
- **`docs/rationale/strings-and-text.md`**: after the comparisons paragraph (line 64), a paragraph: "A value of a string type passes where a `Str` parameter is declared, by the same trait: `width(s)` with a `String s` compiles to the C of `width(s.as_str())`, `m__width(std__string__String__std__string__AsStr__as_str__inline__(&s))`, a view read by address and no copy of the 32-byte struct ([spec 7.7](../spec/7-7-string-literals-as-str.md)). Only an argument converts, as the call ends before the value it views can change. A parameter declared with a type parameter does not, so a `List<Str>` or `Map<Str, V>` never keeps a view of a `String` unless `as_str()` is written." Under **Not chosen**, replace the bullet "Converting a `String` to `Str` wherever a `Str` is wanted, as Rust's deref coercion does: …" with "- Converting a `String` to `Str` wherever a `Str` is wanted, as C++'s `std::string` to `std::string_view` does: `Str v = make();` and `return s;` would keep a view of a string that is freed or gone, with no borrow checker to report it. A view is written `as_str()` there, and an error's note names it." and add "- Converting for a parameter that a type argument makes `Str`, as a literal converts: a container's `push` or `put` would keep views of `String`s the caller frees."
- **`docs/std/string.md`**: after "Each costs what `a.as_str() == b.as_str()` costs, as it compiles to it." (line 69) add "A string type also passes where a function declares a `Str` parameter, `io::write_line(s)`, as its view, at the cost of `as_str()` (spec 7.7)." At line 108, "`s.append(s.as_str())` cannot grow" becomes "`s.append(s)` cannot grow".
- **`docs/std/text.md`**, after the comparisons bullet (line 54): "- A `Utf8` passes as its bytes where a function declares a `Str` parameter, `ascii::trim(u)` ([spec 7.7](../spec/7-7-string-literals-as-str.md))."
- **`docs/std/test.md`** (line 100): "`equal_text(s.as_str(), "text")`" becomes "`equal_text(s, "text")`, a `String` passing as its view".
- **`docs/std/io.md`** (line 123): "a `String` is written as `file.write(name.as_str())`, its length known" becomes "a `String` is written as `file.write(name)`, its view's length known".
- **`docs/std/fmt.md`** (line 131, in `report.cove`): `io::write(text.as_str());` becomes `io::write(text);`.
- **`docs/std/path.md`** (line 33, in `object_path.cove`): `path::strip_prefix(clean.as_str(), "source")` becomes `path::strip_prefix(clean, "source")`.
- **`docs/std/map.md`** (line 156): "`counts.get_str(name.as_str())`" becomes "`counts.get_str(name)`".
- **`ROADMAP.md`**, Strings, the `AsStr` bullet (line 206): after "Maps and sets keyed by a string type are looked up by a `Str` through it (plan `str-key-lookup`)." add "A value of a string type passes where a `Str` parameter is declared, as its view (plan `str-argument-conversion`, spec 7.7)."
- **`ARCHITECTURE.md`**, item 4 (the type checker): in the sentence on `check_call_arguments` ("a literal becomes a `Str` there first, …"), after "a literal becomes a `Str` there first" add ", and a value of a string type its view where `decl_type` of the callee's declaration, or the called pointer's type, gives the parameter `Str` (`view_as_str`)". In the `s.at(i)` sentence, "the checker's only node-making" becomes "the checker's node-making, with `view_as_str`'s". In the operator sentence, "making each other string operand the call `x.as_str()` (`made_expr`) with its `Expr::method` set to the `AsStr` impl's function, which `member_call_type` then calls without looking up the name, and reporting at the operator, naming the impl's module, an impl `impl_in_scope` does not find in scope" becomes "making each other string operand its view by `view_as_str`, which makes the call `x.as_str()` (`made_expr`) with its `Expr::method` set to the `AsStr` impl's function, which `member_call_type` then calls without looking up the name, reporting at the value, naming the impl's module, an impl `impl_in_scope` does not find in scope". After the sentence on `check_conversion`'s `to_str()` note, add "and one naming `as_str()` for a value with an impl of `AsStr`".
- **`.agents/ssot/strings.md`**: after the `AsStr` sentence of the Decisions, add "Calls between string types work without extra work from the developer, through the traits (user decision, 2026-12-23): a value of a string type passes where a `Str` parameter is declared, as its view (plan `str-argument-conversion`, spec 7.7)." In Plan choices add "From plan `str-argument-conversion` (2026-12-23), not the user's and open to change: only an argument converts, never an initializer, assignment or return, which keep the error with a note naming `as_str()`; only a parameter declared `Str`, not one a type argument makes `Str`; an `[[exact]]` `Str` parameter takes the view; a pointer to a string type does not convert; a value that is no lvalue converts, as in comparisons; `view_as_str` makes every view, for comparisons too, and reports an impl out of scope at the value." Summary line and README index line: after "which compare with each other and literals" add "and pass to `Str` parameters".
- **`.agents/ssot/string-literals-as-str.md`**: in Plan choices add "A value of a string type converts to `Str` as an argument for a parameter declared `Str` (plan `str-argument-conversion`, 2026-12-23); a literal's places are unchanged."
- **`.agents/ssot/conversions.md`**: in the summary line and the README index line, after "a C string meeting `Str` with a note naming `to_str()`" add ", a string type meeting `Str` outside an argument with one naming `as_str()`". In Plan choices add "From plan `str-argument-conversion` (2026-12-23): `check_conversion` notes `as_str()` where a value with an impl of `AsStr` meets `Str`."
- **`.agents/ssot/exact-parameters.md`**: add "An `[[exact]]` `Str` parameter takes a string type's view, as it takes a literal (plan `str-argument-conversion`, 2026-12-23, pending the user's review)."
- **`.agents/ssot/bounds-and-operator-traits.md`**: in the Details bullet "Comparisons of string types", "an `AsStr` impl out of scope is an error at the operator naming its module" becomes "an `AsStr` impl out of scope is an error at the operand naming its module, `view_as_str`'s, which arguments share (plan `str-argument-conversion`)".

---

## Potential Challenges

- **The index and the made nodes.** The view's `Member` stands at the call's `)`: `accesses` marks that offset `call`, where no name is, `callee` records nothing since `as_str` is not spelled there (`record` checks `spells`), `lists` skips a call with no `close`, and `dots` skips a `.` with no `op_loc`. The argument's own names keep their `read`. `project/test_vscode` and `project/test_query` confirm nothing changes.
- **Extract variable on a viewed argument.** Selecting `s` in `width(s)` finds `s` under the view's `.`, so the refusal is "The expression is changed or its address taken here", as for a written `width(s.as_str())`: the view takes `&s`. That is exact, and no change is made.
- **`callers` and `callees` miss the view's call,** as they miss every operator's impl call today, since the index records calls only where a name is spelled. The report raises it as a question; no change is made here.
- **A `?:` of a `String` and a literal** as an argument stays C23 6.5.16's error at the `?:`, since its branches have no common type; `flag ? s.as_str() : "x"` works. `flag ? s : t` of two `String`s passes its view of a copy.
- **A call inside a macro argument kept as written** is not checked, so neither a literal nor a view converts there (spec 2.4), as today for literals.
- **`s.append(s)`** now compiles: a view passed to `append` may point into the string only within its bytes in use and when no growth is needed, which `docs/std/string.md` states; the plan rewrites its example to the short form.
- **A `String` that is no lvalue** passed to a `Str` parameter is never freed, as with `make().as_str()`; Cove cannot tell an owning type from a `Utf8`, so no error is given (a question in the report).

---

## Critical Files

- [src/sema/check_impl.cpp:773](src/sema/check_impl.cpp#L773), `compared_struct`: the precedent, whose view-making moves into `view_as_str`.
- [src/sema/check_expr.cpp:564](src/sema/check_expr.cpp#L564), `check_call_arguments`: where the view is made; [:449](src/sema/check_expr.cpp#L449), `check_conversion`, and its `to_str()` note at 497–506.
- [src/sema/check_expr.cpp:1957](src/sema/check_expr.cpp#L1957), `convert_to_item`: the other conversions to language items.
- [src/sema/check_impl.cpp:433](src/sema/check_impl.cpp#L433), `member_call_type`: how a call with `Expr::method` set skips the lookup.
- [src/sema/impls.cpp:510](src/sema/impls.cpp#L510), `find_as_str_functions`.
- [src/sema/index.cpp:1407](src/sema/index.cpp#L1407), `accesses`, and [:1928](src/sema/index.cpp#L1928), `callee`: why the member stands where no name is.
- `plans/implemented/string-comparisons.md`, its Implementation Notes on binding the view to the impl's function.
- `docs/spec/7-7-string-literals-as-str.md`, `docs/spec/8-generics.md` 8.8 and 8.3, `docs/spec/7-13-exact-parameters.md`.

---

## Non-Goals

- **`String` parameters taking a `Str` or a literal**: that would allocate, with no `Error` for the caller to check, and hand ownership over silently.
- **`const char *` parameters taking a `Str` or a `String`**: a `Str` is not null-terminated, and C may keep the pointer. The existing error stays; a hint naming `String`'s `data()` would name a std type in `src/`, which only `Str` is.
- **A `T` bounded by `AsStr`** passed for a `Str` parameter: the view needs an impl's function, and a bound has none. `x.as_str()` works, and the error is spec 8.4's.
- **Receivers**: `self` is a pointer, never a `Str`, so `s.find("x")` on a `String` stays an error; `s.as_str().find("x")` works.
- **Rewriting `f(x.as_str())` in `lib/` and `tests/std`**: both forms stay valid and cost the same; the report asks whether to rewrite them in a commit of their own.
- **Default arguments**: a default is checked where it is declared, as an initializer of its parameter, so a `String` default does not convert; a default is a constant anyway.

---

## Notes

[^budget]: `src/` code lines: `view_as_str` 20 and its declaration 1; `check_call_arguments` 4 (`declared`, the `if`, the call, the brace); `check_conversion`'s note 4; `compared_struct`'s loop 3 added and 15 removed. About 32 added and 15 removed, a net of +17. With doc comments, comments and blank lines, about 58 added and 25 removed. `lib/`: two or three doc comment lines of `AsStr` changed.

[^exact]: `[[exact]]` exists so that an argument does not change its value on the way in, as `long` to `int` does. A view keeps the text exactly, as a literal's conversion keeps it. `std::test::equal_text([[exact]] Str got, [[exact]] Str expected)` is the main user: 54 calls in `tests/std` write `equal_text(x.as_str(), …)` today. Placing the view before the `[[exact]]` branch is also the one place in the loop that needs no second call.

[^declared]: A parameter declared `Str` says the function reads a view; a parameter declared `T` takes whatever the instance holds, and a container's `push(T value)` or `put(K key, V value)` keeps it. With the type at the call deciding, as for literals, `names.push(s)` on a `List<Str>` would keep a view of a `String` that the caller may free, with nothing written to show it. The declared type is the information the rule needs, and `decl_type(declaration)` gives it, unsubstituted, as `bound_method_call_type` already reads it ([src/sema/check_impl.cpp:620](src/sema/check_impl.cpp#L620)). A call through a pointer has no declaration, so the pointer's own type decides; a pointer field of a generic struct's instance has its type arguments put in, which is the only type the call has. Inferred calls need nothing more: spec 8.3 matches each argument by its own type before any conversion, so `same(got, s)` is the existing clash error.

[^place]: `accesses` ([src/sema/index.cpp:1407](src/sema/index.cpp#L1407)) marks each call's callee by its member name's offset before it marks the names that are read, keeping the first mark per offset. `compared_struct` places its member at the operator for the same reason, and `index_type` its `at` at the `[`. The `)` is the one place every written call has that holds no name; the made `Call` keeps the argument's place, so `#line` and errors point at the argument. `span` in `src/sema/extract.cpp` then reaches from the argument to the `)`, which still lets a selection of the argument's own names be found.

[^one-message]: Two messages for one check would be two copies of the rule. A view is a conversion of a value, and conversion errors stand at the value (ssot `conversions.md`), so the comparison's error moves from the operator to the operand. Its text no longer names the operator, which the line shows; `tests/diagnostics/string_view_scope` pins the new text.

[^no-pointer]: Operators do not auto-deref either: a `String *` compares as `*out == "."` (plan `string-comparisons`). Converting a pointer would also make `width(&s)` pass a view and hide a null dereference. `width(*p)` works.

**User decisions (2026-12-23):** the user approved the plan with every recommendation: only a parameter declared `Str` converts (a type parameter made `Str` by a type argument does not); an `[[exact]] Str` parameter takes the view; existing `f(x.as_str())` calls are rewritten in a separate commit after the feature, keeping the tests of `as_str` itself; `callers` and `callees` missing the implicit `as_str` call is recorded as a known gap in `agent-queries.md`, with a later plan for index lines of implicit calls; a `String` that is not an lvalue still converts.

## Implementation Notes

- **User note (2026-12-23).** The user said that the declared-`Str`-only rule (a parameter a type argument makes `Str` does not convert, so `names.push(s)` on a `List<Str>` stays an error) is potentially confusing or annoying for developers, but goes with it for now; an explicit keyword or marker may be introduced later for this. Recorded beside the rule in `.agents/ssot/strings.md`.
- **The run test's named call.** _Expected Behaviour_ writes `framed(.right = s, .left = u)`, which spec 7.16 rejects: named arguments follow the parameters' order (`'left' comes before 'right' among the parameters of 'framed', so its argument goes first`). The test writes `framed(.left = u, .right = s)`, which still passes a `Utf8` and a `String` by name and prints the same 7.
- **The ssot records the five answers as the user's decisions.** _Documentation Impact_ lists the argument rule's parts as plan choices and the `[[exact]]` line as pending review; the user approved them (2026-12-23), so `strings.md` and `exact-parameters.md` record them as user decisions, and `strings.md`'s plan choices keep the rest. The `callers` and `callees` gap is a line of `agent-queries.md`'s known gaps, as the user decided.
- **The rewrite commit.** A script rewrote each `f(x.as_str())` whose argument is a plain operand in `lib/` and `tests/std`, then put `.as_str()` back where `cove check --tests` reported the rewritten argument: a `String *` or `const String *`, a `Builder`, and `lib/`'s two calls through `self`, a pointer. 290 calls in `tests/std` and one in `tests/run/std_io` remain rewritten; `lib/` keeps all of its calls, as each is through a pointer or a `K` bounded by `AsStr`. The generated C of `tests/std`'s test build is identical before and after, but for the source text that `std::test`'s reports quote. `docs/std/string.md`'s scratch copy passes its `String` as it is, in a docs commit of its own.
- **`check_conversion`'s doc comment** names the two notes after "where a structure or union converts only to and from a compatible one" rather than right after "C23 6.5.17.2's", where the next clause would have read as part of the note.
- **Audit round 1, the view's place (fix; deviation from _The view's member stands at the call's `)`_).** The plan put an argument's view member at the call's `)`. `span` in `src/sema/extract.cpp` reaches each `Member` to its own place, so the call's span ran to the `)` while a selection ends at its last operand, and extracting `width(s)` with `String s` was refused as no whole expression. Invariant: a made node's place holds no written name (index `accesses`) and lies inside the span of the written expression around it (extract). The call's `(` (`Expr::loc` of a call) meets both; the readers are `accesses`, `callee`, `lists`, `dots` and `span`, none of which records a name at a `(`. `tests/project/test_extract.sh` extracts `width(name)` and refuses `name` alone, as for a written `width(name.as_str())`; it failed with the `)` placement.
- **Audit round 1, the `as_str()` note (fix).** The note named `as_str()` whenever the value's type has an impl of `AsStr`, but `x.as_str()` may call an inherent `as_str`, or, with the impl out of scope, an `as_str` promoted from a composed `Str`. Invariant: the note names a spelling only where it calls the impl's function, as the `to_str()` note does through `lookup_impl_member`. The note now appears only where `lookup_impl_member(from, "as_str")` gives the `AsStr` impl's function, adding `out_of_scope_hint` where that lookup finds it out of scope; elsewhere the error stands alone. Its only reader is `check_conversion`. `tests/diagnostics/str_arguments` (`return n;` for a `Name` with an inherent `as_str`) and `string_view_scope` (`Str v = made::name();`) pin both.
- **Audit round 1, which declaration decides (spec text; my choice, accepted by the user (2026-12-23)).** A trait impl's function converts by its trait's declaration, as `declaration_of` gives it for every call of a trait impl's function, so a parameter the trait declares `Self` does not convert though the impl spells `Str`; a call through a pointer reads the pointer's type, the type arguments of an instance put in, so a field `int (*f)(T)` of a `Box<Str>` passes a view. The plan chose the second (`[^declared]`); the reviewer asked whether a field should follow its declared `T`. I kept the plan's rule: a pointer has no declaration of its own, and `auto g = b.f;` or a pointer a generic function returns would have to be traced back to one, while a callback does not keep its argument as a container's `push` does. Spec 7.7 now states both, `tests/run/str_arguments` calls `back.call(s)` and `tests/diagnostics/str_arguments` `got.matches(s)`.
- **Audit round 1, skipped advisories.** The README feature line keeps its link to the literals' rationale page, where the feature's heading is. The note spells the value's type without qualifiers, as `describe_type(from)` and the `to_str()` note's neighbours do. The grid's untested cells (a `String` after `...`, the declared-`T` row for `Utf8`, `Name` and non-lvalues) take the code paths of tested cells. `find_as_str_functions(functions_of(_impls, x))` stays at its three readers, each asking a different question of the result. A file that does not import `std::string` gets spec 3.5's error for a view, as for comparisons and method calls. The index's `item` line of a viewed argument says `effect`, which is exact, as a user's `as_str` may have effects.
- **Audit round 2, made nodes in extract (root fix; replaces round 1's invariant).** Round 2 found that the `(` placement let extract offer `(s)`, an argument list `(t, s)` and, already with main's comparison views, `s ==` and `== s`, since `span` counted the made node's own place, outside its operand. Rounds 1 and 2 were two places for one approximation: a token chosen to stand for "written nowhere". Root: extract cannot tell a made node from a written one. `made_expr` now marks its nodes `Expr::made`; `span` gives a made node only its operands' span, and `find_selected` passes through it to its operands, keeping whether they are used in place. Invariant: a selection matches only written nodes, and a made node adds no text; readers are `span` and `find_selected` alone, while the index still reads the place, which holds no name at a `(` or an operator, as before. `s[i]`'s and `x[a:b]`'s made `Call` and `Member` keep their spans, as their operands span the written `Index`. `tests/project/test_extract.sh` refuses `(name)`, `("a", name)`, `name ==` and `== name`, which it extracted before. Within budget: 40 added code lines and a net of +24 in `src/`; the `as_str()` note's block lost its `MemberLookup` local, asking `impl_in_scope` for the hint as `view_as_str` does.
- **Restarted audit, round 1: no BLOCKING finding.** Two advisories were inaccurate text and are fixed, checked by rereading the diff rather than by another round, as each is a sentence: the rationale said a call ends before the viewed value can change, which `s.append(s)` contradicts, and now says the caller cannot free the value while the call runs; `made_expr`'s doc comment named its nodes as if they were all, and now says "such as". Skipped: an `[[exact]] T` made `Str` gets 7.13's error without the `as_str()` note, as it gets none for `to_str()` either (base); no extract line pins `s[i]` and `x[a:b]`, whose made nodes the reviewer checked by hand; extract's refusal of `name` in `width(name)` names the address the view takes, as for a written `name.as_str()`; the grid cells already listed above.
