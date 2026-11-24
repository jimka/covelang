# Const Methods — Implementation Plan

## Overview

A method declared with `const` after its parameter list is a **const method**: its generated `self` has type `const Self *` instead of `Self *`, so it can be called on a `const` value. This resolves the spec section 9 open question "Const self" for `const` receivers; the `volatile` and `_Atomic` receivers and qualified type arguments that item also names become known gaps.

```cove
impl Vec {
    int len() const { return self.n; }     // int main__Vec__len([[maybe_unused]] const struct main__Vec *self)
    void grow() { self.n++; }
}

const Vec c = { 3 };
c.len();     // main__Vec__len(&c)
c.grow();    // error: method 'grow' is not const, so it cannot be called on a const receiver; …
```

The parser sets a flag on the method and qualifies the `Self` of the `self` parameter it already generates ([src/parse/parse_decl.cpp:658](src/parse/parse_decl.cpp#L658)). Everything downstream reads that parameter's type, so the C prints `const struct X *self` with no backend change. The type checker gets one check where receivers are recorded: a method that is not const, called on a receiver whose object is `const`, is a Cove error with a hint. Trait conformance already compares the `self` parameter's type, so it gets a clearer message only. The six `std::ops` traits become const, so every impl of them in `lib/`, `tests/` and `docs/` adds `const`. Operators then pass a `const` left operand by address, as they already do the right one. `Str`'s methods and `String`'s `len`, `capacity` and `as_str` in `lib/std/string.cove` become const too.

**Size budget (hard).** About 30 lines of code in `src/`, about 50 with this repo's doc comments and blank lines (per file in [Ordered Implementation Steps](#ordered-implementation-steps)). Limits for `git diff --shortstat main -- src/`: **at most 60 insertions and at most 50 lines of net growth.** Changes to `lib/`, tests and documents are not counted.

Line numbers are those of `main` at 8e643f7, after the merge of `feature/generics-cleanup`. If a later merge moves them, find each symbol and passage by its name or words.

---

## Architecture Decisions

### Made by the user (2026-11-22)

- **Syntax:** `const` after the parameter list, as in C++: `size_t len() const { … }`. It applies to methods in impls and to method declarations in traits.
- **A method that is not const, called on a const receiver, is a Cove error** at the call, with a hint to declare the method const.
- **The `std::ops` traits become const methods:** `bool equals(const Self *other) const;`, `int compare(const Self *other) const;`, `Self add(const Self *other) const;`, and `sub`, `mul`, `div` alike. Every impl of them adds `const`.
- **Spec 9's "Const self" item is resolved** and removed, with NOTES.md and the CLAUDE.md known gaps it closes.
- **`volatile` and `_Atomic` receivers, and a method that is not const called on a `T` in a copy whose type argument brings `const`, stay with the C compiler** as a known gap.
- **Kept as proposed:** operators pass both operands by address when they can, and the read-only methods of `std::string` become const.

### The flag lives on the method and qualifies the generated `self`

`Decl::const_self` records the trailing `const`, and `Parser::add_self_parameter` gives the generated `Self` the qualifier `const`. This is the seam that already makes `self` ([parse_decl.cpp:644-673](src/parse/parse_decl.cpp#L644)): `apply_static` decides whether a method has a `self`, and `add_self_parameter` builds it. Lowering, printing, inline copies, generic copies and va_list variants all read the parameter's type, so none of them changes.[^downstream]

`const` on a static function (no `self`) is a parse error in `apply_static`. `const` after the parameter list of a function outside an impl or trait keeps today's parse error ("expected ';' after declaration").

### One receiver check, fed by `object_quals`

`Checker::check_const_receiver(quals, method, loc)` reports a method that is not const when `quals` holds `const`. It is called at the three places that record a receiver: `method_call_type` (`x.m()`), `bound_method_call_type` (`p.m()` on a bounded `T`) and `trait_call_type` (`Tr::m(p)`). The qualifiers come from the existing `object_quals` ([check_impl.cpp:52](src/sema/check_impl.cpp#L52)), which `record_operator` already uses for the same question about operands ([check_impl.cpp:581](src/sema/check_impl.cpp#L581)). `object_quals` already counts the qualifiers of an enclosing object (a member of a `const` struct is `const`) and of the pointee after auto-deref.[^object-quals]

A receiver that is not an lvalue is copied into `(struct T[1]){ x }` (spec 3.4 step 6). The copy is a new, unqualified object, so any method may be called on it, and the check gets the qualifiers `0`.[^temporary]

With `struct Vec { int n; }`, `impl Vec { int len() const; void grow(); }`, `struct Holder { Vec v; }` and `struct Sized { compose Vec base; }`:

| Receiver | `self` gets | `len()` | `grow()` |
| --- | --- | --- | --- |
| `Vec v` | `&v` | ok | ok |
| `const Vec c` | `&c`, a `const struct Vec *` | ok | error |
| `const Vec *p` | `p` | ok | error |
| `Vec *const q` | `q`, whose pointee is not const | ok | ok |
| `const Vec **pp` | `*pp` | ok | error |
| `const Holder h`, called as `h.v.m()` | `&h.v` | ok | error |
| `const Sized s`, promoted `s.m()` | `&s.base` | ok | error |
| `make()`, a call returning `Vec` | `(struct Vec[1]){ make() }` | ok | ok |
| `self` inside a const method | `self`, a `const struct Vec *` | ok | error |
| `&c` in `Tr::m(&c)`, with `const Vec c` | `&c` | ok (if `m` is const) | error (if `m` is not) |

Impls on built-in and pointer types follow the same rule: with `impl int { int doubled() const; int bump(); }` and `const int k`, `k.doubled()` passes `&k` and `k.bump()` is an error. With `impl char * { int first() const; }` and `char *const t`, `t.first()` passes `&t`, a `char *const *`, which matches `self`'s `const typeof(char *) *`.

### Trait conformance stays exact, with its own message

An impl's method must have the trait's constness. `same_signature` already enforces it: the trait's and the impl's function types are compared with pointee qualifiers counted ([types.cpp:107](src/sema/types.cpp#L107)), and `self` is the first parameter. `check_trait_function` adds a targeted message before the general one, as it already does for static-ness ([check_impl.cpp:252](src/sema/check_impl.cpp#L252)). The hiding rule of generic impls (spec 8.6) compares the same types, so a hiding function must also keep the hidden one's constness, with the existing message.[^exact]

### Operators pass both operands by address when they can

`record_operator` passes each operand by address when it is an lvalue qualified at most `const`, and copies it otherwise. Today only the right operand gets this rule, and the left one is copied unless it has no qualifiers at all, because the trait's `self` was not const. Now that every operator trait's function is const, the left operand takes the right one's rule. `operand_text` in the backend makes the same check in a copy, with `const` allowed for both operands.[^operators]

| Source | Before | After |
| --- | --- | --- |
| `a < z` with `const Point a, z` | `compare((struct Point[1]){ a }, &z) < 0` | `compare(&a, &z) < 0` |
| `*x != *y` with `const T *x, *y`, copy for `Point` | `!equals((struct Point[1]){ *x }, &*y)` | `!equals(&*x, &*y)` |
| `a < b` in `max<const Point>` | `compare((struct Point[1]){ a }, &b) < 0` | `compare(&a, &b) < 0` |
| `a + b + c` with `Point a, b, c` | `add((struct Point[1]){ add(&a, &b) }, &c)` | unchanged: the inner call is not an lvalue |
| `a < z` with `volatile Point a` | copied | copied |

### The standard library's read-only methods become const

In `lib/std/string.cove`, every method of `Str` and `len`, `capacity` and `as_str` of `String` get `const`. `String::as_str` stops calling `data()`, which stays non-const because it returns a `char *` through which the bytes can change. `docs/std/string.md` loses its note that points to spec 9's "Const self".[^std]

---

## Public API

### Language (spec 3.1)

```cove
impl T { R m(params) const { … } }        // self is const T *
trait Tr { R m(params) const; }           // the impl's m must be const too
```

### `lib/std/ops.cove`

```cove
trait Eq  { bool equals(const Self *other) const; }
trait Ord { int compare(const Self *other) const; }
trait Add { Self add(const Self *other) const; }
trait Sub { Self sub(const Self *other) const; }
trait Mul { Self mul(const Self *other) const; }
trait Div { Self div(const Self *other) const; }
```

### AST and checker

```cpp
// ast.h
struct Decl {                 // existing
    /** Impl and trait functions: true for a method declared `const` after its parameter list, whose `self` is a `const Self *` (spec 3.1). */
    bool const_self = false;
};

// check_internal.h, in class Checker
void check_const_receiver(uint8_t quals, const Decl &method, const Loc &loc);
```

---

## Internal Structure

`Parser::parse_init_declarator` ([parse_decl.cpp:344](src/parse/parse_decl.cpp#L344)), after `decl->type_params = std::move(name.type_params);` (line 352):

```cpp
// `const` after a method's parameter list makes its `self` a `const Self *` (spec 3.1); Parser::apply_static adds it.
if ((ctx == DeclContext::Impl || ctx == DeclContext::Trait) && decl->is_function()) {
    decl->const_self = accept("const");
}
```

`Parser::apply_static` ([parse_decl.cpp:644](src/parse/parse_decl.cpp#L644)), first in the loop over `group->decls`:

```cpp
if (is_static && decl->const_self) {
    fatal(decl->name.loc, "static function '" + decl->name.name + "' has no 'self' to make const (spec 3.1)");
}
```

`Parser::add_self_parameter` ([parse_decl.cpp:658](src/parse/parse_decl.cpp#L658)), after the `Self` segment is pushed:

```cpp
self_type->quals = method->const_self ? QUAL_CONST : 0;   // static_cast<uint8_t>(…) if clang-tidy flags it, as types.cpp:241 does
```

In [src/sema/check_impl.cpp](src/sema/check_impl.cpp), a helper in the anonymous namespace after `receiver_kind` (line 94):

```cpp
/**
 * The qualifiers of the object `x.m()` passes to `self` (spec 3.4 step 6): none for a copy of a receiver that is not an
 * lvalue, else object_quals of the member, whose own type is a function type without qualifiers, so only the
 * receiver's object counts, after auto-deref the pointee's.
 */
uint8_t receiver_quals(const Expr *member) {
    return receiver_kind(member) == ReceiverKind::Temporary ? 0 : object_quals(member);
}
```

The check, as a member of `Checker` (after `check_trait_function`):

```cpp
/**
 * Report a call of `method`, whose `self` is not const, on a receiver whose object is const (spec 3.1).
 *
 * @param quals - the qualifiers of the object `self` would point to.
 * @param method - the impl function, or for a bound the trait's declaration.
 * @param loc - where the error is reported: the method's name, or the first argument of `Tr::m(p)`.
 */
void Checker::check_const_receiver(uint8_t quals, const Decl &method, const Loc &loc) {
    if ((quals & QUAL_CONST) == 0 || method.const_self) {
        return;
    }

    error(loc, "method '" + method.name.name + "' is not const, so it cannot be called on a const receiver; if it "
               "does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)");
}
```

The call sites:

| Function | After | Call |
| --- | --- | --- |
| `method_call_type` | `call->receiver = receiver_kind(member);` (line 365) | `check_const_receiver(receiver_quals(member), *function.decl, member->member.loc);` |
| `bound_method_call_type` | `call->receiver = receiver_kind(member);` (line 457) | `check_const_receiver(receiver_quals(member), *found.declared, member->member.loc);` |
| `trait_call_type` | before `check_argument_conversions(type, call->args, 0);` (line 517) | `check_const_receiver(receiver->base->quals, *function.decl, first->loc);` |

In all three, `member->sem` (or `callee->sem`) is already the function type when the check runs, which `receiver_quals` relies on.

`check_trait_function` ([check_impl.cpp:248](src/sema/check_impl.cpp#L248)), after the static-ness block and before `same_bounds` (line 261):

```cpp
if (declared.const_self != defined.const_self) {
    std::string state = declared.const_self ? "const in trait '" + trait + "' but not in this impl"
                                            : "not const in trait '" + trait + "' but const in this impl";
    error(defined.name.loc, "'" + name + "' is " + state + " (spec 3.3)");

    return;
}
```

`record_operator` ([check_impl.cpp:579](src/sema/check_impl.cpp#L579)) replaces `modifiable` and `addressable` with one lambda used for both operands:

```cpp
auto addressable = [](const Expr *operand) {
    return is_lvalue(operand) && (object_quals(operand) & ~QUAL_CONST) == 0;
};
```

Its doc comment becomes: "each operand is passed by address when it is an lvalue qualified at most `const`, since the trait's function and its parameter are const, and copied otherwise. A copy whose type arguments add other qualifiers copies too."

`operand_text` ([c_printer.cpp:263](src/backend/c_printer.cpp#L263)) drops its `allowed` parameter and always tests `& ~QUAL_CONST`; `binary_text` (lines 281-282) drops the two arguments. Its doc comment says "no qualifier but `const`".

---

## Ordered Implementation Steps

`make` (clang-tidy as an error gate) must pass after steps 1, 2 and 4; `make test` after step 3 and from step 5 on.

1. **Parser** (`src/parse/ast.h` +3 lines, `src/parse/parse_decl.cpp` +11): add `Decl::const_self` after `has_self` ([ast.h:307-308](src/parse/ast.h#L307)), and the three changes of [Internal Structure](#internal-structure) in `parse_init_declarator`, `apply_static` and `add_self_parameter`. Check: `make`; a scratch file with `impl P { int get() const { return self.x; } }` emits `int main__P__get([[maybe_unused]] const struct main__P *self)` under `cove emit`.

2. **Checker** (`src/sema/check_internal.h` +1, `src/sema/check_impl.cpp` +30): declare `check_const_receiver` beside `check_trait_function` ([check_internal.h:241](src/sema/check_internal.h#L241)); add `receiver_quals`, `check_const_receiver`, its three calls and the conformance message. Check: `make`; `make test` still passes (no existing test calls a method on a const receiver, and no trait is const yet).

3. **`std::ops` and every impl of it** (no `src/` change). These edits must land together, or `make test` fails on conformance:
   - [lib/std/ops.cove](lib/std/ops.cove) lines 7, 12, 17, 22, 27, 32: add ` const` before each `;`.
   - Add ` const` after `(const Self *other)` in each impl: [tests/run/generic_bounds/geo.cove](tests/run/generic_bounds/geo.cove) lines 8 and 18, [tests/run/generic_bounds/box.cove](tests/run/generic_bounds/box.cove) line 110, [tests/run/builtin_impls/main.cove](tests/run/builtin_impls/main.cove) line 77, [tests/diagnostics/must_use_methods/main.cove](tests/diagnostics/must_use_methods/main.cove) lines 20 and 24 (`Counter add(…)` and `[[discardable]] bool equals(…)`), [tests/project/test_generic_bounds.sh](tests/project/test_generic_bounds.sh) lines 29 and 33, [tests/diagnostics/generic_bounds/main.cove](tests/diagnostics/generic_bounds/main.cove) line 21, [tests/diagnostics/builtin_impls/main.cove](tests/diagnostics/builtin_impls/main.cove) lines 12 and 13, [docs/std/ops.md](docs/std/ops.md) lines 17 and 21, [docs/rationale.md](docs/rationale.md) line 471, [docs/tour.md](docs/tour.md) lines 605 and 639, [docs/spec.md](docs/spec.md) line 952.
   - In `docs/rationale.md`'s generated C (line 480), `struct order__Point *self` becomes `const struct order__Point *self`.
   - Any impl the list misses gets the same `const`; the grep below finds it.

   Check: `grep -rn 'const Self \*other) {\|const Self \*other);' lib tests docs` prints nothing; `make test` passes.

4. **Operators** (`src/sema/check_impl.cpp` ±0, `src/backend/c_printer.cpp` −1): the `record_operator` and `operand_text` changes of [Internal Structure](#internal-structure). Check: `make`; `make test` passes (`test_builtin_impls.sh` greps `equals(&a, (div_t[1]){ div(7, 2) })`, which keeps its copy since the right operand is a call).

5. **`std::string`** (no `src/` change): in [lib/std/string.cove](lib/std/string.cove), add ` const` after the parameter list of every method in `impl Str` (lines 45-124: `as_str`, `equals`, `compare`, `slice`, `starts_with`, `ends_with`, `find_byte`, `find`, `contains`, `cut`) and of `len`, `capacity` and `as_str` in `impl String` (lines 128, 131, 137). `String::as_str`'s body becomes `return (Str){ self._tag > INLINE_CAPACITY ? self._ptr : self._small, self.len() };`. Check: `make test` (`tests/run/std_string`, `tests/run/std_text`).

6. **Tests**, as [Expected Behaviour](#expected-behaviour) gives them:
   - `tests/run/const_methods/{main.cove,geo.cove,expected.txt}`.
   - `tests/project/test_const_methods.sh`.
   - `tests/diagnostics/const_methods/{main.cove,expected.txt}`.
   - `tests/errors/const_static_method/{main.cove,expect}`.
   - [tests/run/tour/geo.cove](tests/run/tour/geo.cove) line 16: `float length() const {`, to keep mirroring tour section 3.

   Check: `make test`.

7. **Documents**, as [Documentation Impact](#documentation-impact) lists. Check: `make test` (the new rationale block compiles); `grep -rn 'Const self\|const self' docs NOTES.md CLAUDE.md` prints only spec 9's new "Decided: const self" line and CLAUDE.md's known gap that cites it.

8. **Budget check**: `git diff --shortstat main -- src/` within the limits of the Overview.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `lib/std/ops.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `tests/run/generic_bounds/geo.cove` |
| Modify | `tests/run/generic_bounds/box.cove` |
| Modify | `tests/run/builtin_impls/main.cove` |
| Modify | `tests/run/tour/geo.cove` |
| Modify | `tests/project/test_generic_bounds.sh` |
| Modify | `tests/diagnostics/generic_bounds/main.cove` |
| Modify | `tests/diagnostics/builtin_impls/main.cove` |
| Modify | `tests/diagnostics/must_use_methods/main.cove` |
| Create | `tests/run/const_methods/{main.cove,geo.cove,expected.txt}` |
| Create | `tests/project/test_const_methods.sh` |
| Create | `tests/diagnostics/const_methods/{main.cove,expected.txt}` |
| Create | `tests/errors/const_static_method/{main.cove,expect}` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `docs/std/ops.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All of this is testable with `make test`; none needs manual verification.

### Declarations

| Source | Result |
| --- | --- |
| `int len() const { return self.n; }` in `impl Vec`, module `main` | `int main__Vec__len([[maybe_unused]] const struct main__Vec *self)` |
| `int doubled() const { … }` in `impl int` | `int main__int__doubled([[maybe_unused]] const int *self)` |
| `int first() const { … }` in `impl char *` | `int main__char_ptr__first([[maybe_unused]] const typeof(char *) *self)` |
| `T get() const { … }` in `impl<T> Box<T>`, copy for `int` | `int main__Box__get__int([[maybe_unused]] const struct main__Box__int *self)` |
| `inline int sum() const { … }` in `impl Point`, module `geo` | the header's inline copy also takes `const struct geo__Point *self` |
| `bool equals(const Self *other) const;` in a trait | a const method declaration |
| `static P make() const { … }` in an impl, or `static Self zero() const;` in a trait | error: `static function 'make' has no 'self' to make const (spec 3.1)` |
| `int f() const { … }` at file scope | today's parse error, `expected ';' after declaration` |

### Calls

The receiver table of [One receiver check](#one-receiver-check-fed-by-object_quals) gives the cases. Each error reads `method '<m>' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)`, at the method's name, or at the first argument of `Tr::m(p)`.

### Trait conformance

| Trait declares | Impl defines | Result |
| --- | --- | --- |
| `void show() const;` | `void show() const { … }` | conforms |
| `void show() const;` | `void show() { … }` | `'show' is const in trait 'Show' but not in this impl (spec 3.3)` |
| `void plain();` | `void plain() const { … }` | `'plain' is not const in trait 'Plain' but const in this impl (spec 3.3)` |
| `int compare(const Self *other) const;` (`std::ops`) | `int compare(const Self *other) { … }` | `'compare' is const in trait 'Ord' but not in this impl (spec 3.3)` |

### Run test (`tests/run/const_methods`)

`geo.cove`:

```cove
// Const methods of another module (spec 3.1): an exported inline copy, and std::ops impls, whose functions are const.
import std::ops;

struct Point { int x; int y; }

impl Point {
    inline int sum() const { return self.x + self.y; }
}

impl ops::Ord for Point {
    int compare(const Self *other) const { return (self.x > other.x) - (self.x < other.x); }
}

impl ops::Add for Point {
    Self add(const Self *other) const {
        Self total = { self.x + other.x, self.y + other.y };

        return total;
    }
}
```

`main.cove`:

```cove
// Const methods (spec 3.1): calls on const receivers through each path the checker follows, compiled without a C
// warning under the strict flags.
import geo;
import std::ops;
import c "stdio.h";

struct Vec { int n; }
struct Holder { Vec v; }
struct Sized { compose Vec base; int extra; }
struct Box<T> { T value; }

impl Vec {
    int len() const { return self.n; }
    void grow() { self.n++; }
    int twice() const { return self.len() * 2; }
}

impl int { int doubled() const { return *self * 2; } }
impl char * { int first() const { return **self; } }
impl<T> Box<T> { T get() const { return self.value; } }

trait Size { int size() const; }
impl Size for Vec { int size() const { return self.n; } }

int size_of<T: Size>(const T *p) { return p.size(); }
T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }

Vec make(int n) {
    Vec v = { n };

    return v;
}

int main(void) {
    Vec v = { 1 };
    Vec *const q = &v;
    const Vec c = { 3 };
    const Vec *p = &c;
    const Vec **pp = &p;
    const Holder h = { { 5 } };
    const Sized s = { { 7 }, 0 };
    const int k = 21;
    char text[] = "A";
    char *const t = text;
    const Box<int> b = { 9 };
    const geo::Point a = { 1, 2 };
    const geo::Point z = { 3, 4 };

    v.grow();
    q.grow();
    make(4).grow();
    printf("%d %d %d %d %d %d\n", v.len(), c.len(), p.len(), pp.len(), h.v.len(), s.len());
    printf("%d %d %d %d\n", c.twice(), Size::size(&c), size_of<Vec>(p), k.doubled());
    printf("%d %d %d %d %d %d\n", t.first(), b.get(), a.sum(), a < z, (a + z).y, max<const geo::Point>(a, z).x);

    return 0;
}
```

`expected.txt`:

```text
3 3 3 3 5 7
6 3 3 42
65 9 3 1 6 3
```

### Project test (`tests/project/test_const_methods.sh`)

Like [tests/project/test_builtin_impls.sh](tests/project/test_builtin_impls.sh): copy the run test's `main.cove` and `geo.cove` into `source/`, `rm -rf source/net`, check the output with `prints "$(cat "$run/expected.txt")" "$COVE" run`, then grep `build/debug/c/main.c`:

```sh
grep -q 'int main__Vec__len(\[\[maybe_unused\]\] const struct main__Vec \*self)' $main
grep -q 'int main__int__doubled(\[\[maybe_unused\]\] const int \*self)' $main
grep -q 'int main__char_ptr__first(\[\[maybe_unused\]\] const typeof(char \*) \*self)' $main
grep -q 'main__Vec__len(&c), main__Vec__len(p), main__Vec__len(\*pp), main__Vec__len(&h.v), main__Vec__len(&s.base)' $main
grep -q 'main__Vec__grow((struct main__Vec\[1\]){ main__make(4) })' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &z) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &b) < 0' $main
grep -q 'const struct geo__Point \*self' build/debug/c/geo.cove.h
```

The last two `compare` lines are the ordinary `a < z` and the copy `max<const geo::Point>`, both passing the `const` left operand by address. If a spelling differs (the copy's or header's file name, say), check the generated C and fix the grep, not the compiler.

### Diagnostics test (`tests/diagnostics/const_methods`)

`main.cove`, line numbers shown for the expected positions:

```text
 1  // Calls of a method that is not const on a const receiver, and trait impls whose constness differs (spec 3.1, 3.3).
 2  struct Vec { int n; }
 3  struct Holder { Vec v; }
 4  struct Sized { compose Vec base; }
 5
 6  impl Vec {
 7      int len() const { return self.n; }
 8      void grow() { self.n++; }
 9      void bad() const { self.grow(); }
10  }
11
12  impl int { int bump() { return ++*self; } }
13
14  trait Grow { void more(); }
15  impl Grow for Vec { void more() { self.n++; } }
16  trait Show { void show() const; }
17  impl Show for Holder { void show() { } }
18  trait Plain { void plain(); }
19  impl Plain for Holder { void plain() const { } }
20
21  void touch<T: Grow>(const T *p) { p.more(); }
22
23  int main(void) {
24      const Vec c = { 1 };
25      const Vec *p = &c;
26      const Holder h = {};
27      const Sized s = {};
28      const int k = 1;
29      c.grow();
30      p.grow();
31      h.v.grow();
32      s.grow();
33      (void)k.bump();
34      Grow::more(&c);
35      (void)c.len();
36
37      return 0;
38  }
```

`expected.txt` (conformance is checked before bodies; keep the order the compiler prints if it differs, and take each column from the compiler's output if one is off):

```text
main.cove:17:29: error: 'show' is const in trait 'Show' but not in this impl (spec 3.3)
main.cove:19:30: error: 'plain' is not const in trait 'Plain' but const in this impl (spec 3.3)
main.cove:9:29: error: method 'grow' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
main.cove:21:37: error: method 'more' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
main.cove:29:7: error: method 'grow' is not const, …
main.cove:30:7: error: method 'grow' is not const, …
main.cove:31:9: error: method 'grow' is not const, …
main.cove:32:7: error: method 'grow' is not const, …
main.cove:33:13: error: method 'bump' is not const, …
main.cove:34:16: error: method 'more' is not const, …
```

The lines shortened with `…` carry the full message of the line 9 entry.

### Errors test (`tests/errors/const_static_method`)

`main.cove`:

```cove
struct P { int x; }
impl P { static P make() const { return (P){ 0 }; } }
int main() { return 0; }
```

`expect`: `static function 'make' has no 'self' to make const (spec 3.1)`

---

## Verification

- `make` (clang-tidy gate) and `make test` pass.
- `git diff --shortstat main -- src/`: at most 60 insertions and 50 lines of net growth.
- `grep -rn 'const Self \*other) {\|const Self \*other);' lib tests docs` prints nothing: every operator trait declaration and impl is const.
- `grep -rn 'spec 9, const self)' CLAUDE.md` prints nothing (the known gap now cites "spec 9, Decided: const self").
- The run test compiles under `tests/run.sh`'s strict flags (`-pedantic-errors -Werror -Wall -Wextra` and `STRICT_C`), which is what shows that no `const` pointer reaches a `Self *` parameter.

---

## Documentation Impact

- **docs/spec.md**
  - 3.1 ([line 198](docs/spec.md#L198)): after the `self` bullet, a bullet: "A method declared with `const` after its parameter list, `int len() const`, is a **const method**: its `self` has type `const T *`, so the method can be called on a `const` value (3.4). A trait declares a const method alike. `const` on a static function is an error. Inside a const method, `self` is a pointer to `const` as in C, so writing through it is reported by the C compiler."
  - 3.3 ([line 213](docs/spec.md#L213)): "with matching signatures (`Self` replaced by `T`) and constness".
  - 3.4 step 6 ([line 227](docs/spec.md#L227)): add "If the object `self` points to is `const` (a `const` lvalue, a member or element of one, or after auto-deref the target of a `const T *`), the method must be const (3.1), else it is an error. A copy of a receiver that is not an lvalue is not `const`, so any method may be called on it. `Tr::m(p)` follows the same rule for the object `p` points to."
  - 3.8 ([line 310](docs/spec.md#L310)): "in `impl char *`, `self` is a `char **`, or a `char *const *` in a const method."
  - 5.3 ([line 459](docs/spec.md#L459)): a bullet: "The composed field of a `const` object is `const`, so with `const Circle c`, `c.move(1, 1)` is an error unless `move` is const (3.4)."
  - 7.4 ([line 627](docs/spec.md#L627)): after the method-call bullet, "A const method's `self` is printed `const struct T *self`, in its prototype and definition; its calls lower like any method call."
  - 8.7 ([line 991](docs/spec.md#L991)): after the first sentence of "Calling a bound's methods", "On `p`, `m` must be const (3.4)."
  - 8.8 (lines 1009-1011): the three trait lines with ` const`. The "Lowering" paragraph (line 1027): "Each operand is passed as its address when it is an lvalue qualified at most `const`, else as a copy in a one-element array, `(struct T[1]){ a }`, as a method's receiver is (3.4); the trait's functions are const methods taking a `const Self *`. An operand's qualifiers count those of an object it is a member of (`h.p` with `const Holder h`) and, in a copy, those a type argument brings (`a` in `max<volatile Point>`)." Table row at line 1032: `return !geo__Point__std__ops__Eq__equals(&*x, &*y);`.
  - 9 ([line 1043](docs/spec.md#L1043)): remove the "Const self" item, which now names `const`, `volatile` and `_Atomic` receivers and a bound's method on a qualified type argument. Before "Decided: inline hint or force" (line 1055), add "**Decided: const self.** A method is const when it says so, `int len() const`, as in C++ (3.1), rather than by default, which stays deferred below; calling a method that is not const on a `const` receiver is an error. No method can be declared for a `volatile` or `_Atomic` receiver: calling one on such a receiver, or calling a bound's method that is not const on a `T` in a copy whose type argument brings `const` (`x.show()` in the copy for `const geo::Point`, 8.7), passes a qualified pointer as `self`, which the C compiler reports."
- **docs/tour.md** section 3: `length` becomes `float length() const { … }` (line 107). The bullet at line 117 says "Inside `scale`, `self` is a `Vec2 *` …", and a new bullet follows: "**`const` after the parameter list** makes `self` a `const Vec2 *`: `length` only reads the vector, so it can be called on a `const Vec2`, and calling `scale` on one is an error." Section 8's two impls got their `const` in step 3.
- **docs/rationale.md**: a new section `## Const methods` after "Methods and impl blocks" (before line 80), in the format of its neighbours, with the whole-file block below beside its generated C (the ```` ```c ```` fence on the line directly after the `cove` block's closing fence, with no blank line, as in every other rationale pair: `plans/mkdocs-site.md`'s hook matches only that form), then **Why**, **Cost** and **Not chosen** as [Addendum: Rationale section](#addendum-rationale-section) words them. Remove the "**`const self`.**" bullet of "What Cove leaves out, for now" (line 569, which now names `volatile` and `_Atomic` too); the cases it kept are in spec 9's new "Decided" line.
- **docs/from-c.md** C-patterns table, after the `vec2_new` row (line 149): `| \`size_t vec_len(const Vec *v)\`, a function that only reads its struct | \`size_t len() const\` in \`impl Vec\` | [Const methods](rationale.md#const-methods) |`.
- **README.md** feature list, after the Traits line (line 58): `- Const methods: \`int len() const\` takes \`self\` as a pointer to \`const\`, so it works on \`const\` values ([why](docs/rationale.md#const-methods)).`
- **docs/std/ops.md**: the table's Function column adds ` const` to each function (lines 43-48); the operand bullet (lines 54-56) becomes "An operator calls the impl with both operands of the struct's type, each by address when it is an lvalue and copied otherwise (spec 8.8). Any other mix, such as `p < 3`, is C's."
- **docs/std/string.md**: the note at lines 83-84 becomes "Every method of `Str`, and `len()`, `capacity()` and `as_str()` of `String`, is const (spec 3.1), so it works on a `const Str` or a `const String`. `data()` is not, since it returns a `char *` through which the bytes can change, nor are the methods that change the `String`."
- **docs/std/README.md**, "Rules for every module": "A method that only reads its receiver is const (spec 3.1), so it works on a `const` value; one that passes `self` to a C function taking a pointer to non-const, as `std::io`'s do, is not."
- **CLAUDE.md**
  - Architecture item 2: "Pass 1 gives each method a generated first parameter `self` of type `Self *`" becomes "… of type `Self *`, or `const Self *` for a method with `const` after its parameter list (`Decl::const_self`, which `Parser::apply_static` rejects on a static function, spec 3.1)".
  - Item 4, after "recorded in `Expr::method` and `Expr::receiver`": "; `Checker::check_const_receiver` rejects a method that is not const on a receiver whose object `object_quals` finds `const`, in method calls, bound calls and `Tr::m(p)` (spec 3.1, 3.4)". In the operator traits sentence, `record_operator` passes each operand by address when it is an lvalue qualified at most `const`.
  - Decisions: "Methods take an implicit `self` of type `T *`" becomes "… of type `T *`, or `const T *` in a const method (`int len() const`)". A new bullet after the bounds bullet: "Const methods (spec 3.1, user decisions 2026-11-22): `const` after a method's parameter list, as in C++, makes `self` a `const Self *`, in impls and traits; a method that is not const called on a `const` receiver is a Cove error with a hint, while a copy of a receiver that is not an lvalue takes any method; an impl's method has the trait's constness exactly; `const` on a static function is an error; the `std::ops` traits' functions are const, so an operator passes each operand by address when it is an lvalue qualified at most `const`." In the bounds bullet, "the left operand by address when a modifiable lvalue, else copied" becomes "each operand by address when an lvalue qualified at most `const`, else copied".
  - Known gaps: the sentence "Qualified receivers: a method called on a `const`, `volatile` or `_Atomic` receiver, of any impl, and a bound's method called on a `T` whose type argument has such a qualifier (`show_twice<const geo::Point>`), pass a qualified pointer as `self`, which the C compiler reports (spec 9, const self)." becomes "Qualified receivers: a method called on a `volatile` or `_Atomic` receiver, of any impl, and a bound's method that is not const called on a `T` whose type argument brings a qualifier (`show_twice<const geo::Point>`), pass a qualified pointer as `self`, which the C compiler reports (spec 9, Decided: const self); `const` after the parameter list of a function outside an impl or trait gets the generic parse error."
- **NOTES.md**: the Status paragraph mentions const methods and the new case count; a table row `| Const methods: \`int len() const\` | [const-self.md](plans/implemented/const-self.md) | \`feature/const-self\` |`; remove the `const self` bullet of "What is left" item 3 (line 39, which now names `volatile`, `_Atomic` and qualified type arguments too; those cases are recorded in spec 9's "Decided" line and CLAUDE.md's known gaps); a Settled bullet as in CLAUDE.md's Decisions; generics item 7 notes "(since const methods, 2026-11-22, both operands go by address when they are lvalues qualified at most `const`)".

---

## Potential Challenges

- **The sibling plan [plans/generic-results.md](plans/generic-results.md)** (return type lists on generic functions) shares two `src/` files with this plan, in different functions: `src/parse/parse_decl.cpp` (its `check_generic_declaration` against this plan's `parse_init_declarator`, `apply_static` and `add_self_parameter`) and `src/backend/c_printer.cpp` (its `results_struct_type` against this plan's `operand_text` and `binary_text`), and both edit `docs/spec.md`, `docs/tour.md`, `docs/rationale.md`, `docs/from-c.md` and `CLAUDE.md`. In the recommended order `generic-results` lands first, so find each symbol and passage of this plan by its name or words; the overlaps are textual.
- **`feature/generics-cleanup` was merged into `main` (8e643f7)** before this revision, and every line number here is after it. It reworded spec 9's "Const self" item, the CLAUDE.md known gap ("Qualified receivers: …"), the NOTES.md bullet and the rationale's "**`const self`.**" bullet to name `volatile`, `_Atomic` and qualified type arguments too; [Documentation Impact](#documentation-impact) gives the new text for each. It also added the two `Counter` impls of `std::ops` traits in `tests/diagnostics/must_use_methods/main.cove`, now in step 3. None of the functions this plan changes changed meaning.
- **The ops impls must change in one step with `lib/std/ops.cove`** (step 3), or conformance fails across `make test`; the grep of step 3 finds any left behind.
- **`receiver_quals` relies on the member's type being a function type** when it runs, which holds at the three call sites because each sets `member->sem` (or `callee->sem`) first; the doc comment says so.
- **Diagnostics order and columns** in `tests/diagnostics/const_methods/expected.txt` are computed by hand; the runner compares them exactly, so take them from the compiler's output if one differs.
- **`tests/diagnostics/builtin_impls` lines 12-13** report I2 at the impl head, before the added `const`, so their expected lines should not move; `make test` confirms.

---

## Critical Files

- [src/parse/parse_decl.cpp:644-673](src/parse/parse_decl.cpp#L644) — `apply_static` and `add_self_parameter`, the precedent seam that makes `self`.
- [src/parse/parse_decl.cpp:344](src/parse/parse_decl.cpp#L344) — `parse_init_declarator`, where the declarator ends and the body starts.
- [src/sema/check_impl.cpp:52-102](src/sema/check_impl.cpp#L52) — `object_quals`, `receiver_kind`.
- [src/sema/check_impl.cpp:248-274](src/sema/check_impl.cpp#L248) — `check_trait_function`, the precedent for a targeted conformance message.
- [src/sema/check_impl.cpp:330-523](src/sema/check_impl.cpp#L330) — `method_call_type`, `bound_method_call_type`, `trait_call_type`.
- [src/sema/check_impl.cpp:579-591](src/sema/check_impl.cpp#L579) — `record_operator`, the precedent for using `object_quals` on a receiver.
- [src/backend/c_printer.cpp:258-284](src/backend/c_printer.cpp#L258) — `operand_text`, `binary_text`.
- [src/sema/types.cpp:107](src/sema/types.cpp#L107) — `trait_types_match`, which counts pointee qualifiers.
- [tests/project/test_builtin_impls.sh](tests/project/test_builtin_impls.sh) — the shape of the new project test.
- `docs/spec.md` 3.1-3.8, 5.3, 8.7, 8.8, 9.

---

## Non-Goals

- **Checking a const method's body.** Writing through `self`, or returning it as `Self *`, is reported by the C compiler, as for any pointer to `const` in C.
- **Bound methods in copies with a `const` type argument.** A body is checked once with `T` unqualified, so `f<const Point>` calling a bound's method that is not const on a `T` reaches the C compiler; a known gap, by the user's decision (2026-11-22).
- **`volatile` and `_Atomic` receivers.** They pass a pointer so qualified, as today, which the C compiler reports; a known gap, by the user's decision (2026-11-22).
- **A targeted error for `const` after a function outside an impl or trait.** Today's parse error stands.
- **Overloading on constness**, as C++ allows: a name is one function per type (spec 3.2).
- **Const by default** stays deferred (spec 9).
- **`std::io`'s `File` methods.** Each passes `self` to a C function taking `FILE *`, so none can be const.

---

## Addendum: Rationale section

The new `## Const methods` section of `docs/rationale.md`:

> A method declared with `const` after its parameter list only reads its receiver: its `self` is a pointer to `const`, so it can be called on a `const` value. Rules: [spec 3.1](spec.md#31-methods-and-static-functions).

```cove
// gauge.cove
struct Gauge { int level; }

impl Gauge {
    int read() const { return self.level; }
    void fill() { self.level++; }
}

int peek(const Gauge *g) { return g.read(); }
```

```c
// generated C, abridged
int gauge__Gauge__read(const struct gauge__Gauge *self) {
    return self->level;
}
void gauge__Gauge__fill(struct gauge__Gauge *self) {
    self->level++;
}
int gauge__peek(const struct gauge__Gauge *g) {
    return gauge__Gauge__read(g);
}
```

> **Why.** C marks a function that only reads a struct with `const struct T *`, and C APIs hand out pointers to `const`; a method whose `self` could never be `const` could not be called on them without a C warning. C++'s spelling puts `const` where the generated `self` would be written, leaves every method that changes its receiver as it was, and needs no new keyword. Calling a method that is not const on a `const` receiver is a Cove error that names the method, rather than a C warning about the generated call. The operator traits' functions are const, so `a < b` works on `const` structs and passes both operands by address.
>
> **Cost.** None: the `const` appears in the generated prototype and nowhere else.
>
> **Not chosen.**
> - Const by default, with a mark on methods that change `self`: see [What Cove leaves out](#what-cove-leaves-out-for-now).
> - Writing `self` out, `int read(const self)`: every method would have one parameter with a syntax of its own.
> - Inferring constness from the body: a method's signature would change with its body, and a trait could not state it.
> - Overloading on constness, as C++ allows: a name is one function per type in Cove.

---

## Notes

[^downstream]: The backend prints parameters from their AST types (`type_text` prints a `Named` type as its qualifiers plus `name_text`), and no backend file special-cases `self` (`grep -n 'has_self\|"self"' src/backend/*.cpp` finds nothing). The checker lowers a `Named` type's qualifiers with `with_quals` ([check_type.cpp:42](src/sema/check_type.cpp#L42)), so `self` is a `const Self *` in the body too. `Self` already prints as `struct X`, `FILE`, `int`, `typeof(char *)` or an instance's name, and `const` in front of each is valid C.

[^object-quals]: `object_quals` takes a Member expression's own type's qualifiers together with those of the object it reaches: through `.` without auto-deref, the receiver's object recursively (`h.v` with `const Holder h` is `const`); after auto-deref, the pointee at the last level (`p` with `const Vec *p`; `*pp` with `const Vec **pp`). Called on the method's Member expression, whose own type is a function type and so has no qualifiers, it gives exactly the qualifiers of the object `self` points to, composed paths included, since a composed field is declared unqualified (spec 5.1) and gets its `const` only from the outer object. A separate walk over the receiver's pointer levels would duplicate this.

[^temporary]: A receiver that is not an lvalue has no qualifiers after lvalue conversion in C, and the copy `(struct T[1]){ x }` is a modifiable object that lives to the end of the block. Rejecting a method that is not const on it would forbid `make().grow()`, which works today and changes only the copy. A `const` compound literal, `(const Vec){ 1 }.grow()`, is an lvalue, so it is passed by address and checked.

[^exact]: A looser rule, letting a const impl method satisfy a trait method that is not const, would need `same_signature` to skip the first parameter's pointee qualifiers, and a bound call on a `T` would then have a trait type that differs from the impl's. Exact matching costs nothing, because it is what the type comparison already does.

[^operators]: The left operand was copied when qualified because `self` was a `Self *`, and passing `&a` for a `const` `a` would have drawn the C compiler's discarded-qualifier warning. With the trait functions const, the copy is a cost with no reason left, and one rule for both operands is simpler to state (spec 8.8) and to print. A `volatile` operand is still copied, since `const Self *` does not accept a pointer to `volatile`.

[^std]: The brief names `len()` and `as_str()` on `const` values as a reason for the feature, and `docs/std/string.md` points to the spec 9 item this plan removes, so its note must change anyway. Each of these methods only reads its receiver; `String::as_str` currently calls `data()`, which returns `char *` and cannot be const without a cast, so it reads the two fields directly instead. The user accepted it on 2026-11-22.

---

## Implementation Notes

- **Budget, measured against the start point 39e630b** (the generic results plan's tip, which the branch starts from, rather than `main`, which lacks the two plans below it): `git diff --shortstat 39e630b -- src/` gives 60 insertions and 15 deletions, 45 lines of net growth, within the limits of 60 and 50, after the audit's fix below. The first draft had 70 insertions; it fits after writing the same code more compactly: the `const` accepted in one expression in `parse_init_declarator`, the `record_operator` lambda on one line, `check_const_receiver` testing the error condition directly instead of returning early, and shorter doc comments on `Decl::const_self` and `receiver_quals`.
- **`tests/run/std_string`** gains `check_const`, which calls every const method of a `const Str` and `len`, `capacity` and `as_str` of a `const String`. The plan's step 5 checks only that `make test` still passes, which holds before the change too; the test pins the new behaviour first, as the implementation standard asks. The file is not in the plan's file table.
- **Commit split:** the language feature (steps 1 to 4 and the step 6 tests) is one code commit and `std::string` (step 5) another, each followed by its documentation commit. The step 3 edits of `docs/` (the `const` on each `std::ops` impl and the rationale's generated `self`) went into the first documentation commit, since documentation never shares a commit with code, so `make test` compiles those documents only from that commit on.
- **Audit round 1 fix:** `Tr::m(&h.v)` with `const Holder h` passed the check, because a member is typed by its field's declared type, so `&h.v` is a `Vec *`. `trait_call_type` now takes the qualifiers of the object `p` points to from `object_quals` of the operand when `p` is written `&x`, and from `p`'s pointee type otherwise. The rule it restores: `Tr::m(p)` checks the object `p` points to (spec 3.4 step 6), as `x.m()` does through `object_quals`. Only `check_const_receiver` reads the value, and an argument not written with `&` gets the qualifiers it got before. The diagnostics test adds the call. The same typing lets `(&h.v).grow()` through, to a C warning; that form is contrived and stays, since the general fix, giving a member the qualifiers of the object it belongs to, changes expression typing outside this plan. The fix's two lines are paid for by `operand_text`'s qualifier test, which the first draft had split into a local `quals` and which is one line again, 125 columns, as other lines of `c_printer.cpp` are.
- **Audit advisories, fixed (user decision, 2026-11-22), adding no source:** the diagnostics test adds `pp.grow()` with `const Vec **pp` and an `std::ops::Ord` impl that is not const; `tests/errors/const_static_trait_function` covers `static … const` in a trait; the run and project tests pass a `volatile` left operand, which is still copied; the project test greps the header's inline copy itself rather than any `const` `self`; `docs/std/ops.md` says "an lvalue qualified at most `const`".
- **Audit round 2 advisories:** CLAUDE.md's qualified-receivers gap now names `(&h.v).grow()` and `Tr::m(&p?.v)`, the two calls the member typing above still lets through; the second also needs `object_quals` to look through a `?.` chain, a line the source budget, at its 60 insertions, has no room for, for a call that passes a receiver that may be null. The 125-column line in `operand_text` stays, since nothing in the conventions limits the width.
- **Advisory left:** the plan's step 7 grep for `const self` also matches the rationale's `int read(const self)`, which the plan's own addendum words, and the NOTES.md Settled bullet; both are intended.
- **Final-round advisories, fixed without new source lines:** `trait_call_type` computes whether its first argument is written `&x` beside the receiver's other facts, before the impl lookup, so the check sits in the group that records the call; the project test greps the generic copy `main__Box__get__int` with its `const` `self`; `tests/errors/const_function_at_file_scope` pins the parse error a trailing `const` keeps outside impls and traits; the diagnostics test adds an instance's `get` that hides a const generic impl's without being const, which spec 8.6's signature rule reports; CLAUDE.md's qualified-receivers gap adds `Tr::m(h.arr)` for an array member, a third call the member typing lets through.
- **Final-round advisories left:** `59a24fb` changes the `std::ops` traits while the documents' impls get their `const` in the next commit, so `make test` passes only from there on, as the commit split note above says; and `String::as_str` repeats `data()`'s branch on the tag, which the plan chose so that `as_str` can be const.
