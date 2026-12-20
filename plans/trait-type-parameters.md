---
depends-on: [std-math-array-functions]
---

# Trait type parameters — Implementation Plan

## Overview

A trait may take type parameters, so that one trait names its implementer's element type: `trait Matrix<T> { T determinant() const; }` with `impl Matrix<float> for Mat2f` and `impl Matrix<double> for Mat2d`. A bound states the trait's arguments, `X: Matrix<float>` or `X: Matrix<T>`, and a call that leaves out a type parameter only a bound's trait arguments mention reads it from the one impl of the type the call decided. Today `trait Matrix<E>` is a parse error ("expected '{' to open the trait, found '<'"). This is layer 1 of [research/lane-type-generics.md](../research/lane-type-generics.md) (section 5.1, Decisions); the bound `ops::Float`, lane-type vectors in generic code, family impls and the merge of `std::math`'s twin impls are later plans.

The compiler work is in the parser ([src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp)), name resolution ([src/sema/resolve.cpp](../src/sema/resolve.cpp)), the checker ([src/sema/check_type.cpp](../src/sema/check_type.cpp), [check_impl.cpp](../src/sema/check_impl.cpp), [check_infer.cpp](../src/sema/check_infer.cpp)) and the editor index ([src/sema/index.cpp](../src/sema/index.cpp)). `std::math` then replaces `FloatVector` and `DoubleVector` with one `Vector<T>`, and `FloatMatrix` and `DoubleMatrix` with one `Matrix<T>`; the twelve impls stay, each naming its element type. The implementation branches from `feature/std-math-array-functions` (user decision, 2026-12-20); line numbers below are at its commit f7b2f2ec, whose `src/` is `main`'s.

**Budget:** at most 250 added lines of code under `src/` (420 with comments and blank lines), counted by the formula in `## Verification`; the estimate is about 215 code lines ([Addendum: Size](#addendum-size)). At most 330 added lines under `tests/`. `lib/std/math.cove` ends about 320 lines shorter.

---

## Architecture Decisions

### A trait's type parameters are a generic's type parameters

`trait Name<T, U>` reuses `TypeParam` and `parse_type_params`, as generic structs and impls do ([parse_decl.cpp:540](../src/parse/parse_decl.cpp#L540)). In the trait's functions, `T` lowers to a type parameter, as `Self` already does (`TraitDecl::self_param`). Each impl head writes the arguments, `impl Matrix<float> for Mat2f`, and an impl's functions conform with the arguments in place of the trait's parameters, as they already conform with the type in place of `Self` ([check_impl.cpp:328](../src/sema/check_impl.cpp#L328)).[^precedent-self]

### A type keeps one impl of a trait, whatever its arguments

Spec 3.3's rule stays (user decision, 2026-12-20): `impl Matrix<double> for Mat2f` beside `impl Matrix<float> for Mat2f` is the error `implements_already` gives today ([collect_impls.cpp:264](../src/sema/collect_impls.cpp#L264)), unchanged. So a type's trait arguments are a function of the type, which is what lets inference read them.

### Symbol names and qualified calls are unchanged

An impl function stays `<path of T>__<path of Tr>__m` (spec 3.6), and `Matrix::determinant(&m)` finds the type's one impl (spec 3.4). Neither spells the arguments.[^names]

### The checker lowers trait arguments lazily, once

- An impl's arguments are lowered on first use by `Checker::trait_arguments(const ImplInfo &)` into `ImplDecl::trait.type_arg_types`, with `_module` set to the impl's module.
- A bound's arguments are lowered on first use by `Checker::bound_arguments(const NamePath &)` into the bound's `type_arg_types`, with `_module` set to the module whose file spells it (`spelling_module`).

Both go through `lower_type_args` ([check_type.cpp:317](../src/sema/check_type.cpp#L317)), which lowers once and reports an argument that cannot be a type argument (spec 8.3); a list that is needed while it is being lowered is an error saying that Cove cannot decide it (case 25). The module swap follows `decide_enum` ([check_constant.cpp:852](../src/sema/check_constant.cpp#L852)), which lowers on demand the same way.[^lazy] A trait argument is any type argument spec 8.3 allows, a type parameter of the enclosing generic included.[^any-type-argument]

### A bound states the trait's arguments

`X: Matrix<float>` and `X: Matrix<T>` are bounds; `X: Matrix` on a trait with a parameter is an error, as is `T: Show<int>` on a trait without one. The impl head follows the same count rule.[^bare-bound]

### Satisfaction compares the arguments

A type satisfies `Tr<A…>` when it implements `Tr` with exactly those arguments: a type parameter by a bound naming `Tr` with them, any other type by the impl `find_type_trait_impl` finds, whose arguments, with a generic impl's parameters replaced by the instance's arguments, must be `A…`. One helper, `implemented_arguments`, answers "with which arguments does this type implement this trait" for `satisfies`, the error messages, inference and the index. An argument that is unknown, an earlier error's, matches anything, and lists of different lengths match, since a wrong count is reported at its impl head or bound.[^silent]

| Type | Bound | Satisfied |
| --- | --- | --- |
| `Mat2f`, with `impl Matrix<float> for Mat2f` | `Matrix<float>` | yes |
| `Mat2f` | `Matrix<double>` | no: "it implements 'Matrix<float>'" |
| `Stack<int>`, with `impl<T> Holder<T> for Stack<T>` | `Holder<int>` | yes |
| `Stack<int>` | `Holder<long>` | no: "it implements 'Holder<int>'" |
| `Y`, with `Y: Matrix<U>` | `Matrix<U>` | yes |
| `Y`, with `Y: Matrix<U>` | `Matrix<float>` | no |

### Bounds name the generic's other parameters through one substitution

A bound's arguments may name any type parameter in scope: `T total<X: Matrix<T>, T>(const X *m)`. `check_bounds` binds every parameter of the list to its argument, plus an outer substitution its caller passes (a generic impl's arguments for a function's own parameters, `Self` and the trait's arguments for a trait function's own parameters), and checks each bound with its arguments put through that substitution. A default whose parameter has a bound naming a type parameter is checked against its bounds at each use only, since only a use binds the parameters it names.[^default-skip]

### Inference reads a parameter left open from the decided type's impl

Between the pass over the arguments that are no constants and the pass over the constants (spec 8.3), a new step looks at each own type parameter already decided. For each of its bounds, the bound's arguments are matched with the arguments of the decided type's impl of that trait, by the same part-by-part `match_type_args` the arguments use, until no more parameters are decided. A parameter that an argument decided keeps its type: a bound that then disagrees is reported by the bound check, not as a clash.[^inference-order]

| Call | Gives |
| --- | --- |
| `total(&m)`, `Mat3d m`, `T total<X: Matrix<T>, T>(const X *m)` | `X = double<3,3>` from argument 1, then `T = double` from `Mat3d`'s impl |
| `scaled(&m, 2)`, `T scaled<X: Matrix<T>, T>(const X *m, T k)` | `T = double` from the impl; the constant 2 must then keep its value in `double` |
| `scaled(&m, 2.0f)` | `T = float` from argument 2; then the bound error "'double<3,3>' does not satisfy the bound 'Matrix<float>' …: it implements 'Matrix<double>'" |
| `total(m)` in `T outer<Y: Matrix<U>, U>(const Y *m)` | `X = Y`, then `T = U` from `Y`'s bound |
| `total(&p)`, `struct P` with no `Matrix` impl | the inference error "no argument decides it, and 'struct P', the type of 'X', does not implement trait 'Matrix'" |

### Trait parameters may have bounds; they take no defaults

`trait Ordered<T: ops::Ord>` bounds its parameter, checked against each impl head's arguments and each bound's, as a generic struct's bounds are checked at each instance (spec 8.7).[^trait-param-bounds] A default on a trait's parameter is the parse error `reject_type_defaults` gives an impl's ([parse_decl.cpp:514](../src/parse/parse_decl.cpp#L514)), its text gaining "a trait's".[^no-defaults] A trait function's own type parameter may not be named like one of the trait's, as one of an impl function may not be named like the impl's (spec 8.6).

### `std::math` gets one `Vector<T>` and one `Matrix<T>`

The `float` trait becomes the trait with `T` in place of `float`, and the `double` trait is deleted. Its doc comments merge by one rule: text both share stays once; where the two differ, the merged text states both, the `float` text first, each introduced by its type ("In `float`, …", "In `double`, …"); a `Returns:` item labelled `float` is labelled `T`.[^doc-merge] The impls become `impl Vector<float> for Vec2f` and so on, their bodies unchanged.

---

## Public API

### Language

```cove
trait Matrix<T> {                    // type parameters after the name; bounds allowed, defaults not
    Self transpose() const;
    T determinant() const;
    Self inverse() const;
}

impl Matrix<float> for Mat2f { … }   // the arguments: any type argument (spec 8.3), as many as the trait's parameters
impl<T> Holder<T> for Stack<T> { … } // a generic impl's parameters may be arguments

bool invertible<X: Matrix<float>>(const X *m);   // a bound writes the trait's arguments
T total<X: Matrix<T>, T>(const X *m);            // T, which only the bound mentions, is read from X's impl
```

Spec rules, which the spec pages state in these words or better:

- **3.3:** `trait Tr<T, U>` declares type parameters, type names in its function declarations; they may have bounds (8.7), checked at each impl head and each bound, and take no defaults. `impl Tr<A, B> for X` gives one type argument (8.3) per parameter, and the impl's functions match the trait's declarations with the arguments in place of the parameters, as with `Self`. A type implements a trait at most once, whatever its arguments. A trait function's own type parameter may not be named like one of the trait's.
- **3.6:** the names do not spell a trait's arguments, since a type has one impl of a trait.
- **8.2:** a trait's type parameters take no defaults.
- **8.3, Inference:** after the arguments that are no constants and before the constants, each type parameter the call decided gives, for each of its bounds `Tr<A…>`, the arguments of its type's impl of `Tr` (or of its bound naming `Tr`, for a type parameter), matched with `A…` as an argument's type is matched with its parameter's; a parameter decided already keeps its type. The new error case, at the callee: `cannot infer type parameter 'T' of 'total': no argument decides it, and 'struct P', the type of 'X', does not implement trait 'Matrix'; write …`.
- **8.7:** a bound names a trait with its type arguments, as many as its parameters: `X: Matrix<float>`. A type satisfies it when it implements the trait with those arguments (the satisfaction table above). Where bounds are checked, a bound's arguments name the arguments given for the parameters they name. A default whose parameter has a bound naming a type parameter is checked against its bounds at each use.

### Compiler

```cpp
// src/parse/ast.h, struct TraitDecl
std::vector<TypeParam> type_params;   // `trait Tr<T>` (spec 3.3); empty otherwise
Loc signature_end;                    // after the head's last token, before `{`, for cove check --index's span lines

// src/parse/parser_internal.h
const TraitDecl *_trait = nullptr;    // the trait being parsed, as _impl is the impl
void reject_outer_param_names(const Decl &decl, const std::vector<TypeParam> &outer, const std::string &owner) const;
    // replaces reject_impl_param_names; `owner` is "impl (spec 8.6)" or "trait (spec 3.3)"

// src/sema/check_internal.h, struct MemberLookup
const NamePath *bound = nullptr;      // Bound: the bound looked into, after bound_type

// src/sema/check_internal.h, class Checker
const std::vector<const SemType *> &lowered_arguments(const std::vector<Type *> &written,
                                                     std::vector<const SemType *> &out, const Module *module);
std::unordered_set<const void *> _arguments_in_progress;   // beside _decls_in_progress
const std::vector<const SemType *> &trait_arguments(const ImplInfo &impl);
const std::vector<const SemType *> &bound_arguments(const NamePath &bound);
std::vector<const SemType *> required_arguments(const NamePath &bound, const Substitution &binding);
std::optional<std::vector<const SemType *>> implemented_arguments(const SemType *type, const Symbol &trait);
static bool same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b);
static std::string bound_spelling(const Symbol &trait, const std::vector<const SemType *> &args);
static std::string argument_count_problem(const Symbol &trait, size_t given, const std::string &giver);
Substitution trait_substitution(const ImplInfo &impl);
bool satisfies(const SemType *type, const Symbol &trait, const std::vector<const SemType *> &args);
void check_bounds(std::span<const TypeParam> params, const std::vector<const SemType *> &args, const Loc &loc,
                  const std::string &generic, const Substitution &outer = {});
void check_type_params(const std::vector<TypeParam> &params, const std::string &generic);  // was check_type_defaults
bool check_trait_arguments(const ImplInfo &impl);
bool same_bounds(const Decl &declared, const Decl &defined, const Substitution &trait);   // no longer static
void infer_from_bounds(InferredTypeArgs &inferred);

// src/sema/check_infer.cpp, struct InferredTypeArgs, after `fixed`
std::vector<std::string> through;     // per parameter: why a bound could not decide it, for settle_type_args

// src/sema/types.h (moved from check_copies.cpp's anonymous namespace)
bool holds_param(const SemType *type);
```

---

## Internal Structure

`implemented_arguments` is the one place that knows where a type's trait arguments come from:

```cpp
std::optional<std::vector<const SemType *>> Checker::implemented_arguments(const SemType *type, const Symbol &trait) {
    const SemType *unqualified = _types.without_quals(type);

    if (unqualified->kind == SemKind::Param) {
        for (const NamePath &bound : unqualified->param->bounds) {
            if (bound.sym == &trait) {
                return bound_arguments(bound);
            }
        }

        return std::nullopt;
    }

    const ImplInfo *impl = find_type_trait_impl(_impls, unqualified, trait);

    if (impl == nullptr) {
        return std::nullopt;
    }

    // A generic trait impl's parameters are the struct's, in order (spec 8.6).
    Substitution instance = impl->decl->type_params.empty()
                                ? Substitution{}
                                : bind_type_params(impl->decl->type_params, unqualified->tag->type_args);
    std::vector<const SemType *> args;

    for (const SemType *arg : trait_arguments(*impl)) {
        args.push_back(_types.substitute(arg, instance));
    }

    return args;
}
```

`satisfies` keeps its order: a type parameter by its bounds, then an operator trait as C defines it (`std::ops`' traits take no arguments), then the impl; it now also requires `same_arguments(*implemented_arguments(…), args)`, and checks a generic impl's bounds with `required_arguments(bound, instance binding)`.

Both accessors go through one helper, `lowered_arguments`, which lowers a list once, in the module given. Lowering one list can check a generic struct's bounds, which can ask for the same list again: with `struct Box<T: Tr<int>>`, lowering the arguments of `impl Tr<Box<X>> for X` checks that `X` satisfies `Tr<int>`, which needs those arguments. Cove cannot decide that, so a request for a list while it is being lowered is an error that says so, and the inner caller gets an empty list, which `same_arguments` lets pass. Without the guard, `lower_type_args`, which tests only `out.empty()`, would lower the list a second time inside the first and leave every argument in it twice. `_decls_in_progress` guards `decl_type` the same way ([check_type.cpp:452](../src/sema/check_type.cpp#L452)).

```cpp
const std::vector<const SemType *> &Checker::lowered_arguments(const std::vector<Type *> &written,
                                                                std::vector<const SemType *> &out,
                                                                const Module *module) {
    static const std::vector<const SemType *> none;

    if (!out.empty() || written.empty()) {
        return out;
    }

    if (!_arguments_in_progress.insert(&out).second) {
        error(written.front()->loc, "these type arguments are needed to check the bounds of the types they name, "
                                    "which Cove cannot decide (spec 8.7)");

        return none;  // a list of another length, which same_arguments lets pass
    }

    const Module *outer = std::exchange(_module, module);
    lower_type_args(written, out);
    _module = outer;
    _arguments_in_progress.erase(&out);

    return out;
}

const std::vector<const SemType *> &Checker::bound_arguments(const NamePath &bound) {
    // Bounds are reached through `const TypeParam *`; the checker fills the AST as it goes, as made_expr does
    // (check_expr.cpp:1896).
    NamePath &written = const_cast<NamePath &>(bound);

    return lowered_arguments(written.type_args, written.type_arg_types, spelling_module(bound));
}
```

`trait_arguments(impl)` is `lowered_arguments(impl.decl->trait.type_args, impl.decl->trait.type_arg_types, impl.module)`.

`infer_from_bounds`, run once after the first pass of `infer_type_args` and before the constants:

```cpp
for (bool changed = true; std::exchange(changed, false);) {
    for (size_t j = 0; j < inferred.own.size(); j++) {
        const SemType *decided = inferred.types[j];

        for (const NamePath &bound : inferred.own[j].bounds) {
            if (decided == nullptr || is_unknown(decided) || bound.sym == nullptr) {
                continue;
            }

            const std::vector<const SemType *> &wanted = bound_arguments(bound);
            std::optional<std::vector<const SemType *>> implemented = implemented_arguments(decided, *bound.sym);
            // no impl: for each own parameter i that some wanted[k] holds (substituting it changes wanted[k]), set
            //   inferred.through[i], if empty, to "'<decided>', the type of '<own[j]>', does not implement trait '<Tr>'"
            // else: for k < min(sizes), match_type_args(_types, wanted[k], (*implemented)[k], inferred, inferred.by[j]),
            //   and set `changed` when a parameter was decided that was not before
        }
    }
}
```

`settle_type_args`' "no argument decides it" case appends `, and ` and `through[i]` in place of `, and it has no default` where `through[i]` is set.

---

## Ordered Implementation Steps

1. **AST and parser.**
    - [src/parse/ast.h:625](../src/parse/ast.h#L625), `TraitDecl`: add `type_params` and `signature_end` (Public API).
    - [src/parse/parse_decl.cpp:753](../src/parse/parse_decl.cpp#L753), `parse_trait`: after the name, `if (at("<"))` parse `trait->type_params` with `parse_type_params()` and call `reject_type_defaults` on them; `push_type_params(trait->type_params)` before `{` and `pop_scope()` after the closing `}`; set `trait->signature_end = previous_end_loc();` before `expect("{", …)`; set `_trait = trait` before the items and `nullptr` after.
    - `parse_type_params` ([parse_decl.cpp:556](../src/parse/parse_decl.cpp#L556)): after each `params.back().bounds.push_back(parse_name_path())`, `if (at("<"))` parse that bound's `type_args` with `parse_type_args()`; `close_angle` already splits `>>` in `<X: Matrix<T>>`.
    - `parse_impl` ([parse_decl.cpp:647](../src/parse/parse_decl.cpp#L647)): delete the `"a trait takes no type arguments"` check, so `impl->trait` keeps the arguments `parse_impl_type` read.
    - `reject_impl_param_names` ([parse_decl.cpp:525](../src/parse/parse_decl.cpp#L525)) becomes `reject_outer_param_names(decl, outer, owner)`, its message `"type parameter 'T' already names a type parameter of the " + owner`; `check_generic_declaration` ([parse_decl.cpp:479](../src/parse/parse_decl.cpp#L479)) calls it with `_impl->type_params, "impl (spec 8.6)"` where it called the old one, and with `_trait->type_params, "trait (spec 3.3)"` when `ctx == DeclContext::Trait` and `_trait` has type parameters.
    - `reject_type_defaults`' message ([parse_decl.cpp:518](../src/parse/parse_decl.cpp#L518)): `an impl's, a trait's, a trait's function's and a trait impl's function's take none (spec 8.2)`; update `tests/errors/type_default_trait/expect`, `type_default_trait_impl/expect` and `type_default_impl/expect`.
    - Check: `grep -n "a trait takes no type arguments" src/` finds nothing.

2. **Resolution**, [src/sema/resolve.cpp](../src/sema/resolve.cpp).
    - `declare_type_params` ([resolve.cpp:1378](../src/sema/resolve.cpp#L1378)): in the second loop, before the default, `resolve_type` each `Type *` of each bound's `type_args`, so that a bound may name a parameter declared after it.
    - `resolve_trait` ([resolve.cpp:237](../src/sema/resolve.cpp#L237)): `push_scope()` and `declare_type_params(trait.type_params)` before the items, `pop_scope()` after.
    - `resolve_impl` ([resolve.cpp:196](../src/sema/resolve.cpp#L196)): after the target's arguments, `resolve_type` each of `impl.trait.type_args`.
    - [src/sema/unused_imports.cpp:584](../src/sema/unused_imports.cpp#L584): add a loop over `module.ast.all<TraitDecl>()` calling `bounds(trait.type_params)`. The arguments' types are counted by the walk over `all<Type>()` already.

3. **Move `holds_param`** from the anonymous namespace of [src/sema/check_copies.cpp:17](../src/sema/check_copies.cpp#L17) to `types.cpp`, declared in [src/sema/types.h](../src/sema/types.h) beside `type_parts` (line 297).

4. **Arguments and satisfaction**, [src/sema/check_type.cpp](../src/sema/check_type.cpp), with the declarations in [check_internal.h](../src/sema/check_internal.h) (lines 556–563).
    - Add `lowered_arguments`, `trait_arguments` and `bound_arguments` (Internal Structure), `required_arguments` (each of `bound_arguments(bound)` put through `_types.substitute` with `binding`), `implemented_arguments`, `same_arguments` (true if the sizes differ, else each pair equal or either unknown), `bound_spelling` (`Matrix<float>`, or the bare name with no arguments) and `argument_count_problem` (`trait 'Matrix' takes 1 type argument, but <giver> gives none`; `takes no type arguments` for a trait without parameters, using `expected_type_args` of [lookup.cpp:698](../src/sema/lookup.cpp#L698) otherwise).
    - `satisfies` ([check_type.cpp:203](../src/sema/check_type.cpp#L203)) takes `args` (Internal Structure). Update its other caller, `struct_operator_type` ([check_impl.cpp:708](../src/sema/check_impl.cpp#L708)), to pass `{}`.
    - `check_bounds` ([check_type.cpp:236](../src/sema/check_type.cpp#L236)) takes `outer`, builds `binding` = `outer` plus each `params[i]` bound to `args[i]`, and tests `satisfies(args[i], *bound.sym, required_arguments(bound, binding))`. Its message names `bound_spelling(trait, required)` in place of the bare trait name and, when `implemented_arguments(args[i], trait)` has a value that differs, ends `: it implements '<bound_spelling(trait, implemented)>'` before ` (spec 8.7)`.
    - `check_function_bounds` ([check_type.cpp:266](../src/sema/check_type.cpp#L266)): pass `bind_function_type_args(function, args)` as `outer` to both of its `check_bounds` calls.
    - Rename `check_type_defaults` ([check_type.cpp:252](../src/sema/check_type.cpp#L252)) to `check_type_params` and update its two callers ([check.cpp:155](../src/sema/check.cpp#L155), [check.cpp:422](../src/sema/check.cpp#L422)). For each bound with a `sym`: when `bound_arguments(bound).size()` differs from the trait's parameter count, report `argument_count_problem(trait, size, "the bound of type parameter '<name>'") + " (spec 8.7)"` at `bound.loc()`; else `check_bounds(trait's type_params, args, bound.loc(), trait name, {{&self_param, _types.type_param(param)}})`. The default's existing check runs only when no bound of the parameter has arguments that `holds_param`.
    - Check: `grep -n "check_type_defaults" src/` finds nothing.

5. **Impls and conformance**, [src/sema/check_impl.cpp](../src/sema/check_impl.cpp).
    - `check_impls` ([check_impl.cpp:138](../src/sema/check_impl.cpp#L138)): call `check_type_params(impl.decl->type_params, impl.type->name)` for each impl; for a trait impl, run `check_trait_conformance` only when `check_trait_arguments(impl)` returns true.
    - New `check_trait_arguments`: when `trait_arguments(impl).size()` differs from the trait's parameter count, report `argument_count_problem(trait, size, "this impl") + " (spec 3.3)"` at `impl.decl->trait.loc()` and return false; else `check_bounds(trait's type_params, args, impl.decl->trait.loc(), trait name, {{&self_param, impl_target_type(impl)}})` and return true.
    - New `trait_substitution(impl)`: `Self` to `impl_target_type(impl)` and each trait parameter to its argument. `check_trait_function` ([check_impl.cpp:328](../src/sema/check_impl.cpp#L328)) passes it to `same_signature` in place of the `Self`-only substitution, and to `same_bounds`.
    - `same_bounds` ([check_impl.cpp:374](../src/sema/check_impl.cpp#L374)) compares, at each position, the set of pairs (trait, arguments): the declared function's bound arguments put through `trait`, the defined function's put through a substitution of each of its own parameters by the declared one's at its position, as `same_signature` builds `own`.
    - `bound_member` ([check_type.cpp:295](../src/sema/check_type.cpp#L295)): set `.bound = &bound`.
    - `bound_method_call_type` ([check_impl.cpp:528](../src/sema/check_impl.cpp#L528)): return unknown with no message when `bound_arguments(*found.bound)` and the trait's parameters differ in count (reported at the bound). Build `outer` = the trait's parameters bound to those arguments, plus `Self` to `self`, before the own arguments; pass `_types.substitute(decl_type(found.declared), outer)` to `infer_type_args`, `outer` to `check_bounds`, and add the own binding to `outer` for `member->sem`.

6. **Inference**, [src/sema/check_infer.cpp](../src/sema/check_infer.cpp).
    - `InferredTypeArgs` (line 23): add `through`, sized `own.size()` in `infer_type_args`' initializer (line 118).
    - Add `infer_from_bounds` (Internal Structure). In `infer_type_args`' loop (line 145), after the pass with `late == false` has set `fixed`, call it and set `fixed` again for what it decided, so the constants' pass sees those parameters fixed.
    - `settle_type_args`' missing case (line 241): `"no argument decides it, and " + (through[i].empty() ? "it has no default" : through[i])`.

7. **Modules and the editor index.**
    - [src/sema/check.cpp:62](../src/sema/check.cpp#L62), `check_module`'s trait branch: call `check_type_params(group->trait->type_params, group->trait->name.name)` before the items.
    - [src/sema/index.cpp:973](../src/sema/index.cpp#L973): span the trait with `trait.signature_end` in place of `after(trait.name)`, and call `type_params(trait.type_params)`.
    - `bound_methods` ([index.cpp:657](../src/sema/index.cpp#L657)): add to the substitution each trait parameter bound to `bound.type_arg_types[i]`, for `i` below both sizes, so completion shows `float (const X *)` for `X: Measure<float>`.
    - Check: `make` and `make lint` pass; `make PROFILE=release` before the next steps' queries.

8. **Compiler tests** (`## Expected Behaviour` lists the cases).
    - `tests/run/trait_type_parameters/` (`main.cove`, `expected.txt`): cases 1, 2, 7, 8, 10, 11, 12, 14 and 15.
    - `tests/diagnostics/trait_type_parameters/` (`main.cove`, `expected.txt`): cases 3, 4, 5, 6, 9, 13, 16, 17, 18, 19, 20 and 25.
    - `tests/errors/trait_type_param_default/`, `tests/errors/trait_type_param_shadow/` and `tests/errors/trait_args_in_qualified_call/`: cases 21, 22 and 23, each a parse error that stops the build.
    - `tests/format/types/main.cove` and `expected.cove`: a `trait Pick<T> {…}`, an impl `impl Pick<int> for …` and a bound `<X: Pick<T>, T>` spaced badly, laid out as `cove fmt` lays out a struct's parameters.
    - [tests/project/test_index.sh](../tests/project/test_index.sh), after the bound-completion block at line 1583: case 24.

9. **`std::math`**, [lib/std/math.cove](../lib/std/math.cove). First run `cove_refs` on `FloatVector`, `DoubleVector`, `FloatMatrix` and `DoubleMatrix` with `path` `tests/std`: expect uses only in `math.cove` and `math_test.cove`. Edit from the bottom of the file up, since deleting a trait moves the lines after it.
    - Doc comments that name `DoubleVector` (lines 3297, 3784, 3914): `` as `Vector<double>`'s `sincos` `` and `` `sin` `` likewise.
    - The six impls of lines 3003, 3023, 3055 (`impl DoubleMatrix for Mat2d` …) and 2533, 2633, 2737 (`impl DoubleVector for Vec2d` …): `impl Matrix<double> for Mat2d`, `impl Vector<double> for Vec2d`, and so on; bodies unchanged.
    - Delete `trait DoubleMatrix` with its doc comment (lines 2950–3001) and `trait DoubleVector` with its doc comment (lines 2248–2531).
    - The six `float` impls (lines 548, 644, 746, 1012, 1032, 1063): `impl Vector<float> for Vec2f`, `impl Matrix<float> for Mat2f`, and so on.
    - `trait FloatMatrix` (line 975) becomes `trait Matrix<T>`, `float determinant()` becoming `T determinant()`. Its doc comment: "What every square matrix of `float` or `double` elements has, for `Mat2f`, `Mat3f` and `Mat4f`, which implement `Matrix<float>`, and `Mat2d`, `Mat3d` and `Mat4d`, which implement `Matrix<double>`: …", the rest as today. Its example keeps `invertible`, bounded `<T: math::Matrix<float>>`, and adds `T determinant_of<X: math::Matrix<T>, T>(const X *m) { return m.determinant(); }` with a comment saying that a call reads `T` from the matrix's impl. `determinant`'s `Cost:` states both forms' 4×4 cost, from the two traits' texts.
    - `trait FloatVector` (line 276) becomes `trait Vector<T>`, `float` in `dot`, `length`, `length_squared`, `distance` and `lerp`'s `t` becoming `T`, and each `Returns:` item labelled `float` labelled `T`. Its doc comment opens "What every vector of `float` or `double` lanes has, for `Vec2f`, `Vec3f` and `Vec4f`, which implement `Vector<float>`, and `Vec2d`, `Vec3d` and `Vec4d`, which implement `Vector<double>`: …"; its example bounds `longer` by `math::Vector<float>`. The functions whose two doc comments differ take both texts by the merge rule of `## Architecture Decisions`: `normalize` (the range of squared lengths), `normalize_fast`, `sin`, `sin_fast` and `cos_fast` (description and `Cost:`). Run `diff` on the two traits with `double` renamed to `float` before deleting `DoubleVector`, to find each difference.
    - The module doc comment (lines 6–8): "the traits `Vector` and `Matrix`, such as `v.dot(w)`, lane-wise `sin` and `m.inverse()`, …".
    - [tests/std/source/math_test.cove](../tests/std/source/math_test.cove): `sum_lengths<T: math::Vector<float>>` (line 115) and `sum_lengths_d<T: math::Vector<double>>` (line 143); add `determinant_of<X: math::Matrix<T>, T>` beside them and a test `a_generic_reads_the_element_type_from_the_impl`: `determinant_of(&m)` is `-2` as a `float` for `Mat2f m = { { 1, 2 }, { 3, 4 } }`, and as a `double` for the `Mat2d` of the same elements.
    - Check: `grep -rn "FloatVector\|DoubleVector\|FloatMatrix\|DoubleMatrix" lib/ tests/ docs/std/` finds nothing; `make PROFILE=release api-docs`.

10. **Documents and decisions** (`## Documentation Impact`), then `ARCHITECTURE.md`'s paragraphs for the parser (item 2: `parse_trait`'s type parameters, a bound's and an impl head's trait arguments), resolution (item 3: the trait's scope, the bounds' arguments) and the checker (item 4: `trait_arguments`, `bound_arguments`, `implemented_arguments`, satisfaction with arguments, `check_trait_arguments`, `infer_from_bounds`), and the editor index's trait span and type parameters.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_infer.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/index.cpp` |
| Create | `tests/run/trait_type_parameters/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/trait_type_parameters/main.cove`, `expected.txt` |
| Create | `tests/errors/trait_type_param_default/main.cove`, `expect` |
| Create | `tests/errors/trait_type_param_shadow/main.cove`, `expect` |
| Create | `tests/errors/trait_args_in_qualified_call/main.cove`, `expect` |
| Modify | `tests/errors/type_default_trait/expect`, `tests/errors/type_default_trait_impl/expect`, `tests/errors/type_default_impl/expect` |
| Modify | `tests/format/types/main.cove`, `tests/format/types/expected.cove` |
| Modify | `tests/project/test_index.sh` |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `docs/api/std/math.md`, `docs/api/std/types/vector.md`, `docs/api/std/types/matrix.md` (written by `make api-docs`) |
| Modify | `docs/spec/3-impl-blocks-and-traits.md`, `docs/spec/8-generics.md` |
| Modify | `docs/rationale/traits.md`, `docs/rationale/generics.md` |
| Modify | `docs/tour.md`, `README.md`, `docs/conventions.md`, `docs/std/math.md` |
| Modify | `.agents/ssot/impls-and-traits.md`, `.agents/ssot/generics.md`, `.agents/ssot/std-math.md`, `.agents/ssot/README.md` |
| Modify | `ARCHITECTURE.md` |

---

## Expected Behaviour

Unless a case says otherwise, the program declares `trait Matrix<T> { T determinant() const; }`, `typedef float<2,2> Mat2f;` and `typedef double<3,3> Mat3d;` with `impl Matrix<float> for Mat2f` and `impl Matrix<double> for Mat3d` in module `main`, `T total<X: Matrix<T>, T>(const X *m) { return m.determinant(); }` and `bool invertible<X: Matrix<float>>(const X *m)`. All cases are unit-testable through `make test`'s checks.

| # | Source | Result |
| --- | --- | --- |
| 1 | `m.determinant()` on a `Mat2f m` | calls `main__float_x2x2__main__Matrix__determinant(&m)`; type `float` |
| 2 | `Matrix::determinant(&d)` on a `Mat3d d` | the `double` impl's function, as today's qualified call |
| 3 | `impl Matrix<double> for Mat2f` beside the `float` one | `tests/errors/trait_impl_twice`'s error, unchanged |
| 4 | `impl Matrix for Mat2f` | `trait 'Matrix' takes 1 type argument, but this impl gives none (spec 3.3)` at `Matrix` |
| 5 | `impl Show<int> for P`, `trait Show` without parameters | `trait 'Show' takes no type arguments, but this impl gives 1 (spec 3.3)` |
| 6 | `bool f<X: Matrix>(const X *m)` | `trait 'Matrix' takes 1 type argument, but the bound of type parameter 'X' gives none (spec 8.7)` at the bound; the body's `m.determinant()` then reports nothing more |
| 7 | `invertible(&a)` on a `Mat2f a`; in its body, `float d = m.determinant();` | accepted |
| 8 | `total(&d)` on a `Mat3d d` | `total<double<3,3>, double>`, returning a `double` |
| 9 | `invertible(&d)` on a `Mat3d d` | `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'invertible': it implements 'Matrix<double>' (spec 8.7)` |
| 10 | `scaled(&d, 2)`, `T scaled<X: Matrix<T>, T>(const X *m, T k)` | `T = double`; 2 converts; `scaled(&d, -1)` too, since `double` holds -1 |
| 11 | `T outer<Y: Matrix<U>, U>(const Y *m) { return total(m); }`, called on a `Mat3d` | accepted: `total<Y, U>` inside, `total<double<3,3>, double>` in the copy |
| 12 | `trait Holder<T> { T first() const; }`, `impl<T> Holder<T> for Stack<T>`, `T get<S: Holder<T>, T>(const S *s)` | `get(&s)` on a `Stack<int>` returns an `int` |
| 13 | `scaled(&d, 2.0f)` | `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'scaled': it implements 'Matrix<double>' (spec 8.7)` |
| 14 | `trait Ordered<T: ops::Ord> { T key() const; }`, `impl Ordered<int> for Item`, `T top<X: Ordered<T>, T: ops::Ord>(const X *x)` | accepted |
| 15 | `trait Picker<T> { U pick<U: Holder<T>>(U a) const; }`, `impl Picker<int> for Item { U pick<U: Holder<int>>(U a) const … }` | conforms |
| 16 | case 15 with `U pick<U: Holder<long>>` in the impl | `'pick' does not match trait 'Picker': its type parameters or their bounds differ (spec 3.3, 8.7)` |
| 17 | `total(&p)`, `struct P` with no `Matrix` impl | `cannot infer type parameter 'T' of 'total': no argument decides it, and 'struct P', the type of 'X', does not implement trait 'Matrix'; write the type arguments after its name, as in 'total<struct P, int>(…)' (spec 8.3)` at `total` |
| 18 | `int n = m.determinant();` in `total`'s body | the error spec 8.4 gives for a `T` converting to `int` |
| 19 | `impl Ordered<Point> for Item`, `Point` without `ops::Ord`; `T low<X: Ordered<T>, T>(const X *x)` | `'struct Point' does not satisfy the bound 'Ord' of type parameter 'T' of 'Ordered' (spec 8.7)` at the impl head, and `'T' does not satisfy the bound 'Ord' of type parameter 'T' of 'Ordered' (spec 8.7)` at `low`'s bound |
| 20 | `struct Grid<T, X: Holder<T> = Stack<int>> { X cells; }`; `Grid<int> g;` and `Grid<long> h;` | the declaration and `Grid<int>` are accepted; `Grid<long>` reports `'struct Stack<int>' does not satisfy the bound 'Holder<long>' of type parameter 'X' of 'Grid': it implements 'Holder<int>' (spec 8.7)` |
| 21 | `trait Tr<T = int> { T get() const; }` | `a type parameter takes a default only on a struct, or on a function declared at file scope or in an inherent impl; an impl's, a trait's, a trait's function's and a trait impl's function's take none (spec 8.2)` |
| 22 | `trait Tr<T> { T get<T>() const; }` | `type parameter 'T' already names a type parameter of the trait (spec 3.3)` |
| 23 | `Matrix<float>::determinant(&m)` | the parse error it is today, `expected an expression, found 'float'` |
| 24 | `cove check --index` of `trait Measure<T> { T size() const; }` and `float total<X: Measure<float>>(X a) { return a.size(); }` | completion after `a.` lists `size` with `float (const X *)`; `T` of the trait has a `typeParameter` decl line; the trait's `span` line ends after `<T>` |
| 25 | `struct Box<T: Tr<int>> { T v; }`, `trait Tr<T> { T get() const; }`, `struct X { int n; }`, `impl Tr<Box<X>> for X` | `these type arguments are needed to check the bounds of the types they name, which Cove cannot decide (spec 8.7)` at `Box<X>`, once, and no other error |

---

## Verification

- `make` and `make lint` pass.
- Size, from the worktree, against the commit the branch starts from:

    ```sh
    base=$(git merge-base HEAD feature/std-math-array-functions)
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 420
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 250
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 330
    ```

- `grep -rn "FloatVector\|DoubleVector\|FloatMatrix\|DoubleMatrix" lib/ tests/ docs/ .agents/ssot/ README.md` finds nothing.
- `python3 tools/docs/gen_api.py --check` passes after `make PROFILE=release api-docs`; the API page of `std::math` shows `trait Vector<T>` and `trait Matrix<T>` as their signatures, and `impl Vector<float> for Vec2f` among `Vec2f`'s impls.
- The new and changed `tests/run`, `tests/errors`, `tests/diagnostics`, `tests/format` and `test_index.sh` checks pass alone, then `cove test` in `tests/std`, then the whole `make test`, run through the project's memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- Manual: in VS Code, hover `T` in `trait Matrix<T>`'s `determinant` and go to its definition; complete after `m.` in `invertible`'s body and see `determinant` typed `float`.

---

## Documentation Impact

- **Spec:** [docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md) 3.3 (the rules of `## Public API`, an example beside `Incrementable`), 3.6 (one sentence: the names spell no trait arguments); [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.2 (defaults' first bullet), 8.3 (the inference bullet and the error row of case 17), 8.7 (bounds with arguments, the satisfaction table gaining a `Matrix<float>` column, the default rule of case 20).
- **Rationale:** [docs/rationale/traits.md](../docs/rationale/traits.md) gains a "Type parameters" part: a whole-file example (`// measure.cove`, a `trait Measure<T>` with two impls and a bounded generic) beside its generated C, why (one trait per concept, read by inference because a type has one impl), cost (none: the same calls), and not chosen (associated typedefs; several impls per type with different arguments, as Rust allows). [docs/rationale/generics.md](../docs/rationale/generics.md): one sentence in its inference part on reading a parameter from a bound's impl.
- **Tour:** [docs/tour.md](../docs/tour.md), section 8's "Bounds and operators" (line 877): a short paragraph and fragment with `trait Measure<T>`, `X: Measure<float>` and `total(&c)` inferring `T`.
- **README:** line 68: "Traits: compile-time contracts, checked by the compiler, which may take type parameters, `trait Matrix<T>` ([why](docs/rationale/traits.md))".
- **Conventions:** [docs/conventions.md](../docs/conventions.md), "Modules, types and traits" (line 433): a trait whose functions differ only in an element type takes it as a type parameter, `trait Matrix<T>`, not one trait per type.
- **`docs/from-c.md`:** no change; its C-patterns table has no row a trait's type parameters change, and its symbol-name table (line 96) holds.
- **`docs/std/math.md`:** lines 75 and 93: "`Vector<T>` is the trait that `Vec2f` to `Vec4f` implement as `Vector<float>` and `Vec2d` to `Vec4d` as `Vector<double>`, so a generic function can take any vector of one lane type, `<V: math::Vector<float>>`, …", and `Matrix<T>` likewise.
- **API reference:** `make PROFILE=release api-docs` rewrites `docs/api/std/math.md`, `types/vector.md` and `types/matrix.md`.
- **Decisions** ([.agents/ssot/impls-and-traits.md](../.agents/ssot/impls-and-traits.md)), a "Trait type parameters" part:

    - The user's decisions of 2026-12-20: trait type parameters over associated typedefs; one impl per type whatever its arguments; inference from the decided type's impl; the work branching from `feature/std-math-array-functions`.
    - This plan's choices, open to change: a bound and an impl head state every argument, any type argument of spec 8.3; trait parameters take bounds and no defaults; a trait function's own parameter is not named like the trait's; the checker lowers arguments lazily, and a list needed to check its own bounds is an error saying Cove cannot decide it; unknown or miscounted lists match silently after their error; inference reads bounds between the arguments and the constants, an argument's type winning; a default whose bound names a type parameter is checked at each use; `std::math`'s doc comments merge with "In `float`" and "In `double`" paragraphs.
    - The index line in [.agents/ssot/README.md](../.agents/ssot/README.md) gains "traits with type parameters, one impl per type whatever its arguments"; [.agents/ssot/generics.md](../.agents/ssot/generics.md) gains one sentence under the inference decision pointing to the new part.
    - [.agents/ssot/std-math.md](../.agents/ssot/std-math.md) lines 3–4, 75, 91 and 128–129, and its README line 35: the new trait names.

---

## Potential Challenges

- **`>>` after a bound's arguments:** `<X: Matrix<T>>` closes two lists; `parse_type_args` uses `close_angle`, which splits it, so test it in case 7's form.
- **A check that runs before every bound's arguments are lowered:** `check_impls` runs first and calls `satisfies` on type parameters; the lazy accessors make every order work, so no caller may read `type_arg_types` of a bound or impl directly but the index, which runs after the checker.
- **Recursion through a bound:** lowering an impl's arguments can check a generic struct's bounds, which can ask for the same impl's arguments; `lowered_arguments` reports it (case 25) and the outer lowering still fills the list once, so no count error follows. Without the guard the list would hold each argument twice.
- **`std::math`'s line numbers move** with every deletion: edit bottom up, or find each line by its text.
- **The API reference's links:** gen_api links a backticked declaration name in a doc comment; `` `Vector<double>` `` with its arguments may stay plain code, which is correct; check the generated page.
- **Copies:** a bound call in a copy picks the impl by `find_type_trait_impl` as today; nothing in `src/backend/` changes. If a copy fails to compile, the cause is the checker's types, not the backend.

---

## Critical Files

- [src/sema/check_impl.cpp](../src/sema/check_impl.cpp) — `check_trait_function`'s `Self` substitution (line 328), the precedent for the arguments; `bound_method_call_type` (line 528).
- [src/sema/check_type.cpp](../src/sema/check_type.cpp) — `satisfies`, `check_bounds`, `check_type_defaults`, `lower_type_args`.
- [src/sema/check_infer.cpp](../src/sema/check_infer.cpp) — `match_type_args`, the two passes, `settle_type_args`.
- [src/sema/check_constant.cpp:852](../src/sema/check_constant.cpp#L852) — `decide_enum`'s `std::exchange(_module, …)`, the precedent for the lazy accessors.
- [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp) — `parse_trait`, `parse_impl`, `parse_type_params`, `check_generic_declaration`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp) — `declare_type_params`, `resolve_trait`, `resolve_impl`.
- [src/sema/impls.h:147](../src/sema/impls.h#L147) — `find_type_trait_impl`.
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.3 and 8.7, [docs/spec/3-impl-blocks-and-traits.md](../docs/spec/3-impl-blocks-and-traits.md) 3.3.
- [research/lane-type-generics.md](../research/lane-type-generics.md) section 5.1 (in the main tree only).

---

## Non-Goals

- **The bound `ops::Float`, constants of `T`, `T<N>` and `T<C,R>` in generic code:** plan 2. A body generic over both precisions can call a bound's methods and return their results, but cannot do arithmetic on `T` until then.
- **Generic impls on vector and matrix families, per-function hiding, and merging `std::math`'s twin impls and quaternions:** plans 3 and 4. The twelve impls stay as they are.
- **Associated typedefs** and **several impls of one trait per type with different arguments:** decided against (user decision, 2026-12-20).
- **Type arguments in a qualified call,** `Matrix<float>::determinant(&m)`: it stays today's parse error (case 23), since one impl per type needs none.
- **Inference for generic structs** from their bounds: only calls infer (spec 8.3).
- **A bound naming one trait twice,** `X: Matrix<float> + Matrix<double>`: accepted at the declaration and never satisfied; each use reports the bound it fails, with the arguments the type has.

---

## Addendum: Size

Code lines, counted as the `## Verification` formula counts them, braces on lines of their own included:

| Part | Code lines |
| --- | --- |
| Parser and AST: `TraitDecl` fields, `parse_trait`, a bound's arguments, `reject_outer_param_names`, `_trait`; the deleted check | 16 |
| Resolution and unused imports: bound arguments, the trait's scope, an impl's trait arguments, trait bounds | 14 |
| `lowered_arguments`, `trait_arguments`, `bound_arguments`, `required_arguments` | 31 |
| `implemented_arguments`, `same_arguments`, `bound_spelling`, `argument_count_problem` | 38 |
| `satisfies`, `check_bounds`, `check_function_bounds` | 22 |
| `check_type_params`, `check_impls`, `check_trait_arguments`, `trait_substitution`, `same_bounds` | 48 |
| `bound_member`, `bound_method_call_type`, `struct_operator_type` | 9 |
| `infer_from_bounds`, `through`, `settle_type_args` | 30 |
| Index: the trait's span and parameters, `bound_methods` | 5 |
| `holds_param` moved | 2 |
| **Total** | **about 215** |

The budget of 250 leaves about a sixth for the conventions' braces and multi-line expressions, which made plan `type-argument-inference` exceed its estimate by a third. The research report estimated 150 to 250 code lines for this layer ([research/lane-type-generics.md](../research/lane-type-generics.md) section 8).

---

## Notes

[^precedent-self]: Searched for: how a trait's declarations meet an impl's (`check_trait_function`, `same_signature`), how a generic's parameters are declared and scoped (`parse_type_params`, `push_type_params`, `declare_type_params`), and how a bound reaches a trait (`TypeParam::bounds`, `lookup_trait_path`). `Self` in a trait is already a `TypeParam` substituted by the impl's type through a `Substitution`, so trait parameters are more entries in the same map, at conformance, at a bound call and in the index. No new mechanism is needed.

[^names]: With one impl of a trait per type, `Mat2f`'s `Matrix` functions need no arguments to be told apart, so the C names, mocks (`mock(Mat2f::Matrix::determinant, …)`), qualified calls and the index's containers stay as they are. Plan 3's family impls name their copies after the impl's arguments (spec 8.5), which is also independent of the trait's arguments.

[^lazy]: Collection reads impl heads before resolution with `impl_head_type`, which cannot read a type parameter: `impl<T> Holder<T> for Stack<T>` would fail there, and teaching it type parameters would leak them into the typedefs and defaults it reads in other modules. The checker reads every name already resolved. Its first step, `check_impls`, calls `satisfies`, which needs other impls' and bounds' arguments in whatever order the impls come; lowering each list when it is first needed, with the module that spells it, gives the same answer in any order, as `decide_enum` does for enum types. Eager lowering in a first pass was rejected because lowering one list can check a generic struct's bounds, which needs another list not lowered yet.

[^any-type-argument]: The research report proposed the types an impl on one instance can name (spec 8.2's list). One lowering for impl heads and bounds, the checker's `lower_type_args`, gives spec 8.3's list instead, which also admits a generic impl's own parameters and pointers to functions. It is the simpler rule and a superset of the proposal.

[^bare-bound]: A bare `X: Matrix` would mean "with any arguments", which needs either associated-typedef machinery to name them in the body or a second inference rule; both were decided against. An error that names the count and the trait is one line of the count check shared with impl heads.

[^silent]: The checker's convention: an unknown type, an earlier error's, "wins and clashes with nothing" (`match_type_args`), and inference stops "silently after the error that left it" (`settle_type_args`). A wrong count is always reported, at its impl head (`check_trait_arguments`) or its bound (`check_type_params`), both of which run for every declaration; matching silently elsewhere keeps one error per cause.

[^default-skip]: A default's bounds are checked at the declaration with only that parameter bound, so a bound naming another parameter, `X: Holder<T> = Stack<int>`, would compare `Holder<int>` with `Holder<T>` and fail whatever `T` becomes. Spec 8.2 already checks a default's bounds again at each use that takes it, where every parameter is bound, so skipping the declaration's check for such a parameter loses nothing the use does not report.

[^inference-order]: Constants decide last today (spec 8.3) because a literal's own C type is a weak hint. A type's impl is a strong one: it is the only type that can satisfy the bound. So the step runs before the constants, which lets `scaled(&d, 2)` mean `double` rather than fail as `Matrix<int>`. A parameter an argument decided is not overridden: the user's rule reads from the impl only a parameter the arguments leave out, and the bound error then names both arguments (case 13), where a clash message would name only the argument.

[^trait-param-bounds]: Parsing and resolving them is free, since `parse_type_params` and `declare_type_params` already handle bounds; checking them is two `check_bounds` calls, at an impl head and at a bound. Plan 4 declares `trait Vector<T: ops::Float>`, so leaving them out would only move them there.

[^no-defaults]: Spec 8.2 already refuses defaults on the parameters of a trait's functions and of impls. A default on a trait parameter would let a bound leave the argument out, which conflicts with the rule that a bound states every argument.

[^doc-merge]: `docs/conventions.md` (line 417) has a trait function's `Cost:` state the cost of each impl of the library that states none, so one trait function documenting both element types is the convention's form. The alternative, a doc comment on each `double` impl function that differs, would repeat each text three times (`Vec2d`, `Vec3d`, `Vec4d`).
