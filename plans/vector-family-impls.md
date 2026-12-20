---
depends-on: [float-type-parameters]
---

# Impls on vector and matrix families — Implementation Plan

## Overview

An impl may cover a *family* of built-in types: every vector of one lane count whose lanes are `float` or `double`, or every matrix of one shape. `impl<T: ops::Float> T<3> { … }` and `impl<T: ops::Float> Vector<T> for T<3> { … }` attach to `float<3>` and `double<3>`, as `impl<T> Stack<T>` attaches to each instance of a generic struct (spec 8.6). An impl on one type of a family, such as `impl Matrix<double> for double<3,3>`, may then define only the functions it changes: each one hides the family's function for that type, in direct calls and inside generic copies alike. The same per-function rule now holds for a trait impl on one instance of a generic struct, which until now hid the generic trait impl whole.

```cove
impl<T: ops::Float> T<3> {
    T sum() const {
        return self.x + self.y + self.z;
    }
}

// The double form, measured faster; it hides the family's `sum` for double<3> only.
impl double<3> {
    double sum() const {
        return (self.x + self.z) + self.y;
    }
}
```

This is layer 3 of [research/lane-type-generics.md](../research/lane-type-generics.md) (sections 5.3, 5.4 and 6; in the main tree only). It builds on plan `trait-type-parameters` (trait arguments, `implemented_arguments`) and plan `float-type-parameters` (`ops::Float`, `T<N>` and `T<C,R>` in generic code, `lane_param`); this branch stacks on the second. Plan 4, the merge of `std::math`'s twins, comes after it. The work is in the impl table ([src/sema/impls.cpp](../src/sema/impls.cpp)), collection ([src/sema/collect_impls.cpp](../src/sema/collect_impls.cpp)), name resolution ([src/sema/resolve.cpp](../src/sema/resolve.cpp), [src/sema/lookup.cpp](../src/sema/lookup.cpp)), the checker ([src/sema/check_impl.cpp](../src/sema/check_impl.cpp), [check_type.cpp](../src/sema/check_type.cpp) and four one-line sites), the backend ([src/backend/instances.cpp](../src/backend/instances.cpp), [c_statements.cpp](../src/backend/c_statements.cpp)) and the editor index ([src/sema/index.cpp](../src/sema/index.cpp)). The parser needs no change. Line numbers below are at commit f7b2f2ec of `feature/std-math-array-functions`. The two earlier plans move some of them, so find each place by the symbol named beside it.

**Budget:** at most 230 added lines of code under `src/` (400 with comments and blank lines), counted by the formula in `## Verification`; the estimate is about 185 code lines ([Addendum: Size](#addendum-size)). At most 420 added lines under `tests/`.

---

## Architecture Decisions

### A family is a generic with one parameter, the lane type

A family has a symbol of its own, one per shape, kept in a new map `ImplTable::families`. It plays the part a generic struct's symbol plays for its instances: `float<3>` and `double<3>` are the family's instances, and each passes its lane type as the one type argument. The existing machinery for generic impls then carries families unchanged: `lookup_impl_function`'s `generic`, `hiding_function`, `copied_function`, `find_type_trait_impl`, satisfaction and the index's member lists.[^precedent] Three functions are taught the new kind of instance:

- `shared_impl_symbol(table, type)` gives a vector's or matrix's family symbol, when its lanes are `float`, `double` or a type parameter (which plan 2 allows only with the bound `ops::Float`).
- A new `instance_arguments(table, type)` gives the arguments an instance passes to its generic's impls. It replaces each direct read of `tag->type_args` for that purpose.
- A new `instance_type(types, generic, args)` builds the instance back from its arguments. It replaces each `types.tag_type(types.instance_tag(generic, args))` that builds an instance for impl lookup.

| Type | `shared_impl_symbol` | `instance_arguments` |
| --- | --- | --- |
| `Stack<int>` | the generic `Stack` | `int` |
| `double<3>`, with a family impl on `T<3>` | the family `T<3>` | `double` |
| `T<3>` in a body generic over `T: ops::Float` | the family `T<3>` | `T` |
| `int<4>`, with a family impl on `T<4>` | none: its lanes are integers | none |
| `float<4>`, with no family impl on `T<4>` | none | none |

### Only `impl<T: ops::Float> T<N>` and `impl<T: ops::Float> T<C,R>` are family heads

A family head is a type-name head (`ImplDecl::type`) whose type is the impl's one type parameter, unqualified, followed by literal counts. Collection recognises it by its tokens, since it runs before name resolution. A head whose name is one of the impl's type parameters but breaks that form is an error:

| Head | Result |
| --- | --- |
| `impl<T: ops::Float> T<3>`, `impl<T: ops::Float> T<4,4>` | a family impl |
| `impl<T: ops::Float, U> T<3>`, `impl<T: ops::Float> const T<3>` | error: `an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or 'impl<T: ops::Float> T<3,3>', with one type parameter, unqualified, as the lane type (spec 8.6)` |
| `impl<T> T<3>` | plan 2's lane error at `T`, from the checker: `… a type parameter is one only with the bound 'ops::Float' (spec 7.11, 8.8)` |
| `impl<T: ops::Float> T<5>` | plan 2's lane-count error at `5`, from collection |
| `impl<T> float<3>` | today's error: `'float<3>' is not generic, so its impl takes no type parameters (spec 8.6)` |

The parameter may have bounds besides `ops::Float`. They are checked as a generic struct impl's are, at each call and at satisfaction (spec 8.7).[^extra-bounds]

### A family belongs to no module

Any module may write a family impl, as any module may write an impl on a built-in type (spec 3.5, 3.8). The family of each shape has at most one impl of a trait, and each function name once across its inherent impls, program-wide. The existing checks give this for free, since every family impl of one shape attaches to the same symbol (`implements_already`, `clashing_function`); their messages name the family by its first impl's head, `'T<3>' already implements trait 'Measure' (spec 3.3)`.

### Copies are named after the family's head and the lane type

A family impl's function is named as spec 3.6 names a function of an impl on a built-in type, with the head's form spelling the type parameter's name as the lane: `<impl module>__T_x3__m`, or `<impl module>__T_x3__<path of Tr>__m` in a trait impl. A copy appends its arguments as every copy does (spec 8.5):

| Function | Copy for `float` | Copy for `double` |
| --- | --- | --- |
| `sum` in `impl<T: ops::Float> T<3>` in `main` | `main__T_x3__sum__float` | `main__T_x3__sum__double` |
| `dot` in `impl<T: ops::Float> Vector<T> for T<3>` in `std::math` | `std__math__T_x3__std__math__Vector__dot__float` | `…__dot__double` |
| `inverse` in `impl<U: ops::Float> Matrix<U> for U<3,3>` in `std::math` | `std__math__U_x3x3__std__math__Matrix__inverse__float` | not made when `double<3,3>` hides it |

`copy_c_name` needs no change.[^names] The debugger's names file names a family copy after its instance, `std::math::float<3>::Vector::dot`.

### Static functions pass the lane type, through a typedef or `Self`

`Mat4d::perspective(…)` with `typedef double<4,4> Mat4d;` calls the family's copy for `double`, as `IntBox::make(1)` passes `int` today (spec 3.4). `Self::splat(k)` passes `T` inside a family impl and the type's lane inside an impl on one of its types. Resolution sets `NamePath::head_type_arg_types` to `instance_arguments` of the type in both places, as it already does for a typedef of an instance ([resolve.cpp:1103](../src/sema/resolve.cpp#L1103)). A C typedef of a vector type reaches the family's static functions too.

### A function of an impl on one type hides the generic's function of its name

The user decided the rule (2026-12-20, option A of the research report, section 5.4). It holds for every impl on one type that a generic impl covers: an instance of a generic struct, or a vector or matrix type of a family.

- **Inherent functions** hide as spec 8.6 already says; the check of their signature now also runs for impls on one type of a family.
- **Trait functions** hide one by one. A trait impl on one type may leave out functions of its trait when a generic impl of the trait covers the type; that generic impl gives the functions left out. The type's own impl wins for each function it defines, everywhere: member calls, `Tr::m(p)`, bound calls in generic copies and operators.
- **A trait impl that leaves functions out** needs the generic impl to apply to the type (its arguments satisfy that impl's bounds, spec 8.7) and must name the trait arguments the generic impl gives the type. Its functions then have the generic functions' signatures with the type's arguments in place, which conformance to the trait already checks.
- **A trait impl that defines every function** needs nothing of the generic impl, as today: it may name other trait arguments, and the generic impl's bounds need not hold.[^complete]

| Impls of `Measure` | `d.scaled(2)` on a `double<3>` | `d.measure()` | `f.scaled(2)` on a `float<3>` |
| --- | --- | --- | --- |
| only `impl<T: ops::Float> Measure<T> for T<3>` | the family's copy for `double` | the family's copy | the family's copy for `float` |
| plus `impl Measure<double> for double<3> { double scaled(double k) const … }` | the per-type `scaled`, in direct and generic calls | the family's copy for `double` | the family's copy |
| plus `impl Measure<float> for double<3> { float scaled(float k) const … }` | an error at the impl: it leaves out `measure`, so it must implement `Measure<double>` | | |

The lookups take the function's name to make this exact. `find_type_trait_impl(table, type, trait, function)` gives the impl that defines `function`: the type's own if it does, else its generic's. `lookup_impl_function` counts a generic trait impl's function where the type's own impl of that trait does not define the name. Each caller that then reads `impl->functions.at(name)` passes the name.[^per-function]

### The checker finds the impl a type takes functions from with one helper

`covering_generic(table, impl)` gives, for an impl on one type, the symbol whose generic impls it hides functions of: the type's `shared_impl_symbol` when that symbol is generic and is not the impl's own. It is null for a generic or family impl and for an impl on a C struct, whose shared symbol is its declared-only twin. Trait conformance, the inherent signature check and the test build's rule (spec 7.8) all start from it.

---

## Public API

### Language

```cove
impl<T: ops::Float> T<3> { … }                   // a family impl: one parameter bounded by ops::Float, literal counts
impl<T: ops::Float> Matrix<T> for T<3,3> { … }   // a family trait impl
impl Matrix<double> for double<3,3> {            // an impl on one type of the family: may define only some functions
    Mat3d inverse() const { … }                  // hides the family's inverse for double<3,3>, everywhere
}

Vec3d::splat(2);                                 // a family static function through a typedef: T is double
T twice<T: ops::Float>(T<3> v) { return v.sum() * 2; }   // a family method on T<3> in a generic body
```

Spec rules, which the spec pages state in these words or better:

- **3.3:** an impl must define every function of its trait, except a trait impl on one type that a generic impl of the trait covers (8.6).
- **3.5:** a family of vector or matrix types belongs to no module, so any module may write an impl on it.
- **3.6:** a new row: `m` in `impl<T: ops::Float> T<3>` or `impl<T: ops::Float> Tr for T<3>` is `<impl module>__T_x3__m` or `<impl module>__T_x3__<path of Tr>__m`, `T` the impl's parameter, and its copies add the lane type (8.5).
- **8 (introduction):** "specialisation" becomes "specialisation beyond hiding whole functions (8.6)".
- **8.6:** a new part, "Families of vector and matrix types", with the head rule, the instance and argument table, static functions, scope and names; **Hiding** rewritten for trait functions one by one, with the `Measure` table.
- **8.7:** satisfaction's third bullet: an impl applies to a type when it is the type's own, or, for an instance of a generic struct or a type of a family with none of its own, the generic impl, when the type's arguments satisfy its bounds.
- **7.11, 7.17:** each "Impls, generics, bounds" bullet gains one sentence pointing to 8.6's families.

### Compiler

```cpp
// src/sema/impls.h, struct ImplInfo
/** A family impl's head, `T<3>` with this impl's own `T` (spec 8.6); null for any other impl. */
const SemType *head = nullptr;

// src/sema/impls.h, struct ImplTable
/** The symbol of each family of vector or matrix types an impl covers, by shape: `3`, `4x4` (spec 8.6). */
std::unordered_map<std::string, Symbol> families;

// src/sema/impls.h, free functions
std::vector<const SemType *> instance_arguments(const ImplTable &table, const SemType *type);
const SemType *instance_type(TypeTable &types, const Symbol &generic, const std::vector<const SemType *> &args);
const Symbol *covering_generic(const ImplTable &table, const ImplInfo &impl);
const Symbol *impls_named_by(const ImplTable &table, const SemType *type);   // own symbol, else a generic shared one
const ImplInfo *find_type_trait_impl(const ImplTable &table, const SemType *type, const Symbol &trait,
                                     const std::string &function = {});     // gains `function`

// src/sema/symbols.h, struct Symbol
/** Tag: a family's symbol (ImplTable::families), the type parameters of its first impl (spec 8.6); else null. */
const std::vector<TypeParam> *family_params = nullptr;

// src/sema/check_internal.h, class Checker
bool impl_applies(const ImplInfo &impl, const std::vector<const SemType *> &args);   // args satisfy impl's bounds
```

`Symbol::type_params()` returns `family_params` for a family's symbol, so `is_generic()` is true for it. `Symbol::type` of a family's symbol is its first impl's head.

---

## Internal Structure

The family's key and the three instance helpers, in `impls.cpp`:

```cpp
/** The key of `type`'s shape in ImplTable::families: `3` for a vector of 3 lanes, `4x4` for a matrix (spec 8.6). */
std::string family_key(const SemType *type) {
    return std::to_string(type->lanes) + (type->kind == SemKind::Matrix ? "x" + std::to_string(type->base->lanes) : "");
}

// In shared_impl_symbol, first:
if (type->kind == SemKind::Vector || type->kind == SemKind::Matrix) {
    // A vector's lanes are an integer type, `float`, `double` or a type parameter bounded by ops::Float (spec 7.11).
    const SemType *lane = type->kind == SemKind::Matrix ? type->base->base : type->base;
    auto found = table.families.find(family_key(type));

    return !is_integer(lane) && found != table.families.end() ? &found->second : nullptr;
}

std::vector<const SemType *> instance_arguments(const ImplTable &table, const SemType *type) {
    const Symbol *generic = shared_impl_symbol(table, type);

    if (generic == nullptr || !generic->is_generic()) {
        return {};
    }

    return type->kind == SemKind::Tag      ? type->tag->type_args
           : type->kind == SemKind::Vector ? std::vector<const SemType *>{type->base}
                                           : std::vector<const SemType *>{type->base->base};
}

const SemType *instance_type(TypeTable &types, const Symbol &generic, const std::vector<const SemType *> &args) {
    // A family's head with the argument as its lanes (spec 8.6).
    if (generic.family_params != nullptr) {
        return types.substitute(generic.type, {{lane_param(generic.type)->param, args.front()}});
    }

    return types.tag_type(types.instance_tag(generic, args));
}
```

The family's symbol, in `collect_impls.cpp`, called from `resolve_impl_struct` for a type-name head whose name is one of the impl's type parameters:

```cpp
Symbol *family_symbol(Program &program, ImplDecl &impl) {
    const Type &head = *impl.type;
    // the form check of `## Architecture Decisions`: one parameter, no qualifiers, the name alone; else the error
    std::string problem;
    const SemType *lane = program.types.type_param(impl.type_params[0]);
    const SemType *type = head.columns.name.empty()
                              ? vector_type(program.types, lane, head.lanes.name, problem)
                              : matrix_type(program.types, lane, head.columns.name, head.lanes.name, true, problem);
    // a problem: error at the count, as head_type reports it (lookup.cpp:234), and return null
    auto [entry, is_new] = program.impls.families.try_emplace(family_key(type));
    // is_new: kind Tag, name describe_type(type) ("T<3>"), loc head.loc, type `type`, family_params &impl.type_params

    return &entry->second;
}
```

`impl_function_c_name`'s family form: `std::string form = mangled_type(info.head);` gives `<T>_x3`, since `mangled_type` spells a type parameter in angle brackets; `std::erase(form, '<'); std::erase(form, '>');` leaves `T_x3`. The family's symbol has no module, so the existing `is_c_struct()` branch prefixes the impl's module.

The partial trait impl, in `check_trait_conformance`:

```cpp
const Symbol *generic = covering_generic(_impls, impl);
const ImplInfo *covering = generic != nullptr ? find_trait_impl(_impls, *generic, *impl.trait) : nullptr;
std::vector<const SemType *> args = covering != nullptr ? instance_arguments(_impls, impl.type->type)
                                                        : std::vector<const SemType *>{};
bool applies = covering != nullptr && impl_applies(*covering, args);
bool partial = false;
// each trait function the impl lacks: partial = true; reported as today unless `applies`, the message gaining
//   "; the generic impl of '<Tr>', which would give it, does not apply to '<type>': its arguments do not satisfy
//   that impl's bounds" when `covering` is set but does not apply
// after the loop, when partial && applies: the covering impl's trait_arguments, each substituted by
//   bind_type_params(covering->decl->type_params, args), must be same_arguments with trait_arguments(impl);
//   else the error of case 19 at impl.decl->trait.loc()
```

---

## Ordered Implementation Steps

1. **Fields and declarations.**
    - [src/sema/impls.h:27](../src/sema/impls.h#L27), `ImplInfo`: add `head` (Public API); `type`'s doc comment gains "or a family's symbol for a family impl (spec 8.6)".
    - [impls.h:53](../src/sema/impls.h#L53), `ImplTable`: add `families` after `type_symbols`.
    - Declare `instance_arguments`, `instance_type`, `covering_generic` and `impls_named_by` after `shared_impl_symbol` (line 84), each with a doc comment saying what the table of `## Architecture Decisions` says; `find_type_trait_impl` (line 147) gains `const std::string &function = {}`, its comment "with `function`, the impl that defines it: the type's own if it does, else its generic's (spec 8.6)". `shared_impl_symbol`'s comment adds "or a vector's or matrix's family".
    - [src/sema/symbols.h:102](../src/sema/symbols.h#L102): add `family_params` after `type`; `type`'s comment adds "or of a family's symbol, its first impl's head"; `is_c_struct`'s comment (line 115) adds "or a family's symbol".
    - [src/sema/collect.cpp:37](../src/sema/collect.cpp#L37), `Symbol::type_params`: a `Tag` with `family_params` set returns it.
    - Check: `make` builds.

2. **The impl table**, [src/sema/impls.cpp](../src/sema/impls.cpp).
    - Add `family_key` to the anonymous namespace and the vector and matrix branch at the top of `shared_impl_symbol` (line 107), as `## Internal Structure` shows.
    - Add `instance_arguments`, `instance_type` (Internal Structure), `covering_generic` (`impl.type->type` null gives null; else the shared symbol when it `is_generic()` and differs from `impl.type`) and `impls_named_by` (`impl_type_symbol` when not null, else the shared symbol when it `is_generic()`, else null).
    - `own_or_generic_impl` (line 49) takes `const std::string &function`: an impl matches when its trait matches and `function` is empty or `impl->functions.contains(function)`. `find_type_trait_impl` (line 209) passes its `function`; `find_operator_impl` (line 249) passes the method of its trait's first row (`find_operator_trait(candidate)` gives the row; the method is the same for every row of one trait).
    - `lookup_impl_function` (line 122): in the loop over the generic's trait impls, push `impl` when `find_trait_impl(table, type, *impl->trait)` is null **or** does not define `name`. Update the comment above the loop: "A generic trait impl's function counts where the instance's own impl of the trait does not define its name (spec 8.6)". Update the header comment (impls.h:115) the same way.
    - `copied_function` (line 187): build the instance with `instance_type(types, *generic.impl->type, {args.begin(), own})`.
    - Check: `grep -n "instance_tag" src/sema/impls.cpp` finds nothing.

3. **Collection**, [src/sema/collect_impls.cpp](../src/sema/collect_impls.cpp).
    - Add `family_symbol` (Internal Structure) after `type_symbol`. Its form check: `impl.type_params.size() == 1`, `head.kind == TypeKind::Named`, `head.quals == 0`, `!head.name.is_qualified()`, `head.name.type_args.empty()`; otherwise the error of the head table at `impl.loc`, returning null.
    - `resolve_impl_struct` (line 153), in the `impl.type != nullptr` branch, first: when `impl.type->kind == TypeKind::Named`, `impl.type->lanes` is set and its first segment's name equals the name of one of `impl.type_params`, return `family_symbol(program, impl)`.
    - `collect_impl` (line 357): line 374 becomes `type = impl.type == nullptr && type->is_generic() ? generic_impl_type(…) : type;`, since a family's symbol is generic but has no struct head. After `info.trait = trait;` set `info.head = type->family_params != nullptr ? instance_type(program.types, *type, {program.types.type_param(impl.type_params[0])}) : nullptr;`, before the functions are added.
    - `impl_function_c_name` (line 295): `type` is the family form of `## Internal Structure` when `info.head` is set.
    - Check: case 11's names, once the later steps are in.

4. **Resolution**, [src/sema/resolve.cpp](../src/sema/resolve.cpp) and [src/sema/lookup.cpp](../src/sema/lookup.cpp).
    - `resolve_impl` (line 196): add a member `std::vector<const SemType *> _self_arguments` beside `_self_type_args` (line 1923). Set it to `{_types.type_param(impl.type_params[0])}` when `impl.target.sym->family_params` is set, else to `instance_arguments(_impls, impl.target.sym->type)` when that type is not null, else empty; clear it where `_self_type_args` is cleared.
    - `resolve_impl_path`, the `is_self` branch (line 1087): when `_self_type_args` is null, also set `path.head_type_arg_types = _self_arguments`.
    - The Cove typedef branch (line 1103): `path.head_type_arg_types = named != nullptr ? instance_arguments(_impls, named) : std::vector<const SemType *>{};`.
    - The C typedef branch (line 1075): pass `impls_named_by(_impls, c_typedef->type)` in place of `impl_type_symbol(…)`, and set `path.head_type_arg_types = instance_arguments(_impls, c_typedef->type)` when the type is not null.
    - `instance_impls` (line 1200): `impl_type_symbol(_impls, instance_type(_types, generic, args))`.
    - `typedef_impls` ([lookup.cpp:726](../src/sema/lookup.cpp#L726)): the instance branch becomes "when `impls_named_by(impls, named)` is a generic symbol or the own one of a type with a generic shared symbol, return it": write it as `const Symbol *shared = named != nullptr ? shared_impl_symbol(impls, named) : nullptr; if (shared != nullptr && shared->is_generic()) { return impls_named_by(impls, named); }`, its comment "An instance's or a family type's own impls, which share its generic's or family's, else those (spec 8.6)".
    - Check: `grep -n "named->tag->type_args" src/sema/resolve.cpp src/sema/lookup.cpp` finds nothing.

5. **Types and satisfaction**, [src/sema/check_type.cpp](../src/sema/check_type.cpp).
    - `lower_named` (line 137), at the top of `case SymbolKind::Tag:`: when `path.sym->family_params` is set, return `lower_type(path.self_impl->type)`, commented "`Self` in a family impl is its head, `T<3>` with this impl's `T` (spec 8.6)". Only `Self` names a family's symbol.
    - Move the bounds loop at the end of `satisfies` (line 223), in the form plan `trait-type-parameters` leaves it, into `impl_applies(impl, args)`; `satisfies` calls it with `instance_arguments(_impls, unqualified)` in place of `unqualified->tag->type_args`. Declare `impl_applies` in [check_internal.h](../src/sema/check_internal.h) beside `satisfies`.
    - In `satisfies`, where it records `impl` in `_program.bound_impls`: when the trait declares a function `impl` does not define and `covering_generic(_impls, *impl)` is set, also record `find_trait_impl(_impls, *covering, trait)`, commented "a partial impl takes the rest from its generic's impl, whose module the program needs too (spec 8.6)".
    - Plan `trait-type-parameters`' `implemented_arguments`: bind the impl's parameters to `instance_arguments(_impls, unqualified)` in place of `unqualified->tag->type_args`.
    - Check: `grep -n "tag->type_args" src/sema/check_type.cpp` shows no read for a generic impl's arguments.

6. **Impls**, [src/sema/check_impl.cpp](../src/sema/check_impl.cpp).
    - `impl_target_type` (line 195): first, `if (impl.head != nullptr) { return impl.head; }`.
    - `check_impls` (line 138), the inherent hiding check: replace `instance` with `const Symbol *generic = covering_generic(_impls, impl);`; `hidden` is `hiding_function(_impls, *generic, *function)` when `generic` is set; its substitution binds `hidden->impl_type_params()` to `instance_arguments(_impls, impl.type->type)`. The messages stay.
    - `check_trait_conformance` (line 254): the partial rule of `## Internal Structure`. The new error, at `impl.decl->trait.loc()`: `this impl leaves out functions that the generic impl gives '<type>' as '<bound_spelling(trait, expected)>', so it must implement '<bound_spelling(trait, expected)>' too (spec 8.6)`, `<type>` being `impl.type->name`.
    - `generic_call_type` (line 476): `args` is `instance_arguments(_impls, receiver)` for a generic impl's function.
    - `Tr::m(p)` (line 633): pass `callee->name.segments.back().name` to `find_type_trait_impl`.
    - Check: cases 2, 5, 8, 18, 19 and 20.

7. **The other checker sites.**
    - [src/sema/check_expr.cpp:2152](../src/sema/check_expr.cpp#L2152): `builtin && (impl_type_symbol(_impls, target) != nullptr || shared_impl_symbol(_impls, target) != nullptr)`.
    - [src/sema/check_copies.cpp:172](../src/sema/check_copies.cpp#L172), `copied_by`: pass `use.method` to `find_type_trait_impl`; `args` is `instance_arguments(_impls, receiver)`. `copy_spelling` (line 41): name the owner with `instance_type(types, *function.impl->type, …)`.
    - [src/sema/check.cpp:567](../src/sema/check.cpp#L567), `warn_unused_operator`: pass `method` to `find_type_trait_impl`.
    - [src/sema/unused_imports.cpp:624](../src/sema/unused_imports.cpp#L624): pass `std::string(find_operator(expr.op)->method)`; only an operator gives a typed `bound_trait` there.
    - [src/sema/tests.cpp:72](../src/sema/tests.cpp#L72), `replaced_function`: `const Symbol *generic = sym.impl != nullptr ? covering_generic(impls, *sym.impl) : nullptr;` replaces the `Tag` test, and `hiding_function(impls, *generic, sym)` the call on `type->tag->sym`.
    - Check: `make` and `make lint` pass; `make PROFILE=release` before the tests.

8. **Backend.**
    - [src/backend/instances.cpp:185](../src/backend/instances.cpp#L185), `method_copy_name`: `substituted(instance_arguments(_impls, receiver))` in place of `receiver->tag->type_args`.
    - `bound_callee` (line 330): pass `method` to `find_type_trait_impl`.
    - [src/backend/c_statements.cpp:556](../src/backend/c_statements.cpp#L556), `cove_function_name`: when `impl->head` is set, the type part is `describe_type(active_instances().substituted(impl->head))`, so a copy reads `std::math::float<3>::Vector::dot`; else as today.
    - Check: case 11.

9. **Editor index**, [src/sema/index.cpp](../src/sema/index.cpp).
    - `own_members` (line 616): `generic` is the type's `shared_impl_symbol` when it `is_generic()` (computed when `has_impls`), not only an instance's tag symbol; the substitution binds `instance_arguments(_program.impls, type)`.
    - The alias loop (line 164): skip the generic impl's lines only when the own type's impl of the trait hides every function of `impl` (`std::ranges::all_of(impl.functions | std::views::values, …)` over `hidden(own, *function)`); the per-function `hidden` test below stays. Update the comment to "takes no function its own impls define again (spec 8.6)".
    - The C typedef branch of the qualifiers (line 2073): `statics_at(at, type != nullptr ? impls_named_by(_program.impls, type) : nullptr)`.
    - Check: case 24.

10. **Compiler tests** (`## Expected Behaviour` lists the cases).
    - `tests/run/vector_family_impls/` (`main.cove`, `expected.txt`): cases 1–10 and 23.
    - `tests/diagnostics/vector_family_impls/` (`main.cove`, `expected.txt`): cases 12–22.
    - [tests/project/test_index.sh](../tests/project/test_index.sh): case 24, a project `family` after the `ord` block (line 1583; plan `trait-type-parameters` adds its own block there too).
    - `tests/format/types/main.cove` and `expected.cove`: case 25.
    - `tests/project/test_vector_family_impls.sh`, in the form of [tests/project/test_generic_impls.sh](../tests/project/test_generic_impls.sh): copy the run test's `main.cove` into `source/`, `"$COVE" build`, and `grep` `build/debug/c/main.c` for case 11's names (`grep -q` for those it holds, `! grep -q` for those it must not).

11. **Documents and decisions** (`## Documentation Impact`), then [ARCHITECTURE.md](../ARCHITECTURE.md): item 3 (collection: family heads, `ImplTable::families`, `Symbol::family_params`, `ImplInfo::head`, the family form of the C names), item 4 (the checker: `instance_arguments`, `instance_type`, `covering_generic`, partial trait impls and `impl_applies`, `Self` in a family impl), item 5 (the backend: `cove_function_name`'s family form) and the editor index's paragraph (members and aliases through a family). `lookup_impl_function`'s and `find_type_trait_impl`'s sentences there say "per function".

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/impls.h`, `src/sema/impls.cpp` |
| Modify | `src/sema/symbols.h`, `src/sema/collect.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/lookup.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_type.cpp`, `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_copies.cpp`, `src/sema/check.cpp`, `src/sema/unused_imports.cpp`, `src/sema/tests.cpp` |
| Modify | `src/backend/instances.cpp`, `src/backend/c_statements.cpp` |
| Modify | `src/sema/index.cpp` |
| Create | `tests/run/vector_family_impls/main.cove`, `tests/run/vector_family_impls/expected.txt` |
| Create | `tests/diagnostics/vector_family_impls/main.cove`, `tests/diagnostics/vector_family_impls/expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Create | `tests/project/test_vector_family_impls.sh` |
| Modify | `tests/format/types/main.cove`, `tests/format/types/expected.cove` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md`, `docs/spec/8-generics.md`, `docs/spec/7-11-vector-types.md`, `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/rationale/generics.md`, `docs/tour.md`, `README.md`, `docs/from-c.md`, `docs/conventions.md`, `docs/build/editor-index.md` |
| Modify | `.agents/ssot/generics.md`, `.agents/ssot/impls-and-traits.md`, `.agents/ssot/vector-types.md`, `.agents/ssot/matrix-types.md`, `.agents/ssot/README.md` |
| Modify | `ARCHITECTURE.md` |

---

## Expected Behaviour

Unless a case says otherwise, module `main` holds the program below, and `f` is `Vec3f f = { 1, 2, 3 };`, `d` is `Vec3d d = { 1, 2, 3 };`. The per-type forms return values unlike the family's, so each output shows which function ran. All cases are testable through `make test`: run cases print in `tests/run/vector_family_impls/expected.txt`, error cases in `tests/diagnostics/vector_family_impls/expected.txt`, case 11 in `tests/project/test_vector_family_impls.sh`, case 24 in `test_index.sh` and case 25 in `tests/format/types`.

```cove
import std::ops;

typedef float<3> Vec3f;
typedef double<3> Vec3d;

trait Measure<T: ops::Float> {
    T measure() const;
    T scaled(T k) const;
}

impl<T: ops::Float> T<3> {
    T sum() const { return self.x + self.y + self.z; }
    static Self splat(T k) { Self v = { k, k, k }; return v; }
    T doubled() const { return Self::splat(2).x * self.sum(); }
}

impl<T: ops::Float> Measure<T> for T<3> {
    T measure() const { return self.sum(); }
    T scaled(T k) const { return self.sum() * k; }
}

impl double<3> {                          // hides the family's sum for double<3>
    double sum() const { return self.x + self.y + self.z + 100; }
}

impl Measure<double> for double<3> {      // leaves out measure, hides scaled
    double scaled(double k) const { return -k; }
}
```

| # | Source | Result |
| --- | --- | --- |
| 1 | `f.sum()` | `6`; the call is `main__T_x3__sum__float(&f)` |
| 2 | `d.sum()` | `106`; the call is `main__double_x3__sum(&d)` |
| 3 | `Vec3f::splat(2).sum()`, `Vec3d::splat(2).sum()`, `f.doubled()`, `d.doubled()` | `6`, `106`, `12`, `212`: `Self::splat` passes `T`, and the `double` copy of `doubled` calls the per-type `sum` |
| 4 | `d.measure()`, `f.measure()` | `106` and `6`: the family's `measure`, whose `double` copy calls the per-type `sum` |
| 5 | `d.scaled(3)`, `f.scaled(3)`, `Measure::scaled(&d, 3)` | `-3`, `18`, `-3` |
| 6 | `T total<V: Measure<T>, T: ops::Float>(const V *v) { return v.scaled(2); }`; `total(&d)`, `total(&f)` | `-2` and `12`: the generic copy for `double<3>` calls the per-type `scaled` |
| 7 | `T twice<T: ops::Float>(T<3> v) { return v.sum() * 2; }`; `twice(f)`, `twice(d)` | `12` and `212`: a family method on `T<3>` in a generic body; the `double` copy calls the per-type `sum` |
| 8 | `impl<T: ops::Float> T<2,2> { T det() const { return self[0].x * self[1].y - self[1].x * self[0].y; } }`, `impl double<2,2> { double det() const { return -(self[1].x * self[0].y - self[0].x * self[1].y); } }`; `det()` of `{ { 1, 2 }, { 3, 4 } }` as `float<2,2>` and `double<2,2>` | `-2` twice; the calls are `main__T_x2x2__det__float` and `main__double_x2x2__det` |
| 9 | `struct Box<T> { T v; }`, `trait Pair2 { int first() const; int second() const; }`, `impl<T> Pair2 for Box<T> { first returns 1, second 2 }`, `impl Pair2 for Box<int> { int first() const { return 10; } }`; `int both<P: Pair2>(const P *p) { return p.first() + p.second(); }` | on a `Box<int>`: `first()` 10, `second()` 2, `both` 12; on a `Box<char>`: 1, 2, 3 |
| 10 | `bool d_only<V: Measure<double>>(const V *v)` called with `&d` | accepted: `double<3>` implements `Measure<double>` through its own impl, which names the family's arguments |
| 11 | the generated `main.c` of the run test, built as a project | holds `main__T_x3__sum__float`, `main__T_x3__main__Measure__scaled__float` and `main__double_x3__main__Measure__scaled`; holds no `main__T_x3__main__Measure__scaled__double` and no `main__T_x3__sum__double` |
| 12 | `d_only(&f)` | plan `trait-type-parameters`' error: `'float<3>' does not satisfy the bound 'Measure<double>' of type parameter 'V' of 'd_only': it implements 'Measure<float>' (spec 8.7)` |
| 13 | `impl<T: ops::Float, U> T<3> {}`; `impl<T: ops::Float> const T<3> {}` | the family-head error of `## Architecture Decisions`, at `impl`, each |
| 14 | `impl<T> T<4> { T first() const { return self.x; } }` | plan `float-type-parameters`' lane error at `T` |
| 15 | `impl<T: ops::Float> T<5> {}` | plan `float-type-parameters`' lane-count error at `5` |
| 16 | `impl<U: ops::Float> U<3> { U sum() const { return self.x; } }` beside the program | `'T<3>' already has a function named 'sum' (spec 3.2)`, with the note `previous definition is here` |
| 17 | `impl<U: ops::Float> Measure<U> for U<3> { … }` beside the program | `'T<3>' already implements trait 'Measure' (spec 3.3)`, with the note `previous impl is here` |
| 18 | `impl double<3> { long sum() const { return 0; } }` in place of the program's | `'sum' for 'double<3>' must have the signature of the generic impl's 'sum': 'double (const double<3> *)' (spec 8.6)` |
| 19 | `impl Measure<float> for double<3> { float scaled(float k) const { return k; } }` in place of the program's | at `Measure<float>`: `this impl leaves out functions that the generic impl gives 'double<3>' as 'Measure<double>', so it must implement 'Measure<double>' too (spec 8.6)` |
| 20 | case 9 with `impl<T: ops::Ord> Pair2 for Box<T> {…}`, `struct P { int x; }` and `impl Pair2 for Box<P> { int first() const { return 10; } }` | `impl of trait 'Pair2' for 'struct Box<struct P>' is missing 'second'; the generic impl of 'Pair2', which would give it, does not apply to 'struct Box<struct P>': its arguments do not satisfy that impl's bounds (spec 3.3)`, with the note at `second`'s declaration |
| 21 | `impl<T: ops::Float> ops::Add for T<3> {}` | `'T<3>' takes no impl of 'Add' from std::ops: C defines its operators (spec 3.8, 8.8)` |
| 22 | `impl<T: ops::Float> T<4> { T first() const { return self.x; } }`; `i.first()` with `int<4> i` | the existing error that `int<4>` has no member `first`: integer lanes are no family's |
| 23 | case 9's `impl Pair2 for Box<int>` defining both functions, `impl Pair2 for Box<P>` defining both, with `P` not `Ord` | accepted, as today: a complete impl needs nothing of the generic impl |
| 24 | `cove check --index` of a project whose `main.cove` holds the program and `Vec3d v = {}; v.` at the end of `main`, and `Vec3d::` | members of `v`: `doubled`, `measure`, `scaled` and `sum`, each typed with `double` (`double (const double<3> *)` for `sum`), `scaled` and `sum` at the per-type impls' places and the others at the family's; a `static` line for `splat` typed `double<3> (double)` at `Vec3d`; an `alias` line naming `Vec3d` at the family impl's head |
| 25 | `cove fmt` of `impl<T:ops::Float>   T<3,3> {` and `impl<T: ops::Float> Vector<T>  for T<3> {` | laid out as `impl<T: ops::Float> T<3,3> {` and `impl<T: ops::Float> Vector<T> for T<3> {` |


---

## Verification

- `make` and `make lint` pass.
- Size, from the worktree, against plan `float-type-parameters`' tip, where this branch starts:

    ```sh
    base=$(git merge-base HEAD feature/float-type-parameters)
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 400
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 230
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 420
    ```

- `grep -rn "tag->type_args" src/sema/impls.cpp src/sema/check_impl.cpp src/sema/check_copies.cpp src/backend/instances.cpp` shows no read of a generic impl's arguments from a receiver.
- The new `tests/run`, `tests/diagnostics` and `tests/format` checks, `test_vector_family_impls.sh` and `test_index.sh` pass alone, then `cove test` in `tests/std` (nothing in std changes, so it shows that the per-function lookups changed nothing for today's impls), then the whole `make test`, run through the project's memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- `make PROFILE=release api-docs`; `python3 tools/docs/gen_api.py --check` passes (no `lib/` change, so no page changes).
- Manual: in VS Code, complete after `v.` on a `Vec3d` and see `sum` and `scaled` from the per-type impls; go to the definition of `measure` from a call on a `Vec3d` and land in the family impl.

---

## Documentation Impact

- **Spec:** the rules of `## Public API`. [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.6 gets the new part with the head table, the instance table and the names table of `## Architecture Decisions`, and **Hiding** gets the `Measure` table beside its `push` table; the introduction (line 19) and 8.7's satisfaction bullet change. [docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md) 3.3's first bullet, 3.5's orphan bullet and 3.6's table. [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md) line 56 and [docs/spec/7-17-matrix-types.md](../docs/spec/7-17-matrix-types.md) line 67: "A family impl, `impl<T: ops::Float> T<3>`, covers the vectors of one lane count with `float` or `double` lanes (8.6)", and the matrix version.
- **Rationale:** [docs/rationale/generics.md](../docs/rationale/generics.md) gains a part "Impls on vector and matrix families": a whole-file example (`// family.cove`: the `sum` family impl and its `double<3>` form of `## Overview`, and a function that calls `sum` on a `float<3>` and a `double<3>`) beside its generated C from `cove emit`, abridged; why (one body for `std::math`'s twins, while a form measured for one type stays, research sections 1 and 5.4); cost (none: each copy is the C a hand-written function for that type is; a reader looks in two places for a type's functions, which hover and go-to-definition close); not chosen (whole-impl hiding only, branching in the body, per-type kernels through a bound, integer parameters for the lane count; research section 5.4 and 7).
- **Tour:** [docs/tour.md](../docs/tour.md), after "Methods on generic structs" (line 751): a short paragraph and fragment with `impl<T: ops::Float> T<3>` and one hiding function.
- **README:** line 90, the Generics bullet, gains "impls that cover `float<3>` and `double<3>` at once, `impl<T: ops::Float> T<3>`, where one type may keep its own form of a function".
- **`docs/from-c.md`:** the row plan `float-type-parameters` adds ("the same function written for `float` and for `double`") gains "or the same vector method for each lane type: one family impl, `impl<T: ops::Float> T<3>`".
- **Conventions:** [docs/conventions.md](../docs/conventions.md), "Modules, types and traits" (line 433): methods that are the same for `float` and `double` vectors or matrices go in one family impl; a per-type form hides one function, in an impl of its own, with a comment saying what measurement chose it.
- **Editor index:** [docs/build/editor-index.md](../docs/build/editor-index.md) lines 126, 169 and 182: "an instance of a generic struct" becomes "an instance of a generic struct, or a vector or matrix type a family impl covers", with "its generic's" read as "its generic's or family's".
- **Decisions:** [.agents/ssot/generics.md](../.agents/ssot/generics.md) Decisions: the user's decisions of 2026-12-20 (family impls on vector and matrix types; per-type forms by hiding one function, option A, the one restricted form of specialisation; the work stacked on `feature/std-math-array-functions`); the intro's "specialisation deferred" becomes "specialisation beyond hiding whole functions deferred". Plan choices of `vector-family-impls`, open to change: family heads only `T<N>` and `T<C,R>` with one parameter, literal counts; a family's symbol per shape in `ImplTable::families`, with no module; copies named `<impl module>__T_x3__m__<lane>`, the head's own parameter name; `Self::f` and typedefs pass the lane type, C typedefs too; per-function hiding of trait functions on instances of generic structs too; a partial trait impl needs the generic impl to apply and the same trait arguments, a complete one nothing; the names file names a family copy after its instance. [.agents/ssot/impls-and-traits.md](../.agents/ssot/impls-and-traits.md): one sentence, family impls in any module, one impl of a trait per family. [vector-types.md](../.agents/ssot/vector-types.md) and [matrix-types.md](../.agents/ssot/matrix-types.md): one sentence each pointing to generics.md. The three index lines in [.agents/ssot/README.md](../.agents/ssot/README.md) gain "family impls" or "per-function hiding".

---

## Potential Challenges

- **`Symbol::is_generic()` becomes true for a family's symbol.** Only collection, `Self` and the impl tables reach that symbol, since it is in no module's scope; check each `is_generic()` caller in `src/sema/resolve.cpp`, `collect_impls.cpp` and `index.cpp` against the steps (step 3 changes line 374 for this reason).
- **One family, several impls, several `T`s.** The family's `type` and `family_params` are its first impl's. Each impl's own `T` is in `ImplInfo::head`, and each function binds its own impl's parameters (`bind_function_type_args`), so no code may substitute a function's types with the family's `T`; `instance_type` is the only reader of the family's `T`.
- **Interning.** `ImplInfo::head` and the checker's lowering of `T<3>` must give one `SemType`; both go through `TypeTable::vector` with the interned `type_param`. If they differ, `impl_target_type` and `Self` disagree; compare pointers in a debug build when case 3 fails.
- **Plan `float-type-parameters`' substitution of vectors and matrices of `T`** (`TypeTable::substitute`) is what turns `T<3>` into `double<3>` in every copy and in `instance_type`; a failure there shows as a wrong copy name in case 11.
- **Temporary receivers in copies.** `Vec3d::splat(2).sum()` passes a copy of a non-lvalue receiver (spec 3.8); in a generic copy its spelled type must be the substituted one. Case 3 exercises it.
- **`[[inline]]`** cannot force a call that a per-type function without type parameters replaces in a generic copy: the existing error of spec 7.5, unchanged, now reachable from families too.
- **An unknown or miscounted trait argument** in a partial impl matches silently after its own error (`same_arguments`, plan `trait-type-parameters`), so case 19 reports one error.

---

## Critical Files

- [src/sema/impls.cpp](../src/sema/impls.cpp) — `shared_impl_symbol` (107), `lookup_impl_function` (122), `hiding_function` (177), `copied_function` (187), `own_or_generic_impl` (49): the generic-instance machinery families join.
- [src/sema/collect_impls.cpp](../src/sema/collect_impls.cpp) — `type_symbol` (48), the precedent for `family_symbol`; `resolve_impl_struct` (153), `impl_function_c_name` (295), `collect_impl` (357).
- [src/sema/check_impl.cpp](../src/sema/check_impl.cpp) — `check_impls`' hiding check (165), the precedent for the per-type signature rule; `check_trait_conformance` (254).
- [src/sema/resolve.cpp](../src/sema/resolve.cpp) — `resolve_impl` (196), `resolve_impl_path` (1053), `resolve_type_path` (1161).
- [src/sema/index.cpp](../src/sema/index.cpp) — the alias loop (155), `own_members` (616), `statics_at` (1065).
- [src/backend/instances.cpp](../src/backend/instances.cpp) — `copy_name` (257), `method_copy_name` (185), `bound_callee` (330).
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.5, 8.6 (**Hiding**), 8.7; [docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md) 3.3–3.8.
- [plans/trait-type-parameters.md](trait-type-parameters.md) and [plans/float-type-parameters.md](float-type-parameters.md) — `implemented_arguments`, `same_arguments`, `bound_spelling`, `lane_param`, `vector_type` and `matrix_type` with a `Param` lane.
- [research/lane-type-generics.md](../research/lane-type-generics.md) sections 5.3, 5.4 and 6 (in the main tree only).

---

## Non-Goals

- **Integer parameters**, `impl<T: ops::Float, N> T<N>`: spec 8 defers them; a family impl is written once per lane count or shape.
- **Families of integer-lane vectors, or bounded by anything but `ops::Float`:** `ops::Float` is the only bound that makes `T<N>` a type (plan `float-type-parameters`).
- **Pointer heads**, `impl<T: ops::Float> T<3> *`: they fall to today's error that an impl head names no type; nothing in `std::math` needs them.
- **Specialisation in general:** a generic impl hiding another generic impl's function, or two generic impls covering one type. Only an impl on one type hides, and only whole functions with the hidden one's signature.
- **The `std::math` merge**, its quaternions as `Quat<T>`, and the twins of `std::math::arrays`: plan 4.
- **Several impls of one trait per type with different arguments:** decided against in plan `trait-type-parameters`; a complete impl on one type still replaces the generic one whole, as today.

---

## Addendum: Size

Code lines, counted as the `## Verification` formula counts them, braces on lines of their own included:

| Part | Code lines |
| --- | --- |
| `ImplInfo::head`, `ImplTable::families`, the declarations in `impls.h`, `Symbol::family_params`, `type_params()` | 12 |
| `family_key`, `shared_impl_symbol`'s branch, `instance_arguments`, `instance_type`, `covering_generic`, `impls_named_by` | 38 |
| `own_or_generic_impl`'s function, `find_type_trait_impl`, `find_operator_impl`, `lookup_impl_function`, `copied_function` | 10 |
| `family_symbol` with its form check and error, `resolve_impl_struct`'s hook, `collect_impl`, `impl_function_c_name` | 34 |
| Resolution: `_self_arguments`, `Self::`, both typedef branches, `instance_impls`, `typedef_impls` | 15 |
| `lower_named`'s `Self`, `impl_applies`, `satisfies`' covering record, `implemented_arguments` | 18 |
| `impl_target_type`, `check_impls`' hiding check, the partial trait impl, `generic_call_type`, `Tr::m` | 30 |
| `check_expr`, `check_copies` (two sites), `check.cpp`, `unused_imports`, `tests.cpp`, `check_internal.h` | 12 |
| Backend: `method_copy_name`, `bound_callee`, `cove_function_name` | 5 |
| Index: `own_members`, the alias skip, the C typedef statics | 9 |
| **Total** | **about 185** |

The budget of 230 leaves a quarter for the conventions' braces and multi-line messages, which made earlier generics plans exceed their estimates by up to a third. The research report estimated 150 to 250 code lines for this layer ([research/lane-type-generics.md](../research/lane-type-generics.md) section 8). Most lines change a call site from a generic struct's instance to any instance; the new logic is the family's symbol and head (about 50 lines) and the partial trait impl (about 20).

---

## Notes

[^precedent]: Searched for: how an impl attaches to many types (`impl<T> Stack<T>`, `generic_impl_type`, `ImplInfo::type` set to the generic's symbol), how a type finds the impls it shares (`shared_impl_symbol`, `own_or_generic_impl`, `lookup_type_impls`), and how an instance's own function hides its generic's (`hiding_function`, `copied_function`, `check_impls`' signature check). A generic struct and its instances are exactly the relation a family and its vector types have, with the lane type as the one argument, so families reuse that seam. A new kind of symbol was needed only because a family has no declaration: it is made by its first impl, as `type_symbol` makes the symbol of a built-in type an impl names. Registering the family impl under `float<3>` and `double<3>` separately was rejected: it would have made one impl two impls of the trait, which spec 3.3's "one impl per type" and the hiding rule would then have to tell apart.

[^extra-bounds]: A family impl writes `ops::Float` because plan `float-type-parameters` makes `T<3>` a type only for a parameter with that bound. An extra bound, `impl<T: ops::Float + Show> T<3>`, then behaves as an extra bound of `impl<T: Show> Show for Stack<T>` does: `check_function_bounds` reports a call on a `double<3>` whose `double` lacks it, and satisfaction checks it through `impl_applies`. Rejecting extra bounds would be a rule per case for no gain.

[^names]: The coordinator's brief proposed naming copies as an impl on the instance would be named, `std__math__float_x3__std__math__Vector__dot`, which is the C name of today's twin. That needs `copy_c_name` to build the instance's form in the middle of the name, a special case in the one function every copy and instance name goes through. The chosen form, the head's form and then the argument, is spec 8.5's rule for every other copy (`box__Stack__push__int`), needs no change to `copy_c_name`, and still tells a profile's `float` and `double` copies apart by their last part. Spelling the parameter as `T` in the C name is valid C, and the brackets of `mangled_type`'s `<T>` keep a type-symbol key from ever matching a type parameter, which is why the family form drops them only here.

[^per-function]: Until now a trait impl on one instance hid the generic trait impl whole (spec 8.6), and every lookup took the type's own impl first, then read a function from it. With per-function hiding the own impl may lack the function, so asking "which impl" without the name gives a wrong answer for exactly the functions a per-type impl leaves out. Passing the name to the one place that chooses (`own_or_generic_impl`) fixes every caller at once. The rule is applied to instances of generic structs too: they share the code and the user's rule names any type a generic impl covers, and a rule for families only would be a case split.

[^complete]: A complete impl on one type is today's rule: `Stack<int>`'s own `impl Show` "needs nothing of `int`", and plan `trait-type-parameters` lets it name its own arguments. Requiring the generic impl's arguments and bounds of a complete impl would break those programs for no gain, since none of its functions comes from the generic impl. A partial impl mixes its functions with the generic impl's, so both must agree on the trait's arguments, and the generic impl must apply, else its copies would be made for arguments its body was not checked against.
