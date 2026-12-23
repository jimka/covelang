---
depends-on: [str-literal-comparison]
---

# Comparisons Between String Types — Implementation Plan

## Overview

After plan `str-literal-comparison`, `got == "abc"` works for a `Str got`, but every other mix of std's string types is an error: `s == "abc"` and `s == got` for a `String s`, `got == s`, and anything with a `Utf8`, which has no `Eq` or `Ord` impl at all.[^probes] This plan makes the six comparison operators of `ops::Eq` and `ops::Ord` (`==`, `!=`, `<`, `<=`, `>`, `>=`) work between any two of `Str`, `String`, `Utf8` and a string literal, in either order. Each costs what the hand-written `a.as_str() == b.as_str()` costs, because the checker turns it into exactly that.

One rule does it, read from a trait rather than from a list of types:

1. **std::string gains the trait `AsStr`,** `Str as_str() const`, which marks a *string type*: a type whose `as_str()` is a view of its bytes in O(1). `Str`, `String` and `Utf8` implement it. The compiler knows it by its module and name, as it knows `std::ops`'s traits. `Str::as_str` and `String::as_str` move from the inherent impls into the `AsStr` impls, so each type keeps one `as_str`.
2. **A comparison whose struct operands are all of string types, and are not both of one type with an impl of the comparison's trait, compares `Str` views.** Each operand of a string type other than `Str` becomes the call `x.as_str()` in the AST. The existing rule of spec 8.8 then calls `Str`'s impl and converts the other operand to `Str`, so a literal converts by spec 7.7. `String == String` keeps `String`'s own impls. Every case the rule does not cover keeps today's path and today's message.

The plan changes `src/sema/check_impl.cpp`, `src/sema/check_internal.h`, `src/sema/impls.cpp` and `src/sema/impls.h`, and `lib/std/string.cove` and `lib/std/text/utf8.cove`. It adds `tests/run/string_comparisons/` and rewrites the `strings` function of `tests/diagnostics/struct_operands/`. It updates spec 7.7, 8.8 and 9, `ARCHITECTURE.md`, `docs/std/string.md`, `docs/std/text.md`, `docs/std/ops.md`, the tour, `docs/from-c.md`, `docs/rationale/strings-and-text.md`, `ROADMAP.md`, three ssot files and `docs/api/` (`make api-docs`).

**Budget (hard), in `src/`: at most 50 added code lines and a net of at most +45; at most 95 added lines and a net of at most +85 with comments and blank lines. In `lib/`: at most 45 added lines and a net of at most +35, comments included. A changed line counts as one added and one removed, as the Verification formulas measure.** About 42 added and 3 removed code lines are planned in `src/`.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"An operator trait's operator with a struct operand calls the left struct operand's impl, the other operand converted to it"** (spec 8.8, ssot `bounds-and-operator-traits.md`). The struct is picked in one place, `operator_struct` ([src/sema/check_impl.cpp:83](src/sema/check_impl.cpp#L83)), whose result `binary_type` passes to `struct_operator_type` ([src/sema/check_impl.cpp:764](src/sema/check_impl.cpp#L764)). Its only other reader, `cove_operator` ([src/sema/check_constant.cpp:1192](src/sema/check_constant.cpp#L1192)), asks only whether the operator is a call. A string comparison is still a call, so `cove_operator` does not change. `struct_operator_type` is the only caller that acts on the struct. Its first step is now `compared_struct`, which may replace the struct with `Str` and the operands with views. Every reader after it (`record_operator`, the backend's `binary_text` and `operand_text`, `emit_c.cpp`, `warn_unused_operator`, `unused_imports.cpp`) sees two `Str` operands and a `Str` receiver type, as for `got == "abc"` today. So none of them changes.
2. **"`AsStr` and `ToStr` wait for a generic function that needs them"** (user decision 2026-11-29, ssot `strings.md`, ROADMAP "Strings", spec 9 item 10). This plan adds `AsStr` for the comparison rule, which is no generic function. That is a change to a user decision, so the report raises it, and ssot records it as pending the user's review. `ToStr` still waits.

### The rule reads a trait, not a list of types

A *string type* is `Str` or a type with an impl of `std::string`'s `AsStr`. The compiler finds that impl by its trait's module and name, through `find_as_str_functions`, beside `find_operator_functions` ([src/sema/impls.cpp:416](src/sema/impls.cpp#L416)). The precedent is `std::ops`: `find_operator_trait` and `is_float_trait` ([src/sema/impls.cpp:378](src/sema/impls.cpp#L378)) recognise traits by module and name, and `is_std_str` ([src/sema/check_expr.cpp:94](src/sema/check_expr.cpp#L94)) recognises `Str` as a language item. A user's type gets the comparisons by implementing `string::AsStr`. No std type is named in `src/` apart from `Str`, which spec 7.7 already names.[^why-trait]

### A string operand becomes `x.as_str()` in the AST

`compared_struct` replaces each operand of a string type other than `Str` with a new `Call` node whose callee is a new `Member` node: `.as_str` on the old operand. It then checks the call with `check_expr`, as any written `x.as_str()` is checked: method lookup (spec 3.4), scope (3.5), the receiver by address or copied (`ReceiverKind`), the inline copy, and the impl call recorded. The precedent is `s[i]`, which `index_type` makes into `s.at(i)[0]`, and `x[a:b]`, which `sub_slice_type` makes into `x.slice(a, b)`, both through `made_expr` ([src/sema/check_expr.cpp:2069](src/sema/check_expr.cpp#L2069), [:2131](src/sema/check_expr.cpp#L2131), [:2207](src/sema/check_expr.cpp#L2207)). The generated C is then the C of the hand-written form, character for character, so the cost is equal by construction.[^zero-cost]

The new `Member` and its `Ident` take the operator's place (`expr->loc`). The new `Call` takes the operand's place, so a conversion error or a `#line` points at the operand.[^member-place]

### When the rule applies

`compared_struct(expr, entry, type)`, where `type` is what `operator_struct` picked, makes views only when all three hold:

- the operator compares (`entry.compares`: `==`, `!=`, `<`, `<=`, `>`, `>=`);
- each operand is either not a struct or of a string type;
- the two operands are not of one type that has an impl of the operator's trait.

Otherwise it returns `type` unchanged. When it makes views, it returns `Str`'s type, found in the `AsStr` trait's own module.

| `String s, t`, `Str got`, `Utf8 u, v`, `const char *c`, `P p` (`impl ops::Eq`) | Views | Result |
|---|---|---|
| `s == "abc"`, `"abc" < s`, `u == "abb"` | `s`, `u` | `Str`'s impl; the literal converts (7.7) |
| `s == got`, `got >= s`, `s < u`, `u == got` | `s`, `u` | `Str`'s impl |
| `u == v`, `u < v` | both | `Str`'s impl: `Utf8` has no `Eq` or `Ord` impl |
| `s == t`, `s < t` | none | `String`'s own `equals` and `compare`, as today |
| `got == "abc"`, `got == got` | none | as today |
| `s == c`, `u < 3` | `s`, `u` | the conversion error at `c` or `3` to `Str`, `to_str()`'s note for `c`, the operator note naming the view |
| `p == s` | none: `p` is a struct of no string type | as today: `cannot convert 'struct String' to 'struct P'` |
| `s + got` | none: `+` does not compare | as today: `'+' on 'struct String' needs an impl of 'Add'` |
| `"a" == "b"` | never reached: no struct operand | C's, as today |

A string comparison that passes these tests always ends at `Str`'s impls, which exist, so the only error left is the other operand's conversion.

### The operator note names the view

`struct_operator_type`'s note, written when an operand does not convert, gains `, '<type>' through its 'as_str()'` before ` (spec 8.8)` when `compared_struct` changed the struct. `<type>` is the struct `operator_struct` picked, which is then the viewed operand's type, since the operand that fails to convert is no struct. With `String s` and `const char *c`, `s == c` gives:

```text
main.cove:17:18: error: cannot convert 'const char *' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)
main.cove:17:18: note: a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a string literal converts to 'Str' by itself (spec 7.7)
main.cove:17:15: note: '==' on 'struct Str' calls 'equals' of its impl of 'Eq' from std::ops, which takes two 'struct Str' values, 'struct String' through its 'as_str()' (spec 8.8)
```

`got == c` keeps today's three lines word for word, as no view is made.

### `as_str` moves into the `AsStr` impls

`impl string::AsStr for Str`, `for String` and, in `std::text::utf8`, `for Utf8` each define `inline Str as_str() const`. The inherent `Str::as_str` ([lib/std/string.cove:109](lib/std/string.cove#L109)) and `String::as_str` ([lib/std/string.cove:572](lib/std/string.cove#L572)) are deleted, their bodies and doc comments moved into the impls. Every `x.as_str()` in std, tests and user code keeps working: `x.m()` needs only the impl's module in scope, not the trait's (spec 3.5), and a trait method is found where no inherent one is (3.4). `Utf8`'s own impl hides the `as_str` it promoted from `Str` before (spec 5.2, depth 0 before depth 1).[^move]

`Builder::as_str` stays inherent: a `Builder` is a buffer being written, not one of std's string types.

---

## Public API

`lib/std/string.cove`:

```cove
/** A string type, whose `as_str()` is a view of its bytes in O(1); comparisons between string types compare views. */
trait AsStr {
    Str as_str() const;
}

impl AsStr for Str {
    inline Str as_str() const;      // `return *self;`, moved from `impl Str`
}

impl AsStr for String {
    inline Str as_str() const;      // moved from `impl String`, body unchanged
}
```

`lib/std/text/utf8.cove`:

```cove
import std::string { Str, AsStr };

impl AsStr for Utf8 {
    inline Str as_str() const;      // `return self.bytes;`
}
```

Internal to the compiler:

```cpp
// src/sema/impls.h, after find_operator_functions.
/** The entry of `functions` for std::string's trait `AsStr`, which marks a string type (spec 8.8), or null. */
const TraitFunctions *find_as_str_functions(const TypeFunctions &functions);

// src/sema/check_internal.h, a Checker member beside struct_operator_type.
const SemType *compared_struct(Expr *expr, const OperatorTrait &entry, const SemType *type);
```

---

## Internal Structure

`find_as_str_functions`, after `find_operator_functions` in `src/sema/impls.cpp`:

```cpp
const TraitFunctions *find_as_str_functions(const TypeFunctions &functions) {
    auto is_as_str = [](const TraitFunctions &entry) {
        const Symbol &trait = *entry.impl->trait;

        return trait.name == "AsStr" && trait.module != nullptr && trait.module->name == "std::string";
    };
    auto found = std::ranges::find_if(functions.traits, is_as_str);

    return found != functions.traits.end() ? &*found : nullptr;
}
```

`compared_struct`, after `bounded_operator_type` in `src/sema/check_impl.cpp`:

```cpp
/**
 * The struct a comparison with a struct operand calls (spec 8.8): `Str` when its struct operands are each a `Str` or of
 * a type with an impl of std::string's `AsStr`, and are not both of one type with an impl of its trait, each operand
 * of such a type but `Str` made the call `x.as_str()`; else `type`, which operator_struct picked.
 */
const SemType *Checker::compared_struct(Expr *expr, const OperatorTrait &entry, const SemType *type) {
    auto view = [this](const Expr *operand) {
        const SemType *own = _types.without_quals(operand->sem);

        return is_std_str(own) ? nullptr : find_as_str_functions(functions_of(_impls, own));
    };
    auto string = [&](const Expr *operand) {
        const SemType *own = _types.without_quals(operand->sem);

        return operator_struct(own, nullptr) == nullptr || is_std_str(own) || view(operand) != nullptr;
    };
    bool own_impl = _types.without_quals(expr->lhs->sem) == _types.without_quals(expr->rhs->sem) &&
                    find_operator_functions(functions_of(_impls, type), entry.trait) != nullptr;

    if (!entry.compares || own_impl || !string(expr->lhs) || !string(expr->rhs)) {
        return type;
    }

    const SemType *str = type;

    // Made at the operator, so no name of the operand shares the member's place (index accesses, spec 8.8).
    for (Expr **operand : {&expr->lhs, &expr->rhs}) {
        if (const TraitFunctions *found = view(*operand); found != nullptr) {
            str = owner_type(_types, *found->impl->trait->module->scope.find_own("Str"));
            Expr *member = made_expr(ExprKind::Member, expr->loc);
            member->op = ".";
            member->lhs = *operand;
            member->member = Ident{"as_str", expr->loc};
            *operand = made_expr(ExprKind::Call, member->lhs->loc);
            (*operand)->lhs = member;
            check_expr(*operand);
        }
    }

    return str;
}
```

When no operand is viewed, `type` is already `Str` (an operand of a string type that needs no view is a `Str`), so `str = type` is right. `operator_struct(own, nullptr)` is the existing "is it a struct" test.

`struct_operator_type`, its new first lines and its note:

```cpp
    const SemType *picked = type;
    type = compared_struct(expr, entry, type);
    // … the existing impl lookup and conversion loop, with `type` …
    std::string view = type != picked ? ", '" + describe_type(picked) + "' through its 'as_str()'" : "";
    // the note's last piece becomes: "' values" + view + " (spec 8.8)"
```

A view's call that fails, such as one whose impl is out of scope, reports 3.5's error and has the unknown type. `convert_value` judges no operand of the unknown type, so nothing more is reported.

---

## Ordered Implementation Steps

1. **Tests first.** Create `tests/run/string_comparisons/main.cove` and `expected.txt` from _Expected Behaviour_. In `tests/diagnostics/struct_operands/main.cove`, replace the `strings` function and the file's opening comment as _Expected Behaviour_ shows. Check: `build/release/cove emit` on the run test reports errors today at the `String` and `Utf8` lines.
2. **`lib/std/string.cove`.** Before the doc comment of `view` (line 79), after `struct String` and its `static_assert`s, add `trait AsStr` with a doc comment in `docs/conventions.md`'s trait layout, as `ops::Eq` has: summary, then `Example:` showing `bool quits(String line) { return line == "quit"; }`, then `See:`; its `as_str` declaration gets `Returns:` and `Cost:` ("O(1): an impl reads what the value holds and scans nothing"). Move `Str::as_str` (lines 100–111, doc comment included) out of `impl Str` into a new `impl AsStr for Str` after `impl ops::Eq for Str` (ends line 464). Move `String::as_str` (lines 563–574) out of `impl String` into a new `impl AsStr for String` after `impl ops::Ord for String`. Check: `grep -n 'Str as_str() const' lib/std/string.cove` gives four lines: the trait's, the two impls' and `Builder`'s.
3. **`lib/std/text/utf8.cove`.** Change line 29 to `import std::string { Str, AsStr };`. After `struct Utf8` (line 43), add `impl AsStr for Utf8 { inline Str as_str() const { return self.bytes; } }`, laid out over lines as the repo's other impls are. The function adds nothing to its trait's doc, so it has none. Add to `Utf8`'s doc comment: "`==`, `<` and the other comparisons compare its bytes, with another `Utf8`, a `Str`, a `String` or a literal (spec 8.8)."
4. **`src/sema/impls.h`, `src/sema/impls.cpp`.** Declare `find_as_str_functions` after `find_operator_functions` (impls.h line 265) and define it after `find_operator_functions` (impls.cpp line 425), as _Internal Structure_ shows.
5. **`src/sema/check_internal.h`.** Declare `compared_struct` after `struct_operator_type` (line 669).
6. **`src/sema/check_impl.cpp`.** Add `compared_struct` before `struct_operator_type` (line 760). In `struct_operator_type`, add `picked` and the `compared_struct` call before the impl lookup, and the `view` suffix in the note, as _Internal Structure_ shows. Rewrite its doc comment: "An operator trait's operator with an operand of the struct `type`, which operator_struct picks and compared_struct makes `Str` for a comparison of string types: an impl of the trait must apply to it (O3), and each other operand converts to it as if by assignment (spec 7.7, 8.8)."
7. **`src/sema/check_expr.cpp`.** Extend `made_expr`'s doc comment (line 2069): "… the `s.at(i)` a slice's `s[i]` is made into (spec 7.14), and the `x.as_str()` a string operand of a comparison is (8.8)." No code changes here.
8. **Build and run the targeted tests.** `make PROFILE=release`, then `make test ONLY='run/string_comparisons run/str_literals diagnostics/struct_operands diagnostics/incompatible_conversions std?debug'`. Write `tests/diagnostics/struct_operands/expected.txt` from the run after checking each line against _Expected Behaviour_; only the `strings` lines and the line numbers after them change.
9. **Zero-cost check.** In a scratch directory, `cove emit` the file of _Verification_ and compare the two functions' bodies.
10. **API reference.** `make PROFILE=release api-docs`.
11. **Spec.** As _Documentation Impact_ says: `docs/spec/8-generics.md` (line 467 and 471), `docs/spec/7-7-string-literals-as-str.md` (line 32 and the table at line 53), `docs/spec/9-open-questions.md` (item 10).
12. **User docs.** `docs/std/string.md`, `docs/std/text.md`, `docs/std/ops.md`, `docs/tour.md`, `docs/from-c.md`, `docs/rationale/strings-and-text.md` and `ROADMAP.md`, as _Documentation Impact_ says. Write the prose by `WRITING.md`; run `python3 tools/docs/prose_check.py` on each changed page.
13. **`ARCHITECTURE.md`** (item 4, the type checker). After "`find_operator_functions` a type's entry of one" add ", `find_as_str_functions` its entry of std::string's `AsStr`". After "to `struct_operator_type` (O3)," add "which first asks `compared_struct` whether a comparison of string types compares `Str`s, making each other string operand the call `x.as_str()` (`made_expr`), then".
14. **ssot.** As _Documentation Impact_ says: `.agents/ssot/bounds-and-operator-traits.md`, `.agents/ssot/strings.md`, `.agents/ssot/string-literals-as-str.md` and their lines in `.agents/ssot/README.md`.
15. **Last checks.** `make lint`; `make test ONLY='docs/spec/7-7-string-literals-as-str.md site api-docs api/examples project/test_vscode'` and the step 8 set again; then one full `make test`. The orchestrator runs the stack's `make test-checked`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` (comment only) |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `docs/api/` (written by `make api-docs`) |
| Create | `tests/run/string_comparisons/main.cove` |
| Create | `tests/run/string_comparisons/expected.txt` |
| Modify | `tests/diagnostics/struct_operands/main.cove` |
| Modify | `tests/diagnostics/struct_operands/expected.txt` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/spec/7-7-string-literals-as-str.md` |
| Modify | `docs/spec/9-open-questions.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/std/ops.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale/strings-and-text.md` |
| Modify | `ROADMAP.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/string-literals-as-str.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Grid

Rows are the left operand, columns the right one, for every comparison operator. "view" means both sides compare as `Str` through `Str`'s impl, with `as_str()` called on each `String` or `Utf8`; "own" means the type's own impl.

| left \ right | `Str` | `String` | `Utf8` | literal | `const char *` | struct `P` (`Eq`, `Ord`) |
|---|---|---|---|---|---|---|
| `Str` | own (today) | view | view | view (today) | conversion error + `to_str()` note (today) | conversion error to `Str` (today) |
| `String` | view | own (today) | view | view | conversion error to `Str` + `to_str()` note + note naming the view | conversion error to `String` (today) |
| `Utf8` | view | view | view | view | as `String`'s, the note naming `struct Utf8` | `needs an impl of 'Eq'` on `Utf8` (today) |
| literal | view (today) | view | view | C's (today) | C's (today) | conversion error to `P` (today) |

`u == p` with `Utf8 u` keeps the existing rule, as `p` is a struct of no string type: `operator_struct` picks `Utf8`, which has no `Eq` impl, so `'==' on 'struct Utf8' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)`. `p == u` converts `u` to `P`, an error. `+`, `-`, `*` and `/` keep today's behaviour for every cell. A generic body is checked once, so a comparison of a concrete `String` with a literal there makes its view once and every copy prints it; `a == "abc"` with `T a` stays the existing `both operands of '==' must have type 'T'`.

### `tests/run/string_comparisons/main.cove` (unit-testable)

```cove
// Comparisons between std's string types and string literals, in either order, compare their `Str` views, and two
// values of one type with an impl of the comparison's trait call that impl (spec 7.7, 8.8).
import std::io;
import std::string { Str, String };
import std::text::utf8;

/** A `String` that is no lvalue: its view is taken of a copy. */
static String named(Str text) {
    String s, Error e = String::from(text);
    (void)e.failed();

    return s;
}

/** A string comparison in a generic body makes its view once, for every copy (spec 8.4, 8.8). */
static int matches<T>(T value, String s) {
    (void)value;

    return s == "abd";
}

int main() {
    Str got = "abc";
    String s, Error e = String::from("abd");
    String t, Error f = String::from("abc");
    utf8::Utf8 u, bool ok = utf8::validate("abb");
    const String *pt = &t;
    bool flag = true;
    defer s.free();
    defer t.free();

    io::printf("made %d\n", !e.failed() && !f.failed() && ok);
    io::printf("String Str %d %d %d %d %d %d\n", s == got, s != got, s < got, s <= got, s > got, s >= got);
    io::printf("Str String %d %d %d %d %d %d\n", got == s, got != s, got < s, got <= s, got > s, got >= s);
    io::printf("String Utf8 %d %d %d %d %d %d\n", s == u, s != u, s < u, s <= u, s > u, s >= u);
    io::printf("Utf8 String %d %d %d %d %d %d\n", u == s, u != s, u < s, u <= s, u > s, u >= s);
    io::printf("Str Utf8 %d %d %d %d %d %d\n", got == u, got != u, got < u, got <= u, got > u, got >= u);
    io::printf("Utf8 Str %d %d %d %d %d %d\n", u == got, u != got, u < got, u <= got, u > got, u >= got);
    io::printf("String lit %d %d %d %d %d %d\n", s == "abc", s != "abc", s < "abc", s <= "abc", s > "abc", s >= "abc");
    io::printf("lit String %d %d %d %d %d %d\n", "abc" == s, "abc" != s, "abc" < s, "abc" <= s, "abc" > s, "abc" >= s);
    io::printf("Utf8 lit %d %d %d %d %d %d\n", u == "abb", u != "abb", u < "abb", u <= "abb", u > "abb", u >= "abb");
    io::printf("lit Utf8 %d %d %d %d %d %d\n", "abb" == u, "abb" != u, "abb" < u, "abb" <= u, "abb" > u, "abb" >= u);
    io::printf("Utf8 Utf8 %d %d %d %d %d %d\n", u == u, u != u, u < u, u <= u, u > u, u >= u);
    io::printf("String String %d %d %d %d %d %d\n", s == t, s != t, s < t, s <= t, s > t, s >= t);
    io::printf("equal %d %d %d\n", t == got, got == t, *pt == "abc");
    io::printf("forms %d %d %d\n", named("abc") == got, s == (flag ? "abd" : "xyz"), s.as_str() == "abd");
    io::printf("generic %d\n", matches<int>(1, s) + matches<double>(2.0, s));

    return 0;
}
```

The implementer may adjust the setup lines to the language (destructuring and `defer` order) without changing a comparison. `expected.txt`, with `s` = "abd", `got` = "abc", `u` = "abb", `t` = "abc", each line giving `==`, `!=`, `<`, `<=`, `>`, `>=`:

```text
made 1
String Str 0 1 0 0 1 1
Str String 0 1 1 1 0 0
String Utf8 0 1 0 0 1 1
Utf8 String 0 1 1 1 0 0
Str Utf8 0 1 0 0 1 1
Utf8 Str 0 1 1 1 0 0
String lit 0 1 0 0 1 1
lit String 0 1 1 1 0 0
Utf8 lit 1 0 0 1 0 1
lit Utf8 1 0 0 1 0 1
Utf8 Utf8 1 0 0 1 0 1
String String 0 1 0 0 1 1
equal 1 1 1
forms 1 1 1
generic 2
```

`tests/run.sh` compiles the generated C with `-pedantic-errors -Werror` and the strict warnings, which checks every lowering: a view of an lvalue (`&s`), of a dereference (`*pt`), of a temporary (`named(…)`, copied into a one-element array), and a view beside a converted literal and a `?:`.

### `tests/diagnostics/struct_operands` (unit-testable)

The opening comment gains, after "as if by assignment": "; a comparison of string types compares their `Str` views". The `strings` function becomes:

```cove
int strings(Str got, String s, const char *c, Utf8 u, P p) {
    int n = s == c;
    n += got == c;
    n += u < 3;
    n += p == s;
    n += s + got;
    n += got + "abc";

    return n;
}
```

"op note" stands for `note: '<op>' on 'struct <T>' calls '<method>' of its impl of '<Trait>' from std::ops, which takes two 'struct <T>' values<view> (spec 8.8)` at the operator.

| Source | Diagnostics, in order |
|---|---|
| `s == c` | at `c`: `error: cannot convert 'const char *' to 'struct Str': …`; at `c`: the `to_str()` note; op note with `Str`, `equals`, `Eq`, view `, 'struct String' through its 'as_str()'` |
| `got == c` | unchanged: the same error and `to_str()` note; op note with `Str` and no view |
| `u < 3` | at `3`: `error: cannot convert 'int' to 'struct Str': …`; op note with `<`, `Str`, `compare`, `Ord`, view `, 'struct Utf8' through its 'as_str()'` |
| `p == s` | at `s`: `error: cannot convert 'struct String' to 'struct P': …`; op note with `P` and no view |
| `s + got` | at `+`: `error: '+' on 'struct String' needs an impl of 'Add' from std::ops that applies to it (spec 8.8)` |
| `got + "abc"` | unchanged: `'+' on 'struct Str' needs an impl of 'Add' …` |

The `operands` function's diagnostics keep their text; only their line numbers move.

### Unchanged

- `tests/run/str_literals` and `tests/diagnostics/incompatible_conversions` print as before.
- Every `x.as_str()` in `lib/` and `tests/std` compiles as before; std's runs pass.
- `String == String` and `String < String` call `String`'s own impls; the `String` `compare` stays the masked word compare.

---

## Verification

- Test first: step 1's run test fails to compile before step 2, and both tests pass after step 8.
- `make` and `make lint` pass.
- `grep -n 'find_as_str_functions(' src/sema/*.cpp` finds the definition and the call in `compared_struct`; `grep -rn '"AsStr"' src/` finds one line, in `impls.cpp`; `grep -rn '"String"\|"Utf8"' src/sema/check_impl.cpp src/sema/impls.cpp` finds nothing.
- Zero cost: in a scratch directory, `build/release/cove emit` on

    ```cove
    import std::string { Str, String };

    int written(String s) {
        return s.as_str() == "hi";
    }

    int compared(String s) {
        return s == "hi";
    }
    ```

    writes two functions whose bodies are the same line: `return std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__std__string__AsStr__as_str__inline__(&s) }, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });`.
- The targeted checks of step 8, those of step 15 and one full `make test` pass.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 50;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 45;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 95, and `git diff --shortstat <base> -- src/` shows at most 85 more insertions than deletions;
    - `lib/`: `git diff <base> -- lib/ | grep -c '^+[^+]'` prints at most 45, and `git diff --shortstat <base> -- lib/` at most 35 more insertions than deletions.

---

## Documentation Impact

`make api-docs` rewrites `docs/api/std/string.md` and `docs/api/std/text/utf8.md`: `AsStr` appears, and the two `as_str` entries move under its impls. No hand-written page links to their old anchors (`grep -rn 'Str\.as_str\|String\.as_str' docs --include=*.md | grep -v docs/api` finds nothing). README's feature list does not change: it names no comparison. `docs/conventions.md` does not change: its `as_` naming rule holds. Write every change by `WRITING.md`; the spec states the rule, the others link to it.

- **Spec 8.8**, line 467: "The compiler knows these traits by their module and name" becomes "The compiler knows these traits, and `std::string`'s `AsStr` (below), by their module and name". In **Operands** (line 471), after the sentence ending "`p == 3` for a struct `p`.", add: "A *string type* is `Str` or a type with an impl of `std::string`'s trait `AsStr`, `Str as_str() const`, whose `as_str()` is a view of its bytes; `Str`, `String` and `std::text::utf8`'s `Utf8` implement it. A comparison (`==`, `!=`, `<`, `<=`, `>`, `>=`) whose struct operands are each of a string type, and are not both of one type with an impl of its trait, compares `Str`s: each operand of a string type other than `Str` becomes `x.as_str()`, a method call as 3.4 finds it, and the rule above calls `Str`'s impl. With `String s, t`, `Str got`, `Utf8 u` and `const char *c`: `s == "abc"`, `"abc" < s`, `s == got`, `got >= s`, `u == "abc"` and `u < u` compare views; `s == t` and `s < t` call `String`'s own impls; `s == c` is the conversion error at `c`, whose note names `to_str()` (7.7); `p == s`, for a struct `p` of another type, and `s + got` keep the rule above."
- **Spec 7.7**, line 32: after "an operand beside a `Str` of an operator of 8.8's table, whose impl takes two `Str` (8.8);" add "an operand beside a value of a string type in a comparison, which compares as its `Str` view (8.8);". Lowering table, after the `n = got == "hi";` row: `| n = s == "hi"; with String s | n = std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__std__string__AsStr__as_str__inline__(&s) }, &(struct std__string__Str){ "hi", sizeof("hi") - 1 }); |`, with the code in backticks as the neighbouring rows have it.
- **Spec 9**, item 10: "add `std::string`'s `AsStr` and `ToStr` traits if no generic has brought them yet" becomes "add `std::string`'s `ToStr` trait if no generic has brought it yet; `AsStr` exists, for comparisons of string types (8.8)". Keep the rest.
- **`docs/std/string.md`** (lines 64–68): replace "A literal beside a `Str` becomes one, `got == "quit"` (spec 7.7)." with "Comparisons between string types, the types with an impl of `string::AsStr`, `Str`, `String` and `std::text::utf8`'s `Utf8`, and between one and a literal, compare their views in either order: `line == "quit"` with a `String line`, `got < s`, `"quit" == got` (spec 8.8). Each costs what `a.as_str() == b.as_str()` costs, as it compiles to it." Keep the sentence on `<` ordering two `String`s, and add after it: "Two `String`s compare through `String`'s own impls; any other pair through `Str`'s." In the list of const methods (line 84), "`as_str()` of `String`" stays true.
- **`docs/std/text.md`**, after the bullet "A literal never becomes a `Utf8` by itself" (line 52): "- `==`, `<` and the other comparisons compare a `Utf8`'s bytes with another `Utf8`, a `Str`, a `String` or a literal, through its `as_str()` ([spec 8.8](../spec/8-generics.md#88-operator-traits)); for valid UTF-8, byte order is code point order."
- **`docs/std/ops.md`** (the bullet at lines 61–64): after "converts the literal.", add "A comparison of std's string types, or of one and a literal, compares their `Str` views, as `s == "quit"` with a `String s` does ([std::string](string.md))."
- **`docs/tour.md`** (line 603): ", and beside a `Str` in a comparison, `line == "quit"`" becomes ", and in a comparison with a `Str`, `String` or `Utf8`, `line == "quit"`". "Two `String`s order with `<`, by their bytes." becomes "Comparisons work between any two string types, `s < got`, by their bytes."
- **`docs/from-c.md`** (line 236): "`s == "quit"` on a `Str`" becomes "`s == "quit"` on a `Str` or `String`".
- **`docs/rationale/strings-and-text.md`**: in **Why**, add a paragraph: "Comparisons work between any two string types and literals, in either order, by one rule: a type with an impl of `AsStr` is a string type, and a comparison of string types compares the `Str`s their `as_str()` gives (spec 8.8). `s == "quit"` compiles to the C of `s.as_str() == "quit"`, so it costs a view and `Str`'s compare, nothing more. Two `String`s keep `String`'s own `compare`, which reads words with masks." Under **Not chosen**, add: "- `impl Eq<Str> for String` and an impl per pair of types, as Rust's `PartialEq<str> for String`: Cove's traits take type parameters but a type implements a trait once whatever its arguments (user decision, 2026-12-20), and the pairs grow as the square of the string types."[^rejected] and "- Converting a `String` to `Str` wherever a `Str` is wanted, as Rust's deref coercion does: a hidden conversion in every call, which std's names-by-cost rule keeps visible as `as_str()`."
- **`ROADMAP.md`**, Strings: line 197, "apart from `AsStr` and `ToStr`, which wait for a generic that needs them" becomes "apart from `ToStr`, which waits for a generic that needs it; `AsStr` came with comparisons between string types (plan `string-comparisons`)". In the `AsStr` bullet (line 206), add after its first sentence: "`AsStr` exists since plan `string-comparisons` (2026-12-23): comparisons between string types read it (spec 8.8); `Str`, `String` and `Utf8` implement it."
- **`.agents/ssot/bounds-and-operator-traits.md`**: in Details, add: "**Comparisons of string types (plan `string-comparisons`, 2026-12-23, pending the user's review):** a comparison whose struct operands are each `Str` or of a type with an impl of std::string's `AsStr`, and not both of one type with an impl of its trait, compares `Str`s: `compared_struct` makes each such operand but a `Str` the call `x.as_str()` with `made_expr`, at the operator's place, and `struct_operator_type` then calls `Str`'s impl; the operator note adds `'<type>' through its 'as_str()'`; `String == String` keeps `String`'s impls; `+` to `/` are not affected." Add "string types compare as `Str` views" to the summary line and the README index line.
- **`.agents/ssot/strings.md`**: after the 2026-11-29 decision, add: "`AsStr` added by plan `string-comparisons` (2026-12-23, pending the user's review, as it comes before a generic needs it): `trait AsStr { Str as_str() const; }` in std::string, implemented by `Str`, `String` and `Utf8`, whose `as_str` moved from the inherent impls into it; comparisons between string types read it (spec 8.8); `Builder` does not implement it; `ToStr` still waits." In the summary line and the README index line, "`AsStr` and `ToStr` wait for a generic" becomes "`AsStr` marks the string types, which compare with each other and literals; `ToStr` waits for a generic".
- **`.agents/ssot/string-literals-as-str.md`**: in Plan choices, replace "`String == "x"` stays an error, the conversion error at the literal, since a literal converts only to `Str`." with "`String == "x"` compares `s.as_str()` with the literal, by plan `string-comparisons` (2026-12-23); the literal still converts only to `Str`."

---

## Potential Challenges

- **The index and the new nodes.** `callee` in `src/sema/index.cpp` (line 1919) records a method call's name only where the source spells it, else at a `[` it spells; at the operator neither holds, so the view's call records nothing, as an operator records nothing. `lists` skips a call with no `close`. Nothing in the index changes; `project/test_vscode` and `project/test_query` confirm it.
- **A view's impl out of scope.** A module that has a `String` value but cannot call its `as_str()` gets 3.5's error from the method lookup, at the operator, naming the import. That is exact: the comparison calls `as_str()`. No test is added for it.
- **A user type with an inherent `as_str` beside its `AsStr` impl.** `x.as_str()` finds the inherent one (spec 3.4). If it does not return `Str`, the conversion loop reports `cannot convert '<its type>' to 'struct Str'` with the operator note. That is the rule as the spec words it: "`x.as_str()`, a method call as 3.4 finds it".
- **Moving `as_str` renames its C function** to `std__string__String__std__string__AsStr__as_str` and the like. No hand-written file names the old C names (only build outputs do), and the debugger reads fields, not functions.
- **`std::text::utf8` importing `AsStr`.** It already imports `std::string { Str }`; the list gains a name, and `export { uint32_t, size_t, Str }` stays: importers use the impl, which needs no name.

---

## Critical Files

- [src/sema/check_impl.cpp:764](src/sema/check_impl.cpp#L764), `struct_operator_type`, and `record_operator` after it: what changes and how operands are passed.
- [src/sema/check_impl.cpp:83](src/sema/check_impl.cpp#L83), `operator_struct`: the struct pick `compared_struct` refines.
- [src/sema/check_expr.cpp:2198](src/sema/check_expr.cpp#L2198) to 2216, `index_type`'s `s[i]`, and [:2131](src/sema/check_expr.cpp#L2131), `sub_slice_type`'s call: the precedent for making a method call with `made_expr`.
- [src/sema/impls.cpp:378](src/sema/impls.cpp#L378) to 425: `find_operator_trait`, `is_float_trait`, `find_operator_functions`, the precedent for recognising a trait by module and name.
- [src/sema/check_expr.cpp:94](src/sema/check_expr.cpp#L94), `is_std_str`.
- [lib/std/string.cove:96](lib/std/string.cove#L96) to 464 (`impl Str`, its `Ord` and `Eq` impls) and 563–574, 799–860 (`String::as_str`, its `Eq` and `Ord` impls).
- `tests/diagnostics/struct_operands/` and `tests/run/str_literals/`: the tests of plan `str-literal-comparison`, which this plan extends.
- `docs/spec/8-generics.md` 8.8, `docs/spec/7-7-string-literals-as-str.md`, `plans/implemented/str-literal-comparison.md`.

---

## Non-Goals

- **`ToStr`** and comparisons with C strings: `s == c` stays an error, now naming `to_str()`. A C string has no stored length, and its view needs `strlen`, which std keeps visible (ROADMAP, Strings).
- **`Builder` as a string type**: it is a buffer being built, compared through `b.as_str()`.
- **`+` between strings**, or any operator other than the six comparisons: no std string type has `Add`.
- **Rewriting `x.as_str() == y` or `x.as_str().equals("…")` in `lib/`, tests and docs** to the short form: both stay valid and cost the same.
- **A literal beside a literal**: `"a" == "b"` stays C's pointer comparison, which has no struct operand.

---

## Notes

[^probes]: Probes on `build/release/cove` of `feature/std-net-poll` (9ac3c8ec), `cove check` of one file: `s == "abc"` gave `cannot convert 'char *' to 'struct String'` with the operator note; `s == got`, `cannot convert 'struct Str' to 'struct String'`; `got == s`, `cannot convert 'struct String' to 'struct Str'`; `u == u`, `'==' on 'struct Utf8' needs an impl of 'Eq' from std::ops that applies to it`. A user trait impl's `as_str` on a struct composing `Str` was called by `w.as_str()` instead of the promoted `Str::as_str` (`main__W__main__View__as_str(&w)`), and the hand-written `s.as_str() == "abc"` emitted `std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__as_str__inline__(&s) }, &(struct std__string__Str){ "abc", sizeof("abc") - 1 })`.

[^budget]: `src/` code lines: `find_as_str_functions` 7 and its declaration 1, `compared_struct`'s declaration 1, `compared_struct` about 28, `struct_operator_type` 3 added and 2 changed (the note's last line and its concatenation). About 42 added and 3 removed. With doc comments and blank lines, about 70 added. `lib/`: the trait about 20 lines with its doc comment, three impl heads and closing braces about 12, the `Utf8` impl body 3, its doc line 1; the moved functions count as removed and added in place, about 24 lines each way.

[^why-trait]: The trait is the information the rule needs: which types have a view, and that the view is cheap. Spec 7.7 already makes `Str` a language item, so the rule's target needs no new knowledge. A list of std's string types in the compiler would name `String` and `Utf8`, which no spec rule names, and would leave user string types out. Recognising any method named `as_str` without a trait has no precedent and states no contract. `std::string` is found only in the system directory (spec 2.6), so no user module can define the trait the compiler recognises, as with `std::ops`.

[^zero-cost]: The view is the node a written `x.as_str()` produces, checked by the same code, so the backend prints the same C. In plan `str-literal-comparison`, clang 20 at `-O2` folded `Str`'s `equals` of two known views to a constant, as the impl functions are `inline`. `String`'s `as_str` is `inline` too, with its one `__builtin_expect` branch, which the hand-written form has as well. No copy of the string's bytes and no allocation happens; the view's 16-byte `Str` lives in a one-element array on the stack, as for the hand-written form.

[^member-place]: `accesses` in `src/sema/index.cpp` (line 1398) marks a call's callee by the place of its member name before it marks the names that are read, keeping the first mark per place. A member placed at the operand would take the operand's place, so the index would record the operand `s` with the callee's access instead of a read. The operator's place holds no name. The `s[i]` precedent places its `at` at the `[` for the same reason.

[^move]: Keeping the inherent `as_str` and adding a trait impl that forwards to it would give each type two functions named `as_str`, with the inherent one hiding the trait's for every `x.as_str()` (spec 3.4). Moving keeps one function per type, which the comparison, a written `x.as_str()` and a future generic bounded by `AsStr` all call.

[^rejected]: Trait type parameters on `ops::Eq` and `ops::Ord` would also change the operator traits' declarations, which spec 8.8 fixes, and need a resolution step choosing an impl by the right operand's type. Extending plan `str-literal-comparison`'s conversion rule, "the other operand converts to the struct as if by assignment", cannot reach `String == Str`: no conversion from `String` to `Str` exists, and adding one for operands only would be a special case of `String`.

---

## Implementation Notes

- **Spec 9 item 10 is NOTES.md's item 10.** `docs/spec/9-open-questions.md` has no item on `AsStr`; the plan's item 10, "add `std::string`'s `AsStr` and `ToStr` traits if no generic has brought them yet", is item 10 of NOTES.md's "What is left" (type inference). It was narrowed there as the plan words it, to `ToStr` alone, and spec 9 is unchanged.
- **`impl AsStr for Str` stands before `impl Str`,** not after `impl ops::Eq for Str` as step 2 says, so `Str::as_str` and its doc comment stay where they were and only the impl head and the two-line comment on `memcmp` move. The plan's lib budget could not hold both moves with their doc comments.
- **The run test imports `std::error { Error }`,** which its setup lines need (the plan allows adjusting them); no comparison changed.
- **No `See:` in `AsStr`'s doc comment.** `ops::Eq` and `ops::Ord`, the precedent step 2 names, have none; the summary cites spec 8.8. Its `Example:` shows an impl for a user's `Name`, not step 2's `quits` call site, since `docs/conventions.md` says a trait's example shows a short impl (audit round 1).
- **Size:** in `src/`, 46 added and 2 removed code lines, a net of +44 (limits 50 and +45), audit round 1's scope check and question 4's binding included; 68 added lines in all, 79 insertions against 6 deletions, a net of +73 (limits 95 and +85). In `lib/`, 58 added lines and 62 insertions against 19 deletions, a net of +43: **over the limits of 45 and +35** by 13 and 8. The plan's own estimate (its note on the budget: trait about 20, impl heads 12, the `Utf8` impl 3 and its doc line 1, and 24 moved lines) already came to about 60. All of the overrun is doc comments the conventions require: `AsStr`'s, whose `Example:` shows a short impl as a trait's must (audit round 1), its function's `Returns:` and `Cost:`, and `String::as_str`'s, which moves with the function because it states what the trait's cannot (the view is valid until the string grows, shrinks, is moved or freed; the cost of `data()` and `len()`). Code lines in `lib/` are under the plan's figures.
- **Zero cost, checked:** `cove emit` of _Verification_'s file gives `written` and `compared` the same body, `return std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__std__string__AsStr__as_str__inline__(&s) }, &(struct std__string__Str){ "hi", sizeof("hi") - 1 });`.
- **The plan's questions.** Adding `AsStr` now, for the comparison rule rather than for a generic, and including `Utf8` are user decisions (2026-12-23), recorded in ssot `strings.md`, ROADMAP "Strings" and NOTES.md. The third, that `u == p` with a `Utf8 u` and a struct `p` of no string type keeps the existing rule and its message, `'==' on 'struct Utf8' needs an impl of 'Eq' from std::ops that applies to it`, stands as the plan recommends, pending the user's review.
- **Audit round 1 fix: a view needs its `AsStr` impl in scope.** `compared_struct` found the impl with `find_as_str_functions`, which ignores scope, then made the by-name call `x.as_str()`, which 3.4 and 3.5 resolve in scope. Out of scope, the call fell through to the `as_str()` promoted from a composed `Str` with no diagnostic (a user's `Name` composing a `Str` compared the field's bytes, not its view), or reported a member the user never wrote. Invariant: the impl that makes an operand a string type is the one its view calls; `compared_struct` now asks `impl_in_scope` for the impl's module before making the view, as `index_type` does before `s.at(i)`, and reports `'<op>' on '<type>' compares its 'as_str()'` with `out_of_scope_hint`, the comparison then unknown, which `struct_operator_type` returns without a second error. An inherent `as_str` or a second trait's still changed which function the view called; question 4's fix, below, binds the view to the impl's function. Readers of the rule: `compared_struct` alone; spec 8.8 states the requirement. `tests/diagnostics/string_view_scope` pins it. The `string` and `view` lambdas became `own`, `as_str` and `string`, `Str` counting through its own `AsStr` impl, and `type` itself becomes `Str`'s type in place of a local, which kept the code within the budget.
- **Audit round 1 fix: the rule's own-impl branch and a user's string type, tested.** `tests/run/string_comparisons` gains `names.cove`, a `Name` with `AsStr` and an `Eq` that finds every two names equal, so `a == b` printing 1 beside `a == "xyz"` printing 0 shows which path ran, and `a < b`, with no `Ord`, compares views.
- **Audit round 2 fix: ARCHITECTURE.md names the scope check** in the type checker's paragraph, beside `compared_struct`, as it names `s[i]`'s.
- **Audit round 1 fix: `std::text::utf8`'s module example** kept its `import std::string { Str };`, which the import change had reached too.
- **Question 4, fixed at the coordinator's word (2026-12-23): a view calls its `AsStr` impl's function.** The view was a by-name `x.as_str()` that 3.4 resolved, so an inherent `as_str` replaced the impl's, and a second trait in scope with an `as_str` gave 3.4's ambiguity error about a call the user never wrote. Invariant: the impl that makes an operand a string type is the one its view calls. `compared_struct` now sets the made call's `Expr::method` to that impl's `as_str` before `check_expr`, and `member_call_type` takes a call whose `method` is set as that method, with no lookup, so the call keeps everything `check_expr` records for a method call: the receiver, the impl call, the exported inline copy (the zero-cost check still prints the hand-written form's line) and mocks. Readers of `Expr::method` before checking: none, as only `method_call_type` set it. `Str`'s type is now the view call's result, which the trait fixes as `Str`, in place of a lookup in std::string's scope. The scope check stays, now only reporting: the bound call is right either way, so it returns no unknown and `struct_operator_type` lost its early return. Spec 8.8, ARCHITECTURE.md and ssot say so; `tests/run/string_comparisons/names.cove` gives `Name` an inherent `as_str` returning "zzz", which the comparisons never call.
- **The operators across std (user decision, 2026-12-23), a commit of its own after the feature's.** `lib/std` (`path`, `fs`, `cli`, `fmt`), `tests/std/source` and the documents' examples (`docs/std/cli.md`, `docs/std/fs.md`, `docs/from-c.md`) write `a == b` and `a != b` for comparisons between `Str`, `String`, `Utf8` and literals in place of `a.equals(b)`, `a.as_str().equals(b)` and `x.as_str() == y`, and `docs/conventions.md` gains the rule. Left alone: the impls' own `equals` and `compare`, the tests that test those methods (`string_test`'s `views_compare_and_slice`, `const_views_and_strings`, `a_zero_str_through_every_str_method`, the inherent-method test), `Builder`'s views (`b.as_str() == …`, a `Builder` being no string type), and `test.cove`'s `same_bytes`, which its doc comment keeps apart from `Str`'s `equals` because a test may mock that, and `==` calls it. A `String *` compares through `*out == "."`, as operators do not auto-deref. The generated C keeps its kind: `Str`'s `ops::Eq` impl, inline, by address where the method took a value, and the same one-element array for a value that is no lvalue. 8 lines changed in `lib/`, 19 in `tests/std/source` and 5 in the documents, and 3 added to `docs/conventions.md`; none count against the plan's budget.
- **`tests/project/test_std_string.sh` names `as_str` by its trait** (found by the stack's `make test-checked`, 2026-12-23): `String::as_str`, now the function of String's `AsStr` impl, is emitted as `std__string__String__std__string__AsStr__as_str__inline__`, so the check of String's inline copies looks for that name; the targeted checks of the run had not included this project test.
