# Const Type Arguments — Implementation Plan

## Overview

A type argument keeps its qualifiers (spec 8.3), so `Slice<const int>` is an instance whose `T` is `const int`, and every function of `impl<T> Slice<T>` is copied with `T` as `const int`. A generic body is checked once, with `T` opaque, so a body that assigns to a `T` passes Cove's check, and its copy for `const int` fails in the C compiler, inside the generic's file, with nothing at the line that asked for the copy. Plan std-slices makes `Slice<const T>` the read-only view and plan std-const-element-access makes `as_slice()` return one, so `v.as_slice().sort()` becomes an easy mistake that today prints a run of `read-only variable is not assignable` errors at `lib/std/sort.cove` lines (plans/std-slices.md, Questions 1; plans/std-const-element-access.md, Questions 1).

This plan makes Cove report the misuse at the use, with an exact message. While the type checker checks each body once, it records what the body needs of each type parameter's argument: a modifiable type where it assigns to a value holding a `T`, and no qualifier a pointer's target lacks where it converts a `T *` to a pointer to another type. Once every body is checked, each use whose type arguments are concrete is walked through the copies it makes, as the backend prints them, and the first need an argument breaks is an error at the use, with a note per step and one at the line that needs it. The check lives in a new file `src/sema/check_copies.cpp`, fed from five places in the checker, and shares two small helpers with the backend.

**Budget: at most 380 added lines in `src/`, at most 245 of them code,** both by the formulas in `## Verification`; about 34 lines are removed. A prototype of this design on today's `main` came to 365 added lines, 238 of them code, and 34 removed. Std's tests passed `cove check --tests`, the four `tests/run` generics tests and `const_methods` printed their `expected.txt`, and no test under `tests/run`, `tests/errors` or `tests/diagnostics` gained an error.

---

## Decisions Made by the User

On 2026-12-06 the user accepted the five recommendations this plan's report put to them ("Accept all five, go with the recommendations"):

1. A body's needs are inferred from its code, not written as a bound.
2. A pointer conversion of a `T *` that drops a qualifier is a Cove error at the use (C23 6.5.16.1), though clang only warns by default.
3. A bound's method that is not const, called on a qualified type argument, becomes a Cove error at the use; the plan rewrites spec 9's "Decided: const self" text and the gap in `.agents/ssot/const-methods.md`.
4. The budget of at most 380 added lines in `src/`, 245 of them code, is accepted against std-slices' estimate of 100 to 150.
5. The three cases this plan leaves to the C compiler stay as gaps in `.agents/ssot/generics.md`: an explicit cast of a `T *`, a `?:` mixing a `T *` with another pointer type, and type arguments nested deeper than 32 levels.

## Architecture Decisions

### A body's needs are recorded while it is checked once, and checked at each use after every body

The checker keeps, per function body, a list of needs (`CopyNeed`) and a list of the generic uses the body makes (`CopyUse`). After all modules are checked, `Checker::check_copy_needs` walks the copies each concrete use makes. This follows `[[inline]]` calls: they are recorded while bodies are checked (`Checker::_inline_calls`, [src/sema/check_internal.h:555](../src/sema/check_internal.h#L555)) and judged by `check_inline_calls` once every body is checked ([src/sema/check_inline.cpp:219](../src/sema/check_inline.cpp#L219), called at [src/sema/check.cpp:545](../src/sema/check.cpp#L545)), because a callee's body may be checked after its caller, in another module, or be the caller itself.[^after-all-bodies]

The needs are inferred from the body, not written as a bound. The body is still checked once against its bounds (spec 8.4); the needs are a summary of that one check, read at each use.[^inferred]

### Three needs, one per way a copy can break on a qualified argument

| The body, with `T a, b; T *p;` | Need of `T`'s argument | Recorded in |
|---|---|---|
| `a = b`, `*p = b`, `p[i] = b`, `s = t` with `Box<T> s, t` (a value holding a `T` by value, not under `const`) | modifiable: not `const`, nor a struct or union with a `const` member at any depth (C23 6.3.2.1) | `assign_type` |
| `free(p)`, `memcpy(p, q, n)`, `void *v = p;`, `return p;` in a function returning `void *` | no qualifier the target's pointee lacks: `void *` takes none, `const void *` takes `const` | `check_type_parameter_conversion` |
| `a.show()` with `show` not const, `a.swap_with(&b)` with a `Self *other` parameter | no qualifier at all: the impl's `Self` is the type without qualifiers | `bound_method_call_type` |

These are the places where C rejects a copy because of the argument's qualifiers: an assignment to a non-modifiable lvalue, and a pointer conversion that drops a qualifier, both constraint violations in C23 (6.5.16.1).[^which-places] Reading, initializing (`T c = a;`), taking the address (`T *q = &a;`), passing by value and returning need nothing, which is why `max<const geo::Point>` and `first<const int>` keep working.

### Each use is walked through the copies it makes, as the backend prints them

A use is concrete when its type arguments, and for a trait use its receiver, hold no type parameter. For each concrete use, in the order checked, a breadth-first walk visits each copy once: the use's copy, then the copies that copy's body makes with its arguments put in. A copy breaks when one of its body's needs fails for its arguments. The nearest broken copy is reported, so the chain of notes is the shortest one.[^bfs]

The walk resolves each use exactly as the backend does:

- a generic function or generic impl function, through the function that hides it in the instance's own impls (spec 8.6), which `copied_function` decides for both (new, in `src/sema/impls.cpp`, taken out of `Instances::copy_name`, [src/backend/instances.cpp:199](../src/backend/instances.cpp#L199)); a hiding function that is not generic ends that branch, since its body is ordinary code the C compiler judges at its own lines;
- a bound call or an operator, through `find_type_trait_impl` on the receiver with the arguments put in, as `Instances::bound_callee` does ([src/backend/instances.cpp:271](../src/backend/instances.cpp#L271)); only an impl function that is generic is walked into;
- a copy whose arguments nest deeper than `MAX_TYPE_ARGUMENT_DEPTH` is not walked; the backend reports it when it prints (spec 8.5). The constant and its `nesting` function move from `src/backend/instances.cpp` to `src/sema/types.h` (`type_nesting`), shared by both.

A concrete use inside a generic body, such as `fill<const long>(&c, 2)` in `never_used<T>`, is checked like any other, whether or not the generic is ever copied, since its arguments are the same in every copy.

### The message names the use's copy, what breaks, and the path to it

The error is at the use, and names the copy in Cove's spelling. One note follows for each use on the way, then one at the line with the need:

```text
main.cove:10:8: error: 'Slice<const int>::sort' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)
main.cove:5:44: note: through 'std::sort::sort<const int>', used here
<std>/std/sort.cove:46:13: note: through 'std::sort::swap<const int>', used here
<std>/std/sort.cove:353:8: note: 'std::sort::swap<const int>' assigns here
```

That is the prototype's output for `ro.sort()` with `Slice<const int> ro` and a `Slice` defined as plan std-slices defines it, `<std>` standing for the library's directory. The three reasons read:

| Need | Clause after "cannot be copied: it" |
|---|---|
| modifiable, argument `const` | `assigns to a 'const int', which is const` |
| modifiable, argument with a `const` member | `assigns to a 'struct C', which has a const member` |
| pointer target, or `Self` | `converts a 'const int *' to a 'void *', which discards its qualifiers` |

A copy is spelled `<module>::<name><args>` for a function (`std::sort::swap<const int>`), `<instance>::<name><own args>` for a generic impl's function (`List<const int>::push`, the instance without `struct `), and `impl_function_spelling` for any other impl function.[^spelling]

### The bound-method gap of spec 9 "Decided: const self" closes with it

A bound's method that is not const, called on a `T` whose argument is `const geo::Point`, becomes the third need, so `show_twice<const geo::Point>(p)` is a Cove error at the use instead of a C error in the copy. The same need covers `volatile` and `_Atomic` arguments there. Spec 9's text and the gap in `.agents/ssot/const-methods.md` change to match; a method called on a `volatile` or `_Atomic` receiver in ordinary code stays with the C compiler.

---

## Internal Structure

New types, in `src/sema/check_internal.h` after `InlineCall`:

```cpp
/**
 * What a generic body needs of the argument of `param` (spec 8.4): with no `target` and not `to_self`, a modifiable
 * type, since the body assigns to a value holding it; else no qualifier the pointee of `target`, the pointer type a
 * `T *` converts to, lacks, or with `to_self` no qualifier, as for a bound's `Self *`.
 */
struct CopyNeed {
    const TypeParam *param = nullptr;
    const SemType *target = nullptr;
    bool to_self = false;
    Loc loc;
};

/**
 * A use a copy of a body makes (spec 8.5): the generic function `function` with `args`, its impl's then its own, or,
 * with `trait`, the function `method` of `trait`'s impl for `receiver`, with its own `args` (spec 8.7, 8.8).
 */
struct CopyUse {
    const Symbol *function = nullptr;
    const Symbol *trait = nullptr;
    std::string method;
    const SemType *receiver = nullptr;
    std::vector<const SemType *> args;
    Loc loc;
};

/** What a function body needs of the arguments of its copies, and the uses it makes. */
struct CopyFacts {
    std::vector<CopyNeed> needs;
    std::vector<CopyUse> uses;
};
```

Checker members: `std::unordered_map<const Decl *, CopyFacts> _copy_facts` (keyed by `_function`, null for a file-scope initializer; looked up by `Symbol::definition`), and `std::vector<CopyUse> _copy_roots`, the concrete uses in the order checked, so diagnostics come in a stable order. `CopyUse` is built positionally (`CopyUse{&function, nullptr, {}, nullptr, args, loc}`): designated initializers that skip a field fail clang-tidy's `missing-field-initializers`.

The shared helper, in `src/sema/impls.h` after `hiding_function`:

```cpp
/** The function a use copies, and its type arguments: its impl's, then its own (spec 8.6). */
struct CopiedFunction {
    const Symbol *function = nullptr;
    std::vector<const SemType *> args;
};

CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args) {
    const std::vector<TypeParam> *head = generic.impl_type_params();
    auto own = args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const Symbol *type = head != nullptr ? impl_type_symbol(table, types.tag_type(types.instance_tag(
                                               *generic.impl->type, {args.begin(), own})))
                                         : nullptr;
    const Symbol *hider = type != nullptr ? hiding_function(table, *type, generic) : nullptr;

    return hider != nullptr ? CopiedFunction{hider, {own, args.end()}} : CopiedFunction{&generic, std::move(args)};
}
```

`Instances::copy_name` starts with `auto [copied, copied_args] = copied_function(_impls, _types, generic, args);`, sets `hider` to `copied` when it differs from `&generic`, and recurses with `copied_args` where it used `{own_args, args.end()}`; the rest of the function is unchanged.

The walk, in `src/sema/check_copies.cpp`:

```cpp
void Checker::check_copies_of(const CopyUse &root) {
    std::vector<CopyStep> steps;    // CopyStep { CopiedFunction copy; size_t from; Loc loc; }
    std::set<std::pair<const Symbol *, std::vector<const SemType *>>> seen;
    auto reach = [&](const CopyUse &use, const Substitution &substitution, size_t from) {
        std::optional<CopiedFunction> copy = copied_by(use, substitution);
        bool fits = copy && std::ranges::none_of(copy->args, [](const SemType *arg) {
            return type_nesting(arg) > MAX_TYPE_ARGUMENT_DEPTH;
        });

        if (fits && copy->function->is_generic() && seen.insert({copy->function, copy->args}).second) {
            steps.push_back(CopyStep{*copy, from, use.loc});
        }
    };

    reach(root, {}, 0);

    for (size_t i = 0; i < steps.size(); i++) {
        Substitution substitution = bind_function_type_args(*steps[i].copy.function, steps[i].copy.args);
        auto facts = _copy_facts.find(steps[i].copy.function->definition);
        // … for each need: broken_need(need, substitution); the first non-empty one is reported (error at
        // root.loc, a note per step from steps[i] back to steps[0] through `from`, printed outermost first, then
        // the note at need.loc) and the walk returns; else reach(use, substitution, i) for each use.
    }
}
```

`steps` is read by index only, since `reach` appends to it. `copied_by(use, substitution)` substitutes the use's arguments; for a function use it returns `copied_function(...)`; for a trait use it substitutes the receiver, drops its qualifiers, finds the impl with `find_type_trait_impl` and the function by `use.method` (none if either is missing), and puts the instance's arguments first when the function's impl is generic.

`broken_need(need, substitution)` returns the clause of the message table, or empty. The argument is `substitution.at(need.param)` (empty when absent). For a modifiable need it asks `modifiable(arg)`. For a pointer need the target is `need.target` substituted, or for `to_self` `pointer_to(without_quals(arg))`, and the need breaks when `arg->quals & ~target->base->quals` is not 0.

`held_params(type, out)` collects the type parameters a value holds by value: stop at a `const`-qualified level; a `Param` is one; an array recurses into its element; an instance tag recurses into its fields (`fields_of`, which flattens anonymous members). `modifiable(type)` strips arrays, then is false for a `const` type and for a struct or union with a field that is not modifiable.

---

## Ordered Implementation Steps

1. **Shared helpers.** Move `MAX_TYPE_ARGUMENT_DEPTH` and its comment, and `nesting` renamed `type_nesting`, from `src/backend/instances.cpp` (lines 17 to 23 and 41 to 53) to `src/sema/types.h` (before `type_parts`, line 254) and `src/sema/types.cpp` (before `type_parts`' definition). Add `CopiedFunction` and `copied_function` to `src/sema/impls.h` (after `hiding_function`, line 127, with `class TypeTable;` among its forward declarations) and `src/sema/impls.cpp` (before `find_trait_impl`, line 186). Use both in `src/backend/instances.cpp` (`fits` and `copy_name`). Check: `make PROFILE=release`, then `cove run main.cove` in `tests/run/generic_impls` prints its `expected.txt`.
2. **`src/sema/check_internal.h`.** Add `CopyNeed`, `CopyUse` and `CopyFacts` after `InlineCall`; make `check_type_parameter_conversion` a member that is not `static` (line 381); declare `check_copy_needs()` public after `check_inline_calls()` (line 257); add a `// check_copies.cpp` group after `check_generic_function` (line 507) with `note_assigned`, `note_copy_need`, `note_copy_use`, `note_self_pointers`, `check_copies_of`, `copied_by`, `broken_need`, `modifiable` and `held_params`; add `_copy_facts` and `_copy_roots` before `_inline_calls` (line 555); add `check_copies.cpp (what generic bodies need of their type arguments)` to the file list in the comment at the top.
3. **`src/sema/check_copies.cpp`** (new, with the license header): the helpers `holds_param` and `copy_spelling` in an anonymous namespace, then the members of step 2's group as `## Internal Structure` describes. `note_copy_use` pushes a concrete use to `_copy_roots` as well as to `_copy_facts[_function].uses`.
4. **Recording sites.**
    - `Checker::check_function_bounds` ([src/sema/check_type.cpp:228](../src/sema/check_type.cpp#L228)), last line: `note_copy_use(CopyUse{&function, nullptr, {}, nullptr, args, loc});`. Every use of a generic function, generic impl function or impl function with type parameters passes here: by name (`generic_function_type`) and as a method or `Tr::m(p)` (`generic_call_type`).
    - `Checker::assign_type` ([src/sema/check_expr.cpp:321](../src/sema/check_expr.cpp#L321)), after both operands are checked: `note_assigned(target, expr->loc);`.
    - `Checker::check_type_parameter_conversion` ([src/sema/check_expr.cpp:236](../src/sema/check_expr.cpp#L236)): `from` starts as `_types.decayed(value)`, and before the loop: when `to` and `from` are pointers, `from->base` is a `Param`, `to->base` is not, and `(from->base->quals & ~to->base->quals) == 0`, call `note_copy_need(*from->base->param, to, false, loc)`. The last condition leaves a conversion that drops a qualifier the body itself wrote (`const T *` to `void *`) to the C compiler, which reports it in every copy.
    - `Checker::bound_method_call_type` ([src/sema/check_impl.cpp:512](../src/sema/check_impl.cpp#L512)), after `call->receiver_type` is set: `note_copy_use(CopyUse{nullptr, &trait, name, call->receiver_type, member->name.type_arg_types, member->member.loc});` then `note_self_pointers(call, *found.declared, found.bound_type, trait);`. `note_self_pointers` compares each parameter of `decl_type(found.declared)` with `pointer_to(type_param(trait.trait_def->self_param))`; for each that matches, the value given there (parameter 0: `pointer_to(found.bound_type)`; parameter `i`: `decayed(call->args[i - 1]->sem)`) that is a pointer to a `Param` without `const` gets a `to_self` need, at the member's place for `self` and at the argument's otherwise.
    - `Checker::record_operator` ([src/sema/check_impl.cpp:658](../src/sema/check_impl.cpp#L658)), after `note_impl_call`: `note_copy_use(CopyUse{nullptr, &trait, method, type, {}, expr->loc});`.
5. **`src/sema/check.cpp`:** in `check_types`, call `checker.check_copy_needs();` after `checker.check_inline_calls();` (line 545). Check: `make PROFILE=release` builds through clang-tidy.
6. **Tests:** add `tests/diagnostics/const_type_arguments/` and `tests/errors/const_type_argument_sort/` as `## Expected Behaviour` gives them.
7. **Documents and decision files**, as `## Documentation Impact` lists them.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/check_copies.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/backend/instances.cpp` |
| Create | `tests/diagnostics/const_type_arguments/main.cove`, `geo.cove`, `expected.txt` |
| Create | `tests/errors/const_type_argument_sort/main.cove`, `expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/const-methods.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All rows are covered by the two tests below; none needs manual checking.

**`tests/diagnostics/const_type_arguments/`**, `geo.cove`:

```cove
struct Point { int x; int y; }
trait Show { void show(); void swap_with(Self *other) const; }
impl Show for Point {
    void show() { self.x++; }
    void swap_with(Point *other) const { (void)other; }
}
```

`main.cove`:

```cove
import geo;

void show_twice<T: geo::Show>(T x) { x.show(); }
void swap_two<T: geo::Show>(T a, T b) { a.swap_with(&b); }
struct Box<T> { T v; }
impl<T> Box<T> { void set(T x) { self.v = x; } }
impl Box<const int> { void set(const int x) { (void)x; } }
void fill<T>(Box<T> *b, T x) { b.set(x); }
void copy_box<T>(Box<T> *a, const Box<T> *b) { *a = *b; }
T first<T>(const T *p) { return *p; }
void peek<T>(T *p) { const void *q = p; (void)q; }
void never_used<T>(T x) { Box<const long> c = { 1 }; fill<const long>(&c, 2); (void)x; }
struct C { const int k; }

int main(void) {
    const geo::Point p = { 1, 2 };
    show_twice<const geo::Point>(p);
    swap_two<volatile geo::Point>(p, p);
    Box<const int> b = { 1 };
    fill<const int>(&b, 2);
    Box<C> d = {};
    Box<C> e = {};
    copy_box<C>(&d, &e);
    const int n = 3;
    (void)first<const int>(&n);
    peek<const int>(&n);
    return 0;
}
```

`expected.txt`, exactly (the prototype printed these lines):

```text
main.cove:12:54: error: 'main::fill<const long>' cannot be copied: it assigns to a 'const long', which is const (spec 8.4)
main.cove:8:34: note: through 'Box<const long>::set', used here
main.cove:6:41: note: 'Box<const long>::set' assigns here
main.cove:17:5: error: 'main::show_twice<const struct Point>' cannot be copied: it converts a 'const struct Point *' to a 'struct Point *', which discards its qualifiers (spec 8.4)
main.cove:3:40: note: 'main::show_twice<const struct Point>' converts here
main.cove:18:5: error: 'main::swap_two<volatile struct Point>' cannot be copied: it converts a 'volatile struct Point *' to a 'struct Point *', which discards its qualifiers (spec 8.4)
main.cove:4:53: note: 'main::swap_two<volatile struct Point>' converts here
main.cove:23:5: error: 'main::copy_box<struct C>' cannot be copied: it assigns to a 'struct C', which has a const member (spec 8.4)
main.cove:9:51: note: 'main::copy_box<struct C>' assigns here
```

What the rows pin:

| Use | Result | Why |
|---|---|---|
| `fill<const long>` inside `never_used<T>`, never copied | error at line 12 | a concrete use is checked wherever it is; the need is one copy away, in `Box<const long>::set` |
| `show_twice<const geo::Point>` | error | a bound's method that is not const takes the impl's unqualified `Self *` |
| `swap_two<volatile geo::Point>` | error at `&b` | a `T *` passed for a `Self *` parameter; any qualifier counts |
| `fill<const int>` | no error | `impl Box<const int>`'s `set` hides the generic one, and is not generic |
| `copy_box<C>` | error | a struct with a `const` member is not modifiable |
| `first<const int>` | no error | reading needs nothing |
| `peek<const int>` | no error | `const void *` keeps `const` |

**`tests/errors/const_type_argument_sort/main.cove`**, through std:

```cove
import std::sort;
import std::ops;

struct Slice<T> { T *data; size_t len; }
impl<T: ops::Ord> Slice<T> { void sort() { sort::sort<T>(self.data, self.len); } }

int main(void) {
    int a[3] = { 3, 1, 2 };
    Slice<const int> ro = { a, 3 };
    ro.sort();
    Slice<int> rw = { a, 3 };
    rw.sort();
    return 0;
}
```

`expect`: `'Slice<const int>::sort' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)`. Only `ro.sort()` is reported; `rw.sort()` is not.

Further cases the prototype showed, not in the tests: `sort::sort<const int>(a, 3)` reports through `std::sort::swap<const int>` at `sort.cove:46`; `v.push(4)` on a `List<const int>` reports `'List<const int>::push' cannot be copied: it assigns to a 'const int', which is const` with the note at `list.cove:117`; `v.free()` on it reports `converts a 'const int *' to a 'void *'` at `list.cove:141`. Existing uses with `const` arguments that only read keep working: `box::max<const geo::Point>` in `tests/run/generic_bounds`, `max<const geo::Point>` in `tests/run/const_methods`, `pass<const int>` in `tests/run/attribute_spellings`, and the `same<const int>` row of `tests/diagnostics/generic_bounds`.

---

## Verification

- `make` (debug_checked, through clang-tidy) and `make PROFILE=release` build.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 245 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 380 (all lines). Stage the new file first (`git add -N src/sema/check_copies.cpp`) so the diff counts it.
- `make test` through the guard, never directly: the two new tests pass, and no other test changes. Std's tests and doc examples instantiate no generic that writes with a qualified argument, which the prototype's `cove check --tests` of `tests/std` confirmed.
- Time: `cove check --tests` in a copy of `tests/std` takes as long as before, within run-to-run noise (the prototype: 10.7 to 13.4 s for both builds).

---

## Documentation Impact

- **`docs/spec.md` 8.4** ([line 1295](../docs/spec.md#L1295)): after the paragraph on conversions (line 1309), add a paragraph **What a body needs of its arguments**: a type argument keeps its qualifiers (8.3), so a copy's `T` is its argument; the three needs, as the table of `### Three needs` gives them; each use whose type arguments hold no type parameter is checked against the copies it makes, as 8.5 prints them, through hiding functions (8.6) and the impls of bound calls and operators (8.7, 8.8); a broken need is an error at the use, with a note per use on the way and one at the line with the need; an explicit cast converts with C's meaning and needs nothing. Give the `ro.sort()` example and its four lines, and the three rows `first<const int>` (allowed), `peek<const int>` (allowed) and `copy_box<C>` (error).
- **`docs/spec.md` 8.7** "Calling a bound's methods" ([line 1443](../docs/spec.md#L1443)): add that a method that is not const, called on a `T`, needs an argument without qualifiers (8.4).
- **`docs/spec.md` 9** "Decided: const self" ([line 1507](../docs/spec.md#L1507)): the second sentence ends after "passes a qualified pointer as `self`, which the C compiler reports" for `volatile` and `_Atomic` receivers only; a bound's method that is not const called on a `T` whose argument is qualified is an error at the use that makes the copy (8.4).
- **`docs/tour.md`**, Generics ([line 566](../docs/tour.md#L566)): after "it can copy, assign, take the address of and take the size of a `T`", add a sentence: a type argument keeps its qualifiers, so `push<const int>(&s, 3)` is an error at the call, since `push` assigns to a `T`.
- **`docs/rationale.md`**, Generics ([line 951](../docs/rationale.md#L951)): one paragraph before **Cost.**: a body is checked once, and the check also records what it needs of its arguments, so a `const` argument given to a body that writes is reported at the use, with the path, instead of by the C compiler inside the generic's file. **Cost.** gains nothing at run time; the check walks each use's copies once after the bodies. **Not chosen:** a written bound for writable arguments (every generic that writes would have to spell it, std's included, for what the body already shows); reporting the C compiler's errors with the use's line attached (the message would still be C's, about the generated code, and `cove check` and the editor, which run no C compiler, would see nothing).
- **`ARCHITECTURE.md`**, item 4 (line 8): after "`check_type_parameter_conversion` a conversion between a `T` and another type;" add: the body's needs of its arguments (`CopyNeed`: `note_assigned` from `assign_type`, the pointer rule of `check_type_parameter_conversion`, `note_self_pointers` from `bound_method_call_type`) and its generic uses (`CopyUse`, from `check_function_bounds`, `bound_method_call_type` and `record_operator`) are recorded per body in `Checker::_copy_facts`, and after every body `check_copy_needs` walks each concrete use's copies breadth-first (`check_copies_of`, `copied_by` through `copied_function` and `find_type_trait_impl`) and reports the first broken need at the use (`broken_need`, `src/sema/check_copies.cpp`). Item 5: `Instances::copy_name` finds a hiding function through `copied_function`, and `fits` uses `type_nesting` and `MAX_TYPE_ARGUMENT_DEPTH`, now in `src/sema/types.h`.
- **`.agents/ssot/generics.md`:** in Decisions, add: a qualified type argument given to a generic whose copies need it modifiable or unqualified is an error at the use (user decision to plan it, 2026-12-06, under accurate developer information). Add a Plan choices section, "from plan const-type-arguments, not the user's and open to change": needs inferred from the body; the three needs; the walk after all bodies, breadth-first, through hiding functions and bound impls; pointer conversions an error, not a warning; the message form. In Known gaps, add: an explicit cast of a `T *` to a pointer to another type needs nothing, as C23 allows it, so `-Wcast-qual` in a user's flags warns in the copy; a `?:` whose operands are a `T *` and a pointer to another type has a type the body cannot qualify, so its conversion is left to the C compiler; a use whose arguments nest deeper than 32 levels is not walked, and the backend reports it. If plan std-slices or std-const-element-access has added the gap "a generic that writes through a `T *` or to a `T`, given a const-qualified type argument … is reported by the C compiler inside the copy", delete it.
- **`.agents/ssot/const-methods.md`:** in Decisions and Known gaps, drop "a bound's method that is not const on a `T` whose type argument brings `const`" and the `show_twice<const geo::Point>` clause; say instead that it is an error at the use (spec 8.4).
- **`.agents/ssot/README.md`:** the Generics line gains "; a qualified type argument a copy cannot take is an error at the use".

---

## Potential Challenges

- **`CopyUse` built with designated initializers** that skip a field fails clang-tidy (`missing-field-initializers`, an error); build it positionally.
- **Diagnostic order:** iterate `_copy_roots`, a vector in check order, never `_copy_facts`, an unordered map.
- **Plan std-sort-with** also changes `Instances::copy_name` (copies keyed by an `inline` function argument). Whichever lands second applies its change to the other's version; the walk keys copies by function and type arguments only, which is right for those copies too, since a function argument changes no qualifier.
- **Plans std-slices and std-const-element-access** say a `.sort()` on a `Slice<const T>` is reported only inside `lib/std/sort.cove`. After this plan it is reported at the call; a test or document example they convert that sorts `as_slice()` now fails at its own line, which is the intended way to find it.

---

## Critical Files

- [src/sema/check_inline.cpp](../src/sema/check_inline.cpp): the precedent, calls recorded during checking and judged after every body.
- [src/backend/instances.cpp](../src/backend/instances.cpp): `copy_name`, `bound_callee`, `fits`; the walk must resolve uses exactly as these do.
- [src/sema/check_expr.cpp:216](../src/sema/check_expr.cpp#L216): `reject_type_parameter` and `check_type_parameter_conversion`, the once-check of generic bodies.
- [src/sema/check_impl.cpp:433](../src/sema/check_impl.cpp#L433): `generic_call_type` and `bound_method_call_type`.
- [src/sema/check_type.cpp:215](../src/sema/check_type.cpp#L215): `check_bounds` and `check_function_bounds`, where every use with type arguments passes.
- [src/sema/types.cpp:639](../src/sema/types.cpp#L639): `TypeTable::substitute`, which keeps an argument's qualifiers and adds the parameter's.
- `docs/spec.md` 8.3 to 8.8.

---

## Non-Goals

- **Struct instances:** `Box<const int>` alone needs nothing; only function bodies have needs. Assigning to an instance's member in ordinary code is the user's own line, which the C compiler reports there.
- **Errors C reports in every copy,** such as `const T x; x = a;` or `const T *` converted to `void *`, which do not depend on the argument: they stay with the C compiler, as they do today.
- **Explicit casts, `?:` mixing a `T *` with another pointer type, and over-deep arguments:** recorded as gaps in `generics.md` (`## Documentation Impact`).
- **Ordinary code on `volatile` or `_Atomic` receivers:** unchanged (spec 9, Decided: const self).

---

## Notes

[^after-all-bodies]: A body's needs are complete only after its body is checked, and a use may be checked first: `sort::sort` calls `quicksort`, which calls itself and `small_sort`, all in one module, and a user's module may be checked in any order relative to std's within an import cycle. Checking a use at the moment it is met would need the callee's needs before its body is checked. Recording both and judging after every body needs no ordering.

[^inferred]: A written marker, such as a bound that says a `T` must be modifiable, would make every std generic that writes spell it, `swap`, `List::push` and the sort's helpers among them, for a fact each body already shows. The inferred needs keep the language as it is and change only where the error is reported. Rust has no qualified type arguments, and C++ reports the error in the instantiation with a "required from here" trail; this design gives the trail with Cove's own message and needs no C compiler.

[^which-places]: Checked against clang 20 while planning: `const int x; (void)x;` at block scope draws no diagnostic, so a `T` declared without an initializer needs nothing. An explicit `(void *)p` of a `const int *` draws nothing without `-Wcast-qual`, which only `tests/run.sh`'s strict flags enable, so casts need nothing. A conversion of `const int *` to `void *` is a C23 constraint violation (6.5.16.1, which argument passing and `return` follow); clang reports it as a warning by default and an error under `-Werror`, so Cove reports it as an error, as it does for every other constraint it checks.

[^bfs]: With `sort::sort<const int>`, a depth-first walk could report a write several calls deep, through `quicksort` and its helpers, while `sort` calls `swap` directly. Breadth-first order finds `swap`, one step away. Each walk keeps its own set of visited copies, so recursion (`quicksort` calling itself) ends, and a node is never judged from a half-finished visit. The cost is one walk per concrete use over the copies it reaches; std's own check showed no measurable change.

[^spelling]: The `main::` prefix of a function in module `main` comes from `Symbol::module->name`; std's read `std::sort::swap`. An instance's `TagInfo::name` is `struct List<const int>`, so `without_keyword` drops the keyword, as messages name `Slice::sort` today (spec 8.7's bound errors).

---

## Implementation Notes

- **Concrete uses are walked only as roots.** The plan's walk reached every use of a step's body. `note_copy_use` instead records a use whose arguments hold no type parameter only in `_copy_roots`, and any other only in its body's `CopyFacts::uses`. A concrete use inside a generic body names the same copy in every copy of that body, so it is checked once, as a root; walking it again from each copy of the body around it would have reported the same broken copy a second time, at each use of the outer generic, with a longer path.
- **Drift: `Instances::copy_name`** had gained plan std-sort-with's `functions` argument (copies for `inline` function parameters), as `## Potential Challenges` foresaw. `copied_function` replaces only its first lines; a copy for functions is keyed by its generic and type arguments in the walk, which is right, since a function argument changes no qualifier.
- **Further documents:** plan std-const-element-access recorded the gap this plan closes in `.agents/ssot/element-access.md` and plan std-slices in `.agents/ssot/slices.md` and `docs/std/slice.md`; all three now say that a `.sort()` on a `Slice<const T>` is reported at the call. The gap line in `.agents/ssot/generics.md` that plan std-const-element-access added is replaced by the three gaps this plan leaves.
- **`check_copies.cpp`** has no comment at its top after the license header, as `check_inline.cpp`, its precedent, has none; the file list at the top of `check_internal.h` names it.
- **Audit round 1, temporary receivers.** Invariant: a `to_self` need on `self` holds only where the copy passes the receiver's own address. A receiver that is not an lvalue is copied into `(<type>[1]){ x }`, whose type `Instances::spelled_type` prints without qualifiers, so its copy passes an unqualified pointer and C accepts it (spec 3.4: a copy of such a receiver takes any method). `note_self_pointers` now starts after `self` for `ReceiverKind::Temporary`; only `broken_need` reads `to_self` needs. Spec 8.4's table says "on a receiver that is an lvalue".
- **Audit round 1, `_Atomic` and `void *`.** Invariant: a pointer-target need breaks only on a qualifier whose loss C rejects. Clang converts an `_Atomic int *` to `void *` without a diagnostic, so `broken_need` leaves `QUAL_ATOMIC` out of the comparison for a target need; for a `to_self` need it stays, since C rejects an `_Atomic struct P *` given for a `struct P *`. Spec 8.4's table says so.
- **Audit round 1, coverage.** `tests/run/const_type_arguments`, compiled under the strict flags, holds the uses Cove allows: the reads, the hiding impl, a method that is not const on a temporary receiver with a `const` argument, and `free` of an `_Atomic int *` through a generic; it failed on both cases above before the fixes. The diagnostics test gained three rows: an operator into a generic `ops::Add` impl, a bound call into a generic trait impl, and a `T *` given to a `void *` parameter with a `const` argument.
- **Size.** The two fixes bring `src/` to 242 code lines (budget 245) and 383 in all (budget 380): three lines over, from the temporary-receiver comment and the `_Atomic` rule.
- **Audit round 2, the rules restated.** Spec 9's const self entry, `.agents/ssot/const-methods.md` and the plan choices in `.agents/ssot/generics.md` now state round 1's two rules as `broken_need` and `note_self_pointers` apply them: `self` needs an unqualified argument only on a receiver that is an lvalue, and `_Atomic` is exempt from every pointer-target need, since C converts an `_Atomic T *` to `void *` and reports any other pointee as incompatible pointer types itself.
