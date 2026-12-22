---
depends-on: [float-bound]
---

# Impls on Vector and Matrix Families, with Per-Function Hiding — Implementation Plan

## Overview

An impl may be written on a whole family of vector or matrix types: `impl<T: ops::Float> T<3> { … }` and `impl<T: ops::Float> Named for T<3> { … }` give their functions to `float<3>` and `double<3>`, and `impl<T: ops::Float> T<4,4>` to both 4×4 matrices. A *family* is the set of vector types with one lane count, or of matrix types with one shape, whose lanes are `float` or `double`. Beside a family impl, an impl on one member hides the family's functions function by function. `impl double<3> { int f() … }` hides only `f`. `impl Named for double<3> { int name() … }` may leave out `kind`, which the family's `impl Named` then gives `double<3>`. The same per-function hiding applies to an instance of a generic struct beside its generic impls. Today both heads are the error "impl blocks attach to structs, …" ([src/sema/collect_impls.cpp:170](../src/sema/collect_impls.cpp#L170)). This is plan 3 of the lane-type generics redo ([research/lane-type-generics.md](../research/lane-type-generics.md), sections 5.3 and 5.4). Line numbers are at 312476b4, the tip of plan 2.

A family is one more kind of generic owner in plan 0's single impl table ([src/sema/impls.h](../src/sema/impls.h)). It has a symbol, as a generic struct has, whose `TypeFunctions` hold the family impls' functions. A member type reaches them as an instance reaches its generic's, through `shared_symbol`. Each existing rule the feature changes gets one answer, most of them in [src/sema/impls.cpp](../src/sema/impls.cpp), and the old entry points go. Among them are the type an impl is on, the type an owner has for given arguments, a generic impl's arguments for a type, hiding, and the receiver of a method call. Collection ([src/sema/collect_impls.cpp](../src/sema/collect_impls.cpp)) makes the family's symbol. The checker ([src/sema/check_impl.cpp](../src/sema/check_impl.cpp), [check_type.cpp](../src/sema/check_type.cpp)), the printer ([src/backend/c_printer.cpp](../src/backend/c_printer.cpp), [c_statements.cpp](../src/backend/c_statements.cpp)) and the editor index ([src/sema/index.cpp](../src/sema/index.cpp)) read those answers. `lib/` does not change. Plan 4 rewrites `std::math` on top of this plan.

**Budget.** `src/`: at most 190 added code lines, counted by the formula in `## Verification`, and at most 140 more added than removed. The estimate is about 153 added and 50 removed ([Addendum: Size](#addendum-size)). With comments and blank lines, at most 320 added lines. `tests/`: at most 400 added lines.

---

## Architecture Decisions

### Eight rules change, each answered in one place

| Rule at 312476b4 | Readers at 312476b4 | New single answer |
|---|---|---|
| A. A generic impl is on a generic struct. Its arguments for a type are that instance's tag arguments. | `impl_arguments` (impls.cpp:285) and its 8 callers; `collect_impl`'s not-generic check (collect_impls.cpp:390); `resolve_impl_struct`'s type-name head (collect_impls.cpp:156) | `impl_arguments` also reads a family member's lane. `family_symbol` in collection makes a family's symbol, and `is_family(owner)` exempts it from the not-generic check. |
| B. The type an impl is on, which `Self` names, is `impl_target_type` in the checker and `owner_type` elsewhere. | 8: `Checker::impl_target_type` (check_impl.cpp:198) through 5 callers (check_impl.cpp:142, :245, :259, :348; check_type.cpp:212), `qualifier_type`'s `Self` (resolve.cpp:1173), `lower_named`'s `Self` (check_type.cpp:162), `name_text`'s `Self` (c_printer.cpp:905) | `impl_type(types, const ImplDecl &)`. `impl_target_type` is removed. |
| C. The type an owner has for given impl arguments is `instance_tag(owner, args)`. | 4: `copied_function` (impls.cpp:301), `copy_spelling` (check_copies.cpp:46), `impl_target_type` (check_impl.cpp:209), `cove_function_name` (c_statements.cpp:561, which glues the owner's name to the arguments) | `owner_instance(types, owner, args)`. |
| D. A type's shared symbol is an instance's generic or a C struct's declared twin. | `shared_symbol` (impls.cpp:61), read by `add_shared_functions` (:181) and `functions_of` (:192) | the same function, which also maps a `float` or `double` vector or matrix to its family. |
| E. An own trait impl replaces the shared trait impl whole, so it must define every function of the trait. | `add_unhidden` (impls.cpp:93); `check_trait_conformance` (check_impl.cpp:281); `check_replaced_arguments` (check_impl.cpp:243); `satisfies` (check_type.cpp:280), which records the entry's impl | `add_unhidden` merges the shared entry's functions into the own entry, so own names win. Conformance lets a function be missing when the replaced entry gives it and that generic impl applies (`impl_applies`). |
| F. Only an impl on one instance hides, and only an instance's generic's functions. | 3: the `instance` gate in `check_impls` (check_impl.cpp:168), the `Tag` gate in `replaced_function` (tests.cpp:73–77), `shared_of` (impls.cpp:79), read by `hidden_function` and `replaced_trait` | `shared_of` returns the shared entry only for a generic or a family, so a C struct's declared twin hides nothing. The two gates go. |
| G. A method's receiver is a struct: `MemberLookup::owner` is a `TagInfo *`. | 4: set at check_type.cpp:853 and :902, read at check_impl.cpp:445 into `method_call_type` (:465); `lookup_impl_member` (check_type.cpp:959) sets none, so a vector receiver loses its arguments | `MemberLookup::owner` is the receiver's `const SemType *`, set by `lookup_impl_member` and `lookup_unpromoted`. Line 853 goes. |
| H. The index's own spellings of types are the instances' (`struct Pair<int>`). | `typedef_names` (index.cpp:1115), read by `alias_lines` | `typedef_names` also adds each family's `float` and `double` members (`double<3>`), built with `owner_instance`. |

The precedent is plan 0's instance-to-generic sharing. An instance `Box<char>` has no impls of its own until `impl Box<char>` gives it some, and it reaches `impl<T> Box<T>` through `shared_symbol` ([src/sema/impls.cpp:61](../src/sema/impls.cpp#L61)), which gives the generic's symbol. A family symbol takes the generic's place: `float<3>` reaches the family's impls the same way, and `impl double<3>` is the instance's own impl.[^precedent]

### A family is a symbol with no module and a type over its own lane parameter

`ImplTable::families` maps a key to a `Family`, which holds a `TypeParam lane` named `T`, with no bound, and a `Symbol`. The symbol has kind `Tag` and no module, as a built-in type's has (`Symbol::is_c_struct()` is then true). Its `type` is `T<3>` or `T<4,4>` over `lane`, built with the raw `TypeTable::vector` and `TypeTable::matrix`. Its `name` is `describe_type(type)`. The key is the shape: `x3` for a vector of 3 lanes, `x4x4` for 4 columns of 4 rows.

| Head | Family key | Family name | C name of `f` in module `grid` |
|---|---|---|---|
| `impl<T: ops::Float> T<3>` | `x3` | `T<3>` | `grid__T_x3__f` |
| `impl<U: ops::Float> U<3>` | `x3` | `T<3>` | `grid__T_x3__f` |
| `impl<T: ops::Float> Named for T<2,2>` | `x2x2` | `T<2,2>` | `grid__T_x2x2__grid__Named__f` |

The family's own lane is unbounded, so `shared_symbol` of the family's own type is null, and the family never shares with itself.[^own-lane]

### Only one head form makes a family

A head is a family head when its type, through pointers, is an unqualified name with a lane count that names one of the impl's type parameters. A family head must be that name itself: no pointer, no qualifier, and exactly one impl type parameter. Otherwise the impl is the error "an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or 'impl<T: ops::Float> T<3,3>': one type parameter, as the unqualified lane type, and no pointer (spec 8.6)". Extra bounds on the parameter are allowed, and the family impl then applies only to the members whose lane satisfies them.

The checker's `lower_type(impl.decl->type)` in `check_impls` lowers the head, so plan 2's errors report a bad lane or count exactly: `impl<T> T<4>` gets "a vector's lanes are … not 'T'; a type parameter is one only with the bound 'ops::Float' (spec 7.11)", and `T<5>` gets "… does not fit …". Collection clamps a count it cannot read to 0, so such a family never matches a real type.[^bad-heads]

### `impl_type` is the one answer to "which type is this impl on"

```cpp
const SemType *impl_type(TypeTable &types, const ImplDecl &impl);
```

`impl_type` returns `owner_instance` of `impl.target.sym` with the impl's own type parameters as arguments:

| Impl | `impl_type` |
|---|---|
| `impl Point` | `struct Point` |
| `impl<T> Box<T>` | `struct Box<T>` (T the impl's parameter) |
| `impl Box<char>`, `impl CharBox` | `struct Box<char>` |
| `impl int`, `impl double<3>` | `int`, `double<3>` |
| `impl<T: ops::Float> T<3>` | `T<3>`, T the impl's parameter, which has the bound `Float` |

The checker, name resolution and the printer read `Self` through it, and the printer substitutes the copy's arguments into it.[^self-readers]

### `owner_instance` is the one answer to "the type an owner has for these arguments"

```cpp
const SemType *owner_instance(TypeTable &types, const Symbol &owner, const std::vector<const SemType *> &args);
```

With no arguments it returns `owner_type(types, owner)`. For a family it substitutes `args[0]` for the family's lane parameter. Otherwise it returns `types.tag_type(types.instance_tag(owner, args))`.

| Owner | Arguments | Result |
|---|---|---|
| `Box` | `{long}` | `struct Box<long>` |
| family `T<3>` | `{double}` | `double<3>` |
| family `T<2,2>` | `{float}` | `float<2,2>` |
| `int`'s type symbol | `{}` | `int` |

`copied_function`, `copy_spelling`, `impl_type` and the names file's `cove_function_name` call it. The names file then spells a copy after the type it belongs to: `grid::float<3>::f`, `grid::Box<long>::f`.

### `impl_arguments` reads a family member's lane

A generic impl's arguments for a vector are `{lane}`, and for a matrix `{element}`, read with the file-local `lane_type(type)`: a vector's `base`, a matrix's `base->base`. For a struct instance they stay its tag arguments. Every caller of `impl_arguments` keeps calling it unchanged.

### Hiding is per function

`add_unhidden` adds the shared symbol's functions that the own entry does not have:

- Inherent methods and statics: unchanged, `insert` keeps a name the own entry has.
- A trait the own entry lacks: the shared entry is appended, as today.
- A trait the own entry has: the shared entry's functions are inserted into the own entry's `functions`, so own names win. The own entry's `impl` stays the own impl.
- `impls` lists a shared impl when its trait entry was taken whole, or when one of its `defined` functions survives, that is, `counterpart(own, *f) == f`. A shared impl whose functions are all hidden is not listed.[^advisory]

| Own impls of `double<3>` | Family impls | `double<3>` has |
|---|---|---|
| `impl double<3> { f }` | `impl<T: ops::Float> T<3> { f, s, calls }` | own `f`; the family's `s`, `calls` |
| `impl Named for double<3> { name }` | `impl<T: ops::Float> Named for T<3> { name, kind }` | own `name`; the family's `kind`, both in one `Named` entry |
| none | `impl<T: ops::Float> Named for T<3>` | the family's entry, whole |

### A partial trait impl is allowed where the generic impl gives the rest

`check_trait_conformance` accepts a trait function missing from an own impl when `replaced_trait(impl)` has that function and `impl_applies(*replaced->impl, impl_type)` holds. When the replaced entry has the function but the generic impl does not apply, the message says so: "impl of trait 'Named' for 'float<3>' is missing 'kind', which the generic impl of 'Named' would give, but its bounds do not hold for 'float<3>' (spec 3.3, 8.6)". Otherwise the message is the plain "is missing" error of today.

`impl_applies(impl, type)` is the bound loop of `satisfies` (check_type.cpp:307–318), moved into its own function. `satisfies` calls it. A complete own impl still needs nothing of the instance's arguments, as spec 8.6 says today.[^applies]

Plan 1's `check_replaced_arguments` already requires an own trait impl to give the generic impl's trait arguments. Its message changes from "the generic impl it replaces gives" to "the generic impl whose functions it hides gives".

### Only a generic's or a family's functions are hidden

`shared_of(table, impl)` returns the shared symbol's entry only when that symbol `is_generic()` or `is_family`. A C struct's declared twin then hides nothing: C counts the two as one type, and spec 8.6's hiding is about generics. The `instance` gate in `check_impls` and the `Tag` gate in `replaced_function` go. Signature checking and the test-build rule (spec 7.8) then cover family members' impls with no new code.

### A method call's owner is the receiver's type

`MemberLookup::owner` becomes `const SemType *owner`. `lookup_impl_member(type, name)` sets it to `type` on a found method, and `lookup_unpromoted` to `_types.tag_type(tag)`. `lookup_at_depth` stops overwriting it (check_type.cpp:853). `method_call_type(call, function, const SemType *owner)` passes `owner` straight to `generic_call_type`, so `vf.f()` on a `float<3>` binds the family's `T` to `float`.

### The index names a family's members by their own spelling

`typedef_names` adds, for each family and for each lane `float` and `double`, the member's own spelling at `NO_TARGET`: `float<3>`, `double<3>`, `double<2,2>`. `alias_lines` then writes alias lines for them, so `cove query def grid::double<3>::kind` answers the family's `kind`. Member and static lines need no change: `function_type` already substitutes `impl_arguments`, which now reads the lane. A `static` line for `Vec3d::s` therefore gives `int (const double *)`, the substituted type.

---

## Public API

In [src/sema/impls.h](../src/sema/impls.h):

```cpp
/** A family of vector or matrix types: one lane count or shape, for every `float` and `double` lane (spec 8.6). */
struct Family {
    /** The lane parameter of `symbol.type`, named `T`, with no bound. */
    TypeParam lane;

    /** The family's symbol: no module, named `T<3>`, its type `T<3>` over `lane`. */
    Symbol symbol;
};

struct ImplTable {
    // ... existing fields ...

    /** Each family an impl is on, by family_key (spec 8.6). An unordered_map never moves its values. */
    std::unordered_map<std::string, Family> families;
};

/** The key of the family of the vector or matrix `type`: its counts, `x3`, or `x4x4` (columns, then rows). */
std::string family_key(const SemType *type);

/** True if `owner` is a family's symbol: its type is a vector or matrix of a type parameter. */
bool is_family(const Symbol &owner);

/**
 * The type `owner` has with its impls' type arguments `args`: owner_type without any, a family's member, else a
 * generic struct's instance (spec 8.6).
 */
const SemType *owner_instance(TypeTable &types, const Symbol &owner, const std::vector<const SemType *> &args);

/** The type `impl`'s functions belong to, which `Self` names: owner_instance with the impl's own parameters. */
const SemType *impl_type(TypeTable &types, const ImplDecl &impl);

/**
 * The type arguments `type` gives `impl`'s type parameters (spec 8.6): an instance's for a generic struct's impl, a
 * vector's lane or a matrix's element for a family's, else none.
 */
std::vector<const SemType *> impl_arguments(const ImplInfo &impl, const SemType *type);   // doc comment changes
```

In [src/sema/check_internal.h](../src/sema/check_internal.h):

```cpp
struct MemberLookup {
    /** Method: the receiver's type, an instance for a generic impl's method (spec 8.6). */
    const SemType *owner = nullptr;                                         // was TagInfo *
};

const SemType *method_call_type(Expr *call, const Symbol &function, const SemType *owner);   // was TagInfo *owner

/** True if `type`'s arguments satisfy the bounds of generic impl `impl`'s parameters (spec 8.6, 8.7). */
bool impl_applies(const ImplInfo &impl, const SemType *type);

// removed: const SemType *impl_target_type(const ImplInfo &impl);
```

In [src/backend/instances.h](../src/backend/instances.h):

```cpp
/** impl_type of `impl` with the arguments of the copy being printed put in (spec 8.6). */
const SemType *copy_impl_type(const ImplDecl &impl);
```

---

## Internal Structure

`family_symbol` in collect_impls.cpp, file-local:

```cpp
/** The symbol of the family `head` names, `T<3>` or `T<4,4>`, made by the first impl on it (spec 8.6). */
Symbol &family_symbol(Program &program, const Type &head) {
    auto count = [](const Ident &text) { return static_cast<uint8_t>(std::clamp(decimal_count(text.name), 0LL, 255LL)); };
    // build `type` from a fresh TypeParam: vector(type_param(lane), count(head.lanes)), wrapped in
    // matrix(column, count(head.columns)) when head.columns.name is not empty
    // try_emplace(family_key(type)); when new: lane.name.name = "T", symbol.kind = Tag, symbol.name =
    // describe_type(type), symbol.loc = head.loc, symbol.type = type
}
```

The lane `TypeParam` must be the one stored in the map entry: build the type only after `try_emplace`, from `entry->second.lane`, because `type_param` interns by the parameter's address.

`owner_instance` in impls.cpp:

```cpp
const SemType *owner_instance(TypeTable &types, const Symbol &owner, const std::vector<const SemType *> &args) {
    if (args.empty() || (owner.type != nullptr && !is_family(owner))) {
        return owner_type(types, owner);
    }

    return is_family(owner) ? types.substitute(owner.type, {{lane_type(owner.type)->param, args[0]}})
                            : types.tag_type(types.instance_tag(owner, args));
}
```

`shared_symbol`'s new case, before its `return`:

```cpp
const SemType *lane = lane_type(type);   // null unless a vector or matrix
auto family = lane != nullptr && is_float_or_double(lane) ? table.families.find(family_key(type)) : table.families.end();
```

and the result is `family->second.symbol` when found. `is_float_or_double` is true for a `T` bounded by `Float`, so inside a family body, `T<3>` reaches the family too.

The new trait branch of `add_unhidden`:

```cpp
for (const TraitFunctions &trait : shared.traits) {
    auto mine = std::ranges::find(own.traits, trait.impl->trait,
                                  [](const TraitFunctions &entry) { return entry.impl->trait; });

    if (mine == own.traits.end()) {
        own.traits.push_back(trait);
    } else {
        mine->functions.insert(trait.functions.begin(), trait.functions.end());   // keeps own names
    }
}

for (const ImplInfo *impl : shared.impls) {
    bool whole = impl->trait != nullptr && own.implemented(*impl->trait)->impl == impl;
    bool gives = std::ranges::any_of(impl->defined | std::views::values,
                                     [&](const Symbol *function) { return counterpart(own, *function) == function; });

    if (whole || gives) {
        own.impls.push_back(impl);
    }
}
```

The trait loop must run before the `impls` loop, because `whole` reads the merged entries.

---

## Ordered Implementation Steps

1. **impls.h and impls.cpp: the family and its answers.** Add `Family`, `ImplTable::families`, `family_key`, `is_family`, `owner_instance`, `impl_type` and the file-local `lane_type`, as `## Public API` and `## Internal Structure` give them. `is_family(owner)` is `owner.type != nullptr && lane_type(owner.type) != nullptr && lane_type(owner.type)->kind == SemKind::Param`. Rewrite `impl_arguments` (impls.cpp:285): when `impl.decl->type_params` is not empty, a `Tag` type gives its tag arguments, and a type with a `lane_type` gives `{lane_type(type)}`. In `copied_function` (impls.cpp:300–301), replace `types.tag_type(types.instance_tag(*generic.impl->type, {args.begin(), own}))` with `owner_instance(types, *generic.impl->type, {args.begin(), own})`. Check: `make PROFILE=release` builds.

2. **impls.cpp: sharing and hiding.** Add the family case to `shared_symbol` (impls.cpp:61). Rewrite `add_unhidden` (impls.cpp:93) as `## Internal Structure` gives it. In `shared_of` (impls.cpp:79), return the entry only when `own->shared` is not null and `own->shared->is_generic() || is_family(*own->shared)`. Update the doc comments of `TypeFunctions`, `shared_of`, `hidden_function` and `replaced_trait` to say "a generic's or a family's" and "function by function". Check: `grep -n 'own.implemented(\*impl->trait) == nullptr' src/sema/impls.cpp` finds nothing.

3. **collect_impls.cpp: family heads.** Add the file-local `family_head(const ImplDecl &impl)`. It walks `impl.type` through `TypeKind::Pointer`. It returns the innermost `Type` when that type is `TypeKind::Named`, its `lanes.name` is not empty, its `name.segments` has one segment, and that segment's name is the name of one of `impl.type_params`. Otherwise it returns null. Add `family_symbol` as `## Internal Structure` gives it. At the top of `resolve_impl_struct`'s `impl.type != nullptr` branch (collect_impls.cpp:156), when `family_head(impl)` is not null:
    - report the family-form error at `impl.loc` and return null when the head is not `impl.type` itself, when `head->quals != 0`, or when `impl.type_params.size() != 1`;
    - else return `&family_symbol(program, *head)`.

    In `collect_impl` (collect_impls.cpp:390), the not-generic check becomes `!type->is_generic() && !is_family(*type) && …`. In `impl_function_c_name` (collect_impls.cpp:319), remove `<` and `>` from the mangled form (`std::erase(type, '<'); std::erase(type, '>');`), so `<T>_x3` becomes `T_x3`. Check: the scratch file `impl<T: ops::Float> T<3> { int f() const { return 1; } }` beside `int main() { float<3> v = {}; return v.f() - 1; }` passes `cove run`.

4. **check_type.cpp and check_internal.h: `impl_applies`, `Self`.** Move the bound loop of `satisfies` (check_type.cpp:307–318) into `Checker::impl_applies(const ImplInfo &impl, const SemType *type)`. `satisfies` records `entry->impl` and each function's `impl` of the entry in `_program.bound_impls[_module]`, then returns `impl_applies(*entry->impl, unqualified)`. In `lower_named` (check_type.cpp:162), return `path.self_impl != nullptr ? impl_type(_types, *path.self_impl) : owner_type(_types, *path.sym)`. In `lower_trait_arguments` (check_type.cpp:212), call `impl_type(_types, *impl.decl)`.

5. **check_impl.cpp: remove `impl_target_type`, conformance.**
    - Replace each `impl_target_type(impl)` (check_impl.cpp:142, :245, :259, :348) with `impl_type(_types, *impl.decl)`. Delete `Checker::impl_target_type` (check_impl.cpp:197–212) and its declaration (check_internal.h:636).
    - In `check_impls`, delete the `instance` gate (check_impl.cpp:168): `is_function` is `item->kind == GroupKind::Declarations`. The arguments of the hidden function become `impl_arguments(*hidden->impl, head)`.
    - In `check_trait_conformance` (check_impl.cpp:281), compute `replaced_trait(_impls, impl)` once. For a declared function the impl does not define, look it up in the replaced entry. When it is there and `impl_applies(*replaced->impl, impl_type(_types, *impl.decl))` holds, accept the omission. When it is there and the impl does not apply, report the bounds message of `## Architecture Decisions`. Else report today's message. The note "'kind' is declared here" stays for both errors.
    - In `check_replaced_arguments`, change "the generic impl it replaces gives" to "the generic impl whose functions it hides gives", and update the comment above it.

    Check: `grep -rn 'impl_target_type' src/` finds nothing.

6. **Method receivers.** In check_internal.h:172, make `MemberLookup::owner` a `const SemType *` and update its doc comment. In `lookup_impl_member` (check_type.cpp:963), a found method's `MemberLookup` gets `.owner = type`. In `lookup_unpromoted` (check_type.cpp:902), `.owner = _types.tag_type(tag)`. Delete check_type.cpp:853 (`hit.owner = …`). In the built-in branch of check_expr.cpp (2280–2281), the static fallback's `MemberLookup` gets `.owner = target`. In `method_call_type` (check_impl.cpp:465), take `const SemType *owner` and pass it to `generic_call_type` as is. Check: `grep -rn 'TagInfo \*owner' src/sema/check_internal.h` finds nothing.

7. **resolve.cpp, check_copies.cpp, tests.cpp.** In `qualifier_type` (resolve.cpp:1173), return `impl_type(_types, *_self_impl)` for `Self`. In `copy_spelling` (check_copies.cpp:45–47), the owner is `without_keyword(describe_type(owner_instance(types, *function.impl->type, {copy.args.begin(), own})))`. In `replaced_function` (tests.cpp:73–77), delete the `type` test, so it is `hidden_function` and the module test alone.

8. **The printer.** Add `Instances::copy_impl_type(const ImplDecl &impl)`, returning `substituted(impl_type(_types, impl))`. In `name_text` (c_printer.cpp:905–907), replace the `note_struct_types` block with: when `path.self_impl != nullptr` and `sym->type != nullptr`, return `active_instances().spelled_type(active_instances().copy_impl_type(*path.self_impl))`. In `cove_function_name` (c_statements.cpp:560–561), the type part is `describe_type(active_instances().copy_impl_type(*impl->decl))` when `function.impl_type_params()` is not null, else `impl->type->name`, then `without_keyword`; `arguments_text(function.impl_type_params())` goes from that line. Check: in a scratch project with the step 3 file, `build/debug/<name>.cove-names` has a line `function|grid__T_x3__f__float|grid::float<3>::f|…` (tabs shown as `|`).

9. **The index.** In `typedef_names` (index.cpp:1115), after the instance loop, add each family's members: for each entry of `_program.impls.families` and each of `BuiltinKind::Float` and `BuiltinKind::Double`, `owner_instance(_program.types, family.symbol, {_program.types.builtin(lane)})`, at `NO_TARGET`, named by `describe_type`. Update the doc comment of `typedef_names`.

10. **Tests.** Extend `tests/project/test_impl_grid.sh` as `## Expected Behaviour` gives it. Change line 6 of `tests/diagnostics/trait_type_parameters/expected.txt` to the reworded message. Run the grid script, `tests/diagnostics/trait_type_parameters`, `tests/run` and `tests/errors` filtered to `generic`, `impl`, `vector` and `matrix`, and `cove test` of `tests/std`. Each is a heavy job, so run them one at a time.

11. **Documentation, ARCHITECTURE.md and ssot**, as `## Documentation Impact` lists them.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `tests/project/test_impl_grid.sh` |
| Modify | `tests/diagnostics/trait_type_parameters/expected.txt` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/7-11-vector-types.md` |
| Modify | `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/conventions.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/build/queries.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generic-impls.md` |
| Modify | `.agents/ssot/impls-and-traits.md` |
| Modify | `.agents/ssot/vector-types.md` |
| Modify | `.agents/ssot/matrix-types.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### The grid

`tests/project/test_impl_grid.sh` gains five columns, two rows and two check kinds. Existing GRID and main.cove line numbers must not move:

- Append the new fixture after the last line of grid.cove's heredoc (`long long_measure…`, script line 178).
- Add main.cove's new variables and prints after script line 264, before `return 0;`.
- Add the trait `Local` after `local_measure` at the end of main.cove.
- Append the new tests at the end of main_test.cove.

The new columns:

- **C12**: family impls on `Vec3f vf = { 76, 0, 0 }`.
- **C13**: an inherent impl on one member beside the family, on `Vec3d vd = {}`.
- **C14**: partial trait impls on that member, on `vd`.
- **C15**: the matrix family, on `Mat2d md = {}`.
- **C16**: a partial trait impl on a generic struct's instance, on `grid::Box<short> bs = { .v = 1 }`.

Appended to grid.cove (the `DOC` markers become doc comments through the script's `sed`):

```cove
/** Three floats. */
typedef float<3> Vec3f;

/** Three doubles. */
typedef double<3> Vec3d;

/** Two by two doubles. */
typedef double<2,2> Mat2d;

impl<T: ops::Float> T<3> {
    /** DOC */
    int f() const { return 71; }

    /** DOC x */
    static int s([[maybe_unused]] const T *x) { return 72; }

    /** DOC */
    int calls() const {
        Self copy = *self;

        return copy.f();
    }

    /** DOC */
    int calls_name() const { return self.name(); }

    /** DOC */
    int calls_s() const { return Self::s(nullptr); }
}

impl<T: ops::Float> Named for T<3> {
    int name() const { return 73; }
    static int kind() { return 74; }
}

impl<T: ops::Float> Measure<T> for T<3> {
    T size() const { return (*self)[0]; }
    static int unit() { return 77; }
}

impl double<3> {
    /** DOC */
    int f() const { return 81; }

    /** DOC */
    int g() const { return Self::s(nullptr) + 10; }
}

impl Named for double<3> {
    int name() const { return 83; }
}

impl Measure<double> for double<3> {
    double size() const { return 86; }
}

impl<T: ops::Float> T<2,2> {
    /** DOC */
    int f() const { return 91; }

    /** DOC x */
    static int s([[maybe_unused]] const T *x) { return 92; }

    /** DOC */
    int calls() const { return self.f(); }
}

impl<T: ops::Float> Named for T<2,2> {
    int name() const { return 93; }
    static int kind() { return 94; }
}

impl Named for Box<short> {
    int name() const { return 103; }
}

/** DOC x */
int vec_f<T: ops::Float>(const T<3> *x) { return x.f(); }

/** DOC x */
int vec_name<T: ops::Float>(const T<3> *x) { return x.name(); }

/** DOC x */
int mat_f<T: ops::Float>(const T<2,2> *x) { return x.f(); }
```

Appended to main.cove, after `local_measure`; it checks that a trait impl in another module on a typedef of an instance keeps working, which plan 4's `impl … for math::Quatf` needs:

```cove
trait Local {
    int local() const;
}

impl Local for grid::CharBox {
    int local() const { return 111; }
}
```

The cells, in the script's format. **R11** is a new row: a generic function over `T: ops::Float` that calls a family function on a `T<3>`. **R12** is a new row: the names file. Its kinds are `names`, a line of the names file's first three fields with tabs as `|`, and `nonames`, the start of a line that must be absent. In each cell, `<…>` stands for the line or column that the finished fixture puts there. The implementer reads it from the generated grid.cove and main.cove, after checking that the line holds the function the cell names.

| Row | C12 `vf` (family) | C13 `vd` (own inherent) | C14 `vd` (partial traits) | C15 `md` (matrix family) | C16 `bs` (partial on an instance) |
|---|---|---|---|---|---|
| R1 `x.m()` | `vf.f()` 71; `vf.name()` 73; `(int)vf.size()` 76 | `vd.f()` 81; `vd.g()` 82 | `vd.name()` 83; `(int)vd.size()` 86 | `md.f()` 91; `md.name()` 93 | `bs.name()` 103; `bs.f()` 31 |
| R2 `Tr::m(&x)` | `grid::Named::name(&vf)` 73 | none: an inherent impl has no trait | `grid::Named::name(&vd)` 83 | `grid::Named::name(&md)` 93 | `grid::Named::name(&bs)` 103 |
| R2a `Tr<A>::m(&x)` | `(int)grid::Measure<float>::size(&vf)` 76 | none: an inherent impl has no trait | `(int)grid::Measure<double>::size(&vd)` 86 | none: no trait with arguments | none: no trait with arguments |
| R3 `T::f()` | `grid::Vec3f::s(nullptr)` 72; `grid::Vec3f::kind()` 74 | `grid::Vec3d::s(nullptr)` 72 | `grid::Vec3d::kind()` 74; `grid::Vec3d::unit()` 77 | `grid::Mat2d::s(nullptr)` 92; `grid::Mat2d::kind()` 94 | `grid::Box<short>::kind()` 34 |
| R4 `T::Tr::f()` | `grid::Vec3f::grid::Named::kind()` 74 | none: an inherent impl has no trait | `grid::Vec3d::grid::Named::kind()` 74; `grid::Vec3d::grid::Measure::unit()` 77 | `grid::Mat2d::grid::Named::kind()` 94 | `grid::Box<short>::grid::Named::kind()` 34 |
| R5 bound | `grid::named_of(&vf)` 73; `(int)grid::measure_of(&vf)` 76 | none: an inherent impl has no trait | `grid::named_of(&vd)` 83; `(int)grid::measure_of(&vd)` 86 | `grid::named_of(&md)` 93 | `grid::named_of(&bs)` 103 |
| R6 operator | none: C defines a vector's operators | none: likewise | none: likewise | none: C defines a matrix's operators | `(bs + bs).tag` 35 |
| R7 copy calls | `vf.calls()` 71; `vf.calls_name()` 73; `vf.calls_s()` 72 | `vd.calls()` 81; `vd.calls_s()` 72 | `vd.calls_name()` 83 | `md.calls()` 91 | `bs.calls_name()` 103 |
| R8 mock | `r8_c12` | `r8_c13` | `r8_c14` | `r8_c15` | `r8_c16` |
| R9 index | see below | see below | see below | see below | see below |
| R10 API | see below | see below | see below | see below | see below |
| R11 generic fn | `grid::vec_f(&vf)` 71 | `grid::vec_f(&vd)` 81 | `grid::vec_name(&vd)` 83 | `grid::mat_f(&md)` 91 | none: no family |
| R12 names | see below | see below | see below | see below | see below |

Each `run` cell prints as the existing ones do, `R1 C12 71`, one cell per value. The `Local` impl adds the cell `R1 C4 run R1 C4 111`: main.cove prints `bc.local()` for the existing `grid::Box<char> bc`, whose typedef `grid::CharBox` the impl names.

R8, appended to main_test.cove. Mock functions: `static int vec3f([[maybe_unused]] const grid::Vec3f *v) { return 99; }`, likewise `vec3d` for `grid::Vec3d`, `mat2d` for `grid::Mat2d`, `box_short` for `grid::Box<short>`, and `static int kind99(void) { return 99; }`.

- `r8_c12`: mock `grid::Vec3f::f` with `vec3f`. Then `vf.f()` 99, `vf.calls()` 99, `vf.name()` 73.
- `r8_c13`: mock `grid::Vec3d::f` with `vec3d`. Then `vd.f()` 99, and `vd.calls()` 99 (the family's copy for `double` calls the hiding `f`). `vf.f()` stays 71.
- `r8_c14`: mock `grid::Vec3d::grid::Named::kind` with `kind99`, a function the family gives `double<3>`. Then `grid::Vec3d::kind()` 99, `grid::Vec3f::kind()` 74. Mock `grid::Vec3d::grid::Named::name` with `vec3d`. Then `vd.name()` 99, `vd.calls_name()` 99.
- `r8_c15`: mock `grid::Mat2d::f` with `mat2d`. Then `md.f()` 99, `md.calls()` 99.
- `r8_c16`: mock `grid::Box<short>::grid::Named::kind` with `kind99`. Then `grid::Box<short>::kind()` 99, `grid::Box<long>::kind()` 34. Mock `grid::Box<short>::grid::Named::name` with `box_short`. Then `bs.calls_name()` 99.

R9, lines of `cove check --index`, in the script's cell form. `<dot of vf.f>` is the `line:col` of that member access in main.cove, as the existing `member` cells write it. `<NO_TARGET>` is the text `target_of("", 0, 0)` prints (index.cpp:79).

| Cell | Line |
|---|---|
| R9 C12 | `member|<dot of vf.f>|f|method|GRID|<family f>|9|int (const float<3> *)|0|1|` |
| R9 C12 | `static|source/main.cove|<line>|<col of s in grid::Vec3f::s>|s|GRID|<family s>|16|int (const float *)` |
| R9 C12 | `alias|GRID|<family f>|9|GRID|<Vec3f typedef>|<col>|Vec3f` |
| R9 C13 | `member|<dot of vd.f>|f|method|GRID|<double<3> f>|9|int (const double<3> *)|0|1|` |
| R9 C13 | `static|source/main.cove|<line>|<col of s in grid::Vec3d::s>|s|GRID|<family s>|16|int (const double *)` |
| R9 C13 | noindex `alias|GRID|<family f>|9|GRID|<Vec3d typedef>|` (the family's `f` is hidden for `Vec3d`) |
| R9 C14 | `member|<dot of vd.name>|name|method|GRID|<own name>|9|int (const double<3> *)|0|1|` |
| R9 C14 | `static|source/main.cove|<line>|<col of kind in grid::Vec3d::kind>|kind|GRID|<family kind>|16|int (void)` |
| R9 C14 | `alias|GRID|<family kind>|16|<NO_TARGET>|double<3>::Named` |
| R9 C14 | query `grid::double<3>::kind` answers the family's `kind` at `<family kind>`. Copy the answer's text into the cell once it points there. |
| R9 C15 | `member|<dot of md.f>|f|method|GRID|<T<2,2> f>|9|int (const double<2,2> *)|0|1|` |
| R9 C16 | `static|source/main.cove|<line>|<col of kind in grid::Box<short>::kind>|kind|GRID|<generic kind>|16|int (void)` (the generic impl's `kind`) |

R10, lines of the API page of grid. Each typedef's `Impls:` line lists exactly these impls. Copy the generated line into the cell once its list matches:

- **R10 C12** (`Vec3f`): `impl<T: ops::Float> T<3>`, `impl<T: ops::Float> Named for T<3>`, `impl<T: ops::Float> Measure<T> for T<3>`.
- **R10 C13 and C14** (`Vec3d`): `impl double<3>`, `impl Named for double<3>`, `impl Measure<double> for double<3>`, `impl<T: ops::Float> T<3>` (it still gives `s`, `calls`, `calls_name`, `calls_s`), `impl<T: ops::Float> Named for T<3>` (it gives `kind`), `impl<T: ops::Float> Measure<T> for T<3>` (it gives `unit`).
- **R10 C15** (`Mat2d`): `impl<T: ops::Float> T<2,2>`, `impl<T: ops::Float> Named for T<2,2>`.
- **R10 C16**: the existing R10 C3 and C8 lines (struct `Box`) gain `impl Named for Box<short>`. Update both cells to the generated line.

R12, the names file. Read it after `ran=$("$COVE" run)` (script line 535): `names=$(cut -f1-3 build/debug/app.cove-names | tr '\t' '|')`. The `names` kind is `grep -qxF "$text" <<<"$names"`, and `nonames` is `! grep -qF "$text" <<<"$names"`.

| Cell | Check |
|---|---|
| R12 C12 | names `function|grid__T_x3__f__float|grid::float<3>::f` |
| R12 C12 | names `function|grid__T_x3__grid__Named__name__float|grid::float<3>::Named::name` |
| R12 C13 | names `function|grid__double_x3__f|grid::double<3>::f` |
| R12 C13 | nonames `function|grid__T_x3__f__double|` (hidden, so never copied) |
| R12 C14 | names `function|grid__T_x3__grid__Named__kind__double|grid::double<3>::Named::kind` |
| R12 C15 | names `function|grid__T_x2x2__f__double|grid::double<2,2>::f` |
| R12 C16 | names `function|grid__Box__grid__Named__kind__short|grid::Box<short>::Named::kind` |

Before writing R12 C16, check the generic impl's C name form with `grep '__kind__long' build/debug/app.cove-names`, since `Box`'s functions already print today. Write the line the build gives for `short`.

All cells are unit-testable. The R9 query and R10 cells need the one-time copy described above.

### Other cases, each checked alone

A helper `family()` writes `other/main.cove` from `import std::io;`, `import std::ops;`, the trait `Named` of `other()`, `trait Measure<T> { T size() const; static int unit(); }`, `struct Box<T> { T v; }`, and its argument, as `other()` does today (script line 564).

| # | Argument | Result |
|---|---|---|
| F1 | `impl<T: ops::Float, U> T<3> {}` | fails: "an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or 'impl<T: ops::Float> T<3,3>': one type parameter, as the unqualified lane type, and no pointer (spec 8.6)" |
| F2 | `impl<T: ops::Float> const T<3> {}` | fails: the same |
| F3 | `impl<T: ops::Float> T<3> * {}` | fails: the same |
| F4 | `impl<T> T<4> {}` | fails: "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T'; a type parameter is one only with the bound 'ops::Float' (spec 7.11)" |
| F5 | `impl<T: ops::Float> T<5> {}` | fails: "so 'T<5>' does not fit; a 'T' bounded by 'ops::Float' counts as 'double', 8 bytes (spec 7.11)" |
| F6 | `impl<T: ops::Float> T<3> { int f() const { return 1; } }` and `impl<U: ops::Float> U<3> { int f() const { return 2; } }` | fails: "'T<3>' already has a function named 'f' (spec 3.2)" |
| F7 | two `impl<T: ops::Float> Named for T<3> { int name() const { return 1; } }` | fails: "'T<3>' already implements trait 'Named' (spec 3.3)" |
| F8 | `impl<T: ops::Float> T<3> { int f() const { return 1; } }` and `impl double<3> { long f() const { return 2; } }` | fails: "'f' for 'double<3>' must have the signature of the generic impl's 'f': 'int (const double<3> *)' (spec 8.6)" |
| F9 | `impl<T: ops::Float> Measure<T> for T<3> { T size() const { return 1; } static int unit() { return 1; } }` and `impl Measure<int> for double<3> { int size() const { return 2; } static int unit() { return 2; } }` | fails: "'double<3>' implements 'Measure<int>', but the generic impl whose functions it hides gives 'Measure<double>' (spec 8.6)" |
| F10 | `trait Extra {}`, `impl<T: ops::Float + Extra> Measure<T> for T<3> { T size() const { return 1; } static int unit() { return 1; } }` and `impl Measure<float> for float<3> { float size() const { return 2; } }` | fails: "impl of trait 'Measure' for 'float<3>' is missing 'unit', which the generic impl of 'Measure' would give, but its bounds do not hold for 'float<3>' (spec 3.3, 8.6)" |
| F11 | `impl<T: ops::Float> ops::Add for T<3> { Self add([[maybe_unused]] const Self *o) const { return *self; } }` | fails: "'T<3>' takes no impl of 'Add' from std::ops: C defines its operators (spec 3.8, 8.8)" |
| F12 | `impl<T: ops::Float> T<4> { int f() const { return 1; } }` and `int main() { int<4> i = {}; return i.f(); }` | fails: "'int<4>' has no method named 'f' (spec 3.8)" |
| F13 | `impl<T> Named for Box<T> { int name() const { return 1; } }`, `impl Named for Box<int> {}` and a `main` printing `b.name()` for a `Box<int> b` with `io::printf` | `cove run` prints 1: an own impl that defines nothing borrows everything |

### Tests that change

- `tests/diagnostics/trait_type_parameters/expected.txt` line 6: "the generic impl it replaces gives" becomes "the generic impl whose functions it hides gives".
- `tests/project/test_impl_grid.sh` R10 C3 and C8: the lines gain `impl Named for Box<short>`.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- No old entry point is left:

    ```sh
    grep -rn 'impl_target_type' src/                                              # nothing
    grep -rn 'TagInfo \*owner' src/sema/check_internal.h src/sema/check_impl.cpp  # nothing
    grep -rn 'instance_tag(\*generic.impl->type\|instance_tag(\s*\*function.impl->type' src/   # nothing
    grep -rn 'arguments_text(function.impl_type_params())' src/backend/           # nothing
    ```

- Size, from the worktree, against the commit the branch starts from:

    ```sh
    base=312476b4
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # added code, at most 190
    git diff $base -U0 -- src/ | grep '^-[^-]' | grep -vE '^-\s*(//|/?\*|$)' | wc -l    # removed code; added − removed at most 140
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 320
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 400
    ```

- The grid script, the F cases, `tests/diagnostics/trait_type_parameters`, the `tests/run` and `tests/errors` programs about generics, impls, vectors and matrices, and `cove test` of `tests/std` pass. One full `make test` runs at the end of the chain, through the project's guard.
- Manual: in VS Code, on `vd.kind` in a scratch project, hover shows the family's `kind` with `int (void)`, and go to definition goes to it.

---

## Documentation Impact

- **Spec 3.3.** The "must define every function" bullet (line 58) adds: an impl may leave out a function that a generic impl of the trait would give the type, when that generic impl applies to it (8.6).
- **Spec 3.5.** The orphan rule's sentence on types that belong to no module (line 127) adds families: any module may implement a trait for a family, with at most one impl of a trait per family in the whole program.
- **Spec 3.8.** The symbol names bullet (line 250) adds `f` in `impl<T: ops::Float> T<3>` in module `main`: `main__T_x3__f`, and its copy for `float`: `main__T_x3__f__float`.
- **Spec 7.11 and 7.17.** One line each: a family impl gives functions to every `float` and `double` vector of one lane count, or matrix of one shape (8.6).
- **Spec 8.** The intro (line 19) says "specialisation beyond hiding single functions". 8.6 gets a part "Families of vector and matrix types": the head form and its error, the name `T<3>` whatever the parameter is called, the C names, and that extra bounds narrow the members. The **Hiding** bullet (line 317) is rewritten per function. It gets the `double<3>` table of `## Architecture Decisions`, a partial `impl Named for Box<int>`, the bounds error of a partial impl, and the reworded arguments error. 8.7 says that a type satisfies a trait through a merged entry.
- **docs/rationale/generics.md.** A part after "The bound `ops::Float`" (line 234): what a family impl is, Cove beside its generated C (`grid__T_x3__f__float`), why per-function hiding (one body, with a faster member function where one helps), cost (one copy per member used, as for any generic), not chosen (whole-trait replacement; a family per lane type).
- **docs/tour.md.** After the `ops::Float` part (line 953): a paragraph and a fragment with `impl<T: ops::Float> T<3> { T dot(…) }` and `impl double<3>` hiding one function.
- **README.md.** The Generics bullet (line 91) adds "impls on every `float` and `double` vector or matrix of one shape, `impl<T: ops::Float> T<3>`, which an impl on one of them overrides function by function".
- **docs/from-c.md.** The `Float` row (line 273) gets a second row: twin `vec3f_dot`/`vec3d_dot` functions → `impl<T: ops::Float> T<3>`.
- **docs/conventions.md.** Beside the `ops::Float` bullet (line 586): write one family impl instead of a `float<3>` and a `double<3>` impl, and an impl on one member only for the functions that member does better.
- **docs/build/editor-index.md.** The `alias` paragraph (line 188): a family's members add their own spellings, `double<3>`, as instances do.
- **docs/build/queries.md.** The `float<3>::sum` row (line 18): a family impl's functions are named through each member's spelling, as `double<3>::kind`.
- **ARCHITECTURE.md.** Stage 3: `ImplTable::families`, `family_symbol`, per-function `add_unhidden`. Stage 4: `impl_type`, `impl_applies`, `MemberLookup::owner` as a type. Stage 5: `copy_impl_type` for `Self` and the names file. The editor index: family members in `typedef_names`.
- **ssot.** `generic-impls.md`: per-function hiding, the partial-impl rule, `shared_of` limited to generics and families. `impls-and-traits.md`: partial own trait impls. `vector-types.md` and `matrix-types.md`: family impls. `README.md`: the index lines of these areas.
- `make api-docs` is not needed: `lib/` does not change.

---

## Potential Challenges

- **`Self` in a generic struct's impl now lowers to `Box<T>` in name resolution, not to the generic's own type.** `functions_of` reaches the same functions through the shared symbol, and `head_type_args` is already set from `_self_type_args`. Run the grid's R3, R4 and R7 cells for C3 and C4 right after step 7.
- **`impls.h` holds a `TypeParam` by value in `Family`.** Check that `sema/symbols.h` brings in `parse/ast.h`; if not, include it in impls.h.
- **The interned lane.** `type_param` interns by the `TypeParam`'s address. Build the family type from the map entry's `lane`, never from a local copy.
- **Duplicate alias lines.** An own impl's functions on `double<3>` already carry the container `double<3>`. The new alias lines name the same functions. Check that `cove query def grid::double<3>::f` gives one answer, not two.
- **Order in `add_unhidden`.** The `impls` loop reads the merged trait entries, so it runs after the trait loop.
- **`satisfies` and unused imports.** A merged entry's functions may come from another module's impl. Recording each function's impl in `bound_impls` keeps that import used.

---

## Critical Files

- [src/sema/impls.cpp](../src/sema/impls.cpp) and [src/sema/impls.h](../src/sema/impls.h): plan 0's table, `shared_symbol`, `add_unhidden`, `impl_arguments`, `copied_function`. This is the precedent.
- [src/sema/collect_impls.cpp:153](../src/sema/collect_impls.cpp#L153): `resolve_impl_struct`, `type_symbol` (:50), `impl_function_c_name` (:313), `collect_impl` (:381).
- [src/sema/check_impl.cpp:137](../src/sema/check_impl.cpp#L137): `check_impls`, `impl_target_type`, `check_replaced_arguments`, `check_trait_conformance`, `method_call_type`, `generic_call_type`.
- [src/sema/check_type.cpp:280](../src/sema/check_type.cpp#L280): `satisfies`, `lower_named` (:139), `lookup_impl_member` (:959).
- [src/sema/types.cpp:1206](../src/sema/types.cpp#L1206): `vector_type` and `matrix_type`, plan 2's errors that the checker gives a bad head.
- [plans/implemented/impl-resolution-one-source.md](implemented/impl-resolution-one-source.md) and [plans/implemented/traits-with-type-parameters.md](implemented/traits-with-type-parameters.md): plans 0 and 1, whose grid this plan extends.
- [tests/project/test_impl_grid.sh](../tests/project/test_impl_grid.sh).

---

## Non-Goals

- **Families over other lanes.** A head `T<4>` with `T` bounded by an integer trait is plan 2's lane error. Families are for `ops::Float` lanes only, the user's choice.
- **Pointer heads, `T<3> *`.** They are the family-form error. A family impl's methods already take `const Self *self`.
- **Two lane parameters or a lane count parameter, `impl<T, N> T<N>`.** Integer parameters are not part of Cove (spec 8 intro).
- **Hiding a C struct's declared twin's functions per function.** A C struct and its twin are one type to C. They share impls as today, and neither hides the other's.
- **Rewriting `std::math`.** That is plan 4.

---

## Addendum: Readers at 312476b4

Found with `grep -rn` over `src/` for each entry point, then read.

- `impl_arguments`, 8 callers: impls.cpp:142 (`TraitFunctions::arguments`), check_impl.cpp:175 and :509, check_type.cpp:310, check_copies.cpp:184, instances.cpp:188, index.cpp:1083, resolve.cpp:1208. None changes.
- `impl_target_type`, 5 callers: check_impl.cpp:142, :245, :259, :348; check_type.cpp:212. All switch to `impl_type`.
- `Self` outside `impl_target_type`: resolve.cpp:1173 (`qualifier_type`), check_type.cpp:162 (`lower_named`), c_printer.cpp:905 (`name_text`).
- An owner's instance: impls.cpp:301, check_copies.cpp:46, check_impl.cpp:209, c_statements.cpp:561.
- Hiding: `add_unhidden` (impls.cpp:93, called once at :184); `hidden_function`, called at check_impl.cpp:173 and tests.cpp:79; `replaced_trait`, called at impls.cpp:264 and check_impl.cpp:244; `shared_of`, called at impls.cpp:268 and :282.
- `MemberLookup::owner`: check_type.cpp:853 and :902 write it; check_impl.cpp:445 reads it.
- Not changed, because they read the table's answers: `lookup_impl_function`, `counterpart`, `trait_function` (unused_imports.cpp:620, instances.cpp:332), `alias_lines`, `statics_at`, `function_type`, `own_members`, gen_api.py, query.cpp.

---

## Addendum: Size

| Place | Added code | Removed code |
|---|---|---|
| impls.h: `Family`, `families`, four declarations | 10 | 0 |
| impls.cpp: `lane_type`, `family_key`, `is_family`, `owner_instance`, `impl_type` | 30 | 0 |
| impls.cpp: `shared_symbol`, `shared_of`, `impl_arguments`, `copied_function` | 10 | 5 |
| impls.cpp: `add_unhidden` | 18 | 10 |
| collect_impls.cpp: `family_head`, `family_symbol`, the head branch, the form error, the C name | 32 | 1 |
| check_type.cpp: `impl_applies`, `satisfies`, `lower_named`, owners | 12 | 4 |
| check_impl.cpp: `impl_target_type` removed, gate, conformance, `method_call_type` | 16 | 18 |
| check_internal.h, check_expr.cpp, check_copies.cpp, resolve.cpp, tests.cpp | 6 | 8 |
| instances.h/.cpp, c_printer.cpp, c_statements.cpp | 12 | 4 |
| index.cpp: `typedef_names` | 7 | 0 |
| **Total** | **about 153** | **about 50** |

The budget of 190 added code lines leaves room for the estimate's error. The first attempt took 230 code lines added and 370 in all. This plan needs no head record on `ImplInfo`, no extra symbol fields, no lookup of covering generic impls and no bound lookup in collection.[^first-attempt]

---

## Notes

[^precedent]: Plan 0 made an instance's generic its shared symbol, and `add_shared_functions` fills the instance's `TypeFunctions` with the generic's unhidden functions once, after collection. A family is a second kind of generic owner in the same slot. So lookup, `T::f`, `T::Tr::f`, bounds, copies, mocks, the index and the API reference reach family functions through `functions_of` with no change of their own. The first attempt added a parallel path (`covering_generic`, `impls_named_by`), and each review round found one more reader that had not learned it.

[^own-lane]: A family's lane parameter belongs to the family, not to any impl: two impls of one family may call their parameter `T` and `U`, and both must land in one symbol, or their functions would not clash and their trait impls would not count as one. The impls' own parameters are bound to it through `impl_arguments` and `owner_instance`. The lane has no bound because collection runs before bounds are resolved. The check that only `Float` lanes make a family is `is_float_or_double` in `shared_symbol`, which a real member always passes. The family's own type never passes it, which keeps `add_shared_functions` from sharing a family with itself.

[^bad-heads]: Collection cannot judge a lane: `T`'s bounds are resolved later, in name resolution. So collection makes a symbol for any count, and the checker's `lower_type(head)`, which `check_impls` already runs for every type-name head, reports the exact plan-2 error. A head such as `T<5>` or `T<16>` gets a family whose key no valid vector has, so no real type reaches it. Rejecting earlier would need the bound lookup in collection that the first attempt had and that plan 2's notes advise against.

[^self-readers]: `impl_target_type` answered "the impl's type" only in the checker. Name resolution's `qualifier_type` and the checker's `lower_named` answered "what `Self` is" with `owner_type`, which for a family would be the family's own unbounded `T<3>`, not the impl's `T<3>`. The printer answered with the symbol's C name, which has no copy's arguments in it. One function over `ImplDecl`, which name resolution, the checker and the printer all have, replaces the three answers. Inside a generic struct's impl it gives `Box<T>`, as `impl_target_type` did.

[^advisory]: Plan 0's audit, advisory 1: `add_unhidden` listed a shared inherent impl in `TypeFunctions::impls` even when the own impls hid every one of its functions, so alias lines and the API page named an impl that gives the type nothing. The rule above lists an impl exactly when the type gets something from it: a whole trait entry, which may be a marker trait with no functions, or at least one function.

[^applies]: Hiding per function means a member type may call the generic impl's functions. Their copies need the generic impl's bounds to hold for that member, or the copy would be checked against bounds it fails. The check sits at the impl, where the omission is written, and names the cause. A complete own impl borrows nothing, so it still "needs nothing of `int`", as spec 8.6 promises, and existing code that relies on that keeps working.

[^first-attempt]: The first attempt (branch `feature/vector-family-impls`, set aside 2026-12-21) used `src/` 230 code lines, 370 in all, and 553 test lines. Its late fixes covered a set of calls for argument checking, which plan 1's `check_replaced_arguments` makes unneeded. Its `Qualifier::instance` is covered by plan 0's `Qualifier::type`. Its hiding in gen_api.py is covered because gen_api reads alias lines. The `Quatf` breakage cannot recur, since heads that are typedefs of instances are untouched; the main.cove `Local` impl pins that. Its false "missing" from `T::Tr::f` and mocks goes away because the merged trait entry holds every function.

---

## Implementation Notes

- **Pending user review: the planner's seven questions**, each decided as the plan recommends (coordinator, 2026-12-22): (1) a family is named `T<3>`, its C form `T_x3`, whatever the impl calls its parameter; (2) a shared impl is listed in `TypeFunctions::impls`, and so on the API page and in `alias` lines, only when something of it survives hiding; (3) a partial own trait impl requires the generic impl to apply to the type, else the bounds message; (4) no alias lines for a member's own spellings beyond those `typedef_names` adds; (5) plan 1's message reads "the generic impl whose functions it hides gives"; (6) collection makes a family symbol even for a head the checker rejects (`T<5>`, an unbounded `T`), and the checker gives the error; (7) a C struct and its declared twin keep sharing impls whole. Recorded in `.agents/ssot/generic-impls.md`.
- **Pending user review: the arguments before `::` of a family impl's function.** The plan's family symbol has no type parameters, so resolution's count check (`resolve_type_args`, which counted the arguments `impl_arguments` gives `Self::s` and `Vec3f::s` against the struct's parameters) said "'T<3>' is not generic", and the checker's `generic_function_type` would have read the family symbol's `tag_def` to fill defaults. Chose to count against the generic struct's parameters, else the impl's own one, and to fill defaults only from a generic struct (`impl->type->is_generic()`), because a family's one argument always comes from the type and has no default. The central alternative is that `Symbol::type_params()` answers a family's lane, which would need a symbol field the plan ruled out and make a family `is_generic()`, so `Self` in a family impl would need its own handling in resolution and `lower_named`.
- `family_symbol` keys the family by `family_key` of the head's shape built over `float` (`shaped`), then builds the symbol's type over the entry's own lane, since the plan's sketch needed the key before the entry whose lane the type is built from; one lambda builds both, so the key and the type cannot disagree.
- `satisfies` records the entry's impl and each of its functions' impls in `bound_impls`, as `## Potential Challenges` asks, and `impl_applies` is the bound loop moved out of it.
- The grid: the plan's query cell `grid::double<3>::kind` does not name a trait function, as `grid::Point::kind` does not today; a trait function is queried with its trait, so the cell is `grid::double<3>::Named::kind`, and the `query` kind puts grid.cove's path in for `GRID`, since the answer names that file absolutely. R9b C7's place moved from `59:13` to `86:13`: the new lines of `main` come before `local_measure`. R10 C13's line lists the family's impls first, the order gen_api.py writes. The plan's checks of `cove query def grid::double<3>::f` give one answer.
- The rationale's example (`docs/rationale/generics.md`, `grid.cove`) and the tour's fragment use `dot` and `length_squared`, with the generated C copied from `cove emit`.
- Checks run (release build, under the heavy-job lock): the grid with its five new columns, R11, R12 and the thirteen F cases; every `tests/run`, `tests/errors` and `tests/diagnostics` case (510); `test_builtin_impls.sh`, `test_generic_impls.sh`, `test_generic_bounds.sh`, `test_generics.sh`, `test_float_grid.sh`, `test_vector_types.sh`, `test_matrix_types.sh`, `test_index.sh`, `test_query.sh`, `test_api_docs.sh`, `test_mocks.sh`, `test_typedef_statics.sh`, `test_const_methods.sh`, `test_cove_test.sh`; `cove test --filter math` and `--filter types_test` in a copy of `tests/std` (133 and 4 passed); the rationale's whole-file block with `-Werror`; the website's strict build. The full `make test` is left to the end of the redo chain (user decision, 2026-12-21).
- Size by the Verification formula: `src/` adds 185 code lines (budget 190) and removes 70, net 115 (budget 140), 316 added lines in all (budget 320); `tests/` adds 314 (budget 400).
- Audit round 1 found no BLOCKING item, so the audit stopped there. Its advisories are left for the user but one: four lines the branch added passed 120 columns and are wrapped. Left: regression cells for a non-square matrix family, a family narrowed by an extra bound, the test-file rule on a member and a partial trait impl from another module (all probed by hand and correct); spelling a family's C form directly rather than erasing `<>` from `mangled_type` (a Cove struct named `T_x3` with an impl in the same module would share its C names, which `type_symbol`'s clash check does not see); a vector method named like a swizzle, which `.` can never call (pre-existing); messages and query answers naming the family, `T<3>`, as spec 8.6 says; the index listing a family's members even where an extra bound narrows it, as it does for a narrowed generic struct's instances. The reviewer also ran the whole `cove test` of a copy of `tests/std` (634 passed) and clang-tidy on the changed files.
- After the audit: `make` (debug_checked) and `make lint` pass, and the grid passes with the debug_checked compiler, under ASan and UBSan.
